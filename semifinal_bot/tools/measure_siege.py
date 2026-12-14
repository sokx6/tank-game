"""Compare phase timing and role presence in the local official example engine."""
import argparse
import json
import statistics
from concurrent.futures import ProcessPoolExecutor
from contextlib import closing
from pathlib import Path

from local_native import Arena, NativePlayer, build_native
from local_tournament import MAPS
from siege_phases import race, summary


def trial(job):
    bot, opponent, side, field = job
    arena = Arena("zone", field, 2, revised_skills=True, grass_cover=True,
                  resource_points=True, destructible_cover=True)
    names = [opponent, opponent]
    names[side] = bot
    frames = []
    with closing(NativePlayer(bot, side)) as player, closing(NativePlayer(opponent, 1-side)) as rival:
        while True:
            frame = arena.frame(None, visuals=True)
            frames.append(dict(frame=frame))
            if arena.result is not None:
                break
            actions = player.decide(arena)
            actions.update(rival.decide(arena))
            arena.step(actions)
        frames[0].update(names=names, map=arena.public_map(), code=opponent, round=field)
        g = race(frames, side)
        g["won"] = arena.result["winner"] == side
        g["margin"] = arena.result["tower_hp"][side] - arena.result["tower_hp"][1-side]
        return g


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("versions", nargs="+")
    parser.add_argument("--opponents", nargs="+", required=True)
    parser.add_argument("--workers", type=int, default=20)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if args.output.exists():
        parser.error("Choose a new output file")
    for version in set(args.versions + args.opponents):
        build_native(version)
    jobs = [(v, o, side, i) for v in args.versions for o in args.opponents
            for side in (0, 1) for i in range(MAPS)]
    with ProcessPoolExecutor(max_workers=args.workers) as pool:
        games = list(pool.map(trial, jobs))
    for v in args.versions:
        rows = [g for g in games if g["team"] == v]
        print(v, sum(g["won"] for g in rows), round(statistics.mean(g["margin"] for g in rows), 1),
              summary(rows))
    with args.output.open("x", encoding="utf8") as stream:
        json.dump(games, stream, ensure_ascii=False)


if __name__ == "__main__":
    main()
