"""Compare builds with the same recorded openings and a responsive local driver.

The driver is another one of our builds. Only the first 96 ticks of positions
come from the observed winning side. These are traffic tests, not PvP results.
"""
import argparse
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor
import json
from pathlib import Path
from statistics import mean
from tempfile import TemporaryDirectory

from replay_race import field
from search_team_lanes import CACHE, MAPS, RESULTS, build_native, build_trial, trial
from trace_recovery import live_opening


def distinct_lanes(lanes):
    """Count identical inputs to the local driver once across ranked rooms."""
    seen = set()
    for row in lanes:
        # Match the .001 cell quantization used by search_team_lanes.install.
        paths = tuple((role, tuple(float(f"{v:.3f}") for point in points for v in point))
                      for role, points in sorted(row["paths"].items()))
        key = row["map"], row["side"], paths
        if key not in seen:
            seen.add(key)
            yield row


def openings(rooms, winner, both):
    observations = {}
    for path in RESULTS.glob("?" * 32 + ".json"):
        data = json.loads(path.read_bytes())
        match = data["match"]
        if match["room"] not in rooms or match["kind"] != "ranked":
            continue
        for g in data["summary"]:
            p = CACHE / f'{match["id"]}-{g["game"]}.json'
            if p.is_file():
                observations[match["room"], g["game"]] = json.loads(p.read_bytes())
    # Prefer a completed official replay over a partial live capture.
    for path in sorted((CACHE.parent / "live-observations").glob("*.jsonl")):
        if path.stem.split("-")[0] not in rooms:
            continue
        groups = defaultdict(list)
        for line in path.read_bytes().splitlines():
            if line.endswith(b"}"):
                row = json.loads(line)
                if row.get("frame") and row.get("code") in rooms:
                    groups[row["code"], row["round"]].append(row)
        for key, group in groups.items():
            # Team-perspective streams have incomplete enemy vision.
            if all(len(r["frame"]["tanks"]) == 6 for r in group) and live_opening(group):
                observations.setdefault(key, group)
    for records in observations.values():
        for row in live_opening(records):
            if (both or row["side"] == row["origin_side"]) and (
                    records[0]["names"][row["origin_side"]] == winner):
                yield row


def compare(versions, drivers, lanes, workers):
    maps = [field(i).terrain.name for i in range(MAPS)]
    for version in versions:
        build_native(version)
    for driver in drivers:
        with TemporaryDirectory(dir=RESULTS) as tmp:
            library = build_trial(driver, Path(tmp))
            jobs = [(library, maps.index(lane["map"]), lane["side"], lane["source"], lane, v,
                     dict(map=lane["map"], side=1-lane["side"], source="native"))
                    for lane in lanes for v in versions]
            with ProcessPoolExecutor(max_workers=workers) as pool:
                for game in pool.map(trial, jobs):
                    yield dict(driver=driver, version=game["opponent"], map=maps[game["index"]],
                               source=game["choice"], side=1-game["side"], score=1-game["score"],
                               margin=-game["margin"], ticks=game["ticks"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("versions", nargs="+")
    parser.add_argument("--drivers", nargs="+", required=True)
    parser.add_argument("--winner", required=True)
    parser.add_argument("--rooms", nargs="+", required=True)
    parser.add_argument("--mirror", action="store_true")
    parser.add_argument("--unique", action="store_true",
                        help="Count each map, side and set of recorded paths once")
    parser.add_argument("--workers", type=int, default=16)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if args.output.exists():
        parser.error("Choose a new output file")
    lanes = list(openings(args.rooms, args.winner, args.mirror))
    if args.unique:
        observed = len(lanes)
        lanes = list(distinct_lanes(lanes))
        print(f"{len(lanes)} distinct driver inputs from {observed} observations")
    if not lanes:
        parser.error("No suitable winning lanes")
    results = list(compare(args.versions, args.drivers, lanes, args.workers))
    with args.output.open("x", encoding="utf8") as f:
        json.dump(results, f, ensure_ascii=False, indent=2)
    for driver in args.drivers:
        for v in args.versions:
            games = [g for g in results if g["driver"] == driver and g["version"] == v]
            print(driver, v, "W/D/L", [sum(g["score"] == s for g in games) for s in (1, .5, 0)],
                  "avg tower HP difference", round(mean(g["margin"] for g in games), 2))


if __name__ == "__main__":
    main()
