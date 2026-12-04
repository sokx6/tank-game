"""Run a local bot in official online practice matches."""

from __future__ import annotations

import argparse
import json
import os
import queue
import subprocess
import sys
import threading
import time
from getpass import getpass
from pathlib import Path

ROOT = Path(__file__).resolve().parent
SDK_ROOT = Path(os.environ.get("TEMP", "")) / "seedcup-wheel"
if SDK_ROOT.exists():
    sys.path.insert(0, str(SDK_ROOT))

from online_eval import login, play_room


def read_client_output(process, messages):
    for line in process.stdout:
        line = line.rstrip()
        messages.put(line)
        print(f"[client] {line}", flush=True)


def wait_for_login(process, messages, timeout):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if process.poll() is not None:
            raise RuntimeError("SeedCup 客户端提前退出")
        try:
            line = messages.get(timeout=0.5)
        except queue.Empty:
            continue
        if "已登录" in line:
            return
    raise TimeoutError("SeedCup 客户端登录超时")


def main():
    parser = argparse.ArgumentParser(description="使用指定程序参加线上人机练习")
    parser.add_argument("--games", type=int, default=2)
    parser.add_argument("--bot", default="my_bot.py:MyBot")
    parser.add_argument("--level", choices=("rookie", "mid", "strong", "boss"), default="boss",
                        help="人机档位，基础为 mid，进阶为 strong")
    parser.add_argument("--seed", type=int, default=int(time.time()) % 1_900_000_000)
    parser.add_argument("--timeout-per-pair", type=int, default=300)
    parser.add_argument("--username", default="U202613273")
    parser.add_argument("--policy", type=Path, help="NPZ weights for league_training.league_bot entrypoints")
    parser.add_argument("--server", default="https://tank.dian.org.cn")
    parser.add_argument(
        "--output",
        type=Path,
        default=ROOT / "results" / "online" / "online_results_live.json",
    )
    args = parser.parse_args()
    if args.games < 1:
        parser.error("--games must be positive")
    league_entrypoint = any(
        marker in args.bot.replace("\\", "/")
        for marker in ("league_training/league_bot.py:", "league_training.league_bot:")
    )
    policy_path = args.policy
    if policy_path is None and league_entrypoint:
        configured_path = os.environ.get("LEAGUE_POLICY_PATH")
        policy_path = Path(configured_path) if configured_path else ROOT / "league_training" / "weights.npz"
    if policy_path is not None:
        policy_path = policy_path.resolve()
        if not policy_path.is_file():
            parser.error(f"找不到模型权重：{policy_path}，请用 --policy 指定 NPZ 文件")
        from league_training.policy import load_weights

        if load_weights(policy_path) is None:
            parser.error(f"模型权重无效：{policy_path}")
    elif league_entrypoint:
        parser.error("LeagueBot 需要模型权重，请用 --policy 指定 NPZ 文件")
    if not SDK_ROOT.exists():
        parser.error(f"找不到 SeedCup SDK：{SDK_ROOT}")

    password = os.environ.get("SEEDCUP_PASSWORD") or getpass(f"{args.username} 密码: ")
    api = login(args.username, password)
    active = [
        room for room in api.request("/api/team/rooms")["rooms"]
        if room["status"] in ("waiting", "playing")
    ]
    if active:
        codes = ", ".join(f"{room['code']} ({room['status']})" for room in active)
        raise RuntimeError(f"账号已有进行中的练习房，未启动新测试：{codes}")

    client_env = os.environ.copy()
    client_env["PYTHONUTF8"] = "1"
    client_env["PYTHONPATH"] = os.pathsep.join(
        [str(SDK_ROOT), client_env.get("PYTHONPATH", "")]
    ).rstrip(os.pathsep)
    if policy_path is not None:
        client_env["LEAGUE_POLICY_PATH"] = str(policy_path)
    client_env["SEEDCUP_PASSWORD"] = password
    client = subprocess.Popen(
        [
            sys.executable,
            "-m",
            "seedcup.client.sdk",
            args.bot,
            "--server",
            args.server,
            "--username",
            args.username,
        ],
        cwd=ROOT,
        env=client_env,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        encoding="utf-8",
        errors="replace",
        bufsize=1,
    )
    client_env.pop("SEEDCUP_PASSWORD", None)
    password = None

    messages = queue.Queue()
    reader = threading.Thread(target=read_client_output, args=(client, messages), daemon=True)
    reader.start()
    results = []
    total_score = 0.0
    try:
        wait_for_login(client, messages, 30)
        print(f"开始 {args.games} 局线上 {args.level} 练习，起始种子 {args.seed}", flush=True)
        for pair in range((args.games + 1) // 2):
            seed = args.seed + pair
            room_results = play_room(api, seed, args.timeout_per_pair, min(2, args.games - len(results)), args.level)
            results.extend(room_results)
            args.output.parent.mkdir(parents=True, exist_ok=True)
            args.output.write_text(
                json.dumps(results, ensure_ascii=False, indent=2), encoding="utf-8"
            )
            wins = sum(item["outcome"] == "win" for item in results)
            draws = sum(item["outcome"] == "draw" for item in results)
            losses = sum(item["outcome"] == "loss" for item in results)
            details = []
            for row in room_results:
                score = row[f"{row['side']}_score"]
                total_score += score
                details.append(f"{row['outcome']} {row['side']} {score:.1f} 分")
            print(
                f"房间 {pair + 1} {'，'.join(details)}，累计 {wins} 胜 {draws} 平 {losses} 负，"
                f"总分 {total_score:.1f}，场均 {total_score / len(results):.1f}",
                flush=True,
            )
        print(f"线上结果已写入 {args.output}", flush=True)
    finally:
        if client.poll() is None:
            client.terminate()
            try:
                client.wait(timeout=5)
            except subprocess.TimeoutExpired:
                client.kill()
                client.wait()


if __name__ == "__main__":
    main()
