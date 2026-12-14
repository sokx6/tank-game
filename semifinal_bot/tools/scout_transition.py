"""Measure scout movement after a nearby assault disappears in settled games."""

import argparse
from collections import defaultdict
import json
import math
from statistics import mean

from export_siege_openings import towerside_shot
from series_report import CACHE, OUTPUT


def gap(a, b):
    return math.hypot(a["x"] - b["x"], a["y"] - b["y"])


def vehicle(frame, side, role):
    return next(u for u in frame["tanks"] if u["side"] == side and u["role"] == role)


def transition(records, side):
    """Only use first deaths seen on consecutive ticks and an entire reload after."""
    frames = {r["frame"]["tick"]: r["frame"] for r in records}
    end = max(frames)
    if min(frames) > 1 or not frames[end].get("result"):
        return
    if any(len(f["tanks"]) != 6 for f in frames.values()):
        return
    death = next((t for t in sorted(frames)
                  if vehicle(frames[t], 1-side, "assault")["hp"] <= 0), None)
    if death is None or death-1 not in frames or end < death+40 or death+15 not in frames:
        return
    scout = vehicle(frames[death], side, "scout")
    runner = vehicle(frames[death], 1-side, "assault")
    after = vehicle(frames[death+15], side, "scout")
    if scout["hp"] <= 0 or after["hp"] <= 0 or gap(scout, runner) > 3.6:
        return
    tower = frames[death]["towers"][1-side]
    closing = gap(scout, tower) - gap(after, tower)
    # For the firing interval skip incomplete live footage, even if both
    # endpoints are present. A dropped tick can hide an entire shot.
    delay = None
    complete = True
    for t in range(death+1, end+1):
        if t not in frames:
            complete = False
            break
        f = frames[t]
        unit = vehicle(f, side, "scout")
        if unit["hp"] <= 0:
            break
        if any(len(fx) > 4 and fx[0] == "fire" and fx[4] == unit["id"] for fx in f["fx"]):
            if towerside_shot(unit, tower):
                delay = t - death
                break
    return dict(room=records[0]["code"], game=records[0]["round"], team=records[0]["names"][side],
                tick=death, closing=round(closing, 3), initial=round(gap(scout, tower), 2),
                delay=delay, complete=complete, won=frames[end]["result"]["winner"] == side)


def observations(rooms):
    saved = set()
    for path in sorted(OUTPUT.glob("?"*32 + ".json")):
        report = json.loads(path.read_bytes())
        m = report["match"]
        if m["kind"] != "ranked" or m["room"] not in rooms:
            continue
        for g in report["summary"]:
            saved.add((m["room"], g["game"]))
            yield json.loads((CACHE / f'{m["id"]}-{g["game"]}.json').read_bytes())
    for path in sorted((CACHE.parent / "live-observations").glob("*.jsonl")):
        if path.stem.split("-")[0] not in rooms:
            continue
        groups = defaultdict(list)
        for line in path.read_bytes().splitlines():
            row = json.loads(line)
            if row.get("frame") and row.get("code") in rooms:
                groups[row["code"], row["round"]].append(row)
        for key, rows in groups.items():
            if key not in saved and rows[-1]["frame"].get("result"):
                saved.add(key)
                yield rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rooms", nargs="+")
    parser.add_argument("--details", action="store_true")
    args = parser.parse_args()
    teams = defaultdict(list)
    for game in observations(set(args.rooms)):
        for side in (0, 1):
            row = transition(game, side)
            if row:
                teams[row["team"]].append(row)
                if args.details:
                    print(json.dumps(row, ensure_ascii=False))
    for team, rows in sorted(teams.items(), key=lambda p: -len(p[1])):
        fired = [r["delay"] for r in rows if r["delay"] is not None]
        complete = sum(r["complete"] for r in rows)
        print(team, "samples", len(rows), "initial", round(mean(r["initial"] for r in rows), 2),
              "closing in 15 ticks", round(mean(r["closing"] for r in rows), 2),
              "tower-directed fire", f"{len(fired)}/{complete}",
              "mean delay when fired", round(mean(fired), 1) if fired else "-")


if __name__ == "__main__":
    main()
