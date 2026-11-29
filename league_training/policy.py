"""Inference helpers shared by league training and the submitted bot."""

from __future__ import annotations

import math

import numpy as np

from rl_policy import ACTIONS, FORWARD_VALUES, TURN_VALUES, encode


ACTION_REPEAT = 1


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
) -> np.ndarray:
    if side == 0:
        return encode(obs, grid)
    if mirrored_grid is None:
        mirrored_grid = [row[::-1] for row in grid]
    return encode(orient_observation(obs, side, len(grid[0])), mirrored_grid)


def action_from_id(action_id: int, side: int) -> dict:
    forward, turn, fire = ACTIONS[action_id]
    return {"forward": forward, "turn": -turn if side == 1 else turn, "fire": fire}


def action_label(action: dict, side: int) -> int:
    forward = min(FORWARD_VALUES, key=lambda value: abs(value - action["forward"]))
    turn = -action["turn"] if side == 1 else action["turn"]
    turn = min(TURN_VALUES, key=lambda value: abs(value - turn))
    return ACTIONS.index((forward, turn, bool(action["fire"])))


