"""Compare two team policies against the same opponents, maps and starting sides."""

import argparse
import csv
import json
import math
import statistics
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

from local_native import Arena, NativePlayer, build_native
from local_tournament import MAPS, NATIVE_RUN


def sample(game):
    version, opponent, side, index = game
    arena = Arena("zone", index, 2, revised_skills=True, grass_cover=True,
                  resource_points=True, destructible_cover=True)
    heavy = next(t for t in arena.tanks if t.side == side and t.role == "heavy")
    scout = next(t for t in arena.tanks if t.side != side and t.role == "scout")
    tower = arena.frame(side)["towers"][1-side]
    players = []
    inside = 0
    intercepted = 0
    deaths = 0
    entry = None
    try:
        players.append(NativePlayer(version if side == 0 else opponent, 0))
        players.append(NativePlayer(version if side == 1 else opponent, 1))
        while arena.result is None:
            alive = heavy.hp > 0
            actions = {}
            for player in players:
                actions.update(player.decide(arena))
            arena.step(actions)
            deaths += int(alive and heavy.hp <= 0)
            if heavy.hp > 0:
                distance = math.hypot(heavy.x - tower["x"], heavy.y - tower["y"])
                if distance <= 11.5:
                    if entry is None:
                        entry = arena.tick
                    inside += 1
                elif scout.hp > 0 and math.hypot(heavy.x-scout.x, heavy.y-scout.y) <= 2.0:
                    intercepted += 1
        hp = arena.result["tower_hp"]
        winner = arena.result["winner"]
        return dict(version=version, opponent=opponent, side=side, map=arena.terrain.name,
                    result=0.5 if winner is None else int(winner == side),
                    margin=hp[side] - hp[1-side], deaths=deaths, shots=heavy.shots,
                    entry=entry, inside=inside, intercepted=intercepted, ticks=arena.tick)
    finally:
        for player in players:
            player.close()


def summary(rows):
    return dict(games=len(rows), wins=sum(r["result"] == 1 for r in rows),
                draws=sum(r["result"] == .5 for r in rows),
                deaths=sum(r["deaths"] for r in rows),
                first_push=sum(r["entry"] is not None and r["entry"] <= 100 for r in rows),
                **{k: round(statistics.mean(row[k] for row in rows), 3)
                   for k in ("margin", "shots", "inside", "intercepted")})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before")
    parser.add_argument("after")
    parser.add_argument("--standings", type=Path, default=NATIVE_RUN / "standings.csv")
    parser.add_argument("--skip", type=int, default=0, help="Skip opponents already used for tuning")
    parser.add_argument("--workers", type=int, default=20)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    versions = [args.before, args.after]
    if args.before == args.after or args.output.exists() or args.skip < 0:
        parser.error("Use two different versions, a new output file and a nonnegative skip count")
    with args.standings.open(encoding="utf-8-sig", newline="") as stream:
        rivals = [r["version"] for r in csv.DictReader(stream)
                  if r["version"] not in versions][args.skip:args.skip + 10]
    if len(set(rivals)) != 10:
        parser.error("Expected ten different opponents")
    for name in [*versions, *rivals]:
        build_native(name)
    tasks = [(v, r, s, m) for r in rivals for m in range(MAPS) for s in (0, 1) for v in versions]
    with ProcessPoolExecutor(max_workers=args.workers) as pool:
        rows = list(pool.map(sample, tasks))
    results = {v: summary([row for row in rows if row["version"] == v]) for v in versions}
    print(json.dumps(results, ensure_ascii=False))
    args.output.parent.mkdir(exist_ok=True, parents=True)
    with args.output.open("x", encoding="utf8") as stream:
        json.dump(dict(summary=results, games=rows), stream, ensure_ascii=False)


if __name__ == "__main__":
    main()
