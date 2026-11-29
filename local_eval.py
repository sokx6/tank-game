"""本地评测：我方 Bot 对仿 Boss，可模拟线上练习的动作延迟。

线上练习时服务器每帧最多等 60 毫秒，没收到动作就沿用最近一次收到的动作。
--lag 是每帧我方动作没按时送达的概率；送达失败时引擎执行上一次送达的动作，
并把对应的 source_frame 传给引擎，使观测里的 last_action 与线上一致。

用法：python local_eval.py --bot my_bot:MyBot --games 40 --lag 0 0.3 0.5
"""

import argparse
import importlib
import json
import os
import random
import sys
import time
from pathlib import Path

ROOT = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(os.environ.get("TEMP", ""), "seedcup-wheel"), ROOT]

from seedcup.game.engine import Game, parse_action  # noqa: E402
from seedcup.game.maps import generate_map  # noqa: E402

from seedcup.game.bots import BaselineBot  # noqa: E402

STILL = {"forward": 0.0, "turn": 0.0, "fire": False}


def load_bot(spec):
    module, name = spec.split(":")
    return getattr(importlib.import_module(module), name)


def play(bot_cls, seed, us, lag, rng, opponent_cls=BaselineBot, timings=None):
    game_map = generate_map(seed)
    grid = game_map.rows()
    game = Game(game_map)
    bots = [None, None]
    bots[us] = bot_cls()
    bots[1 - us] = opponent_cls()
    for side, bot in enumerate(bots):
        bot.on_match_start({
            "side": "red" if side == 0 else "blue",
            "map": {"width": len(grid[0]), "height": len(grid), "grid": grid, "seed": game_map.seed},
        })
    delivered, delivered_frame = dict(STILL), None
    stale = 0
    while not game.over:
        frame = game.tick
        actions = [None, None]
        actions[1 - us] = bots[1 - us].decide(game.observe(1 - us))
        observation = game.observe(us)
        if timings is None:
            wanted = bots[us].decide(observation)
        else:
            start = time.perf_counter()
            cpu_start = time.process_time()
            wanted = bots[us].decide(observation)
            timings["cpu"] += time.process_time() - cpu_start
            timings["wall"] += time.perf_counter() - start
            timings["max"] = max(timings["max"], time.perf_counter() - start)
        wanted, invalid = parse_action(wanted)
        if invalid:
            raise ValueError(f"Invalid action on seed {seed}, side {us}, frame {frame}")
        if rng.random() >= lag:
            delivered, delivered_frame = wanted, frame
        else:
            stale += 1
        actions[us] = delivered
        sources = [frame, frame]
        sources[us] = delivered_frame
        game.step(actions, source_frames=sources)
    return game, stale


def evaluate(bot_cls, opponent_cls, games, seed, lag=0.0):
    totals = dict.fromkeys(("wins", "draws", "score", "against", "shots", "hits", "damage",
                            "opp_shots", "opp_hits", "opp_damage", "ticks", "stale"), 0)
    limits = dict(cpu=0.0, wall=0.0, max=0.0)
    for index in range(games):
        side = index % 2
        map_seed = seed + index // 2
        rng = random.Random(f"lag:{lag}:{map_seed}:{side}")
        timings = dict(cpu=0.0, wall=0.0, max=0.0)
        game, stale = play(bot_cls, map_seed, side, lag, rng, opponent_cls, timings)
        me, other = game.tanks[side], game.tanks[1 - side]
        result = game.result
        totals["wins"] += result.winner == side
        totals["draws"] += result.winner == -1
        totals["score"] += result.scores[side]["total"]
        totals["against"] += result.scores[1 - side]["total"]
        totals["shots"] += me.shots
        totals["hits"] += me.hits
        totals["damage"] += me.dmg_dealt
        totals["opp_shots"] += other.shots
        totals["opp_hits"] += other.hits
        totals["opp_damage"] += other.dmg_dealt
        totals["ticks"] += game.tick
        totals["stale"] += stale
        for key, value in timings.items():
            limits[key] = max(limits[key], value)
    return {**totals, "games": games, "seed": seed, "lag": lag, "timing": limits}


def main():
    parser = argparse.ArgumentParser(description="本地对仿 Boss 评测，可模拟动作延迟")
    parser.add_argument("--bot", nargs="+", default=["my_bot:MyBot"])
    parser.add_argument("--opponent", nargs="+", default=[
        "seedcup.game.bots:BaselineBot",
        "opponents:ChargerBot",
        "opponents:KiterBot",
        "opponents:StaticShooterBot",
        "my_bot:MyBot",
    ])
    parser.add_argument("--games", type=int, default=40)
    parser.add_argument("--seed", type=int, default=777000)
    parser.add_argument("--lag", type=float, nargs="+", default=[0.0])
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    if args.games <= 0 or any(not 0.0 <= lag <= 1.0 for lag in args.lag):
        parser.error("--games must be positive and --lag must be between 0 and 1")
    results = []
    for bot in args.bot:
        for opponent in args.opponent:
            for lag in args.lag:
                row = evaluate(load_bot(bot), load_bot(opponent), args.games, args.seed, lag)
                results.append({"bot": bot, "opponent": opponent, **row})
                print(
                    f"{bot} vs {opponent} lag={lag:.2f} W {row['wins']}/{args.games} D {row['draws']} "
                    f"score {row['score'] / args.games:.1f}:{row['against'] / args.games:.1f} "
                    f"damage {row['damage'] / args.games:.1f}:{row['opp_damage'] / args.games:.1f} "
                    f"hit {row['hits'] / max(1, row['shots']):.1%}:{row['opp_hits'] / max(1, row['opp_shots']):.1%} "
                    f"max frame {row['timing']['max'] * 1000:.2f}ms, match CPU {row['timing']['cpu']:.2f}s",
                    flush=True,
                )
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
