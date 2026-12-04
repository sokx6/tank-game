"""Shared observation encoder and NumPy inference for the PPO tank policy."""

from __future__ import annotations

import math
from pathlib import Path

import numpy as np


HIDDEN = 96
SHELL_SLOTS = 6
RAY_ANGLES = tuple(range(-180, 180, 45))
FORWARD_VALUES = (-1.0, -0.5, 0.0, 0.5, 1.0)
TURN_VALUES = tuple(value / 10.0 for value in range(-10, 11))
ACTIONS = tuple(
    (forward, turn, fire)
    for forward in FORWARD_VALUES
    for turn in TURN_VALUES
    for fire in (False, True)
)
PROJECTILE_SPEED = 12.0
PREDICTION_FEATURES = 8


def _wall(grid, width, height, x, y):
    cx, cy = math.floor(x), math.floor(y)
    return cx < 0 or cy < 0 or cx >= width or cy >= height or grid[cy][cx] == 1


def _segment_clear(grid, width, height, start_x, start_y, end_x, end_y) -> float:
    distance = math.hypot(end_x - start_x, end_y - start_y)
    steps = max(1, math.ceil(distance / 0.25))
    for index in range(1, steps + 1):
        fraction = index / steps
        if _wall(
            grid,
            width,
            height,
            start_x + (end_x - start_x) * fraction,
            start_y + (end_y - start_y) * fraction,
        ):
            return 0.0
    return 1.0


def _intercept_features(me: dict, enemy: dict, enemy_velocity: tuple[float, float], grid: list[list[int]]) -> list[float]:
    width, height = len(grid[0]), len(grid)
    relative_x = enemy["x"] - me["x"]
    relative_y = enemy["y"] - me["y"]
    velocity_x, velocity_y = enemy_velocity
    distance_squared = relative_x * relative_x + relative_y * relative_y
    velocity_squared = velocity_x * velocity_x + velocity_y * velocity_y
    linear_term = 2.0 * (relative_x * velocity_x + relative_y * velocity_y)
    quadratic_term = velocity_squared - PROJECTILE_SPEED * PROJECTILE_SPEED
    times = []
    if abs(quadratic_term) < 1e-6:
        if abs(linear_term) > 1e-6:
            times.append(-distance_squared / linear_term)
    else:
        discriminant = linear_term * linear_term - 4.0 * quadratic_term * distance_squared
        if discriminant >= 0.0:
            root = math.sqrt(discriminant)
            times.extend(
                (
                    (-linear_term - root) / (2.0 * quadratic_term),
                    (-linear_term + root) / (2.0 * quadratic_term),
                )
            )
    positive_times = [value for value in times if value > 0.0]
    intercept_time = min(positive_times, default=math.sqrt(distance_squared) / PROJECTILE_SPEED)
    intercept_time = min(max(intercept_time, 0.0), 3.0)
    predicted_x = enemy["x"] + velocity_x * intercept_time
    predicted_y = enemy["y"] + velocity_y * intercept_time
    aim_angle = math.atan2(predicted_y - me["y"], predicted_x - me["x"])
    heading = math.radians(me["heading"])
    aim_error = (aim_angle - heading + math.pi) % (2.0 * math.pi) - math.pi
    predicted_distance = math.hypot(predicted_x - me["x"], predicted_y - me["y"])
    lateral_velocity = (relative_x * velocity_y - relative_y * velocity_x) / max(math.sqrt(distance_squared), 1e-6)
    return [
        (predicted_x - me["x"]) / width,
        (predicted_y - me["y"]) / height,
        math.sin(aim_error),
        math.cos(aim_error),
        min(predicted_distance / max(width, height), 1.0),
        intercept_time / 3.0,
        _segment_clear(grid, width, height, me["x"], me["y"], predicted_x, predicted_y),
        max(-1.0, min(1.0, lateral_velocity / PROJECTILE_SPEED)),
    ]


def encode(obs: dict, grid: list[list[int]]) -> np.ndarray:
    """Encode a red-oriented observation. Blue observations must be mirrored first."""
    me, enemy, zone = obs["self"], obs["enemy"], obs["zone"]
    width, height = len(grid[0]), len(grid)
    values = [
        (me["x"] - width / 2) / (width / 2),
        (me["y"] - height / 2) / (height / 2),
        math.sin(math.radians(me["heading"])),
        math.cos(math.radians(me["heading"])),
        me["hp"] / 100.0,
        min(me["reload"] / 1.5, 1.0),
        min(me["still"] / 5.0, 1.0),
        (enemy["x"] - me["x"]) / width,
        (enemy["y"] - me["y"]) / height,
        math.sin(math.radians(enemy["heading"] - me["heading"])),
        math.cos(math.radians(enemy["heading"] - me["heading"])),
        max(-1.0, min(1.0, obs.get("enemy_velocity", (0.0, 0.0))[0] / 2.5)),
        max(-1.0, min(1.0, obs.get("enemy_velocity", (0.0, 0.0))[1] / 2.5)),
        enemy["hp"] / 100.0,
        float(enemy["alive"]),
        (zone["x"] - me["x"]) / width,
        (zone["y"] - me["y"]) / height,
        zone["radius"] / max(width, height),
        min(obs["time_left"] / 90.0, 1.0),
        float(me["repairing"]),
        float(obs["collision"]),
    ]

    for offset in RAY_ANGLES:
        angle = math.radians(me["heading"] + offset)
        dx, dy = math.cos(angle), math.sin(angle)
        distance = 0.0
        while distance < 8.0 and not _wall(
            grid, width, height, me["x"] + dx * distance, me["y"] + dy * distance
        ):
            distance += 0.25
        values.append(min(distance, 8.0) / 8.0)

    shells = sorted(
        obs["shells"],
        key=lambda sh: (sh["x"] - me["x"]) ** 2 + (sh["y"] - me["y"]) ** 2,
    )[:SHELL_SLOTS]
    for index in range(SHELL_SLOTS):
        if index >= len(shells):
            values.extend((0.0,) * 7)
            continue
        shell = shells[index]
        relative_x = me["x"] - shell["x"]
        relative_y = me["y"] - shell["y"]
        along = relative_x * shell["dx"] + relative_y * shell["dy"]
        lateral = relative_x * shell["dy"] - relative_y * shell["dx"]
        values.extend(
            (
                (shell["x"] - me["x"]) / width,
                (shell["y"] - me["y"]) / height,
                shell["dx"],
                shell["dy"],
                1.0 if shell["mine"] else -1.0,
                max(-1.0, min(1.0, along / 12.0)),
                max(-1.0, min(1.0, lateral / 4.0)),
            )
        )
    values.extend(_intercept_features(me, enemy, obs.get("enemy_velocity", (0.0, 0.0)), grid))
    return np.asarray(values, dtype=np.float32)


