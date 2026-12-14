"""Measure full-game tower phases from spectator replays. No simulation or inferred hits."""

import argparse
import json
import math
import statistics
from collections import defaultdict

from review_ranked import CACHE


ROLES = ("scout", "assault", "heavy")
LIMIT = dict(scout=13.85, assault=13.85, heavy=11.5)


def distance(a, b):
    return math.hypot(a["x"] - b["x"], a["y"] - b["y"])


def first_blast(frame, tower):
    """Nominal damage from a nearby impact, before simultaneous hits and HP caps."""
    for event in frame.get("fx", []):
        if event[0] != "explosion":
            continue
        gap = math.hypot(event[2] - tower["x"], event[3] - tower["y"])
        if gap <= 2.5:
            return round(32 - 8 * max(0., gap - .5), 2)
    return None


def race(records, side):
    """Measure each 75 HP interval, starting at the previous shield expiry.

    A unit in range may still have a wall, another vehicle or a supply station
    blocking the line. Only an observed tower HP change counts as damage.
    """
    if side not in (0, 1) or not records or not records[-1]["frame"].get("result"):
        raise ValueError("Need a complete game and its actual side")
    phases = [dict(start=0, first=None, end=None, hp=300)]
    previous = -1
    gaps = {role: [] for role in ROLES}
    runner_contact = heavy_contact = 0
    after = []
    previous_hp = 300
    blast = None
    for record in records:
        frame = record["frame"]
        tick = frame["tick"]
        if tick == previous:
            continue
        if tick != previous + 1:
            raise ValueError(f"Missing frame at tick {previous + 1}")
        previous = tick
        tower = next(t for t in frame["towers"] if t["side"] != side)
        phase = phases[-1]
        if blast is None and len(phases) == 1:
            blast = first_blast(frame, tower)
        if tower["hp"] < previous_hp:
            if phase["first"] is None:
                phase["first"] = tick
            phase["hp"] = previous_hp = tower["hp"]
            if tower["shield_ticks"] or tower["hp"] == 0:
                phase["end"] = tick
                if tower["hp"] > 0:
                    phases.append(dict(start=tick + tower["shield_ticks"], first=None,
                                       end=None, hp=tower["hp"]))

        units = {(u["side"], u["role"]): u for u in frame["tanks"] if u["hp"] > 0}
        scout = units.get((side, "scout"))
        if scout and 60 <= tick < 150:
            def close(role):
                unit = units.get((1-side, role))
                return int(unit is not None and distance(scout, unit) <= 3)
            runner_contact += close("assault")
            heavy_contact += close("heavy")
        if 170 <= tick < 270:
            for role in ROLES:
                unit = units.get((side, role))
                gaps[role].append(distance(unit, tower) if unit else None)
        if tick >= 100 and phase["start"] <= tick:
            count = sum(distance(u, tower) <= LIMIT[r] for (s, r), u in units.items() if s == side)
            after.append(count)
    for phase in phases:
        phase["delay"] = None if phase["first"] is None else phase["first"] - phase["start"]
    return dict(team=records[0]["names"][side], side=side, room=records[0]["code"],
                game=records[0]["round"], field=records[0]["map"]["name"],
                phases=phases, first_blast=blast, ticks=previous, contact=[runner_contact, heavy_contact],
                # Denominator includes death and respawn frames.
                presence=[sum(v is not None and v <= LIMIT[r] for v in gaps[r]) for r in ROLES],
                samples=len(gaps["scout"]), unsupported=sum(v <= 1 for v in after),
                vulnerable=len(after))


def summary(rows):
    def median(values):
        return statistics.median(values) if values else None
    times = [median([g["phases"][i]["end"] for g in rows
                     if i < len(g["phases"]) and g["phases"][i]["end"] is not None])
             for i in range(4)]
    delays = [p["delay"] for g in rows for p in g["phases"][1:] if p["delay"] is not None]
    samples = sum(g["samples"] for g in rows)
    vulnerable = sum(g["vulnerable"] for g in rows)
    blasts = [g["first_blast"] for g in rows if g["first_blast"] is not None]
    return dict(games=len(rows), phase_ends=times, immediate=sum(v == 0 for v in delays),
                blast_median=median(blasts), blasts=len(blasts),
                resumed=len(delays), contact=[round(statistics.mean(v), 1)
                                              for v in zip(*(g["contact"] for g in rows))],
                in_range=[round(100 * sum(g["presence"][i] for g in rows) / samples, 1)
                          if samples else None for i in range(3)],
                unsupported=round(100 * sum(g["unsupported"] for g in rows) / vulnerable, 1)
                if vulnerable else None)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rooms", nargs="+")
    parser.add_argument("--detail", action="store_true")
    args = parser.parse_args()
    selected = set(args.rooms)
    seen = set()
    by_team = defaultdict(list)
    for path in sorted(CACHE.glob("*.json")):
        with path.open("rb") as stream:
            if not any(f'"{room}"'.encode() in stream.peek(128) for room in selected):
                continue
        records = json.loads(path.read_bytes())
        if not records or records[0]["code"] not in selected:
            continue
        key = records[0]["code"], records[0]["round"]
        if key in seen:
            continue
        seen.add(key)
        for side in (0, 1):
            g = race(records, side)
            by_team[g["team"]].append(g)
            if args.detail:
                print(*key, g["field"], g["team"], [(p["delay"], p["end"]) for p in g["phases"]],
                      g["contact"], g["presence"], g["first_blast"])
    missing = selected - {key[0] for key in seen}
    if missing:
        parser.error("No cached games for " + ", ".join(sorted(missing)))
    for team, rows in by_team.items():
        print(team, json.dumps(summary(rows)))


if __name__ == "__main__":
    main()
