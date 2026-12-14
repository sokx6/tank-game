"""Check combinations of observed opening routes against separate groups of traffic.

Only the first 96 ticks of positions come from observations. Both sides
make new decisions, so this measures robustness to openings, not PvP wins.
"""
import argparse
from concurrent.futures import ProcessPoolExecutor
from collections import defaultdict
import json
from pathlib import Path
import re
import shutil
from tempfile import TemporaryDirectory

from build import ROOT as BOT, build
from learn_openings import ROLES, distinct, export
from mirrored_openings import diverse, examples, quality
from replay_race import field
from search_team_lanes import RESULTS, MAPS, build_native, build_trial, trial
from versioning import copy_version


CONTROLS = ("v112", "v122", "v132", "v139", "v147", "v152", "v158", "v161", "v163", "v166")


def combinations(current, winners):
    """Change one role or keep two roles together from the same winning team."""
    if current["source"] == "native":
        # Without an opening table there are no existing routes to splice.
        yield current
        for winner in winners:
            yield {k: winner[k] for k in ("map", "side", "paths", "source")}
        return
    seen = set()
    for row in [current, *winners]:
        masks = [0] if row is current else [1, 2, 4, 3, 5, 6, 7]
        for mask in masks:
            replaced = [role for i, role in enumerate(ROLES)
                        if mask & (1 << i) and distinct(current, row, role)]
            paths = dict(current["paths"])
            for role in replaced:
                paths[role] = row["paths"][role]
            signature = tuple(round(v, 2) for role in ROLES
                              for point in paths[role][2::2] for v in point)
            if signature in seen:
                continue
            seen.add(signature)
            yield dict(map=current["map"], side=current["side"], paths=paths,
                       source=row["source"] + "".join("+"+r for r in replaced))


def split_openings(rows):
    """Do not count several rooms from the same team in both groups."""
    unique = diverse(rows, 18)
    teams = list(dict.fromkeys(r["winner"] for r in unique))
    test = set(teams[1::2])
    return ([r for r in unique if r["winner"] not in test][:8],
            [r for r in unique if r["winner"] in test][:8])


def stats(games):
    groups = defaultdict(list)
    for g in games:
        groups[g["choice"]].append(g)
    return {i: quality(group) for i, group in groups.items()}


def shortlist(results, candidates, size=5):
    """Reject a nominal gain caused only by one larger win."""
    points, margin = results[0]
    better = [i for i in candidates if i and results[i][0] > points and results[i][1] > margin]
    return [0] + sorted(better, key=results.get, reverse=True)[:size]


def choose(training, held, controls):
    """Require progress on new openings and preserve the historical controls."""
    if not held or not controls:
        return 0
    valid = []
    for i in controls:
        if not i or any(results[i][0] <= results[0][0] or results[i][1] <= results[0][1]
                        for results in (training, held)):
            continue
        if controls[i][0] < controls[0][0] or controls[i][1] < controls[0][1]-5:
            continue
        valid.append(i)
    return max(valid, key=lambda i: (training[i][0]+held[i][0], controls[i], held[i][1]), default=0)


def compare(base, keys, observations, workers):
    current = {(r["map"],r["side"]):r for r in json.loads((RESULTS/f"{base}-lanes.json").read_bytes())}
    maps = [field(i).terrain.name for i in range(MAPS)]
    with TemporaryDirectory(dir=RESULTS) as temp:
        lib = build_trial(base, Path(temp))
        for other in CONTROLS:
            build_native(other)
        with ProcessPoolExecutor(max_workers=workers) as pool:
            for name, side in keys:
                old = current.get((name,side),dict(map=name,side=side,source="native"))
                train, test = split_openings(observations[name,1-side])
                if min(len(train),len(test)) < 3:
                    continue
                held_teams = {r["winner"] for r in test}
                sources = [r for r in observations[name,side] if r["winner"] not in held_teams]
                plans = list(combinations(old, diverse(sources, 10)))
                index = maps.index(name)
                def games(selected, opponents):
                    return list(pool.map(trial, [
                        (lib,index,side,i,plans[i],"lane-"+r["source"],r)
                        for i in selected for r in opponents]))

                # Run the unchanged route on the same examples, including
                # examples whose score may be maximal already.
                rows = games(range(len(plans)),train)
                a = stats(rows)
                promising = shortlist(a,range(len(plans)))
                held = games(promising,test) if len(promising)>1 else []
                b = stats(held)
                confirmed = shortlist(b,promising) if held else [0]
                default = dict(map=name,side=1-side,source="native")
                controls = list(pool.map(trial, [
                    (lib,index,side,i,plans[i],other,default)
                    for i in confirmed for other in CONTROLS])) if len(confirmed)>1 else []
                c = stats(controls)
                selected = choose(a,b,c)
                print(name,side,"tested",len(plans),"selected",selected,
                      [(values.get(0),values.get(selected)) for values in (a,b,c)],flush=True)
                yield dict(base=base, key=[name,side], selected=selected, plans=plans, training=rows,
                           held=held, controls=controls,
                           teams=[[r["winner"] for r in group] for group in (train,test)])


