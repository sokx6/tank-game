"""Compare candidates against recorded movement and fire, up to the real game end.

The rival follows a recording. It cannot adapt to changed traffic. Score the
opposing tower HP against the original deadline, never as a PvP win rate.
"""
import argparse
from concurrent.futures import ProcessPoolExecutor
from contextlib import closing
import json
import math
from pathlib import Path
from statistics import mean

from local_native import Action, Arena, NativePlayer, build_native
from local_tournament import MAPS
from review_ranked import CACHE
from series_report import OUTPUT


def field(index):
    return Arena("zone", index, 2, revised_skills=True, grass_cover=True,
                 resource_points=True, destructible_cover=True)


def frames_of(records):
    frames = {r["frame"]["tick"]: r["frame"] for r in records}
    if not frames or len(frames) != max(frames)+1 or not frames[max(frames)]["result"]:
        raise ValueError("Need consecutive frames through the official game result")
    return [frames[t] for t in range(len(frames))]


def recorded_driver(arena, frames, side):
    # Only the simulated rival sees the recording. Our player receives
    # the usual side-specific state from the official example engine.
    tick = arena.tick + 1
    before, after = frames[tick-1], frames[tick]
    starts = {u["id"]: u for u in before["tanks"]}
    fired = {e[4] for e in after["fx"] if e[0] == "fire" and len(e) >= 5}
    later = {e[4] for e in frames[tick+3]["fx"] if e[0] == "fire" and len(e) >= 5} \
        if tick+3 < len(frames) else set()
    actions = {}
    for unit in after["tanks"]:
        if unit["side"] != side:
            continue
        i = unit["id"]
        t, previous = arena.tanks[i], starts[i]
        if not t.alive or previous["hp"] <= 0:
            continue
        boost = unit["boost"] and not previous["boost"]
        skill = unit["role"] == "scout" and unit["shield"] and not previous["shield"]
        if unit["role"] == "assault":
            skill = i in fired and i in later
        aim = math.radians(unit["turret_heading"])
        distance = None
        if i in fired and unit["role"] == "heavy":
            # Infer the new impact point from its bearing and time of flight.
            launches = []
            for smoke, points in [(False, after["artillery"]), (True, after.get("smoke_incoming", []))]:
                for x, y, ticks, *_ in points:
                    dx, dy = x-unit["x"], y-unit["y"]
                    gap = math.hypot(dx, dy)
                    if gap > 9.01 or abs(math.remainder(math.atan2(dy, dx)-aim, math.tau)) > .004:
                        continue
                    if max(9 if smoke else 5, math.ceil((gap-.002)/.9)) <= ticks:
                        launches.append((gap, smoke))
            if launches:
                gap, skill = min(launches)
                distance = min(9., max(1., gap))
        # Use observed body yaw, including reverse driving. Do not treat a
        # tower push or respawn as an intended input. Let the engine apply it.
        x, y = unit["x"], unit["y"]
        if math.hypot(x-previous["x"], y-previous["y"]) > .38:
            x, y = previous["x"], previous["y"]
        dx, dy = x-t.x, y-t.y
        heading = unit["heading"]
        if math.hypot(dx, dy) > .55:
            heading = math.degrees(math.atan2(dy, dx))
            if abs(math.remainder(heading-t.h, 360)) > 90:
                heading += 180
        turn = min(1., max(-1., math.remainder(heading-t.h, 360)/18))
        angle = math.radians(t.h + turn*18)
        stride = .25*(1.45 if boost else t.speed_multiplier(tick))
        forward = (dx*math.cos(angle)+dy*math.sin(angle))/stride
        actions[i] = Action(turn=turn, forward=min(1., max(-1., forward)), aim=aim,
                            fire=i in fired, boost=boost, skill=skill, range=distance,
                            use_item=bool(unit.get("guard") and not previous.get("guard")))
    return actions


def run(case):
    path, name, index, version = case
    records = json.loads(path.read_bytes())
    side = records[0]["names"].index(name)
    frames = frames_of(records)
    arena = field(index)
    if arena.terrain.name != records[0]["map"]["name"]:
        raise ValueError("Replay terrain mismatch")
    target = arena.towers[1-side]
    errors, locks = [], []
    with closing(NativePlayer(version, side)) as player:
        while arena.tick < len(frames)-1 and not arena.result:
            actions = player.decide(arena)
            actions.update(recorded_driver(arena, frames, 1-side))
            arena.step(actions)
            observed = frames[arena.tick]
            if target.shields_used > len(locks):
                locks.append(arena.tick)
            for u in observed["tanks"]:
                t = arena.tanks[u["id"]]
                if u["side"] != side and u["hp"] > 0 and t.alive:
                    errors.append(math.hypot(u["x"]-t.x, u["y"]-t.y))
    return dict(room=records[0]["code"], game=records[0]["round"], version=version,
                field=arena.terrain.name, side=side, target=target.hp, ticks=arena.tick,
                locks=locks, error=round(mean(errors), 3),
                actual=frames[-1]["towers"][1-side]["hp"], deadline=len(frames)-1)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("versions", nargs="+")
    parser.add_argument("--rooms", nargs="+", required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--workers", type=int, default=16)
    args = parser.parse_args()
    if args.output.exists():
        parser.error("Use a new output path")
    maps = [field(i).terrain.name for i in range(MAPS)]
    jobs = []
    visited = set()
    for path in OUTPUT.glob("?"*32+".json"):
        report = json.loads(path.read_bytes())
        match = report["match"]
        if match["room"] not in args.rooms or match["kind"] != "ranked":
            continue
        visited.add(match["room"])
        name = match["name_a" if match["team_a"] == report["team"] else "name_b"]
        for game in report["summary"]:
            for version in args.versions:
                jobs.append((CACHE/f'{path.stem}-{game["game"]}.json', name,
                             maps.index(game["map"]), version))
    if set(args.rooms) != visited:
        parser.error("Incomplete selection of cached ranked rooms")
    for version in args.versions:
        build_native(version)
    with ProcessPoolExecutor(max_workers=args.workers) as pool:
        rows = list(pool.map(run, jobs))
    with args.output.open("x", encoding="utf8") as out:
        json.dump(rows, out, ensure_ascii=False)
    for room in args.rooms:
        for version in args.versions:
            games = [r for r in rows if r["room"] == room and r["version"] == version]
            print(room, version, "remaining", [r["target"] for r in games],
                  "recorded", [r["actual"] for r in games],
                  "rival path error", round(mean(r["error"] for r in games), 2))


if __name__ == "__main__":
    main()
