"""Try complete winning routes from spectated games in reproducible ranked losses."""

from __future__ import annotations

import json
import math
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
from statistics import mean
from tempfile import TemporaryDirectory

from export_assault_routes import symmetric_map
from learn_openings import ROLES, book, export, traffic_cost, representative_lanes
from replay_race import field, run
from search_team_lanes import (BOT, CACHE, RESULTS, RIVALS, MAPS, build_native, build_trial,
                               install, trial)


def live_opening(records):
    """Use a finished broadcast to learn positions only, never simulated outcomes."""
    if not records or not records[0].get("map") or not records[-1]["frame"].get("result"):
        return []
    side = records[-1]["frame"]["result"]["winner"]
    if side not in (0, 1):
        return []
    terrain = records[0]["map"]
    paths = {role: [] for role in ROLES}
    positions = {}
    for row in records:
        frame = row["frame"]
        if frame["tick"] > 96:
            break
        vehicles = {u["role"]: [u["x"], u["y"]] for u in frame["tanks"]
                    if u["side"] == side and u["hp"] > 0}
        if set(vehicles) != set(paths):
            return []
        positions[frame["tick"]] = vehicles
    if not positions or min(positions) > 1 or max(positions) < 96:
        return []
    if 0 not in positions:
        spawns = [[s["x"], s["y"]] for s in terrain["spawns"] if s["side"] == side]
        if len(spawns) != 3:
            return []
        positions[0] = dict(zip(ROLES, spawns))
    # The live feed sometimes skips one tick. Do not bridge longer holes,
    # a respawn or a tower push. Interpolations are only steering hints.
    for i in range(97):
        if i not in positions:
            if i+1 not in positions:
                return []
            positions[i] = {role: [(p+q)/2 for p, q in zip(positions[i-1][role], positions[i+1][role])]
                            for role in ROLES}
        for role in ROLES:
            if i and math.dist(positions[i][role], positions[i-1][role]) > .365:
                return []
            if i % 3 == 0:
                paths[role].append(positions[i][role])
    provenance = "ranked" if records[0].get("ranked") else "live"
    source = f'{provenance}-{records[0]["code"]}-{records[0]["round"]}'
    names = records[0].get("names") or []
    lane = dict(map=terrain["name"], side=side, paths=paths, source=source, origin_side=side,
                winner=names[side] if len(names) == 2 else source.rsplit("-", 1)[0])
    result = [lane]
    rotation = symmetric_map(terrain)
    if rotation is not None:
        mirrored = {role: [[terrain["width"]-x, terrain["height"]-y if rotation else y]
                           for x, y in points] for role, points in paths.items()}
        result.append(dict(lane, side=1-side, paths=mirrored))
    return result


def broadcasts(directory):
    grouped = defaultdict(list)
    for path in sorted(directory.glob("*.jsonl")):
        games = defaultdict(list)
        with path.open("rb") as stream:
            for line in stream:
                if not line.endswith(b"\n"):
                    continue
                row = json.loads(line)
                if all(k in row for k in ("frame", "code", "names", "round")):
                    games[row["round"]].append(row)
        for game in games.values():
            for choice in live_opening(game):
                grouped[choice["map"], choice["side"]].append(choice)
    return grouped


def replay_trial(job):
    name, map_index, lane, path, team, choice = job
    install(name, lane)
    return dict(run((path, team, map_index, name)), choice=choice)


def select(rows, controls, retained=()):
    """Only use a replay if the old version reproduces the actual failure."""
    base = rows[0]
    if (base["error"] > .35 or base["target"] <= 0 or
            abs(base["target"]-base["actual"]) > 10):
        return 0
    def quality(index):
        scores = [g for g in controls if g["choice"] == index]
        return sum(g["score"] for g in scores), mean(g["margin"] for g in scores)
    reference = quality(0)
    scores = {0: (0, 0, 0)}
    protected = {}
    for example in retained:
        if example["choice"] == 0 and example["error"] <= .35 and example["target"] == 0:
            protected[example["room"], example["game"]] = example
    regressed = {r["choice"] for r in retained if (r["room"], r["game"]) in protected
                 and r["error"] <= .35 and r["target"] > 0}
    for row in rows[1:]:
        if row["choice"] in regressed:
            continue
        if row["error"] > .35 or row["target"] >= base["target"]:
            continue
        points, margin = quality(row["choice"])
        if points < reference[0] or margin < reference[1]-10:
            continue
        improvement = base["target"]-row["target"]
        if row["target"] and improvement < 16:
            continue
        scores[row["choice"]] = (improvement, points, -row["ticks"])
    return max(scores, key=scores.get)


def previous_wins(report, keys):
    """Use at most two distinct previous opponents per map/side as a check."""
    target = report["match"]
    found = defaultdict(dict)
    for path in sorted(RESULTS.glob("?"*32+".json"), key=lambda p: p.stat().st_mtime, reverse=True):
        other = json.loads(path.read_bytes())
        match = other["match"]
        if match["kind"] != "ranked" or match["finished_at"] >= target["finished_at"]:
            continue
        own = other["team"]
        rival = match["team_b"] if match["team_a"] == own else match["team_a"]
        team = match["name_a" if match["team_a"] == own else "name_b"]
        for g in other["summary"]:
            key = g["map"], int(g["color"] == "blue")
            if key not in keys or g["margin"] <= 0 or len(found[key]) >= 2:
                continue
            game = CACHE / f'{match["id"]}-{g["game"]}.json'
            if game.exists():
                found[key].setdefault(rival, (game, team))
    return found


