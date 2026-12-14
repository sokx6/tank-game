"""Test a recorded opening with a scout that follows the selected attacker.

Only the opposing scout changes its decisions. Other opponents still follow
the recording. Report tower timings and stalls, never simulated PvP wins.
"""
import argparse
from concurrent.futures import ProcessPoolExecutor
from contextlib import closing
import json
import math
from pathlib import Path
from statistics import mean

from replay_race import (Action, CACHE, MAPS, NativePlayer, OUTPUT, build_native,
                         field, frames_of, recorded_driver)


def mark(arena, side, previous, style, role="assault"):
    scout = arena.tanks[3*side]
    if not scout.alive:
        return None, None
    state = arena.frame(side)
    runner = next((u for u in state["tanks"] if u["side"] != side and
                   u["role"] == role and u["hp"] > 0), None)
    if runner is None:
        return None, None
    x, y = runner["x"], runner["y"]
    dx, dy = x-scout.x, y-scout.y
    gap = math.hypot(dx, dy)
    if gap > 6:
        return (x, y), None
    vx, vy = (0., 0.) if previous is None else (x-previous[0], y-previous[1])
    if math.hypot(vx, vy) > .4:
        vx = vy = 0.
    frames = 0 if gap < 2.1 else math.ceil((gap-.92)/1.2)
    aim = math.atan2(dy+vy*frames, dx+vx*frames)
    if style == "cut" and gap > 1.3:
        ahead = min(6, (gap-1)*4)
        dx, dy = dx+vx*ahead, dy+vy*ahead
    return (x, y), Action(x=dx, y=dy, aim=aim, fire=True, skill=gap < 3)


def simulate(job):
    path, index, team, version, style, end, role = job
    rows = json.loads(path.read_bytes())
    side = rows[0]["names"].index(team)
    frames = frames_of(rows)
    arena = field(index)
    if rows[0]["map"]["name"] != arena.terrain.name:
        raise ValueError("Replay map changed")
    tower = arena.towers[1-side]
    runner = next(t for t in arena.tanks if t.side == side and t.role == role)
    contact = stalled = 0
    first = lock = None
    previous = None
    with closing(NativePlayer(version, side)) as player:
        while arena.tick < min(end, len(frames)-1) and arena.result is None:
            moves = recorded_driver(arena, frames, 1-side)
            if style != "recorded":
                previous, chase = mark(arena, 1-side, previous, style, role)
                if chase is not None:
                    moves[3*(1-side)] = chase
            moves.update(player.decide(arena))
            x, y = runner.x, runner.y
            scout = arena.tanks[3*(1-side)]
            close = runner.alive and scout.alive and math.hypot(x-scout.x, y-scout.y) < 1.4
            arena.step(moves)
            contact += int(close)
            stalled += int(close and math.hypot(x-runner.x, y-runner.y) < .035)
            if first is None and tower.hp < 300:
                first = arena.tick
            if lock is None and tower.shields_used:
                lock = arena.tick
    return dict(room=rows[0]["code"], game=rows[0]["round"], field=arena.terrain.name,
                side=side, version=version, role=role, style=style, contact=contact, stalled=stalled,
                first=first, lock=lock, tower=tower.hp, runner=runner.hp, tick=arena.tick)


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("versions", nargs="+")
    cli.add_argument("--rooms", nargs="+", required=True)
    cli.add_argument("--role", choices=("assault", "heavy"), default="assault")
    cli.add_argument("--end", type=int, default=180)
    cli.add_argument("--workers", type=int, default=12)
    cli.add_argument("--output", type=Path, required=True)
    args = cli.parse_args()
    if args.output.exists() or args.end <= 0:
        cli.error("Choose a new output file and a positive frame limit")
    for v in args.versions:
        build_native(v)
    maps = [field(i).terrain.name for i in range(MAPS)]
    styles = ("recorded", "push", "cut")
    jobs = []
    for report in OUTPUT.glob("?"*32 + ".json"):
        obj = json.loads(report.read_bytes())
        match = obj["match"]
        if match["room"] not in args.rooms or match["kind"] != "ranked":
            continue
        team = match["name_a" if obj["team"] == match["team_a"] else "name_b"]
        for g in obj["summary"]:
            path = CACHE / f'{report.stem}-{g["game"]}.json'
            jobs.extend((path, maps.index(g["map"]), team, v, style, args.end, args.role)
                        for v in args.versions for style in styles)
    with ProcessPoolExecutor(max_workers=args.workers) as pool:
        rows = list(pool.map(simulate, jobs))
    if set(args.rooms) != {r["room"] for r in rows}:
        cli.error("Missing reviewed room")
    with args.output.open("x", encoding="utf8") as out:
        json.dump(rows, out, ensure_ascii=False)
    for room in args.rooms:
        for style in styles:
            for v in args.versions:
                subset = [r for r in rows if (r["room"], r["style"], r["version"]) == (room, style, v)]
                print(room, style, v, "reached first lock", sum(r["lock"] is not None for r in subset),
                      "/", len(subset), "mean remaining tower HP", round(mean(r["tower"] for r in subset), 2),
                      "total blocked frames", sum(r["stalled"] for r in subset))


if __name__ == "__main__":
    main()
