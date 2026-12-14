"""Isolate a single role in an observed lane. Results are not match predictions."""

from contextlib import closing
from dataclasses import replace
import math

from local_native import Arena, NativePlayer
from local_match import Action
from siege_phases import race


def snapshots(records, side, role, locks):
    """Start before and during contact, with identical initial state for every candidate."""
    phase = race(records, side)["phases"][3-locks]
    end = phase["end"] or records[-1]["frame"]["tick"]
    frames = {r["frame"]["tick"]: r["frame"] for r in records}
    chosen = []
    for tick in range(max(38, phase["start"]-18), end-5, 3):
        f = frames[tick]
        tank = next(t for t in f["tanks"] if t["side"] == side and t["role"] == role)
        if tank["hp"] <= 0:
            continue
        tower = next(t for t in f["towers"] if t["side"] != side)
        gap = math.hypot(tank["x"]-tower["x"], tank["y"]-tower["y"])
        if gap > 22 or gap < 5:
            continue
        if chosen and tick-chosen[-1]["tick"] < 19:
            continue
        reloads = {}
        for i in range(max(0, tick-35), tick+1):
            for e in frames[i]["fx"]:
                if e[0] == "fire" and len(e) >= 5:
                    reloads[e[4]] = i
        latest = next(r["map"] for r in reversed(records) if r["frame"]["tick"] <= tick and r.get("map"))
        chosen.append(dict(tick=tick, tanks=f["tanks"], towers=f["towers"], walls=latest["walls"],
                           fired=reloads, role=role, side=side))
        if len(chosen) == 3:
            break
    return chosen


def pressure_trial(name, index, snap, chase):
    arena = Arena("zone", index, 2, revised_skills=True, grass_cover=True,
                  resource_points=True, destructible_cover=True)
    arena.tick = snap["tick"]
    arena.terrain = replace(arena.terrain, walls=tuple(map(tuple, snap["walls"])))
    arena.combat.map = arena.terrain
    for gate in arena.combat.cover:
        if gate.rect not in arena.terrain.walls:
            gate.hp = 0
    for row in snap["towers"]:
        tower = arena.towers[row["side"]]
        tower.hp = row["hp"]
        tower.shields_used = 3-row["locks"]
        tower.shield_until = arena.tick+row["shield_ticks"]
    side = snap["side"]
    for row in snap["tanks"]:
        t = arena.tanks[row["id"]]
        t.x, t.y, t.h, t.hp = row["x"], row["y"], row["heading"], row["hp"]
        t.turret_heading = row["turret_heading"]
        # Spectator frames omit cooldowns. Keep them the same between trials.
        t.skill_ready_at = t.boost_ready_at = t.respawn = arena.tick + 80
        cycle = 35 if t.role == "heavy" else 15
        t.reload = max(0, snap["fired"].get(t.id, -100)+cycle-arena.tick)
    tank = next(t for t in arena.tanks if t.side == side and t.role == snap["role"])
    scout = next(t for t in arena.tanks if t.side != side and t.role == "scout")
    tower = arena.towers[1-side]
    initial = tower.hp
    delivered = 0
    with closing(NativePlayer(name, side)) as player:
        for _ in range(60):
            if arena.result is None:
                moves = {tank.id: player.decide(arena)[tank.id]}
                if chase and scout.hp > 0 and math.hypot(tank.x-scout.x, tank.y-scout.y) < 7:
                    moves[scout.id] = Action(10*(tank.x-scout.x), 10*(tank.y-scout.y))
                arena.step(moves)
            delivered += initial - tower.hp
    return round(delivered / 60, 2)
