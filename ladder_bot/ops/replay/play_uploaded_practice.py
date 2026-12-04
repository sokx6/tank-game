"""Play one official practice game with an explicit archived C++ submission."""

import argparse
import asyncio
import gzip
import json
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT))
from online_eval import Api
from ladder_bot.fetch_replay import fetch_replay, read_token


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--submission-id", required=True, type=int)
    parser.add_argument("--level", default="boss", choices=("rookie", "mid", "strong", "boss"))
    args = parser.parse_args()
    token = read_token(ROOT / ".local" / "api.txt")
    api = Api(token, "seedcup_session=" + token)
    room = api.request("/api/team/rooms", {
        "mode": "evaluation", "submission_id": args.submission_id, "level": args.level, "games": 1,
    })
    code = room["code"]
    api.request(f"/api/team/rooms/{code}/start", {})
    print(f"Room {code}, submission {args.submission_id}, level {args.level}.", flush=True)
    while True:
        rooms = api.request("/api/team/rooms")["rooms"]
        current = next((row for row in rooms if row["code"] == code), None)
        if current is None or current["status"] in ("cancelled", "failed", "closed"):
            raise RuntimeError(f"Room {code} ended before the replay became available")
        if current.get("queue_status") == "failed":
            raise RuntimeError(f"Room {code} failed to start: {current.get('queue_note')}")
        if current["status"] == "finished":
            break
        time.sleep(10)
    matches = api.request("/api/team/matches")["matches"]
    match = next(row for row in matches if row.get("room_code") == code)
    match_id = match["id"]
    replay = asyncio.run(fetch_replay(match_id, token))
    directory = ROOT / "ladder_bot" / "results" / "online_replays"
    directory.mkdir(parents=True, exist_ok=True)
    path = directory / f"{match_id}.json.gz"
    with gzip.open(path, "wt", encoding="utf-8") as stream:
        json.dump(replay, stream, ensure_ascii=False, separators=(",", ":"))
    print(f"Replay {match_id}, winner {replay['result']['winner_side']}, {path}", flush=True)
    api.request(f"/api/team/rooms/{code}/close", {})


if __name__ == "__main__":
    main()
