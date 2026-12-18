"""Exact local games for a block of red versions and a block of blue versions.

An engine state can be shared while both sides return byte-identical actions.
Every participating bot has its own state. At the first different command we
fork the engine *before* applying that command. A player needed in multiple
branches gets a fresh native instance fed its exact observation history.
No outcome is extrapolated from a sample of opponents or maps.
"""

from collections import defaultdict
from contextlib import ExitStack
from copy import deepcopy
import json
from time import monotonic

from local_native import Action, Arena, NativePlayer, validate_actions


def observation(arena, side, revision):
    message = dict(type="state", frame=arena.tick, side=side, state=arena.frame(side))
    if revision != arena.cover_revision:
        message["map"] = arena.public_map()
    return json.dumps(message, separators=(",", ":")).encode("utf-8")


def decide(player, message):
    raw = player.library.zcy_decide(player.handle, message)
    if raw is None:
        raise RuntimeError(player.library.zcy_error(player.handle).decode("utf-8", "replace"))
    return raw


def actions(arena, side, raw, members):
    reply = json.loads(raw)
    if reply.get("type") != "action" or reply.get("frame") != arena.tick:
        raise ValueError("Strategy returned a mismatched action frame")
    orders = {}
    for command in reply.get("actions", []):
        tank_id = command.pop("id")
        # The archived V403 emits a diagnostic string on its assault tank.
        # Strip just that non-control field in this offline comparison.
        if "debug" in command and members.keys() == {"v403"} and isinstance(command["debug"], str):
            del command["debug"]
        if tank_id in orders:
            raise ValueError(f"Duplicate tank ID {tank_id}")
        orders[tank_id] = Action(**command)
    return validate_actions(orders, {tank.id for tank in arena.tanks if tank.side == side})


def create(stack, version, side, history=()):
    player = NativePlayer(version, side)
    stack.callback(player.close)
    for message in history:
        decide(player, message)
    return player


def branch(arena, players, history, revision, deadline):
    while arena.result is None:
        if monotonic() > deadline:
            raise TimeoutError(f"Block exceeded its time limit at tick {arena.tick}")
        groups = []
        for side, team in enumerate(players):
            message = observation(arena, side, revision)
            history[side].append(message)
            replies = defaultdict(dict)
            for version, player in team.items():
                replies[decide(player, message)][version] = player
            groups.append([(actions(arena, side, raw, members), members) for raw, members in replies.items()])
        revision = arena.cover_revision
        if len(groups[0]) == len(groups[1]) == 1:
            arena.step(groups[0][0][0] | groups[1][0][0])
            continue
        # A team in a given group is reused only when the opposite side
        # splits. Consume original handles once and replay for other branches.
        used = set()
        for red_orders, reds in groups[0]:
            for blue_orders, blues in groups[1]:
                if len(reds) == len(blues) == 1 and reds.keys() == blues.keys():
                    continue
                with ExitStack() as stack:
                    teams = []
                    for side, team in enumerate((reds, blues)):
                        if id(team) in used:
                            team = {v: create(stack, v, side, history[side]) for v in team}
                        else:
                            used.add(id(team))
                        teams.append(team)
                    child = deepcopy(arena)
                    child.step(red_orders | blue_orders)
                    yield from branch(child, teams, [h.copy() for h in history], revision, deadline)
        return
    details = dict(map=arena.terrain.name, result=arena.result, ticks=arena.tick,
                   shots_fired=[sum(t.shots for t in arena.tanks if t.side == side)
                                for side in (0, 1)], backend="native-batch")
    for red in players[0]:
        for blue in players[1]:
            if red != blue:
                yield red, blue, details


def run_block(job, timeout=120):
    reds, blues, map_index = job
    start = monotonic()
    count = len(reds)*len(blues) - len(set(reds) & set(blues))
    if not count:
        return []
    arena = Arena("zone", map_index, 2, revised_skills=True, grass_cover=True,
                  resource_points=True, destructible_cover=True)
    with ExitStack() as stack:
        players = [{v: create(stack, v, side) for v in team}
                   for side, team in enumerate((reds, blues))]
        rows = list(branch(arena, players, [[], []], None, start + timeout * count))
    if {r[:2] for r in rows} != {(r, b) for r in reds for b in blues if r != b} or len(rows) != count:
        raise RuntimeError("Block did not cover its exact fixture set")
    return rows
