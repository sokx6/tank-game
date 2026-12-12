"""Learn firing positions from actual 75-HP tower phases in ranked replays."""

import argparse
import json
import math
from collections import defaultdict
from pathlib import Path

from export_siege_openings import ROLES, towerside_shot


def examples(records):
    if not records or not records[0].get("ranked") or not records[-1]["frame"].get("result"):
        return
    field = records[0]["map"]["name"]
    for side in (0, 1):
        shots = defaultdict(list)
        phase = 3
        start = 0
        last_tick = -1
        for record in records:
            frame = record["frame"]
            tick = frame["tick"]
            if tick <= last_tick:
                continue
            last_tick = tick
            tower = frame["towers"][1 - side]
            remaining = tower["locks"]
            if remaining < phase or tower["hp"] <= 0:
                duration = tick - start
                for role, volley in shots.items():
                    if len(volley) < 2 or volley[-1][0] - volley[0][0] < 14:
                        continue
                    # Preserve a physically observed point. An average can land inside a wall.
                    first, last = volley[0], volley[-1]
                    pressure = int(any(shot[3] < 4 for shot in volley))
                    score = duration + 0.3 * (first[0] - start) - min(3, len(volley))
                    yield (field, side, role, phase, pressure), (score, first[1:3], last[1:3])
                shots.clear()
                phase, start = remaining, tick
            fired = {fx[4] for fx in frame["fx"] if fx[0] == "fire" and len(fx) > 4}
            enemies = [v for v in frame["tanks"] if v["side"] != side and v["hp"] > 0]
            for v in frame["tanks"]:
                if v["side"] != side or v["id"] not in fired or not towerside_shot(v, tower):
                    continue
                gap_to_tower = math.hypot(v["x"] - tower["x"], v["y"] - tower["y"])
                flight = (max(5, math.ceil(min(9.0, gap_to_tower) / 0.9)) if v["role"] == "heavy"
                          else max(0, math.ceil((gap_to_tower - 1.85) / 1.2) - 1))
                if tower["shield_ticks"] > flight:
                    continue
                gap = min((math.hypot(v["x"] - e["x"], v["y"] - e["y"]) for e in enemies), default=99)
                shots[v["role"]].append((tick, v["x"], v["y"], gap))


def export(cache, output):
    options = defaultdict(list)
    for path in sorted(cache.glob("*.json")):
        records = json.loads(path.read_bytes())
        if not isinstance(records, list):
            continue
        for key, sample in examples(records):
            options[key].append((sample, path.stem))
    lines = ["// Firing positions from completed ranked tower phases, in map coordinates.",
             "struct VolleyStation { const char* field; int side, role, locks, pressure; Vec launch, follow; };",
             "constexpr VolleyStation volley_stations[] = {"]
    for (field, side, role, locks, pressure), samples in sorted(options.items()):
        selected = []
        seen_series = set()
        for (score, start, end), source in sorted(samples):
            series = source.split("-")[0]
            if series in seen_series or any(math.dist(start, a) < 1.6 and math.dist(end, b) < 1.6
                                            for a, b in selected):
                continue
            selected.append((start, end))
            seen_series.add(series)
            lines.append(f'    {{u8{json.dumps(field)}, {side}, {ROLES.index(role)}, {locks}, {pressure}, '
                         f'{{{start[0]:.3f}, {start[1]:.3f}}}, {{{end[0]:.3f}, {end[1]:.3f}}}}},')
            if len(selected) == 3:
                break
    if len(lines) == 3:
        raise ValueError("No complete tower phases with multiple volleys")
    output.write_text("\n".join([*lines, "};", ""]), encoding="utf-8")
    return len(lines) - 3


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cache", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    print(f"Exported {export(args.cache, args.output)} ranked volley stations")
