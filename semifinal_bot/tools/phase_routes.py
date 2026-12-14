"""Recover attempts to rejoin tower volleys after the opening or a push.

Only save position samples from completed ranked games. The executable has
no team, match or room identifiers. It decides whether a route is usable
from the current map, tower phase and observed traffic.
"""

import json
import math
from collections import defaultdict
from pathlib import Path

from export_assault_routes import near_tower_damage
from export_siege_openings import ROLES, towerside_shot
from review_ranked import CACHE
from series_report import OUTPUT
from siege_phases import race

INDEX = CACHE.parent / "phase-index"


def sample(records):
    if (not records or not records[0].get("ranked") or
            not records[-1]["frame"].get("result")):
        return []
    frames = {r["frame"]["tick"]: r["frame"] for r in records}
    if len(frames) != max(frames)+1:
        return []
    side = frames[max(frames)]["result"]["winner"]
    if side not in (0, 1):
        return []
    report = race(records, side)
    towers = [next(t for t in frames[i]["towers"] if t["side"] != side) for i in range(len(frames))]
    losses = {i for i in range(1, len(towers)) if towers[i]["hp"] < towers[i-1]["hp"]}
    cars = [{t["role"]: t for t in frames[i]["tanks"] if t["side"] == side}
            for i in range(len(frames))]
    result = []
    for index, phase in enumerate(report["phases"]):
        if not phase["end"]:
            continue
        start = max(60, phase["start"]-10)
        end = phase["end"]
        for role in ROLES:
            for i in range(start, end+1):
                unit = cars[i].get(role)
                if not unit or unit["hp"] <= 0 or not towerside_shot(unit, towers[i]):
                    continue
                if not any(e[0] == "fire" and len(e) >= 5 and e[4] == unit["id"]
                           for e in frames[i]["fx"]):
                    continue
                if role == "heavy":
                    hits = [j for j in range(i+5, min(end, i+10)+1) if j in losses and
                            any(e[0] == "explosion" and
                                math.hypot(e[2]-towers[j]["x"], e[3]-towers[j]["y"]) <= 2.5
                                for e in frames[j]["fx"])]
                    if not hits:
                        continue
                elif not near_tower_damage(unit, towers[i], i, losses):
                    continue
                # An observed launch and HP change are consistent with a hit,
                # but simultaneous arrivals prevent assigning damage exactly.
                trail = []
                for tick in range(i, i-49, -4):
                    t = cars[tick].get(role)
                    if not t or t["hp"] <= 0:
                        break
                    point = [t["x"], t["y"]]
                    if trail and math.dist(point, trail[-1]) > 1.6:
                        break  # never teach a pulse displacement as a drive
                    trail.append(point)
                if len(trail) < 4 or math.dist(trail[-1], trail[0]) < 1.8:
                    continue
                result.append(dict(field=report["field"], side=side, role=role, locks=3-index,
                                   launch=i, time=end-phase["start"], health=unit["hp"],
                                   trail=trail[::-1]))
                break
    return result


def library():
    INDEX.mkdir(exist_ok=True, parents=True)
    library = defaultdict(list)
    updated = Path(__file__).stat().st_mtime_ns
    for path in sorted(CACHE.glob("*.json")):
        out = INDEX / path.name
        if not out.exists() or out.stat().st_mtime_ns < max(updated, path.stat().st_mtime_ns):
            records = json.loads(path.read_bytes())
            rows = sample(records)
            out.write_text(json.dumps(rows, ensure_ascii=False), encoding="utf8")
        else:
            rows = json.loads(out.read_bytes())
        for row in rows:
            row["source"] = path.stem
            library[key(row)].append(row)
    return library


def key(row):
    return row["field"], row["side"], row["role"], row["locks"]


def export(routes, out):
    lines = ["// Successful approaches to the next tower volley. No replay identifiers.",
             "struct PhaseRoute { const char* field; int side, role, locks, count; Vec path[13]; };",
             "constexpr PhaseRoute phase_routes[] = {"]
    for row in sorted(routes, key=key):
        path = row["trail"]
        if not 4 <= len(path) <= 13:
            raise ValueError("Invalid route length")
        tag = json.dumps(row["field"])
        coords = ",".join("{%.3f,%.3f}" % tuple(p) for p in path)
        lines.append(f'    {{u8{tag}, {row["side"]}, {ROLES.index(row["role"])}, '
                     f'{row["locks"]}, {len(path)}, {{{coords}}}}},')
    if not routes:
        raise ValueError("No usable recovery routes")
    out.write_text("\n".join([*lines, "};", ""]), encoding="utf8")


