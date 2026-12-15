"""Test demonstrated team openings against multiple responsive opponents.

The opponent also uses our C++ decision code, with a different observed
approach. These games measure sensitivity to traffic, not live win rates.
"""
import argparse
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor
from functools import lru_cache
import json
from pathlib import Path
import re
from statistics import mean
from tempfile import TemporaryDirectory

from build import build
from learn_openings import distinct, export
from replay_race import field
from search_team_lanes import BOT, CACHE, MAPS, RESULTS, RIVALS, build_native, build_trial, trial
from trace_recovery import broadcasts, live_opening
from versioning import copy_version

HOLDOUT = ("v104", "v112", "v118", "v122", "v123", "v132", "v139", "v141")


def quality(rows):
    return sum(row["score"] for row in rows), round(mean(row["margin"] for row in rows), 2)


def pick(rows, holdouts):
    """Require a gain across other approaches and no lost control points."""
    def stats(i, games):
        return quality([r for r in games if r["choice"] == i])

    base = stats(0, rows)
    control = stats(0, holdouts)
    eligible = {}
    for i in {r["choice"] for r in holdouts} - {0}:
        score, margin = stats(i, rows)
        other, difference = stats(i, holdouts)
        if score <= base[0] or margin <= base[1] or other < control[0]:
            continue
        if other == control[0] and difference < control[1] - 5:
            continue
        eligible[i] = (score + other, margin + difference)
    return max(eligible, key=eligible.get, default=0)


def confirmed(rows, winner):
    """The newer policies must also gain points and mean tower HP."""
    baseline = quality([r for r in rows if r["choice"] == 0])
    candidate = quality([r for r in rows if r["choice"] == winner])
    return candidate[0] > baseline[0] and candidate[1] > baseline[1]


@lru_cache(maxsize=2048)
def cached_opening(path, modified_ns, size):
    """Keep just the first 96 ticks of each completed demonstration in memory."""
    records = json.loads(path.read_bytes())
    return tuple(dict(lane, winner=records[0]["names"][lane["origin_side"]])
                 for lane in live_opening(records))


def examples(report, *, fields=None):
    # Put the last losing games first. Pool earlier demonstrations from
    # different teams without using an opponent ID at competition time.
    result = defaultdict(list)
    latest = report["match"]["id"]
    keys = set(fields) if fields is not None else {g["map"] for g in report["summary"] if g["margin"] < 0}
    paths = sorted(RESULTS.glob("?"*32+".json"), key=lambda p: p.stat().st_mtime, reverse=True)
    for path in paths:
        old = json.loads(path.read_bytes())
        if old["match"]["kind"] != "ranked":
            continue
        for game in old["summary"]:
            if game["map"] not in keys:
                continue
            replay = CACHE/f'{path.stem}-{game["game"]}.json'
            if not replay.exists():
                continue
            stat = replay.stat()
            for lane in cached_opening(replay, stat.st_mtime_ns, stat.st_size):
                result[lane["map"], lane["side"]].append(dict(lane, recent=path.stem == latest))
    for key, lanes in broadcasts(CACHE.parent/"live-observations").items():
        for lane in lanes:
            result[key].append(dict(lane, recent=False))
    return result


def diverse(rows, limit):
    # Rotate winners before adding further examples from the same team.
    pool = []
    seen = set()
    for row in sorted(rows, key=lambda r: (not r["recent"], not r["source"].startswith("live-"))):
        if row["winner"] not in seen:
            pool.append(row)
            seen.add(row["winner"])
    selected = []
    for row in [*pool, *rows]:
        if all(distinct(row, old, "scout") or distinct(row, old, "assault") for old in selected):
            selected.append(row)
        if len(selected) == limit:
            break
    return selected


