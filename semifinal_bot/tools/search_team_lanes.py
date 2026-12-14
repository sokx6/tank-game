"""Compare complete three-vehicle openings in the official local example engine."""

import argparse
import ctypes
import hashlib
import json
import os
import random
import re
import shutil
import statistics
import subprocess
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor
from itertools import product
from pathlib import Path

from learn_openings import CACHE, ROLES, book, distinct, export, representative_lanes, traffic_cost
from local_native import Arena, BOT, NATIVE, WRAPPER, build_native, library_for, run_native_game, source_fingerprint
from local_tournament import MAPS


RESULTS = CACHE.parent / "daily-reviews"
RIVALS = ("v80", "v83", "v101", "v110", "v111", "v114")


def choices(base, count):
    pool = book(CACHE)
    initial = json.loads((RESULTS / f"{base}-lanes.json").read_bytes())
    fields = [Arena("zone", i, 2, revised_skills=True, grass_cover=True, resource_points=True,
                    destructible_cover=True).terrain.name for i in range(MAPS)]
    options = {}
    known = {(row["map"], row["side"]): row for row in initial}
    for field, side in product(fields, (0, 1)):
        fallback = dict(map=field, side=side, source="native")
        row = known.get((field, side), fallback)
        rivals = representative_lanes(pool[field, 1 - side])
        ranked = sorted(pool[field, side], key=lambda lane: lane["score"] +
                        traffic_cost(lane, rivals) + .7 * lane["assault"])
        selected = [row] if row is fallback else [row, fallback]
        for alt in ranked:
            if len(selected) >= count:
                break
            if all(old is fallback or any(distinct(old, alt, role) for role in ROLES) for old in selected):
                selected.append(alt)
        options[fields.index(field), side] = selected
    if len(options) != MAPS * 2:
        raise ValueError("Incomplete map and side coverage")
    return options


def build_trial(base, directory):
    """Only the local copy's route table changes. Each worker runs one game at a time."""
    root = directory / "player"
    shutil.copytree(BOT / base, root / base)
    shutil.copytree(BOT / "common", root / "common")
    header = root / base / "data" / "team_lanes.hpp"
    # Both slots stay valid for the lifetime of the native players, including
    # cover changes which cause a player to read the map again.
    header.write_text("""struct TeamLane { const char* field; int side; Vec points[3][33]; };
inline char trial_fields[2][256]{};
// Single-sided replay trials only install one slot. Never compare a map
// name to a null field when red uses its built-in route.
inline TeamLane team_lanes[2]{{trial_fields[0],0,{}},{trial_fields[1],1,{}}};
""", encoding="utf8")
    wrapper = root / "trial.cpp"
    wrapper.write_text(WRAPPER.read_text(encoding="utf8") + """
ZCY_EXPORT int zcy_lane(int side, const char* field, const double* values) noexcept {
    if (side < 0 || side > 1 || !field || !values) return 0;
    auto& lane = zcy::team_lanes[side];
    auto& label = zcy::trial_fields[side];
    const auto length = std::char_traits<char>::length(field);
    if (length >= sizeof(label)) return 0;
    std::copy(field, field + length + 1, label);
    lane.field = label;
    lane.side = side;
    for (auto& path : lane.points)
        for (auto& p : path) { p.x = *values++; p.y = *values++; }
    return 1;
}
""", encoding="utf8")
    fingerprint = hashlib.sha256((source_fingerprint(base) + wrapper.read_text(encoding="utf8") +
                                  header.read_text(encoding="utf8")).encode()).hexdigest()
    name = "lane_" + fingerprint[:16]
    library = NATIVE / (name + (".dll" if os.name == "nt" else ".so"))
    if not library.exists():
        manifest = json.loads((root / base / "submission.json").read_bytes())
        command = ["g++", "-std=c++17", "-O2", "-shared",
                   '-DZCY_STRATEGY_ENTRY="' + (root / manifest["entrypoint"]).as_posix() + '"',
                   str(wrapper), *(str(root / s) for s in manifest.get("sources", [])),
                   "-o", str(library), "-Wl,--exclude-all-symbols" if os.name == "nt" else "-fPIC"]
        subprocess.run(command, check=True)
    return name


