"""Measure sensitivity to ranked openings. The simulated opponent runs our own controller."""

import argparse
import json
import re
import statistics
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

from search_team_lanes import (Arena, CACHE, MAPS, RESULTS, ROLES, build_native, build_trial,
                               install, run_native_game)


def opening(frames, side):
    paths = {r: [] for r in ROLES}
    for tick in range(0, 97, 3):
        frame = frames[tick]["frame"]
        if frame["tick"] != tick:
            return None
        for tank in frame["tanks"]:
            if tank["side"] == side:
                if tank["hp"] <= 0:
                    return None
                paths[tank["role"]].append([tank["x"], tank["y"]])
    if not all(len(p) == 33 for p in paths.values()):
        return None
    return dict(map=frames[0]["map"]["name"], paths=paths, side=side, source="replay")


def play(task):
    version, name, index, lane, room, match, number, opponent = task
    side = 1 - lane["side"]
    install(name, lane)
    red, blue = (version, name) if side == 0 else (name, version)
    game = run_native_game((red, blue, index))
    return dict(version=version, room=room, series=match, game=number, rival=opponent,
                field=lane["map"], side=side, score=.5 if game["winner"] is None else int(game["winner"] == side),
                margin=(1 - 2 * side) * (game["red_hp"] - game["blue_hp"]))


def probes(versions, name, ids):
    fields = [Arena("zone", i, 2, revised_skills=True, grass_cover=True, resource_points=True,
                    destructible_cover=True).terrain.name for i in range(MAPS)]
    used = {row["source"] for v in versions for row in json.loads((RESULTS / f"{v}-lanes.json").read_bytes())}
    unique = set()
    for path in sorted(RESULTS.glob("?" * 32 + ".json"), key=lambda f: f.stat().st_mtime, reverse=True):
        report = json.loads(path.read_bytes())
        match = report["match"]
        rival = match["team_b"] if match["team_a"] == report["team"] else match["team_a"]
        if match["kind"] != "ranked" or rival not in ids:
            continue
        for g in report["summary"]:
            source = f"{path.stem}-{g['game']}"
            if source in used:
                continue
            frames = json.loads((CACHE / f"{source}.json").read_bytes())
            lane = opening(frames, int(g["color"] == "red")) if len(frames) >= 97 else None
            if not lane:
                continue
            key = (rival, lane["map"], lane["side"],
                   tuple(round(v, 1) for r in ROLES for point in lane["paths"][r] for v in point))
            if key in unique:
                continue
            unique.add(key)
            for version in versions:
                yield version, name, fields.index(lane["map"]), lane, match["room"], path.stem, g["game"], rival


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("versions", nargs="+")
    parser.add_argument("--controller", default="v116")
    parser.add_argument("--opponents", nargs="+", type=int, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--workers", type=int, default=20)
    args = parser.parse_args()
    if not all(re.fullmatch(r"v\d+", v) for v in [args.controller, *args.versions]):
        parser.error("Use local versions such as v116")
    root = args.output.resolve()
    root.mkdir(parents=True)
    for version in args.versions:
        build_native(version)
    name = build_trial(args.controller, root)
    todo = list(probes(args.versions, name, args.opponents))
    if not todo:
        raise ValueError("No complete, distinct opening traces in the selected reviews")
    with ProcessPoolExecutor(max_workers=args.workers) as pool:
        games = list(pool.map(play, todo, chunksize=2))
    grouped = defaultdict(list)
    for g in games:
        grouped[g["rival"], g["version"]].append(g)
    for key, rows in sorted(grouped.items()):
        print(*key, len(rows), "points", sum(r["score"] for r in rows),
              "margin", round(statistics.mean(r["margin"] for r in rows), 2))
    (root / "checks.json").write_text(json.dumps(games, ensure_ascii=False), encoding="utf8")


if __name__ == "__main__":
    main()
