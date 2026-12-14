"""Select relief for an assault that never reached the tower, preserving other maps."""

import json
import math
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
from tempfile import TemporaryDirectory

from learn_openings import book, export, sample, representative_lanes, traffic_cost
from search_team_lanes import BOT, CACHE, RESULTS, RIVALS, MAPS, Arena, build_native, build_trial, trial
from formation_trials import CONTROLS, stats


def checked_choice(training, controls):
    """Require a meaningful gain and preserve results against newer policies."""
    baseline = controls[0]
    accepted = [i for i, result in controls.items() if i and
                training[i][0] > training[0][0] and training[i][1] >= training[0][1] and
                result[0] >= baseline[0] and result[1] >= baseline[1]-5]
    return max(accepted, key=lambda i: (controls[i], training[i]), default=0)


def relieve(report, base, version, workers=20):
    pool = book(CACHE)
    current = {(r["map"], r["side"]): r for r in json.loads((RESULTS / f"{base}-lanes.json").read_bytes())}
    fields = [Arena("zone", i, 2, revised_skills=True, grass_cover=True, resource_points=True,
                    destructible_cover=True).terrain.name for i in range(MAPS)]
    plans = {}
    for g in sorted(report["summary"], key=lambda g:g["margin"]):
        if g["margin"] >= 0 or g["us"]["tower_fires"][1] > 3:
            continue
        field, side = g["map"], int(g["color"] == "blue")
        k = fields.index(field), side
        if k in plans:
            continue
        source = CACHE / f'{report["match"]["id"]}-{g["game"]}.json'
        observed = sample(json.loads(source.read_bytes()))
        mirrors = [dict(r, source=source.stem) for r in observed if r["side"] == side and
                   r["origin_side"] != side]
        enemy = [r for r in observed if r["side"] != side and r["origin_side"] != side]
        threats = enemy + representative_lanes(pool[field, 1-side])
        default = dict(source="native", map=field, side=side)
        old = current.get((field, side), default)
        entries = [old]
        # Keep the mirrored winner in the comparison, and the single-role
        # variants. Never mirror without the terrain check in sample().
        if old is not default:
            entries.append(default)
        for mirror in mirrors:
            entries.append(mirror)
            if old is not default:
                for roles in [("assault",), ("scout",), ("assault", "scout")]:
                    paths = dict(old["paths"])
                    paths.update({role: mirror["paths"][role] for role in roles})
                    entries.append(dict(old, paths=paths, source=source.stem + "+" + ",".join(roles)))
        others = sorted(pool[field, side], key=lambda r: r["score"] + traffic_cost(r, threats))
        for alternative in others:
            if len(entries) >= 14:
                break
            if all(r is default or any(math.dist(r["paths"][role][i], alternative["paths"][role][i]) > 2
                                       for i in (12, 20, 28) for role in ("assault", "scout")) for r in entries):
                entries.append(alternative)
        plans[k] = entries, enemy, g
        if len(plans) >= 3:
            break
    if not plans:
        return []
    for v in (*RIVALS, *CONTROLS):
        build_native(v)
    with TemporaryDirectory(dir=RESULTS) as tmp:
        name = build_trial(version, Path(tmp))
        jobs = []
        for (index, side), (entries, enemy, _) in plans.items():
            fallback = dict(map=fields[index], side=1-side, source="native")
            for j, lane in enumerate(entries):
                jobs.extend((name, index, side, j, lane, rival, fallback) for rival in RIVALS)
                for opposite in enemy:
                    jobs.append((name, index, side, j, lane, "lane-observed", dict(opposite, source="recent")))
        with ProcessPoolExecutor(max_workers=workers) as executor:
            games = list(executor.map(trial, jobs))
            holdout_jobs = []
            for (index, side), (entries, _, _) in plans.items():
                train = stats([g for g in games if (g["index"], g["side"]) == (index, side)])
                better = [i for i in range(1, len(entries))
                          if train[i][0] > train[0][0] and train[i][1] >= train[0][1]]
                if not better:
                    continue
                default = dict(map=fields[index], side=1-side, source="native")
                for j in [0, *sorted(better, key=train.get, reverse=True)[:3]]:
                    holdout_jobs.extend((name, index, side, j, entries[j], v, default) for v in CONTROLS)
            checks = list(executor.map(trial, holdout_jobs))
    changes = []
    for (index, side), (entries, enemy, g) in plans.items():
        train = stats([r for r in games if (r["index"], r["side"]) == (index, side)])
        hold = stats([r for r in checks if (r["index"], r["side"]) == (index, side)])
        if not hold:
            continue
        best = checked_choice(train, hold)
        field = fields[index]
        if best == 0:
            continue
        selected = entries[best]
        if selected["source"] == "native":
            current.pop((field, side), None)
        else:
            current[field, side] = selected
        changes.append(dict(key=[field, side], source=selected["source"], before=train[0],
                            after=train[best], controls=[hold[0],hold[best]],
                            previous_tower_fires=g["us"]["tower_fires"]))
    (RESULTS / f"{version}-entry-tests.json").write_text(json.dumps(games), encoding="utf8")
    (RESULTS / f"{version}-entry-checks.json").write_text(json.dumps(checks), encoding="utf8")
    if changes:
        export(current, BOT / version / "data/team_lanes.hpp")
        (RESULTS / f"{version}-lanes.json").write_text(json.dumps(list(current.values())), encoding="utf8")
        (RESULTS / f"{version}-changes.json").write_text(json.dumps(changes), encoding="utf8")
    return changes


if __name__ == "__main__":
    import argparse
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("report", type=Path)
    p.add_argument("base")
    p.add_argument("version")
    args = p.parse_args()
    print(relieve(json.loads(args.report.read_bytes()), args.base, args.version))
