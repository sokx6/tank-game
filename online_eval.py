"""Run paired online practice matches against the competition boss bot."""

from __future__ import annotations

import argparse
import gzip
import getpass
import http.cookiejar
import json
import time
import urllib.error
import urllib.request
from pathlib import Path
from urllib.parse import urlsplit


BASE_URL = "https://tank.dian.org.cn"
ROOT = Path(__file__).resolve().parent
ONLINE_RESULTS = ROOT / "results" / "online"


class Api:
    def __init__(self, token: str, cookie_header: str):
        self.token = token
        self.cookie_header = cookie_header

    def request(self, path: str, body: dict | None = None):
        data = None if body is None else json.dumps(body).encode("utf-8")
        headers = {"Authorization": f"Bearer {self.token}"}
        if data is not None:
            headers["Content-Type"] = "application/json"
        request = urllib.request.Request(BASE_URL + path, data=data, headers=headers)
        for attempt in range(3):
            try:
                with urllib.request.urlopen(request, timeout=20) as response:
                    return json.loads(response.read()) if response.status != 204 else None
            except urllib.error.HTTPError as error:
                message = error.read().decode("utf-8", "replace")
                raise RuntimeError(f"服务器返回 {error.code}: {message}") from None
            except (urllib.error.URLError, ConnectionError, TimeoutError):
                if body is not None or attempt == 2:
                    raise
                time.sleep(attempt + 1)

    def download(self, path: str) -> bytes:
        request = urllib.request.Request(BASE_URL + path, headers={"Authorization": f"Bearer {self.token}"})
        with urllib.request.urlopen(request, timeout=30) as response:
            return response.read()

    def replay(self, match_id: int) -> dict:
        from websockets.sync.client import connect

        base = urlsplit(BASE_URL)
        scheme = "wss" if base.scheme == "https" else "ws"
        url = f"{scheme}://{base.netloc}/ws/replay/{match_id}"
        headers = {
            "Authorization": f"Bearer {self.token}",
            "Cookie": self.cookie_header,
        }
        data = None
        frames = []
        frame_count = 0
        with connect(url, additional_headers=headers, open_timeout=30) as connection:
            while data is None or len(frames) < frame_count:
                message = json.loads(connection.recv())
                if message.get("type") == "start":
                    data = message["data"]
                    frames = [message["first"]]
                    frame_count = message["frame_count"]
                elif message.get("type") == "frames":
                    if data is None:
                        raise RuntimeError(f"回放 {match_id} 在起始帧前发送了帧数据")
                    frames.extend(message["frames"])
                elif message.get("type") == "error":
                    raise RuntimeError(f"回放 {match_id} 读取失败：{message.get('message', message)}")
        if data is None or len(frames) != frame_count:
            raise RuntimeError(f"回放 {match_id} 帧数不完整：{len(frames)}/{frame_count}")
        data["frames"] = frames
        return data


def login(username: str, password: str) -> Api:
    data = json.dumps({"username": username, "password": password}).encode("utf-8")
    request = urllib.request.Request(
        BASE_URL + "/api/login", data=data, headers={"Content-Type": "application/json"}
    )
    cookies = http.cookiejar.CookieJar()
    opener = urllib.request.build_opener(urllib.request.HTTPCookieProcessor(cookies))
    try:
        with opener.open(request, timeout=20) as response:
            token = json.loads(response.read())["token"]
        cookie_header = "; ".join(f"{cookie.name}={cookie.value}" for cookie in cookies)
        return Api(token, cookie_header)
    except urllib.error.HTTPError as error:
        raise RuntimeError(f"登录失败，HTTP {error.code}") from None


def play_pair(api: Api, seed: int, timeout: int):
    return play_room(api, seed, timeout, 2)


