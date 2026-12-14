"""Run a new semifinal candidate against a fixed historical tournament roster."""

import argparse
import concurrent.futures
import json
import os
import re
import sqlite3
from pathlib import Path

from local_native import build_native, run_native_game
from local_tournament import MAPS, NATIVE_RUN, configuration, connect_db, run_versions, standings


def schedule(candidate, opponents):
    for opponent in opponents:
        for m in range(MAPS):
            yield candidate, opponent, m
            yield opponent, candidate, m


def tally(games):
    outcomes = [game["result"] for game in games]
    n = len(outcomes)
    return dict(games=n, wins=outcomes.count(1), draws=outcomes.count(.5), losses=outcomes.count(0),
                point_rate=round(sum(outcomes) / n, 6) if n else None,
                mean_tower_margin=round(sum(g["margin"] for g in games) / n, 3) if n else None)


def summarize(connection, candidate, opponents, reference):
    games = []
    for red, blue, m, winner, hp0, hp1 in connection.execute(
            "SELECT red,blue,map_index,winner,red_hp,blue_hp FROM games"):
        side = int(blue == candidate)
        games.append(dict(opponent=red if side else blue, side=side, map=m,
                          result=.5 if winner is None else int(winner == side),
                          margin=(hp0 - hp1) * (1 - 2 * side)))
    board = standings(reference, opponents)
    top = [r["version"] for r in board[:10]]
    result = dict(candidate=candidate, overall=tally(games), top=top,
                  against_top10=tally([g for g in games if g["opponent"] in top]),
                  by_map=[tally([g for g in games if g["map"] == m]) for m in range(MAPS)],
                  by_side=[tally([g for g in games if g["side"] == s]) for s in (0, 1)])
    # Compare on precisely the same map, opponent and side as each reference.
    # Sweeps 7 to 10 occurred after v101's map selection was frozen.
    comparisons = {}
    for version in dict.fromkeys([*top[:3], "v80", "v81", "v82", "v100"]):
        if version not in opponents:
            continue
        pairs = {}
        for r, b, m, sw, winner, hp0, hp1 in reference.execute(
                "SELECT red,blue,map_index,sweep,winner,red_hp,blue_hp FROM games WHERE red=? OR blue=?",
                (version, version)):
            side = int(b == version)
            pairs[(r if side else b, side, m)] = dict(sweep=sw, result=.5 if winner is None else int(winner == side),
                                                       margin=(hp0 - hp1) * (1 - 2 * side))
        matched = [(g, pairs[key]) for g in games if (key := (g["opponent"], g["side"], g["map"])) in pairs]
        late = [(a, b) for a, b in matched if b["sweep"] >= 6]
        comparisons[version] = {
            bucket: {"candidate": tally([a for a, b in rows]), "reference": tally([b for a, b in rows])}
            for bucket, rows in [("all", matched), ("sweeps_7_10", late)]}
    result["same_fixtures"] = comparisons
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("version", type=lambda v: v.lower())
    parser.add_argument("--reference", type=Path, default=NATIVE_RUN)
    parser.add_argument("--workers", type=int, default=os.cpu_count() or 1)
    args = parser.parse_args()
    ref_path = args.reference / "games.sqlite3"
    if not ref_path.is_file() or not re.fullmatch(r"v[0-9]+", args.version) or args.workers < 1:
        parser.error("Expected an existing tournament, a version such as v101 and at least one worker")
    opponents = [v for v in run_versions(args.reference) if v != "v0"]
    if args.version in opponents or not opponents:
        parser.error("Candidate must be outside the historical roster")
    directory = args.reference / ("candidate-" + args.version)
    directory.mkdir(parents=True, exist_ok=True)
    build_native(args.version)
    config = configuration([args.version, *opponents], "native")
    ref = sqlite3.connect(ref_path.resolve().as_uri() + "?mode=ro", uri=True)
    stored = json.loads(ref.execute("SELECT value FROM meta WHERE key='configuration'").fetchone()[0])
    for key in ("files", "native_sources", "native_libraries"):
        for name, digest in config[key].items():
            if name in stored[key] and stored[key][name] != digest:
                raise ValueError(f"Reference input changed: {name}")
    if config["native_adapter"] != stored["native_adapter"]:
        raise ValueError("Reference adapter changed")
    db = connect_db(directory / "games.sqlite3", config)
    try:
        done = set(db.execute("SELECT red,blue,map_index FROM games"))
        plan = list(schedule(args.version, opponents))
        if not done.issubset(set(plan)):
            raise ValueError("Unexpected fixtures in candidate database")
        pending = [fixture for fixture in plan if fixture not in done]
        print(f"{args.version}: {len(done)}/{len(plan)} completed, workers={args.workers}", flush=True)
        if pending:
            with concurrent.futures.ProcessPoolExecutor(max_workers=args.workers) as pool:
                for n, row in enumerate(pool.map(run_native_game, pending), len(done) + 1):
                    db.execute("INSERT INTO games VALUES (?,?,?,?,?,?,?,?,?,?,?)", (
                        row["red"], row["blue"], row["map_index"], 0, (n - 1) // (MAPS * 2), row["winner"],
                        row["red_hp"], row["blue_hp"], row["ticks"], row["seconds"],
                        json.dumps(row["details"], ensure_ascii=False)))
                    if n % 20 == 0:
                        db.commit()
                        print(f"{args.version}: {n}/{len(plan)}", flush=True)
        db.commit()
        ref.execute("BEGIN")
        report = summarize(db, args.version, opponents, ref)
        if report["overall"]["games"] != len(plan):
            raise RuntimeError("Incomplete candidate schedule")
        (directory / "results.json").write_text(json.dumps(report, indent=2), encoding="utf8")
        print(json.dumps(report, ensure_ascii=False))
    finally:
        db.close()
        ref.close()


if __name__ == "__main__":
    main()
