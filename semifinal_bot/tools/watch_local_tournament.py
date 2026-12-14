"""Show local tournament progress without starting games or touching the website."""

from __future__ import annotations

import argparse
import json
import time
from pathlib import Path


DEFAULT_RUN = Path(__file__).resolve().parents[2] / ".local" / "semifinal" / "tournament-v0-v100-final"


def render(status: dict, top: int) -> str:
    completed, total = status["completed_games"], status["total_games"]
    fraction = completed / total if total else 0
    filled = int(fraction * 30)
    eta = status.get("estimated_remaining_seconds")
    eta_text = f"{eta / 60:.1f} 分钟" if eta is not None else "待计算"
    lines = [
        f"本地对练 {status['state']}  更新于 {status.get('updated_at', '未知')}",
        f"[{'#' * filled}{'-' * (30 - filled)}] {completed:,}/{total:,} 局  {fraction:.1%}",
        f"速度 {status['games_per_second']:.2f} 局/秒  预计剩余 {eta_text}  失败 {status['failure_count']}",
        f"每版已赛 {status.get('minimum_games_per_version', '?')}–{status.get('maximum_games_per_version', '?')} 局",
        "排名  版本    局数    胜/平/负           胜率     得分率    平均塔血差",
    ]
    for rank, row in enumerate(status["standings"][:top], 1):
        count = row["games"]
        if not count:
            continue
        results = f"{row['wins']}/{row['draws']}/{row['losses']}"
        lines.append(f"{rank:>3}   {row['version']:<6} {count:>5}   {results:<17} "
                     f"{row['wins']/count:>7.1%}  {row['point_rate']:>7.1%}  "
                     f"{row['average_tower_difference']:>10.2f}")
    if status["state"] != "complete":
        lines.append("赛程尚未完成，当前名次仅供观察。得分率按胜 1、平 0.5、负 0 计算。")
    return "\n".join(lines)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run-dir", type=Path, default=DEFAULT_RUN)
    parser.add_argument("--seconds", type=float, default=5)
    parser.add_argument("--top", type=int, default=10)
    parser.add_argument("--once", action="store_true")
    args = parser.parse_args()
    if args.seconds <= 0 or args.top < 1:
        parser.error("seconds and top must be positive")
    try:
        while True:
            try:
                status = json.loads((args.run_dir / "status.json").read_text(encoding="utf-8"))
                if not args.once:
                    print("\033[2J\033[H", end="")
                print(render(status, args.top), flush=True)
                if args.once or status["state"] in ("complete", "failed", "paused"):
                    return
            except (FileNotFoundError, PermissionError, json.JSONDecodeError):
                if args.once:
                    raise
                print("等待完整的状态文件", flush=True)
            time.sleep(args.seconds)
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