def choose(report, previous, seen, options, limit=2):
    """Target the lost phase with the greatest time deficit, retain every win."""
    chosen = {key(r): r for r in previous}
    changes = []
    match = report["match"]["id"]
    games = sorted(report["summary"], key=lambda g: g["margin"])
    for game in [g for g in games if g["margin"] < 0] or games[:1]:
        if len(changes) >= limit:
            break
        side = int(game["color"] == "blue")
        records = json.loads((CACHE / f'{match}-{game["game"]}.json').read_bytes())
        ours, rival = (race(records, s) for s in (side, 1-side))
        frames = {r["frame"]["tick"]: r["frame"] for r in records}
        offers = []
        for i, (phase, other) in enumerate(zip(ours["phases"], rival["phases"])):
            if not other["end"] or phase["start"] >= ours["ticks"]:
                continue
            start = max(48, phase["start"] - 18)
            end = phase["end"] or ours["ticks"]
            duration = end - phase["start"]
            deficit = duration - (other["end"] - other["start"])
            if not phase["end"]:
                deficit += (phase["hp"] - 75*(3-i)) * .65
            roles = defaultdict(list)
            for tick in range(start, end+1, 4):
                f = frames[tick]
                tower = next(t for t in f["towers"] if t["side"] != side)
                for t in f["tanks"]:
                    if t["side"] != side or t["hp"] <= 0:
                        continue
                    roles[t["role"]].append((t["x"], t["y"], math.hypot(
                        t["x"]-tower["x"], t["y"]-tower["y"])))
            for role, trace in roles.items():
                k = game["map"], side, role, 3-i
                reach = 11.5 if role == "heavy" else 13.85
                stranded = sum(gap > reach for _, _, gap in trace)
                missing = max(0, game["them"]["tower_fires"][ROLES.index(role)] -
                              game["us"]["tower_fires"][ROLES.index(role)])
                for row in options.get(k, []):
                    if (k, row["source"]) in seen:
                        continue
                    if row["source"].split("-")[0] == match:
                        continue
                    # Require a reachable spatial join, not matching timestamps.
                    trail = row["trail"]
                    if k in chosen and math.dist(chosen[k]["trail"][-1], trail[-1]) < 1.1:
                        continue
                    separation = min(math.dist(p, (x, y)) for p in trail[:-1]
                                     for x, y, gap in trace)
                    if separation > 3.75:
                        continue
                    score = (deficit + 2*stranded + 3*missing - .6*row["time"] -
                             7*separation + .08*row["health"] - (7 if role == "scout" else 0))
                    offers.append((score, row, round(deficit, 1), stranded))
        if not offers:
            continue
        _, row, deficit, stranded = max(offers, key=lambda x: x[0])
        chosen[key(row)] = row
        seen.add((key(row), row["source"]))
        changes.append(dict(key=key(row), deficit=deficit, outside_samples=stranded,
                            source=row["source"], margin=game["margin"], game=game["game"]))
    return list(chosen.values()), changes


def adapt(report, base, version, directory):
    old = OUTPUT / f"{base}-phases.json"
    previous = json.loads(old.read_bytes()) if old.exists() else []
    seen = {(key(row), row["source"]) for f in OUTPUT.glob("v*-phases.json")
            for row in json.loads(f.read_bytes())}
    routes, changes = choose(report, previous, seen, library())
    if not changes:
        raise ValueError("No remaining phase route with a plausible spatial join")
    export(routes, directory / "data/phase_routes.hpp")
    (OUTPUT / f"{version}-phases.json").write_text(
        json.dumps(routes, ensure_ascii=False, indent=2), encoding="utf8")
    (OUTPUT / f"{version}-changes.json").write_text(
        json.dumps(changes, ensure_ascii=False, indent=2), encoding="utf8")
    (OUTPUT / f"{version}-lanes.json").write_bytes((OUTPUT / f"{base}-lanes.json").read_bytes())
    return changes