def selected_plan(candidate, current):
    """Refuse an edited decision, a stale baseline, or repeated teams."""
    key = name, side = tuple(candidate["key"])
    before = current.get(key, dict(map=name, side=side, source="native"))
    if candidate["plans"][0]["source"] != before["source"] or (
            candidate["plans"][0].get("paths") != before.get("paths")):
        raise ValueError("Opening changed since the experiment")
    train, held = candidate["teams"]
    if set(train).intersection(held):
        raise ValueError("Repeated teams between groups")
    i = choose(*(stats(candidate[k]) for k in ("training", "held", "controls")))
    if not i or i != candidate["selected"]:
        raise ValueError("Candidate did not pass all comparisons")
    plan = candidate["plans"][i]
    if (plan["map"],plan["side"]) != key or plan["paths"] == before.get("paths"):
        raise ValueError("Expected a new route on the selected side")
    return plan


def formation_keys(games, limit=2):
    """Also inspect narrow wins where a siege vehicle was lost."""
    def order(g):
        ours = g["us"]
        return (g["margin"], sum(ours["tower_fires"][1:]), -sum(ours["deaths"][1:]))

    keys = []
    for g in sorted(games, key=order):
        key = (g["map"], int(g["color"] == "blue"))
        if key not in keys and (g["margin"] <= 0 or sum(g["us"]["deaths"][1:])):
            keys.append(key)
            if len(keys) == limit:
                break
    return keys


def recover_formation(report, base, version, workers=16):
    """Last resort after single-route checks. Only write a tested formation."""
    keys = formation_keys(report["summary"])
    if not keys:
        return []
    observations = examples(report, fields=[key[0] for key in keys])
    with (RESULTS/f"{version}-formations.jsonl").open("x", encoding="utf8") as log:
        for row in compare(base, keys, observations, workers):
            log.write(json.dumps(row, ensure_ascii=False)+"\n")
            if row["selected"]:
                return apply_formations(base, version, [row])
    return []


def apply_formations(base, version, selected, *, create=False):
    if not all(re.fullmatch(r"v[0-9]+", v) for v in (base,version)) or int(version[1:]) <= int(base[1:]):
        raise ValueError("Use an existing base and a higher version")
    current = {(r["map"],r["side"]):r for r in json.loads((RESULTS/f"{base}-lanes.json").read_bytes())}
    changes = {}
    for row in selected:
        key = tuple(row["key"])
        if row.get("base",base) != base or key in changes:
            raise ValueError("Mismatched version or repeated map and side")
        plan = selected_plan(row,current)
        current[key] = plan
        changes[key] = dict(key=key, source=plan["source"], base=base,
                            groups=[[stats(row[k])[j] for j in (0,row["selected"])]
                                    for k in ("training","held","controls")])
    if not changes:
        raise ValueError("Provide at least one new formation")
    if create:
        if (BOT/version).exists() or any(RESULTS.glob(f"{version}-*.json")):
            raise ValueError("Provide an unused destination")
        copy_version(BOT/base, BOT/version)
    elif ((BOT/version/"data/team_lanes.hpp").read_bytes() != (BOT/base/"data/team_lanes.hpp").read_bytes()
          or (RESULTS/f"{version}-changes.json").exists() or (RESULTS/f"{version}-lanes.json").exists()):
        raise ValueError("Existing candidate has already changed")
    export(current, BOT/version/"data/team_lanes.hpp")
    for label, data in (("lanes",current),("changes",changes)):
        with (RESULTS/f"{version}-{label}.json").open("x",encoding="utf8") as out:
            json.dump(list(data.values()),out,ensure_ascii=False,indent=2)
    return list(changes.values())


def package(base, version, selected):
    """Build manually reviewed rows. Never upload or start a match."""
    changes = apply_formations(base, version, selected, create=True)
    shutil.copyfile(RESULTS/f"{base}-phases.json", RESULTS/f"{version}-phases.json")
    build(version)
    return changes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("version")
    parser.add_argument("reports", nargs="+", type=Path)
    parser.add_argument("--workers", type=int, default=16)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if args.output.exists() or args.workers < 1:
        parser.error("Choose a fresh output path and at least one worker")
    reports = [json.loads(p.read_bytes()) for p in args.reports]
    games = [g for r in reports for g in r["summary"] if g["margin"] < 0]
    keys = list(dict.fromkeys((g["map"],int(g["color"]=="blue")) for g in games))
    observations = examples(dict(match=reports[0]["match"],summary=games))
    with args.output.open("x",encoding="utf8") as out:
        for row in compare(args.version,keys,observations,args.workers):
            out.write(json.dumps(row,ensure_ascii=False)+"\n")
            out.flush()


if __name__ == "__main__":
    main()
