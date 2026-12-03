"""Inference helpers shared by league training and the submitted bot."""

from __future__ import annotations

import math

import numpy as np

from rl_policy import ACTIONS, FORWARD_VALUES, OBS_SIZE, TURN_VALUES, encode, load_weights as load_base_weights


ACTION_REPEAT = 1
CLOSE_RANGE = 5.0
DUEL_INPUTS = 9
DUEL_OBS_SIZE = OBS_SIZE + DUEL_INPUTS
ZONE_MARGIN, CLOSE_EXCHANGE, SHELL_RISK = range(OBS_SIZE + 6, DUEL_OBS_SIZE)


def load_weights(path, allow_legacy=False):
    return load_base_weights(path, allow_legacy, extra_inputs=DUEL_INPUTS)


def close_exchange(obs):
    me, enemy = obs["self"], obs["enemy"]
    return enemy["alive"] and math.hypot(enemy["x"] - me["x"], enemy["y"] - me["y"]) <= CLOSE_RANGE


def observed_enemy_release(obs, previous_hp, previous_shells, last_release):
    """Date a release from the first visible shell position or an immediate close hit."""
    me, enemy, tick = obs["self"], obs["enemy"], obs["frame"]
    for shell in obs["shells"]:
        if not shell["mine"] and math.hypot(shell["x"] - enemy["x"] - 1.7 * shell["dx"],
                                            shell["y"] - enemy["y"] - 1.7 * shell["dy"]) < 0.09:
            return tick
    if (previous_hp is None or previous_hp - me["hp"] < 9.9 or tick - last_release < 15
            or math.hypot(me["x"] - enemy["x"], me["y"] - enemy["y"]) > 1.7 + 0.42 + 0.02):
        return last_release
    for shell in previous_shells:
        if shell["mine"]:
            continue
        rx, ry = me["x"] - shell["x"], me["y"] - shell["y"]
        travel = min(1.2, max(0.0, rx * shell["dx"] + ry * shell["dy"]))
        if math.hypot(rx - travel * shell["dx"], ry - travel * shell["dy"]) <= 0.44:
            return last_release
    return tick


class DuelHistory:
    """Track the opposing gun using only observations available in a submitted match."""

    def __init__(self):
        self.previous = None
        self.previous_shells = ()
        self.last_release = -100

    def features(self, obs, side):
        me, enemy, zone, tick = obs["self"], obs["enemy"], obs["zone"], obs["frame"]
        x, y, ex, ey = me["x"], me["y"], enemy["x"], enemy["y"]
        gap = math.hypot(ex - x, ey - y)
        heading = math.radians(me["heading"])
        enemy_heading = math.radians(enemy["heading"])
        angle = math.atan2(y - ey, x - ex) - enemy_heading
        sign = -1 if side else 1
        turn = speed = 0.0
        if self.previous is not None:
            old_tick, old_x, old_y, old_heading, _ = self.previous
            elapsed = max(1, tick - old_tick)
            turn = ((enemy["heading"] - old_heading + 180) % 360 - 180) / elapsed
            speed = ((x - old_x) * math.cos(heading) + (y - old_y) * math.sin(heading)) / (0.25 * elapsed)
        previous_hp = self.previous[4] if self.previous is not None else None
        self.last_release = observed_enemy_release(obs, previous_hp, self.previous_shells, self.last_release)
        self.previous_shells = obs["shells"]
        self.previous = tick, x, y, enemy["heading"], me["hp"]
        incoming = False
        for shell in obs["shells"]:
            if shell["mine"]:
                continue
            dx, dy = shell["dx"], shell["dy"]
            rx, ry = x - shell["x"], y - shell["y"]
            incoming |= 0 < rx * dx + ry * dy <= 6 and abs(rx * dy - ry * dx) <= 1.2
        reload_left = max(0, 15 - (tick - self.last_release)) / 15
        vx, vy = obs["enemy_velocity"]
        flight = max(0, gap - 0.5) / 12
        aim = math.atan2(ey + flight * vy - y, ex + flight * vx - x)
        lead_turn = (math.degrees(aim - heading) + 180) % 360 - 180
        margin = zone["radius"] - math.hypot(x - zone["x"], y - zone["y"])
        close = close_exchange(obs)
        risk = incoming or (close and reload_left <= 0.2 and math.cos(angle) >= 0.85)
        return (reload_left, sign * max(-1, min(1, turn / 18)), max(-1, min(1, speed)),
                sign * math.sin(angle), math.cos(angle), sign * max(-1, min(1, lead_turn / 18)),
                max(-1, min(1, margin / 4)), float(close), float(risk))


