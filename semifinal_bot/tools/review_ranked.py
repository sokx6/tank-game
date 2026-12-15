"""Review one settled ranked series, caching verified official replay frames."""

import argparse
from contextlib import contextmanager
import json
import math
import os
import re
import time
from pathlib import Path
from tempfile import NamedTemporaryFile

import websocket

from export_siege_openings import towerside_shot
from site_ops import ROOT, connect, get_json
from tower_timeline import ViewerBusy, player_frames


CACHE = ROOT / ".local/semifinal/review"
VIEWER_LOCK = CACHE.parent / "replay-player.lock"


@contextmanager
def reserve_player():
    """Leave cached games readable while another process fetches a replay."""
    VIEWER_LOCK.parent.mkdir(parents=True, exist_ok=True)
    with VIEWER_LOCK.open("a+b") as lock:
        lock.seek(0)
        try:
            if os.name == "nt":
                import msvcrt
                msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as error:
            raise ViewerBusy("本机已有进程在读取官网回放") from error
        yield


def load_game(session, match_id, game):
    CACHE.mkdir(parents=True, exist_ok=True)
    path = CACHE / f"{match_id}-{game}.json"
    if path.exists():
        records = json.loads(path.read_bytes())
        if records and records[-1].get("frame", {}).get("result"):
            return records
    token = session.headers["Authorization"].removeprefix("Bearer ")
    for attempt in range(3):
        try:
            with reserve_player():
                records = list(player_frames(token, match_id, game))
            if not records or not records[-1]["frame"].get("result"):
                raise RuntimeError("回放尚未包含终局帧")
            break
        except ViewerBusy:
            raise
        except (RuntimeError, OSError, websocket.WebSocketException):
            if attempt == 2:
                raise
            time.sleep(2 ** attempt)
    with NamedTemporaryFile(mode="w", encoding="utf-8", dir=CACHE, delete=False) as tmp:
        json.dump(records, tmp, ensure_ascii=False, separators=(",", ":"))
    Path(tmp.name).replace(path)
    return records


def scout_pressure(records, side):
    events = []
    previous = {}
    last_tick = -1
    for record in records:
        frame = record["frame"]
        tick = frame["tick"]
        if tick <= last_tick:
            continue
        last_tick = tick
        units = {unit["id"]: unit for unit in frame["tanks"]}
        scout = next((unit for unit in units.values() if unit["side"] == side and unit["role"] == "scout"), None)
        if scout and any(fx[0] == "fire" and len(fx) > 4 and fx[4] == scout["id"] for fx in frame["fx"]):
            angle = math.radians(scout["turret_heading"])
            targets = []
            for target in units.values():
                if target["side"] == side or previous.get(target["id"], target)["hp"] <= 0:
                    continue
                offset_x = target["x"] - scout["x"]
                offset_y = target["y"] - scout["y"]
                distance = math.hypot(offset_x, offset_y)
                along = offset_x * math.cos(angle) + offset_y * math.sin(angle)
                across = abs(offset_x * math.sin(angle) - offset_y * math.cos(angle))
                if distance <= 2.12 and 0 < along <= 2.12 and across <= 0.42:
                    targets.append((distance, target["id"]))
            if targets:
                distance, target_id = min(targets)
                target = units[target_id]
                loss = previous.get(target_id, target)["hp"] - target["hp"]
                hit = any(fx[0] in ("hit", "kill") and fx[1] == target["side"] and
                          math.hypot(fx[2] - target["x"], fx[3] - target["y"]) < 0.1 for fx in frame["fx"])
                if hit and loss > 0 and target["role"] != "scout":
                    if not events or events[-1]["target"] != target["role"] or tick - events[-1]["end"] > 17:
                        events.append({"target": target["role"], "start": tick, "hits": 0, "min_gap": 2.12})
                    current = events[-1]
                    current["end"] = tick
                    current["hits"] += 1
                    current["min_gap"] = min(current["min_gap"], round(distance, 2))
                    current["remaining_hp"] = target["hp"]
        previous = units
    return events


def attack_stats(records, side):
    first_hit, locks = None, []
    roles = {}
    previous_hp = {}
    previous_tick = -1
    for record in records:
        frame = record["frame"]
        tick = frame["tick"]
        if tick <= previous_tick:
            continue
        previous_tick = tick
        tower = frame["towers"][1 - side]
        if first_hit is None and tower["hp"] < 300:
            first_hit = tick
        if len(locks) < 3 and tower["hp"] <= 225 - len(locks) * 75:
            locks.append(tick)
        fired = {fx[4] for fx in frame["fx"] if fx[0] == "fire" and len(fx) > 4}
        enemies = [v for v in frame["tanks"] if v["side"] != side and v["hp"] > 0]
        for unit in frame["tanks"]:
            if unit["side"] != side:
                continue
            role = unit["role"]
            stats = roles.setdefault(role, {"first_tower_fire": None, "tower_fires": 0,
                                             "other_fires": 0, "deaths": 0, "close_damage": 0.0})
            previous = previous_hp.get(role, unit["hp"])
            if previous > 0 and unit["hp"] <= 0:
                stats["deaths"] += 1
            if unit["hp"] < previous and any(math.hypot(unit["x"] - e["x"], unit["y"] - e["y"]) <= 4
                                             for e in enemies):
                stats["close_damage"] = round(stats["close_damage"] + previous - unit["hp"], 1)
            previous_hp[role] = unit["hp"]
            if unit["id"] in fired:
                if towerside_shot(unit, tower):
                    if stats["first_tower_fire"] is None:
                        stats["first_tower_fire"] = tick
                    stats["last_tower_fire"] = tick
                    stats["tower_fires"] += 1
                else:
                    stats["other_fires"] += 1
    for role, stats in roles.items():
        if role == "scout":
            continue
        if "last_tower_fire" in stats:
            stats["final_silence_ticks"] = previous_tick - stats["last_tower_fire"]
    return {"first_hit": first_hit, "locks": locks, "roles": roles,
            "scout_close_hit_estimates": scout_pressure(records, side)}


def review(session, room_or_id, games=None):
    if re.fullmatch(r"[a-f\d]{32}", room_or_id):
        match_id = room_or_id
    else:
        rows = get_json(session, "/api/team/semifinal/matches")["rows"]
        row = next((r for r in rows if r["room"] == room_or_id), None)
        if not row or row.get("live") or not row.get("replay"):
            raise ValueError(f"{room_or_id} 尚无已结算系列回放")
        match_id = row["id"]
    detail = get_json(session, "/api/team/semifinal/matches/" + match_id)
    report = {"match": detail["match"], "rounds": []}
    for info in detail["rounds"]:
        game = info["game"]
        if games and game not in games:
            continue
        summary = dict(info)
        if info.get("replay"):
            try:
                records = load_game(session, match_id, game)
                summary["red"] = attack_stats(records, 0)
                summary["blue"] = attack_stats(records, 1)
            except ViewerBusy as exc:
                # A single session is shared by all rounds. Defer the rest
                # of this series until the next poll instead of retrying each.
                summary["replay_error"] = str(exc)
                report["rounds"].append(summary)
                break
            except (OSError, RuntimeError, websocket.WebSocketException) as exc:
                summary["replay_error"] = str(exc)
        report["rounds"].append(summary)
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("room_or_id")
    parser.add_argument("games", type=int, nargs="*")
    args = parser.parse_args()
    print(json.dumps(review(connect(), args.room_or_id, args.games), ensure_ascii=False))


if __name__ == "__main__":
    main()