def candidates(old, live, records, histories):
    plans = []
    other = representative_lanes(histories.get((old["map"], 1-old["side"]), []))
    traces = histories.get((old["map"], old["side"]), [])
    ranked = sorted(traces, key=lambda x: x["score"]+traffic_cost(x, other))
    observed = live_opening(records)
    signatures = set()
    def add(plan):
        sig = tuple(round(v, 1) for role in ROLES for p in plan.get("paths", {}).get(role, [])[4::4] for v in p)
        if sig not in signatures:
            signatures.add(sig)
            plans.append(plan)
    add(old)
    for row in [*observed, *live, *ranked]:
        if row["side"] != old["side"] or row["map"] != old["map"]:
            continue
        add(row)
        if "paths" in old and len(plans) <= 10:
            for role in ("assault", "scout", "heavy"):
                paths = dict(old["paths"])
                paths[role] = row["paths"][role]
                add(dict(old, paths=paths, source=row["source"]+"+"+role))
        if len(plans) >= 18:
            break
    return plans


def recover(report, base, version, workers=16, dry_run=False):
    """Compare full opponent movement in addition to still-reactive control bots."""
    losses = [g for g in report["summary"] if g["margin"] < 0]
    if not losses:
        return []
    match = report["match"]
    current = {(r["map"], r["side"]): r for r in json.loads((RESULTS / f"{base}-lanes.json").read_bytes())}
    histories = book(CACHE)
    live = broadcasts(CACHE.parent / "live-observations")
    maps = [field(i).terrain.name for i in range(MAPS)]
    plans, cases = {}, []
    with TemporaryDirectory(dir=RESULTS) as tmp:
        name = build_trial(version, Path(tmp))
        for g in sorted(losses, key=lambda x: x["margin"]):
            key = g["map"], int(g["color"] == "blue")
            if key in plans:
                continue
            path = CACHE / f'{match["id"]}-{g["game"]}.json'
            records = json.loads(path.read_bytes())
            team = records[0]["names"][key[1]]
            old = current.get(key, dict(map=key[0], side=key[1], source="native"))
            plans[key] = candidates(old, live[key], records, histories)
            cases.extend((name, maps.index(key[0]), plan, path, team, j) for j, plan in enumerate(plans[key]))
        for rival in RIVALS:
            build_native(rival)
        with ProcessPoolExecutor(max_workers=workers) as pool:
            traces = list(pool.map(replay_trial, cases))
            checks = previous_wins(report, plans)
            jobs, held_out = [], []
            for key, entries in plans.items():
                rows = [r for r in traces if (r["field"], r["side"]) == key]
                if not any(r["target"] < rows[0]["target"] and r["error"] <= .35 for r in rows):
                    continue
                default = dict(map=key[0], side=1-key[1], source="native")
                for j, lane in enumerate(entries):
                    if j and (rows[j]["error"] > .35 or rows[j]["target"] >= rows[0]["target"]):
                        continue
                    jobs.extend((name, maps.index(key[0]), key[1], j, lane, rival, default) for rival in RIVALS)
                    held_out.extend((name, maps.index(key[0]), lane, path, team, j)
                                    for path, team in checks[key].values())
            controls = list(pool.map(trial, jobs))
            retained = list(pool.map(replay_trial, held_out))
    changes = []
    for key, entries in plans.items():
        rows = [r for r in traces if (r["field"], r["side"]) == key]
        checks = [r for r in controls if (maps[r["index"]], r["side"]) == key]
        if not checks:
            continue
        selected = select(rows, checks, [r for r in retained if (r["field"], r["side"]) == key])
        if selected:
            current[key] = entries[selected]
            changes.append(dict(key=key, source=entries[selected]["source"], game=rows[0]["game"],
                                remaining=[rows[0]["target"], rows[selected]["target"]],
                                error=[rows[0]["error"], rows[selected]["error"]]))
    if dry_run:
        return changes
    (RESULTS/f"{version}-traces.json").write_text(
        json.dumps(dict(traces=traces, controls=controls, retained=retained), ensure_ascii=False),
        encoding="utf8")
    if changes:
        export(current, BOT / version / "data/team_lanes.hpp")
        for suffix, values in [("lanes", list(current.values())), ("changes", changes)]:
            (RESULTS/f"{version}-{suffix}.json").write_text(
                json.dumps(values, ensure_ascii=False, indent=2), encoding="utf8")
    return changes


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description="Check a saved ranked replay without editing source files")
    parser.add_argument("report", type=Path)
    parser.add_argument("version")
    args = parser.parse_args()
    print(recover(json.loads(args.report.read_bytes()), args.version, args.version, dry_run=True))