def track_enemy_motion(obs: dict, previous: tuple | None) -> tuple[dict, tuple]:
    enemy = obs["enemy"]
    position = (enemy["x"], enemy["y"])
    if previous is None:
        velocity = (0.0, 0.0)
    else:
        dx = (position[0] - previous[0]) * 10.0
        dy = (position[1] - previous[1]) * 10.0
        speed = math.hypot(dx, dy)
        if speed > 3.75:
            dx = dy = 0.0
        velocity = (0.15 * previous[2] + 0.85 * dx, 0.15 * previous[3] + 0.85 * dy)
        if dx * previous[2] + dy * previous[3] < 0 and speed > 0.5:
            velocity = (dx, dy)
    return obs | {"enemy_velocity": velocity}, (*position, *velocity)


def normalize_grid(map_info: dict) -> list[list[int]]:
    raw = map_info["grid"]
    width = int(map_info["width"])
    height = int(map_info["height"])
    if isinstance(raw, str):
        cells = "".join(raw.split())
        if len(cells) != width * height:
            raise ValueError("map grid string length does not match its dimensions")
        return [[int(cell) for cell in cells[y * width:(y + 1) * width]] for y in range(height)]
    rows = [[int(cell) for cell in row] for row in raw]
    if len(rows) != height or any(len(row) != width for row in rows):
        raise ValueError("map grid dimensions do not match map metadata")
    return rows


def orient_observation(obs: dict, side: int, width: int) -> dict:
    if side == 0:
        return obs

    def mirror_tank(tank: dict) -> dict:
        return tank | {"x": width - tank["x"], "heading": (180.0 - tank["heading"]) % 360.0}

    mirrored = obs | {
        "self": mirror_tank(obs["self"]),
        "enemy": mirror_tank(obs["enemy"]),
        "shells": [shell | {"x": width - shell["x"], "dx": -shell["dx"]}
                   for shell in obs["shells"]],
        "zone": obs["zone"] | {"x": width - obs["zone"]["x"]},
    }
    if "enemy_velocity" in obs:
        vx, vy = obs["enemy_velocity"]
        mirrored["enemy_velocity"] = (-vx, vy)
    return mirrored


def encode_for_side(
    obs: dict,
    grid: list[list[int]],
    side: int,
    mirrored_grid: list[list[int]] | None = None,
    duel: DuelHistory | None = None,
) -> np.ndarray:
    if side == 0:
        base = encode(obs, grid)
    else:
        if mirrored_grid is None:
            mirrored_grid = [row[::-1] for row in grid]
        base = encode(orient_observation(obs, side, len(grid[0])), mirrored_grid)
    if duel is None:
        return base
    return np.concatenate((base, np.asarray(duel.features(obs, side), dtype=np.float32)))


def action_from_id(action_id: int, side: int) -> dict:
    forward, turn, fire = ACTIONS[action_id]
    return {"forward": forward, "turn": -turn if side == 1 else turn, "fire": fire}


def action_label(action: dict, side: int) -> int:
    forward = min(FORWARD_VALUES, key=lambda value: abs(value - action["forward"]))
    turn = -action["turn"] if side == 1 else action["turn"]
    turn = min(TURN_VALUES, key=lambda value: abs(value - turn))
    return ACTIONS.index((forward, turn, bool(action["fire"])))