def install(name, row):
    setter = library_for(name).zcy_lane
    setter.argtypes = [ctypes.c_int, ctypes.c_char_p, ctypes.POINTER(ctypes.c_double)]
    setter.restype = ctypes.c_int
    field = row["map"].encode() if row["source"] != "native" else b""
    numbers = ([float(f"{x:.3f}") for role in ROLES for point in row["paths"][role] for x in point]
               if field else [0.] * 198)
    if len(numbers) != 198 or not setter(row["side"], field, (ctypes.c_double * 198)(*numbers)):
        raise ValueError("Unexpected lane data")


def trial(task):
    name, index, side, choice, row, rival, opposite = task
    install(name, row)
    install(name, opposite)
    enemy = name if rival.startswith("lane-") else rival
    red, blue = (name, enemy) if side == 0 else (enemy, name)
    result = run_native_game((red, blue, index))
    return dict(index=index, side=side, choice=choice, opponent=rival, ticks=result["ticks"],
                score=.5 if result["winner"] is None else int(result["winner"] == side),
                margin=(result["red_hp"] - result["blue_hp"]) * (1 - 2 * side))


def tasks(name, options):
    for (index, side), lanes in sorted(options.items()):
        others = options[index, 1 - side]
        for i, lane in enumerate(lanes):
            for rival in RIVALS:
                yield name, index, side, i, lane, rival, others[0]
            for j in (0, 2, 5, 8):
                if j < len(others):
                    yield name, index, side, i, lane, "lane-" + str(j), others[j]


def select(games, options):
    by_lane = defaultdict(list)
    for g in games:
        by_lane[g["index"], g["side"], g["choice"]].append(g)
    chosen, report = {}, []
    for (index, side), lanes in sorted(options.items()):
        def measure(i):
            rows = by_lane[index, side, i]
            points = sum(r["score"] for r in rows)
            margin = statistics.mean(r["margin"] for r in rows)
            return points, round(margin, 2)
        scores = [measure(i) for i in range(len(lanes))]
        best = max(range(len(scores)), key=lambda i: scores[i])
        # Preserve the current lane on marginal differences.
        if scores[best][0] < scores[0][0] + 1.5 or scores[best][1] <= scores[0][1]:
            best = 0
        lane = lanes[best]
        if lane["source"] != "native":
            chosen[lane["map"], side] = lane
        report.append(dict(map=lane["map"], side=side, selected=best,
                           original=scores[0], final=scores[best], source=lane["source"]))
    return chosen, report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base", type=lambda x: x if re.fullmatch(r"v\d+", x) else None)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--workers", type=int, default=os.cpu_count() or 1)
    parser.add_argument("--lanes", type=int, default=12)
    args = parser.parse_args()
    if not args.base or args.output.exists() or args.lanes < 2 or args.workers < 1:
        parser.error("Use a strategy version, new results directory, positive workers and at least two lanes")
    root = args.output.resolve()
    root.mkdir(parents=True)
    for version in (*RIVALS, args.base):
        build_native(version)
    options = choices(args.base, args.lanes)
    export({(rows[0]["map"], side): rows[0] for (_, side), rows in options.items()
            if rows[0]["source"] != "native"}, root / "base.hpp")
    original = BOT / args.base / "data/team_lanes.hpp"
    if (root / "base.hpp").read_text(encoding="utf8") != original.read_text(encoding="utf8"):
        raise ValueError("Stored lanes differ from source")
    (root / "choices.json").write_text(json.dumps([[i, s, rows] for (i, s), rows in options.items()],
                                                  ensure_ascii=False), encoding="utf8")
    name = build_trial(args.base, root)
    todo = list(tasks(name, options))
    random.Random(117).shuffle(todo)
    print(f"Running {len(todo)} games with {args.workers} processes", flush=True)
    rows = []
    with ProcessPoolExecutor(max_workers=args.workers) as pool, (root / "games.jsonl").open("w") as out:
        for result in pool.map(trial, todo, chunksize=3):
            rows.append(result)
            out.write(json.dumps(result) + "\n")
            if len(rows) % 250 == 0:
                out.flush()
                print(f"{len(rows)} / {len(todo)}", flush=True)
    selected, summary = select(rows, options)
    export(selected, root / "team_lanes.hpp")
    for filename, data in [("lanes", list(selected.values())), ("summary", summary)]:
        (root / f"{filename}.json").write_text(json.dumps(data, ensure_ascii=False, indent=2), encoding="utf8")
    print("Changed", sum(r["selected"] > 0 for r in summary), "of", len(summary), "map/side pairs")


if __name__ == "__main__":
    main()
