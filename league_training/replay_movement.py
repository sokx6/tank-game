"""Training labels from the team's recorded SeedCup practice games."""

import math
from copy import copy

from seedcup.game.engine import Game
from seedcup.game.rules import DT, RELOAD_TICKS, SPEED

from my_bot import TANK_RADIUS
from rl_policy import ACTIONS, FORWARD_VALUES, TURN_VALUES
from tactical_bot import HIT_RADIUS, TURN_STEP, angle_delta
from league_training.policy import action_label


def opening_action(physics, obs, side, next_frame):
    """Recover an observed action only when the recorded displacement identifies the drive command."""
    me, enemy = obs["self"], obs["enemy"]
    x, y, heading = next_frame[1 + side][:3]
    target = enemy["x"], enemy["y"]
    # Both tanks can be sent back to their starting positions after a collision.
    # Near contact the final pose alone does not identify the chosen drive.
    if math.hypot(me["x"] - target[0], me["y"] - target[1]) < 1.4:
        return None
    errors = []
    for drive in FORWARD_VALUES:
        px, py = physics.advance(me["x"], me["y"], heading, drive, target)
        errors.append((math.hypot(px - x, py - y), drive))
    errors.sort()
    if errors[0][0] > 0.04 or errors[1][0] - errors[0][0] < 0.03:
        return None
    fire = any(event[:2] == ["fire", side] for event in next_frame[4])
    turn = angle_delta(heading, me["heading"]) / TURN_STEP
    return action_label({"forward": errors[0][1], "turn": turn, "fire": fire}, side)


def safe_drives(physics, obs, side, label, future):
    """Compare repeated drive commands along the labelled turn over a short replay window."""
    me, enemy, zone = obs["self"], obs["enemy"], obs["zone"]
    # These labels concern shells. Leave engagements near the zone edge to the
    # normal teacher and score reward, where leaving the circle has a cost.
    if zone["radius"] - math.hypot(me["x"] - zone["x"], me["y"] - zone["y"]) < 1.6:
        return None
    incoming = [s for s in obs["shells"] if not s["mine"]]
    paths = physics.projectile_paths(incoming, me)
    for offset, frame in enumerate(future[:2]):
        for event in frame[4]:
            if event[:2] != ["fire", 1 - side]:
                continue
            heading = math.radians(frame[2 - side][2])
            shot = {"x": event[2], "y": event[3], "dx": math.cos(heading), "dy": math.sin(heading)}
            for points, extra in zip(paths[offset:], physics.projectile_paths([shot], me)):
                points.extend(extra)
    if not any(paths[:len(future)]):
        return None

    steer = ACTIONS[label][1] * (-1 if side else 1)
    clearance = []
    for drive in FORWARD_VALUES:
        x, y, heading = me["x"], me["y"], me["heading"]
        target = enemy["x"], enemy["y"]
        nearest = math.inf
        for points, frame in zip(paths, future):
            heading += steer * TURN_STEP
            px, py = physics.advance(x, y, heading, drive, target)
            next_target = frame[2 - side][:2]
            if (px - next_target[0]) ** 2 + (py - next_target[1]) ** 2 >= (2 * TANK_RADIUS) ** 2:
                x, y = px, py
            elif math.dist(next_target, target) > 0.02:
                # The SDK would roll both tanks back. The recorded opponent
                # trajectory and any shot from its new position no longer apply.
                return None
            target = next_target
            for sx, sy in points:
                nearest = min(nearest, (x - sx) ** 2 + (y - sy) ** 2)
        clearance.append(nearest)
    # Compact replay coordinates are rounded. Require clear separation on both sides.
    safe = [d >= (HIT_RADIUS + 0.04) ** 2 for d in clearance]
    if any(safe) and min(clearance) <= (HIT_RADIUS - 0.025) ** 2:
        return safe
    return None


def duel_manoeuvres(game, side, label, current, future):
    """Label moves that improve the next exchange in a short SDK replay rollout."""
    mine, enemy = game.tanks[side], game.tanks[1 - side]
    if not 2 <= mine.reload <= RELOAD_TICKS:
        return None
    if not any(shell.owner != side for shell in game.shells) and not any(
        event[:2] == ["fire", 1 - side] for frame in future[:2] for event in frame[4]
    ):
        return None

    future = future[:mine.reload + 4]
    if len(future) < mine.reload + 2:
        return None
    opponent_commands = []
    for before, after in zip([current, *future], future):
        ox, oy, oh = before[2 - side][:3]
        nx, ny, nh = after[2 - side][:3]
        angle = math.radians(nh)
        forward = ((nx - ox) * math.cos(angle) + (ny - oy) * math.sin(angle)) / (SPEED * DT)
        opponent_commands.append({
            "forward": max(-1.0, min(1.0, forward)),
            "turn": max(-1.0, min(1.0, angle_delta(nh, oh) / TURN_STEP)),
            "fire": any(event[:2] == ["fire", 1 - side] for event in after[4]),
        })

    teacher_drive, teacher_turn, _ = ACTIONS[label]
    turn_index = TURN_VALUES.index(teacher_turn)
    turns = {0, len(TURN_VALUES) // 2, len(TURN_VALUES) - 1, turn_index,
             max(0, turn_index - 6), min(len(TURN_VALUES) - 1, turn_index + 6)}
    orientation = -1 if side else 1
    candidates = {}
    for drive_index, drive in enumerate(FORWARD_VALUES):
        for turn in sorted(turns):
            replay = Game(game.map, tick=game.tick, tanks=[copy(tank) for tank in game.tanks],
                          shells=[copy(shell) for shell in game.shells])
            us, them = replay.tanks[side], replay.tanks[1 - side]
            for step, opponent in enumerate(opponent_commands):
                if step < min(3, mine.reload - 1):
                    steering = orientation * TURN_VALUES[turn]
                else:
                    bearing = math.degrees(math.atan2(them.y - us.y, them.x - us.x))
                    steering = max(-1.0, min(1.0, angle_delta(bearing, us.h) / TURN_STEP))
                command = {"forward": drive, "turn": steering, "fire": us.reload <= 1}
                replay.step([opponent, command] if side else [command, opponent])
                if replay.over:
                    break
            candidates[drive_index * len(TURN_VALUES) + turn] = (
                us.alive, -them.hits, -round(us.zone_damage, 1), us.hits,
            )
    teacher = FORWARD_VALUES.index(teacher_drive) * len(TURN_VALUES) + turn_index
    best = max(candidates.values())
    if best <= candidates[teacher] or not best[0]:
        return None
    allowed = [False] * (len(FORWARD_VALUES) * len(TURN_VALUES))
    for movement, outcome in candidates.items():
        allowed[movement] = outcome == best
    return allowed
