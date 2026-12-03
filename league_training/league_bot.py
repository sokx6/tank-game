"""Tournament entry point for the trained league policy."""

from __future__ import annotations

import os
from pathlib import Path

from rl_policy import forward_numpy
from league_training.policy import (
    DUEL_OBS_SIZE, DuelHistory, action_from_id, encode_for_side, load_weights, normalize_grid, track_enemy_motion,
)


class LeagueBot:
    use_gunnery = False

    def __init__(self, weights=None):
        self.supplied_weights = weights
        self.weights = None
        self.grid = None
        self.side = 0
        self.enemy_track = None

    def on_match_start(self, info: dict) -> None:
        configured_path = os.environ.get("LEAGUE_POLICY_PATH")
        weights_path = Path(configured_path) if configured_path else Path(__file__).with_name("weights.npz")
        self.weights = self.supplied_weights if self.supplied_weights is not None else load_weights(weights_path)
        if self.weights is None:
            raise ValueError(f"could not load trained policy weights from {weights_path}")
        self.grid = normalize_grid(info["map"])
        self.side = 0 if info.get("side") == "red" else 1
        self.oriented_grid = self.grid if self.side == 0 else [row[::-1] for row in self.grid]
        self.enemy_track = None
        self.gunnery = None
        self.duel = DuelHistory() if self.weights["w1"].shape[0] == DUEL_OBS_SIZE else None
        if self.use_gunnery:
            from league_training.gunnery import DuelGunnery, LeagueGunnery

            self.gunnery = DuelGunnery() if self.duel else LeagueGunnery()
            self.gunnery.on_match_start(info | {"map": info["map"] | {"grid": self.grid}})

    def decide(self, obs: dict) -> dict:
        if self.weights is None or self.grid is None:
            raise RuntimeError("on_match_start must be called before decide")
        tracked, self.enemy_track = track_enemy_motion(obs, self.enemy_track)
        features = encode_for_side(tracked, self.grid, self.side, self.oriented_grid, self.duel)
        probabilities, _ = forward_numpy(features, self.weights)
        action_id = int(probabilities.argmax())
        action = action_from_id(action_id, self.side)
        return self.gunnery.resolve(obs, action) if self.gunnery else action

    def on_match_end(self, result: dict) -> None:
        pass


class HybridLeagueBot(LeagueBot):
    use_gunnery = True
