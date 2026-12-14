"""Summarize tower damage and shield timing from the official per-game replay player."""

from __future__ import annotations

import argparse
import json
from contextlib import closing
from itertools import chain

import websocket

from site_ops import BASE, connect, request


class ViewerBusy(RuntimeError):
    """The account is already using the official live or replay player."""


def timeline(records):
    first = next(records)
    names = {player["side"]: player["name"] for player in first["members"]}
    for tower in first["frame"]["towers"]:
        names.setdefault(tower["side"], "官方人机")
    stats = {side: {"first_hit_s": None, "unshield_to_hit_s": [], "blocked": 0,
                    "blocked_last_two_ticks": 0} for side in names}
    previous_hp = {}
    vulnerable_at = {}
    last_tick = -1
    for record in chain((first,), records):
        frame = record["frame"]
        tick = frame["tick"]
        if tick <= last_tick:
            continue
        last_tick = tick
        hz = frame["hz"]
        towers = frame["towers"]
        for tower in towers:
            owner = tower["side"]
            stats_for_attacker = stats[1 - owner]
            hp = tower["hp"]
            if hp < previous_hp.get(owner, tower["max_hp"]):
                if stats_for_attacker["first_hit_s"] is None:
                    stats_for_attacker["first_hit_s"] = tick / hz
                if owner in vulnerable_at:
                    delay = (tick - vulnerable_at.pop(owner)) / hz
                    stats_for_attacker["unshield_to_hit_s"].append(delay)
                if tower["shield_ticks"]:
                    vulnerable_at[owner] = tick + tower["shield_ticks"]
            previous_hp[owner] = hp
            stats[owner]["home_hp"] = hp
        for event in frame.get("fx", []):
            if event[0] != "tower_block":
                continue
            tower = min(towers, key=lambda t: (t["x"] - event[2])**2 + (t["y"] - event[3])**2)
            attack = stats[1 - tower["side"]]
            attack["blocked"] += 1
            if 0 < tower["shield_ticks"] <= 2:
                attack["blocked_last_two_ticks"] += 1
    for owner in vulnerable_at:
        stats[1 - owner]["unshield_to_hit_s"].append(None)
    return {"map": first["map"]["name"], "seconds": last_tick / hz,
            "attack": {names[side]: result for side, result in stats.items()}}


def player_frames(token, match_id, game):
    url = BASE.replace("https://", "wss://", 1) + f"/ws/semifinal/replay/{match_id}/{game}"
    with closing(websocket.create_connection(url, origin=BASE, timeout=30)) as socket:
        socket.send(json.dumps({"token": token}))
        expected = None
        received = 0
        while True:
            opcode, raw = socket.recv_data()
            if opcode == websocket.ABNF.OPCODE_CLOSE:
                if int.from_bytes(raw[:2], "big") == 4409:
                    raise ViewerBusy("官网提示当前账号正在观看直播或回放，稍后继续")
                break
            message = json.loads(raw)
            if message["type"] == "start":
                expected = message["count"]
            elif message["type"] == "frames":
                for frame in message["frames"]:
                    received += 1
                    yield frame
            elif message["type"] == "error":
                raise RuntimeError(message.get("message", "replay error"))
        if not received or received != expected:
            raise RuntimeError(f"Incomplete replay: received {received} of {expected} frames")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("match_id")
    parser.add_argument("games", type=int, nargs="*", help="One-based game numbers. Defaults to all available.")
    args = parser.parse_args()
    session = connect()
    detail = request(session, "GET", "/api/team/semifinal/matches/" + args.match_id).json()
    games = args.games or [r["game"] for r in detail["rounds"] if r.get("replay")]
    token = session.headers["Authorization"].removeprefix("Bearer ")
    for game in games:
        report = timeline(player_frames(token, args.match_id, game))
        print(json.dumps({"game": game, **report}, ensure_ascii=False), flush=True)


if __name__ == "__main__":
    main()