def compare(report, base, workers=16):
    rows = examples(report)
    current = {(row["map"],row["side"]):row
               for row in json.loads((RESULTS/f"{base}-lanes.json").read_bytes())}
    maps = [field(i).terrain.name for i in range(MAPS)]
    cases, changes = [], []
    with TemporaryDirectory(dir=RESULTS) as tmp:
        name = build_trial(base, Path(tmp))
        for rival in (*RIVALS,*HOLDOUT):
            build_native(rival)
        with ProcessPoolExecutor(max_workers=workers) as pool:
            used = set()
            for game in sorted(report["summary"], key=lambda g:g["margin"]):
                key = terrain, side = game["map"], int(game["color"]=="blue")
                if game["margin"] >= 0 or key in used:
                    continue
                used.add(key)
                old = current.get(key, dict(map=terrain, side=side, source="native"))
                rivals = diverse(rows[terrain,1-side], 6)
                if len(rivals) < 3:
                    continue
                plans = [old]
                for lane in diverse(rows[key], 7):
                    plans.append(lane)
                    if "paths" in old:
                        for role in ("assault", "scout"):
                            if not distinct(old, lane, role):
                                continue
                            routes = dict(old["paths"])
                            routes[role] = lane["paths"][role]
                            plans.append(dict(old, paths=routes, source=lane["source"]+"+"+role))
                index = maps.index(terrain)
                games = list(pool.map(trial, [
                    (name,index,side,i,lane,"lane-"+r["source"],r)
                    for i,lane in enumerate(plans) for r in rivals]))
                scores = [quality([g for g in games if g["choice"]==i]) for i in range(len(plans))]
                shortlist = [i for i,score in enumerate(scores)
                             if not i or (score[0]>scores[0][0] and score[1]>scores[0][1])]
                if len(shortlist) == 1:
                    continue
                default = dict(map=terrain, side=1-side, source="native")
                controls = list(pool.map(trial, [
                    (name,index,side,i,plans[i],other,default) for i in shortlist for other in RIVALS]))
                winner = pick(games, controls)
                checks = list(pool.map(trial, [
                    (name,index,side,i,plans[i],other,default)
                    for other in HOLDOUT for i in (0,winner)])) if winner else []
                accepted = winner and confirmed(checks, winner)
                cases.append(dict(key=key, sources=[r["source"] for r in plans],
                                  trials=games, controls=controls, holdout=checks,
                                  selected=winner if accepted else 0))
                if not accepted:
                    continue
                plan = plans[winner]
                current[key] = {k:plan[k] for k in ("map","side","paths","source")}
                change = dict(key=key, game=game["game"], source=plan["source"],
                              lanes=[scores[0],scores[winner]], opponents=len(rivals),
                              controls=[quality([r for r in controls if r["choice"]==i]) for i in (0,winner)],
                              holdout=[quality([r for r in checks if r["choice"]==i]) for i in (0,winner)])
                changes.append(change)
                print(change, flush=True)
    return current, changes, cases


def apply_mirrors(report, base, version, *, workers=16, create=False):
    """Update a fresh copy only after a held-out improvement."""
    lanes, changes, cases = compare(report, base, workers)
    if not changes:
        return []
    if create:
        copy_version(BOT/base, BOT/version)
    header = Path("data/team_lanes.hpp")
    if (BOT/version/header).read_bytes() != (BOT/base/header).read_bytes():
        raise ValueError("Opening table has already changed")
    export(lanes, BOT/version/header)
    if (BOT/version/header).read_bytes() == (BOT/base/header).read_bytes():
        raise ValueError("Selected the existing opening table")
    for kind, data in [("lanes",list(lanes.values())),("changes",changes),("mirrors",cases)]:
        with (RESULTS/f"{version}-{kind}.json").open("x",encoding="utf8") as dst:
            json.dump(data,dst,ensure_ascii=False,indent=2)
    return changes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=Path)
    parser.add_argument("base")
    parser.add_argument("version")
    parser.add_argument("--workers", type=int, default=16)
    args = parser.parse_args()
    if (not all(re.fullmatch(r"v[0-9]+", v) for v in (args.base,args.version)) or
            int(args.version[1:]) <= int(args.base[1:]) or (BOT/args.version).exists()):
        parser.error("Use an existing base and a new higher version")
    report = json.loads(args.report.read_bytes())
    if not apply_mirrors(report, args.base, args.version, workers=args.workers, create=True):
        print("No changes met both checks.")
        return
    with (RESULTS/f"{args.version}-phases.json").open("xb") as dst:
        dst.write((RESULTS/f"{args.base}-phases.json").read_bytes())
    build(args.version)


if __name__ == "__main__":
    main()
