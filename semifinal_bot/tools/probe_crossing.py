"""Compare an opening from several starting frames of one ranked game.

Replay positions warm up the strategy through the chosen decision frame.
After it, control the assault alone or the scout and heavy together. Hold
the other allies still and drive opponents toward their recorded positions.
This tests a local decision and cannot predict a BO11 score.
"""
import argparse
from contextlib import closing
import json

from replay_race import CACHE, MAPS, NativePlayer, OUTPUT, build_native, field, frames_of, recorded_driver


def snapshot(arena, frame, fired):
    arena.tick = tick = frame["tick"]
    for row in frame["towers"]:
        arena.towers[row["side"]].hp = row["hp"]
    for event in frame["fx"]:
        if event[0] == "fire" and len(event) > 4:
            fired[event[4]] = tick
    for row in frame["tanks"]:
        unit = arena.tanks[row["id"]]
        unit.x, unit.y = row["x"], row["y"]
        unit.h, unit.turret_heading = row["heading"], row["turret_heading"]
        unit.hp = row["hp"]
        cycle = 35 if unit.role == "heavy" else 15
        unit.reload = max(0, fired.get(unit.id, -100) + cycle - tick)


def probe(frames, index, side, version, start, end, pair=False):
    # This approximation omits in-flight effects, pickups and boost history.
    # Restrict it to the first crossing before deaths or tower pulses.
    arena = field(index)
    for unit in arena.tanks:
        unit.skill_ready_at = unit.boost_ready_at = end + 1
    runner = arena.tanks[3 * side + (2 if pair else 1)]
    target = arena.towers[1 - side]
    first = None
    grass = 0
    fired = {}
    with closing(NativePlayer(version, side)) as player:
        for frame in frames[:start+1]:
            if (any(t["hp"] <= 225 or t["side"] != side and t["hp"] < 300 for t in frame["towers"])
                    or any(t["hp"] <= 0 for t in frame["tanks"])):
                raise ValueError("Choose an earlier starting frame")
            snapshot(arena, frame, fired)
            moves = player.decide(arena)
        while arena.tick < end and runner.alive and not arena.result:
            actions = recorded_driver(arena, frames, 1-side)
            actions[runner.id] = moves[runner.id]
            if pair and 3*side in moves:
                actions[3*side] = moves[3*side]
            arena.step(actions)
            if first is None and target.hp < 300:
                first = arena.tick
            if runner.alive and arena.grass_group((runner.x,runner.y)) is not None:
                grass += 1
            if runner.alive and arena.tick < end and not arena.result:
                moves = player.decide(arena)
    return dict(start=start, version=version, first=first, hp=round(runner.hp,1), grass_ticks=grass)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("room")
    parser.add_argument("game", type=int)
    parser.add_argument("versions", nargs="+")
    parser.add_argument("--start", type=int, nargs=2, required=True, metavar=("FROM", "TO"))
    parser.add_argument("--end", type=int, required=True)
    parser.add_argument("--pair", action="store_true", help="Use scout and heavy instead of assault")
    args = parser.parse_args()
    reports = (json.loads(p.read_bytes()) for p in OUTPUT.glob("?"*32 + ".json"))
    report = next((r for r in reports if r["match"]["room"] == args.room), None)
    if not report:
        parser.error("Provide a reviewed ranked room")
    match = report["match"]
    name = match["name_a" if report["team"] == match["team_a"] else "name_b"]
    records = json.loads((CACHE / f'{match["id"]}-{args.game}.json').read_bytes())
    side = records[0]["names"].index(name)
    index = next(i for i in range(MAPS) if field(i).terrain.name == records[0]["map"]["name"])
    frames = frames_of(records)
    lo, hi = args.start
    if not 0 <= lo <= hi < args.end < len(frames):
        parser.error("Frame range must be inside the game")
    if any((r.get("map") or {}).get("cover_revision", 0) for r in records if r["frame"]["tick"] <= hi):
        parser.error("Opening snapshots cannot restore a changed map")
    for version in args.versions:
        build_native(version)
    for tick in range(lo,hi+1):
        for version in args.versions:
            print(json.dumps(probe(frames, index, side, version, tick, args.end, args.pair)), flush=True)


if __name__ == "__main__":
    main()