def play_room(api: Api, seed: int, timeout: int, games: int, level: str = "boss"):
    if games not in (1, 2):
        raise ValueError("每个练习房支持一局或两局")
    room = api.request("/api/team/rooms", {
        "opponent": "baseline", "level": level, "games": games, "seed": seed, "public": False
    })
    code = room["code"]
    api.request(f"/api/team/rooms/{code}/start", {})
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        current = next((r for r in api.request("/api/team/rooms")["rooms"] if r["code"] == code), None)
        if current is None:
            raise RuntimeError(f"练习房 {code} 消失")
        if current["status"] == "finished":
            break
        time.sleep(2)
    else:
        raise TimeoutError(f"练习房 {code} 在 {timeout} 秒内未完成")

    matches = sorted(
        (match for match in api.request("/api/team/matches")["matches"]
         if match["room_code"] == code),
        key=lambda match: match["game"],
    )
    if len(matches) != games:
        raise RuntimeError(f"练习房 {code} 预期 {games} 局，收到 {len(matches)} 局结果")
    results = []
    for match in matches:
        our_side = 0 if match["game"] == 0 else 1
        if match["winner"] == -1:
            outcome = "draw"
        elif match["winner"] == our_side:
            outcome = "win"
        else:
            outcome = "loss"
        results.append({
            "match_id": match["id"], "room_code": code,
            "seed": match["map_seed"], "game": match["game"], "side": "red" if our_side == 0 else "blue",
            "outcome": outcome, "red_score": match["red_score"], "blue_score": match["blue_score"],
            "ticks": match["ticks"], "reason": match["reason"],
        })
    api.request(f"/api/team/rooms/{code}/close", {})
    return results


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--games", type=int, default=20)
    parser.add_argument("--seed", type=int, default=int(time.time()) % 2_000_000_000)
    parser.add_argument("--timeout-per-pair", type=int, default=300)
    parser.add_argument("--username", default="U202613273")
    parser.add_argument("--inspect-rooms", action="store_true")
    parser.add_argument("--download-replays", action="store_true")
    parser.add_argument("--results-file", type=Path, default=ONLINE_RESULTS / "online_results.json",
                        help="result JSON used by --download-replays")
    args = parser.parse_args()
    if args.games < 1:
        parser.error("--games must be positive")
    api = login(args.username, getpass.getpass(f"{args.username} password: "))
    rooms = api.request("/api/team/rooms")["rooms"]
    if args.inspect_rooms:
        for room in rooms:
            print({key: room[key] for key in ("code", "opponent", "games", "seed", "status")})
            for match in room["matches"]:
                print({key: match[key] for key in ("game", "winner", "red_score", "blue_score", "ticks")})
        return
    if args.download_replays:
        with args.results_file.open(encoding="utf-8") as source:
            results = json.load(source)
        match_ids = {int(row["match_id"]) for row in results if row.get("match_id") is not None}
        seeds = {row["seed"] for row in results if row.get("seed") is not None}
        replay_dir = ONLINE_RESULTS / "replays"
        replay_dir.mkdir(parents=True, exist_ok=True)
        selected = [match for match in api.request("/api/team/matches")["matches"]
                    if match["status"] == "finished" and (
                        match["id"] in match_ids if match_ids else match["map_seed"] in seeds
                    )]
        for match in selected:
            replay = api.replay(match["id"])
            path = replay_dir / f"{match['id']}.json.gz"
            compressed = gzip.compress(json.dumps(replay, ensure_ascii=False).encode("utf-8"), mtime=0)
            path.write_bytes(compressed)
            print(f"match {match['id']} seed={match['map_seed']} ticks={match['ticks']} "
                  f"events={len(replay.get('frames', []))} saved={path}", flush=True)
        return
    finished_rooms = [room for room in rooms if room["status"] == "finished"]
    for room in finished_rooms:
        api.request(f"/api/team/rooms/{room['code']}/close", {})
    if finished_rooms:
        print(f"closed {len(finished_rooms)} finished practice rooms", flush=True)
    matches = []
    for pair in range((args.games + 1) // 2):
        results = play_room(api, args.seed + pair, args.timeout_per_pair, min(2, args.games - len(matches)))
        matches.extend(results)
        wins = sum(item["outcome"] == "win" for item in matches)
        draws = sum(item["outcome"] == "draw" for item in matches)
        losses = sum(item["outcome"] == "loss" for item in matches)
        detail = ", ".join(f"{r['outcome']} {r['side']}" for r in results)
        print(f"room {pair + 1}: {detail} | total {wins}W {draws}D {losses}L", flush=True)
    wins = sum(item["outcome"] == "win" for item in matches)
    draws = sum(item["outcome"] == "draw" for item in matches)
    losses = sum(item["outcome"] == "loss" for item in matches)
    print(f"FINAL {wins}/{len(matches)} wins, {draws} draws, {losses} losses", flush=True)
    args.results_file.parent.mkdir(parents=True, exist_ok=True)
    with args.results_file.open("w", encoding="utf-8") as output:
        json.dump(matches, output, ensure_ascii=False, indent=2)


if __name__ == "__main__":
    main()