OBS_SIZE = len(encode(
    {
        "self": {"x": 1, "y": 1, "heading": 0, "hp": 100, "reload": 0, "still": 0,
                 "repairing": False},
        "enemy": {"x": 2, "y": 1, "heading": 0, "hp": 100, "alive": True},
        "zone": {"x": 16, "y": 12, "radius": 20},
        "time_left": 90,
        "collision": False,
        "shells": [],
    }, [[0] * 32 for _ in range(24)]
))
LEGACY_OBS_SIZE = OBS_SIZE - PREDICTION_FEATURES


def init_weights(seed: int = 0) -> dict[str, np.ndarray]:
    rng = np.random.default_rng(seed)
    actor_size = len(FORWARD_VALUES) + len(TURN_VALUES) + 2
    return {
        "w1": rng.normal(0, math.sqrt(2 / OBS_SIZE), (OBS_SIZE, HIDDEN)).astype(np.float32),
        "b1": np.zeros(HIDDEN, dtype=np.float32),
        "w2": rng.normal(0, math.sqrt(2 / HIDDEN), (HIDDEN, HIDDEN)).astype(np.float32),
        "b2": np.zeros(HIDDEN, dtype=np.float32),
        "actor": rng.normal(0, 0.01, (HIDDEN, actor_size)).astype(np.float32),
        "actor_b": np.zeros(actor_size, dtype=np.float32),
        "critic": rng.normal(0, 0.01, (HIDDEN, 1)).astype(np.float32),
        "critic_b": np.zeros(1, dtype=np.float32),
    }


def forward_numpy(observation: np.ndarray, weights: dict[str, np.ndarray], *, temperature: float = 1.0):
    hidden = np.tanh(observation @ weights["w1"] + weights["b1"])
    hidden = np.tanh(hidden @ weights["w2"] + weights["b2"])
    output = hidden @ weights["actor"] + weights["actor_b"]
    if temperature != 1.0:
        output = output / temperature
    forward_end = len(FORWARD_VALUES)
    turn_end = forward_end + len(TURN_VALUES)
    forward_logits = output[:forward_end]
    turn_logits = output[forward_end:turn_end]
    fire_logits = output[turn_end:]
    forward_prob = np.exp(forward_logits - np.max(forward_logits))
    forward_prob /= forward_prob.sum()
    turn_prob = np.exp(turn_logits - np.max(turn_logits))
    turn_prob /= turn_prob.sum()
    fire_prob = np.exp(fire_logits - np.max(fire_logits))
    fire_prob /= fire_prob.sum()
    probabilities = (
        forward_prob[:, None, None] * turn_prob[None, :, None] * fire_prob[None, None, :]
    ).reshape(-1).astype(np.float32, copy=False)
    probabilities /= probabilities.sum()
    value = float((hidden @ weights["critic"] + weights["critic_b"])[0])
    return probabilities, value


def load_weights(path: str | Path, allow_legacy: bool = False, *, extra_inputs: int = 0) -> dict[str, np.ndarray] | None:
    try:
        with np.load(path) as archive:
            weights = {name: archive[name].astype(np.float32) for name in archive.files}
        expected = init_weights(0)
        if not all(weights[name].shape == expected[name].shape for name in expected if name != "w1"):
            return None
        if weights["w1"].shape in ((OBS_SIZE, HIDDEN), (OBS_SIZE + extra_inputs, HIDDEN)):
            return weights
        if not allow_legacy or weights["w1"].shape != (LEGACY_OBS_SIZE, HIDDEN):
            return None
        weights["w1"] = np.pad(
            weights["w1"],
            ((0, PREDICTION_FEATURES), (0, 0)),
            mode="constant",
        )
        return weights
    except (OSError, ValueError, KeyError):
        return None


def save_weights(path: str | Path, weights: dict[str, np.ndarray]) -> None:
    np.savez(path, **{name: value.detach().cpu().numpy() if hasattr(value, "detach") else value
                      for name, value in weights.items()})


def mirror_observation(obs: dict, grid: list[list[int]]):
    width = len(grid[0])

    def mirror_tank(tank):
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
    return mirrored, [list(reversed(row)) for row in grid]
