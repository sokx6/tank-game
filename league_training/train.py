"""Train a full neural SeedCup policy against archived C++ bots."""

from __future__ import annotations

import argparse
import csv
import json
import math
import os
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ProcessPoolExecutor
from contextlib import nullcontext
from pathlib import Path

import numpy as np
import torch
from torch import nn
from torch.nn import functional as F

ROOT = Path(__file__).resolve().parents[1]
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT))
SDK_ROOT = Path(tempfile.gettempdir()) / "seedcup-wheel"
if SDK_ROOT.is_dir():
    sys.path.append(str(SDK_ROOT))

from rl_policy import (  # noqa: E402
    ACTIONS,
    FORWARD_VALUES,
    OBS_SIZE,
    TURN_VALUES,
    forward_numpy,
    init_weights,
)
from league_training.build_opponents import (  # noqa: E402
    PackagedOpponent,
    compile_opponents,
    default_archives,
    unpack_python_opponent,
)
from league_training.gunnery import ClassicLeagueGunnery, DuelGunnery, LeagueGunnery  # noqa: E402
from league_training.league_bot import HybridLeagueBot, LeagueBot  # noqa: E402
from league_training.score_imitation import PracticeExamples, action_loss  # noqa: E402
from league_training.policy import (  # noqa: E402
    ACTION_REPEAT,
    CLOSE_EXCHANGE,
    CLOSE_RANGE,
    DUEL_OBS_SIZE,
    DuelHistory,
    action_from_id,
    action_label,
    encode_for_side,
    load_weights,
    track_enemy_motion,
)
from seedcup.game.bots import BaselineBot  # noqa: E402
from seedcup.game.engine import Game, parse_action  # noqa: E402
from seedcup.game.maps import generate_map  # noqa: E402
from seedcup.game.rules import HP, RULES_VERSION, TICK_HZ, speed_score  # noqa: E402
from tactical_bot import TacticalBot  # noqa: E402


SCORE_COMPONENTS = ("kill", "damage", "survive", "time")
OWN_SCORE_FIELDS = ("own_score", *(f"own_{key}" for key in SCORE_COMPONENTS))
EXCHANGE_TIMINGS = ("first_safe_shot_seconds", "first_shot_seconds")
EXCHANGE_COUNTS = ("close_hits", "reload_close_hits_taken", "reload_close_frames")
EXCHANGE_FIELDS = (*EXCHANGE_TIMINGS, *EXCHANGE_COUNTS, "avg_damage_taken")
REWARD_WEIGHTS = {"kill": 2.0, "damage": 1.25, "survive": 0.5, "time": 1.0}
GAMMA = 0.995
GAE_LAMBDA = 0.95
WIN_REWARD = 5.0
OVERALL_WIN_TARGET = 0.90
MINIMUM_WIN_TARGET = 0.50
SDK_ROOKIE = "sdk:rookie"
OpponentPolicy = str | PackagedOpponent | tuple[dict[str, np.ndarray], bool]


class PPOModel(nn.Module):
    def __init__(self, weights: dict[str, np.ndarray]):
        super().__init__()
        for name, value in weights.items():
            setattr(self, name, nn.Parameter(torch.from_numpy(value.copy())))

    def forward(self, observations: torch.Tensor, *, temperature: float = 1.0) -> tuple[torch.Tensor, torch.Tensor]:
        hidden = torch.tanh(observations @ self.w1 + self.b1)
        hidden = torch.tanh(hidden @ self.w2 + self.b2)
        output = hidden @ self.actor + self.actor_b
        if temperature != 1.0:
            output = output / temperature
        forward_end = len(FORWARD_VALUES)
        turn_end = forward_end + len(TURN_VALUES)
        forward_log = torch.log_softmax(output[:, :forward_end], dim=-1)
        turn_log = torch.log_softmax(output[:, forward_end:turn_end], dim=-1)
        fire_log = torch.log_softmax(output[:, turn_end:], dim=-1)
        # ACTIONS enumerates forward, turn, then fire in this same order.
        joint_log = (
            forward_log[:, :, None, None] + turn_log[:, None, :, None] + fire_log[:, None, None, :]
        ).flatten(start_dim=1)
        value = (hidden @ self.critic + self.critic_b).squeeze(-1)
        return joint_log, value


class OpponentProcess:
    def __init__(self, executable: str | PackagedOpponent):
        self.executable = executable
        self.process: subprocess.Popen[str] | None = None

    def start(self, side: int, game_map, grid: list[list[int]]) -> None:
        directory = None
        env = None
        stderr = subprocess.DEVNULL
        if isinstance(self.executable, PackagedOpponent):
            directory = self.executable.directory
            entrypoint = self.executable.entrypoint
            command = [sys.executable, "-B"]
            if ":" in entrypoint:
                command.extend(("-m", "seedcup.server.evaluation_adapter"))
            command.append(entrypoint)
            env = os.environ.copy()
            env.pop("LEAGUE_POLICY_PATH", None)
            stderr = None
        else:
            command = [self.executable]
        self.process = subprocess.Popen(
            command,
            cwd=directory,
            env=env,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=stderr,
            text=True,
            encoding="utf-8",
            bufsize=1,
        )
        try:
            self._send({
                "type": "match_start",
                "side": "red" if side == 0 else "blue",
                "map": {
                    "width": len(grid[0]),
                    "height": len(grid),
                    "seed": game_map.seed,
                    "grid": grid,
                },
            })
        except Exception:
            self.close()
            raise

    def decide(self, obs: dict) -> dict:
        self._send({"type": "obs", **obs})
        process = self.process
        if process is None or process.stdout is None:
            raise RuntimeError("opponent process is not running")
        line = process.stdout.readline()
        if not line:
            code = process.poll()
            raise RuntimeError(f"opponent exited without an action, code={code}")
        action = json.loads(line)
        parsed, invalid = parse_action(action)
        if invalid:
            raise ValueError(f"opponent returned an invalid action: {action!r}")
        return parsed

    def _send(self, message: dict) -> None:
        process = self.process
        if process is None or process.stdin is None or process.poll() is not None:
            raise RuntimeError("opponent process is not available")
        process.stdin.write(json.dumps(message, separators=(",", ":")) + "\n")
        process.stdin.flush()

    def close(self) -> None:
        process, self.process = self.process, None
        if process is None:
            return
        try:
            if process.poll() is None:
                if process.stdin is not None:
                    if isinstance(self.executable, str):
                        process.stdin.write('{"type":"match_end"}\n')
                    process.stdin.close()
                process.wait(timeout=5)
        except (OSError, subprocess.TimeoutExpired):
            process.kill()
            process.wait()
        finally:
            if process.stdin is not None and not process.stdin.closed:
                process.stdin.close()
            if process.stdout is not None:
                process.stdout.close()


def _match_info(side: int, game_map, grid: list[list[int]]) -> dict:
    return {
        "side": "red" if side == 0 else "blue",
        "map": {
            "width": len(grid[0]),
            "height": len(grid),
            "seed": game_map.seed,
            "grid": grid,
        },
    }


def match_scores(game: Game) -> list[dict]:
    scores = game.result.scores
    if game.result.reason == "time" and all(tank.alive for tank in game.tanks):
        # Tournament rule: split the 50 kill points when both survive the clock.
        return [s | {"kill": 25.0, "total": round(s["total"] - s["kill"] + 25.0, 2)} for s in scores]
    return scores


def _episode_result(game: Game, learner_side: int, diagnostics: dict[str, float]) -> dict:
    result = game.result
    mine = game.tanks[learner_side]
    other = game.tanks[1 - learner_side]
    scores = match_scores(game)
    mine_score, other_score = scores[learner_side], scores[1 - learner_side]
    own_first = mine.first_hit_tick >= 0 and (other.first_hit_tick < 0 or mine.first_hit_tick < other.first_hit_tick)
    enemy_first = other.first_hit_tick >= 0 and (mine.first_hit_tick < 0 or other.first_hit_tick < mine.first_hit_tick)
    return {
        "win": int(result.winner == learner_side),
        "draw": int(result.winner < 0),
        "score_diff": mine_score["total"] - other_score["total"],
        "own_score": mine_score["total"],
        **{f"own_{key}": mine_score[key] for key in SCORE_COMPONENTS},
        "ticks": result.ticks,
        "shots": mine.shots,
        "hits": mine.hits,
        "opp_shots": other.shots,
        "opp_hits": other.hits,
        "own_first": int(own_first),
        "enemy_first": int(enemy_first),
        "win_after_enemy_first": int(enemy_first and result.winner == learner_side),
        "first_hit_seconds": mine.first_hit_tick / 10.0 if mine.first_hit_tick >= 0 else None,
        "opp_first_hit_seconds": other.first_hit_tick / 10.0 if other.first_hit_tick >= 0 else None,
        **diagnostics,
        **{f"{key}_diff": mine_score[key] - other_score[key] for key in SCORE_COMPONENTS},
    }


def play_episode(
    weights: dict[str, np.ndarray] | None,
    opponent_policy: OpponentPolicy,
    seed: int,
    learner_side: int,
    action_seed: int,
    sample: bool,
    collect: bool,
    hybrid: bool = False,
    official_score: bool = False,
    win_bonus_points: float = 0.0,
    gunnery_type: type[ClassicLeagueGunnery] | None = None,
    win_rate_objective: bool = False,
    teacher_executable: str | None = None,
    score_credit: bool = False,
    trace_opening: bool = False,
    score_tempo: bool = False,
    opening_drill: bool = False,
    rollout_temperature: float = 1.0,
) -> tuple[dict[str, np.ndarray] | None, dict]:
    game_map = generate_map(seed)
    grid = game_map.rows()
    oriented_grid = grid if learner_side == 0 else [row[::-1] for row in grid]
    game = Game(game_map)
    opponent_side = 1 - learner_side
    learner_info = _match_info(learner_side, game_map, grid)
    duel = DuelHistory() if weights is not None and weights["w1"].shape[0] == DUEL_OBS_SIZE else None
    gunnery = (gunnery_type or (DuelGunnery if duel else LeagueGunnery))() if hybrid else None
    rule_bot = TacticalBot() if weights is None else None
    if gunnery:
        gunnery.on_match_start(learner_info)
    if rule_bot:
        rule_bot.on_match_start(learner_info)
    sdk_rookie = isinstance(opponent_policy, str) and opponent_policy == SDK_ROOKIE
    external_opponent = isinstance(opponent_policy, (str, PackagedOpponent)) and not sdk_rookie
    if sdk_rookie:
        opponent = BaselineBot()
        opponent.on_match_start(_match_info(opponent_side, game_map, grid))
    elif external_opponent:
        opponent = OpponentProcess(opponent_policy)
        opponent.start(opponent_side, game_map, grid)
    else:
        opponent_weights, opponent_hybrid = opponent_policy
        opponent = (HybridLeagueBot if opponent_hybrid else LeagueBot)(opponent_weights)
        opponent.on_match_start(_match_info(opponent_side, game_map, grid))
    rng = np.random.default_rng(action_seed)
    enemy_track = None
    pending = None
    aim_error_sum = 0.0
    aim_error_samples = 0
    distance_sum = 0.0
    distance_samples = 0
    trajectory = {"observations": [], "actions": [], "values": [], "rewards": [], "dones": [], "durations": []}
    teacher = OpponentProcess(teacher_executable) if collect and teacher_executable else None
    teacher_actions = []
    incoming_onsets = []
    previous_score = game.score(learner_side)
    previous_opponent_score = game.score(opponent_side)
    # Counting from zero makes the undiscounted deltas sum to the SDK's final total, including starting HP.
    previous_own_total = 0.0
    gamma = 1.0 if official_score else GAMMA
    own_tank, opponent_tank = game.tanks[learner_side], game.tanks[opponent_side]
    previous_damage_dealt = 0.0
    previous_damage_taken = 0.0
    previous_opponent_total = 0.0
    first_exchange_decided = False
    previous_potential = 0.0
    reward_keys = ("kill", "survive", "time") if hybrid else SCORE_COMPONENTS
    first_shot = first_safe_shot = None
    close_hits = reload_close_hits_taken = reload_close_frames = 0

    try:
        if teacher is not None:
            teacher.start(learner_side, game_map, grid)
        while not game.over:
            observation = game.observe(learner_side)
            tracked, enemy_track = track_enemy_motion(observation, enemy_track)
            if teacher is not None:
                suggestion = teacher.decide(observation)
                if game.tick % ACTION_REPEAT == 0:
                    teacher_actions.append(action_label(suggestion, learner_side))
            if game.tick % ACTION_REPEAT == 0:
                features = encode_for_side(tracked, grid, learner_side, oriented_grid, duel)
                if features[OBS_SIZE - 2] > 0.5:
                    aim_error_sum += math.degrees(abs(math.atan2(float(features[OBS_SIZE - 6]), float(features[OBS_SIZE - 5]))))
                    aim_error_samples += 1
                distance_sum += math.hypot(
                    observation["enemy"]["x"] - observation["self"]["x"],
                    observation["enemy"]["y"] - observation["self"]["y"],
                )
                distance_samples += 1
                if rule_bot:
                    action_id, value = 0, 0.0
                    learner_action = rule_bot.decide(observation)
                else:
                    probabilities, value = forward_numpy(
                        features, weights, temperature=rollout_temperature if sample else 1.0
                    )
                    action_id = int(rng.choice(len(ACTIONS), p=probabilities)) if sample else int(np.argmax(probabilities))
                    learner_action = action_from_id(action_id, learner_side)
                pending = {
                    "observation": features,
                    "action": action_id,
                    "value": value,
                    "reward": 0.0,
                    "duration": 0,
                }
            if pending is None:
                raise RuntimeError("policy action schedule did not start at frame zero")

            actions = [None, None]
            actions[learner_side] = gunnery.resolve(observation, learner_action) if gunnery else learner_action
            if ((trace_opening or not collect) and first_safe_shot is None and gunnery
                    and gunnery.opening_shot_available(observation)):
                first_safe_shot = game.tick / TICK_HZ
            actions[opponent_side] = opponent.decide(game.observe(opponent_side))
            if not collect or score_tempo:
                nearby = math.hypot(own_tank.x - opponent_tank.x, own_tank.y - opponent_tank.y) <= CLOSE_RANGE
                reloading = own_tank.reload > 1
                before_us, before_them = own_tank.hits, opponent_tank.hits
            game.step(actions)
            if first_shot is None and own_tank.fired:
                first_shot = (game.tick - 1) / TICK_HZ
            if not collect or score_tempo:
                if nearby:
                    close_hits += own_tank.hits - before_us
                    if reloading:
                        reload_close_frames += 1
                        reload_close_hits_taken += opponent_tank.hits - before_them
            if not collect:
                continue

            scores = match_scores(game) if game.over else None
            current_score = scores[learner_side] if scores else game.score(learner_side)
            dealt = own_tank.dmg_dealt - previous_damage_dealt
            taken = opponent_tank.dmg_dealt - previous_damage_taken
            previous_damage_dealt = own_tank.dmg_dealt
            previous_damage_taken = opponent_tank.dmg_dealt
            if official_score:
                reward = (current_score["total"] - previous_own_total) / 100.0
                previous_own_total = current_score["total"]
                if score_tempo:
                    # The win objective already credits uncapped damage on both sides.
                    if not win_rate_objective:
                        reward += (0.40 * dealt - 0.45 * taken) / 100.0
                    if taken and nearby and reloading:
                        reward -= 0.20 * taken / 100.0
                    if opening_drill and own_tank.first_hit_tick == game.tick - 1:
                        reward += 0.005 * max(0.0, 25.0 - own_tank.first_hit_tick / TICK_HZ)
                    # Attribute part of the available speed score to the actions
                    # that remove enemy HP. With gamma=1 the terminal subtraction
                    # leaves the total episode reward for speed exactly unchanged.
                    potential = 0.0 if game.over else (
                        speed_score(game.tick) * (1.0 - opponent_tank.hp / HP) / 100.0
                    )
                    reward += potential - previous_potential
                    previous_potential = potential
                    if teacher is not None and taken and (opening_drill or (nearby and reloading)):
                        incoming_onsets.append(len(teacher_actions) - 1)
                elif score_credit:
                    # Give earlier credit for finishing the second half of the HP bar
                    # and for acting quickly. Zero terminal potential preserves the
                    # undiscounted four-component return for wins, draws and losses.
                    potential = 0.0 if game.over else (
                        max(0.0, 50.0 - opponent_tank.hp) - game.tick / TICK_HZ
                    ) / 100.0
                    reward += potential - previous_potential
                    previous_potential = potential
                if win_rate_objective:
                    opponent_total = (scores[opponent_side] if scores else game.score(opponent_side))["total"]
                    reward -= (opponent_total - previous_opponent_total) / 100.0
                    previous_opponent_total = opponent_total
                    # The official damage score is capped. Keep credit for each actual
                    # hit, including the hits needed to finish a damaged opponent.
                    reward += 0.5 * (dealt - taken) / 100.0
                    if not first_exchange_decided and (own_tank.hits or opponent_tank.hits):
                        reward += 0.20 * (bool(own_tank.hits) - bool(opponent_tank.hits))
                        first_exchange_decided = True
            else:
                current_opponent_score = scores[opponent_side] if scores else game.score(opponent_side)
                reward = sum(
                    REWARD_WEIGHTS[key]
                    * (current_score[key] - previous_score[key] - current_opponent_score[key] + previous_opponent_score[key])
                    for key in reward_keys
                ) / 100.0
                if hybrid:
                    reward += 1.5 * (dealt - taken) / 100.0
                previous_score = current_score
                previous_opponent_score = current_opponent_score
                if game.over:
                    if game.result.winner == learner_side:
                        reward += WIN_REWARD
                    elif game.result.winner >= 0:
                        reward -= WIN_REWARD

            if game.over and win_bonus_points > 0:
                if game.result.winner == learner_side:
                    reward += win_bonus_points / 100.0
                elif game.result.winner >= 0:
                    reward -= win_bonus_points / 100.0

            pending["reward"] += (gamma ** pending["duration"]) * reward
            pending["duration"] += 1
            if pending["duration"] >= ACTION_REPEAT or game.over:
                trajectory["observations"].append(pending["observation"])
                trajectory["actions"].append(pending["action"])
                trajectory["values"].append(pending["value"])
                trajectory["rewards"].append(pending["reward"])
                trajectory["dones"].append(game.over)
                trajectory["durations"].append(pending["duration"])
                pending = None
    finally:
        if teacher is not None:
            teacher.close()
        if external_opponent:
            opponent.close()

    diagnostics = {
        "aim_error_deg": aim_error_sum / max(aim_error_samples, 1),
        "aim_samples": aim_error_samples,
        "distance": distance_sum / max(distance_samples, 1),
        "distance_samples": distance_samples,
        "first_shot_seconds": first_shot,
        "first_safe_shot_seconds": first_safe_shot,
        "close_hits": close_hits,
        "damage_received": opponent_tank.dmg_dealt,
        "reload_close_hits_taken": reload_close_hits_taken,
        "reload_close_frames": reload_close_frames,
    }
    if not collect:
        return None, _episode_result(game, learner_side, diagnostics)
    arrays = {
        "observations": np.asarray(trajectory["observations"], dtype=np.float32),
        "actions": np.asarray(trajectory["actions"], dtype=np.int64),
        "values": np.asarray(trajectory["values"], dtype=np.float32),
        "rewards": np.asarray(trajectory["rewards"], dtype=np.float32),
        "dones": np.asarray(trajectory["dones"], dtype=np.bool_),
        "durations": np.asarray(trajectory["durations"], dtype=np.int16),
    }
    if teacher is not None:
        labels = np.asarray(teacher_actions, dtype=np.int64)
        if score_tempo:
            keep = np.zeros(len(labels), dtype=bool)
            if opening_drill:
                through_hit = own_tank.first_hit_tick + 1 if own_tank.first_hit_tick >= 0 else game.tick
                opening_frames = min(through_hit, 25 * TICK_HZ)
                keep[:math.ceil(opening_frames / ACTION_REPEAT)] = True
            # Include the approach to the incoming shot. Some hits land in
            # the frame when an enemy fires, too late for visible-shell dodging.
            for index in incoming_onsets:
                keep[max(0, index - math.ceil(6 / ACTION_REPEAT)):index + 1] = True
            labels[~keep] = -1
        arrays["teacher_actions"] = labels
    return arrays, _episode_result(game, learner_side, diagnostics)


def train_episode_worker(task: tuple) -> tuple[dict[str, np.ndarray], dict]:
    (weights, opponent, seed, learner_side, action_seed, hybrid, official_score, win_bonus_points,
     win_rate_objective, teacher, score_credit, trace_opening, score_tempo, opening_drill,
     rollout_temperature) = task
    trajectory, result = play_episode(
        weights,
        opponent,
        seed,
        learner_side,
        action_seed,
        sample=True,
        collect=True,
        hybrid=hybrid,
        official_score=official_score,
        win_bonus_points=win_bonus_points,
        win_rate_objective=win_rate_objective,
        teacher_executable=teacher,
        score_credit=score_credit,
        trace_opening=trace_opening,
        score_tempo=score_tempo,
        opening_drill=opening_drill,
        rollout_temperature=rollout_temperature,
    )
    return trajectory, result


def collect_demonstration(executable: str, seed: int, expert_side: int, duel_control=False,
                          *, opening_time_target=None) -> tuple[list[np.ndarray], list[int]]:
    game_map = generate_map(seed)
    grid = game_map.rows()
    oriented_grid = grid if expert_side == 0 else [row[::-1] for row in grid]
    game = Game(game_map)
    baseline_side = 1 - expert_side
    baseline = BaselineBot(seed=seed)
    baseline.on_match_start(_match_info(baseline_side, game_map, grid))
    expert = OpponentProcess(executable)
    expert.start(expert_side, game_map, grid)
    features_out: list[np.ndarray] = []
    labels_out: list[int] = []
    enemy_track = None
    duel = DuelHistory() if duel_control else None

    try:
        while not game.over:
            expert_obs = game.observe(expert_side)
            tracked, enemy_track = track_enemy_motion(expert_obs, enemy_track)
            raw_expert_action = expert.decide(expert_obs)
            expert_action, expert_invalid = parse_action(raw_expert_action)
            if expert_invalid:
                raise ValueError(f"expert returned an invalid action: {raw_expert_action!r}")
            if game.tick % ACTION_REPEAT == 0 and (opening_time_target is None or game.tanks[expert_side].hits == 0):
                features_out.append(encode_for_side(tracked, grid, expert_side, oriented_grid, duel))
                labels_out.append(action_label(expert_action, expert_side))

            baseline_obs = game.observe(baseline_side)
            baseline_action, baseline_invalid = parse_action(baseline.decide(baseline_obs))
            if baseline_invalid:
                raise ValueError("baseline returned an invalid action during imitation warmup")
            actions = [None, None]
            actions[expert_side] = expert_action
            actions[baseline_side] = baseline_action
            game.step(actions)
    finally:
        expert.close()

    if opening_time_target is not None:
        score = match_scores(game)[expert_side]
        if score["kill"] < 50 or score["survive"] < 100 or score["time"] < opening_time_target:
            return [], []
    return features_out, labels_out


def fit_imitation(
    model: PPOModel,
    observations: list[np.ndarray],
    labels: list[int],
    device: torch.device,
    epochs: int = 8,
    batch_size: int = 2048,
) -> float:
    model.to(device)
    features = torch.as_tensor(np.asarray(observations), dtype=torch.float32, device=device)
    actions = torch.as_tensor(labels, dtype=torch.long, device=device)
    optimizer = torch.optim.Adam(model.parameters(), lr=5e-4)
    losses = []
    for _ in range(epochs):
        for indices in torch.randperm(len(actions), device=device).split(batch_size):
            joint_log, _ = model(features[indices])
            loss = F.nll_loss(joint_log, actions[indices])
            optimizer.zero_grad(set_to_none=True)
            loss.backward()
            nn.utils.clip_grad_norm_(model.parameters(), 0.5)
            optimizer.step()
            losses.append(float(loss.detach()))
    return float(np.mean(losses))


def action_log_probability(joint_log, actions, fire_inactive):
    chosen = joint_log.gather(1, actions[:, None]).squeeze(1)
    if fire_inactive is None:
        return chosen
    # Forward and turn still affect the game during a reload. Both requests
    # for the unused fire bit execute the same move, so use their summed probability.
    rows = torch.arange(len(actions), device=actions.device)
    moves = joint_log.reshape(len(actions), -1, 2)[rows, actions // 2].logsumexp(1)
    return torch.where(fire_inactive, moves, chosen)


def ppo_update(
    model: PPOModel,
    optimizer: torch.optim.Optimizer,
    episodes: list[dict[str, np.ndarray]],
    device: torch.device,
    epochs: int = 4,
    batch_size: int = 1024,
    gamma: float = GAMMA,
    gae_lambda: float = GAE_LAMBDA,
    reference_model: PPOModel | None = None,
    reference_kl_coef: float = 0.0,
    practice: PracticeExamples | None = None,
    teacher_weight: float = 0.0,
    hybrid: bool = False,
    rollout_temperature: float = 1.0,
) -> float:
    all_observations = []
    all_actions = []
    all_advantages = []
    all_returns = []

    for episode in episodes:
        values = episode["values"]
        rewards = episode["rewards"]
        dones = episode["dones"]
        durations = episode["durations"]
        advantages = np.zeros_like(values)
        gae = 0.0
        next_value = 0.0
        for index in range(len(values) - 1, -1, -1):
            discount = gamma ** int(durations[index])
            lambda_discount = gae_lambda ** int(durations[index])
            alive = not bool(dones[index])
            delta = rewards[index] + discount * next_value * alive - values[index]
            gae = delta + discount * lambda_discount * gae * alive
            advantages[index] = gae
            next_value = values[index]
        all_observations.append(episode["observations"])
        all_actions.append(episode["actions"])
        all_advantages.append(advantages)
        all_returns.append(advantages + values)

    observations = torch.as_tensor(np.concatenate(all_observations), dtype=torch.float32, device=device)
    actions = torch.as_tensor(np.concatenate(all_actions), dtype=torch.long, device=device)
    advantages = torch.as_tensor(np.concatenate(all_advantages), dtype=torch.float32, device=device)
    returns = torch.as_tensor(np.concatenate(all_returns), dtype=torch.float32, device=device)
    advantages = (advantages - advantages.mean()) / advantages.std(unbiased=False).clamp_min(1e-8)
    # At <= 0.3 s the controller can already use fire intent to pre-align.
    fire_inactive = observations[:, 5] > (0.30001 / 1.5) if hybrid else None
    if practice is not None:
        teacher_actions = torch.as_tensor(np.concatenate([
            ep["teacher_actions"] if "teacher_actions" in ep else np.full(len(ep["actions"]), -1, dtype=np.int64)
            for ep in episodes
        ]), dtype=torch.long, device=device)

    with torch.no_grad():
        old_logs, _ = model(observations, temperature=rollout_temperature)
        old_log_probs = action_log_probability(old_logs, actions, fire_inactive)

    losses = []
    for _ in range(epochs):
        for indices in torch.randperm(len(actions), device=device).split(batch_size):
            joint_log, values = model(observations[indices], temperature=rollout_temperature)
            inactive = fire_inactive[indices] if fire_inactive is not None else None
            log_probs = action_log_probability(joint_log, actions[indices], inactive)
            ratio = (log_probs - old_log_probs[indices]).exp()
            clipped = ratio.clamp(0.8, 1.2) * advantages[indices]
            policy_loss = -torch.minimum(ratio * advantages[indices], clipped).mean()
            value_loss = 0.5 * (values - returns[indices]).square().mean()
            entropy = -(joint_log.exp() * joint_log).sum(1)
            if inactive is not None:
                fire_log = joint_log.reshape(len(indices), -1, 2).logsumexp(1)
                entropy = entropy + inactive * (fire_log.exp() * fire_log).sum(1)
            loss = policy_loss + 0.5 * value_loss - 0.015 * entropy.mean()
            if practice is not None:
                labelled = teacher_actions[indices] >= 0
                if labelled.any():
                    loss = loss + teacher_weight * action_loss(
                        joint_log[labelled], observations[indices][labelled], teacher_actions[indices][labelled]
                    )
                examples, labels, masks = practice.sample(64, include_drive_masks=True)
                example_logs, _ = model(examples)
                loss = loss + teacher_weight * action_loss(example_logs, examples, labels, masks)
                loss = loss + teacher_weight * practice.focused_loss(model)
            if reference_model is not None and reference_kl_coef > 0:
                with torch.no_grad():
                    reference_logs, _ = reference_model(observations[indices], temperature=rollout_temperature)
                    reference_probabilities = reference_logs.exp()
                reference_kl = (reference_probabilities * (reference_logs - joint_log)).sum(dim=1)
                if practice is not None and practice.duel:
                    # Anchor the approach to contact more strongly than the close-range action.
                    reference_kl = reference_kl * (4 - 3 * observations[indices, CLOSE_EXCHANGE])
                loss = loss + reference_kl_coef * reference_kl.mean()
            optimizer.zero_grad(set_to_none=True)
            loss.backward()
            nn.utils.clip_grad_norm_(model.parameters(), 0.5)
            optimizer.step()
            losses.append(float(loss.detach()))
    return float(np.mean(losses))


def choose_experts(opponents: list[dict], count: int = 6) -> list[dict]:
    distinct = []
    seen = set()
    for opponent in opponents:
        executable = opponent["executable"]
        if executable not in seen:
            distinct.append(opponent)
            seen.add(executable)
    if len(distinct) <= count:
        return distinct
    indexes = np.linspace(0, len(distinct) - 1, count, dtype=int)
    return [distinct[int(index)] for index in indexes]


def append_csv(path: Path, fields: list[str], row: dict) -> None:
    write_header = not path.exists() or path.stat().st_size == 0
    if not write_header:
        with path.open("r", newline="", encoding="utf-8") as stream:
            reader = csv.DictReader(stream)
            previous_fields = reader.fieldnames
            previous_rows = list(reader) if previous_fields and previous_fields != fields else None
        if previous_rows is not None:
            temporary = path.with_name(path.name + ".tmp")
            with temporary.open("w", newline="", encoding="utf-8") as output:
                writer = csv.DictWriter(output, fieldnames=fields, extrasaction="ignore")
                writer.writeheader()
                writer.writerows(previous_rows)
            os.replace(temporary, path)
    with path.open("a", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=fields, extrasaction="ignore")
        if write_header:
            writer.writeheader()
        writer.writerow(row)


def append_jsonl(path: Path, row: dict) -> None:
    with path.open("a", encoding="utf-8") as stream:
        stream.write(json.dumps(row, ensure_ascii=False) + "\n")


def model_weights(model: PPOModel) -> dict[str, np.ndarray]:
    return {name: value.detach().cpu().numpy().copy() for name, value in model.named_parameters()}


def save_weights_atomic(path: Path, weights: dict[str, np.ndarray]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(path.name + ".tmp")
    with temporary.open("wb") as stream:
        np.savez(stream, **weights)
    os.replace(temporary, path)


def save_training_state(
    run_dir: Path,
    model: PPOModel,
    optimizer: torch.optim.Optimizer,
    episodes_done: int,
    opponent_names: list[str],
    opponent_rates: dict[str, float],
    best_key: tuple[float, ...] | None,
    best_episode: int,
    hybrid: bool = False,
    official_score: bool = False,
    *,
    gae_lambda: float = GAE_LAMBDA,
    screen_games: int = 1,
    best_screen: dict | None = None,
    rollout_seed: int | None = None,
    score_reference: dict | None = None,
    weak_opponent_names: list[str] | None = None,
    win_bonus_points: float = 0.0,
    win_rate_objective: bool = False,
    reference_model: PPOModel | None = None,
    reference_kl_coef: float = 0.0,
    score_teacher: dict | None = None,
    score_opponent_weights: dict[str, float] | None = None,
    max_screen_regressions: int = 0,
    screen_lr_decay: float = 0.5,
    min_learning_rate: float = 5e-6,
    screen_failures: int = 0,
    paired_fresh_screens: bool = False,
    rollout_temperature: float = 1.0,
    rollback_patience: int = 0,
) -> None:
    weights = model_weights(model)
    save_weights_atomic(run_dir / "latest.npz", weights)
    state = {
        "episodes_done": episodes_done,
        "model": {name: value.detach().cpu() for name, value in model.state_dict().items()},
        "optimizer": optimizer.state_dict(),
        "opponent_names": opponent_names,
        "opponent_rates": opponent_rates,
        "best_key": best_key,
        "best_episode": best_episode,
        "hybrid": hybrid,
        "official_score": official_score,
        "gae_lambda": gae_lambda,
        "screen_games": screen_games,
        "best_screen": best_screen,
        "rollout_seed": rollout_seed,
        "score_reference": score_reference,
        "weak_opponent_names": weak_opponent_names,
        "win_bonus_points": win_bonus_points,
        "win_rate_objective": win_rate_objective,
        "score_teacher": score_teacher,
        "score_opponent_weights": score_opponent_weights,
        "reference_model": ({name: value.detach().cpu() for name, value in reference_model.state_dict().items()}
                            if reference_model is not None else None),
        "reference_kl_coef": reference_kl_coef,
        "max_screen_regressions": max_screen_regressions,
        "screen_lr_decay": screen_lr_decay,
        "min_learning_rate": min_learning_rate,
        "screen_failures": screen_failures,
        "paired_fresh_screens": paired_fresh_screens,
        "rollout_temperature": rollout_temperature,
        "rollback_patience": rollback_patience,
        "torch_rng_state": torch.get_rng_state(),
        "cuda_rng_state": torch.cuda.get_rng_state_all() if torch.cuda.is_available() else None,
    }
    temporary = run_dir / "latest.pt.tmp"
    torch.save(state, temporary)
    os.replace(temporary, run_dir / "latest.pt")


def _worker_pool(workers: int):
    return ProcessPoolExecutor(max_workers=workers) if workers > 1 else nullcontext()


def _play_evaluation_batch(task: tuple) -> list[dict]:
    weights, executable, first_seed, count, seed_multiplier, hybrid, gunnery_type = task
    results = []
    for map_seed in range(first_seed, first_seed + count):
        for side in (0, 1):
            _, result = play_episode(
                weights, executable, map_seed, side, map_seed * seed_multiplier + side,
                sample=False, collect=False, hybrid=hybrid, gunnery_type=gunnery_type,
            )
            results.append(result)
    return results


def _evaluation_results(weights, opponents, first_seed, maps_per_side, seed_multiplier, executor,
                        hybrid=False, gunnery_type=None):
    # Pool.map preserves the opponent, map and side order used for the reports.
    maps_per_job = 8
    tasks = (
        (weights, opponent["executable"], first_seed + start,
         min(maps_per_job, maps_per_side - start), seed_multiplier, hybrid, gunnery_type)
        for opponent in opponents for start in range(0, maps_per_side, maps_per_job)
    )
    batches = map(_play_evaluation_batch, tasks) if executor is None else executor.map(_play_evaluation_batch, tasks)
    for batch in batches:
        yield from batch


def exchange_summary(games):
    summary = {key: sum(game[key] for game in games) for key in EXCHANGE_COUNTS}
    summary["avg_damage_taken"] = float(np.mean([game["damage_received"] for game in games]))
    for key in EXCHANGE_TIMINGS:
        seconds = [game[key] for game in games if game[key] is not None]
        summary[key] = float(np.mean(seconds)) if seconds else None
    return summary


def screen_evaluation(
    weights: dict[str, np.ndarray] | None,
    opponents: list[dict],
    games_per_side: int,
    seed: int,
    episodes_done: int,
    run_dir: Path,
    label: str = "screen",
    executor: ProcessPoolExecutor | None = None,
    hybrid: bool = False,
    fixed_maps: bool = False,
) -> list[dict]:
    rows = []
    print(
        f"Starting {label} evaluation: {len(opponents)} versions, "
        f"{games_per_side} maps per side and version.",
        flush=True,
    )
    first_seed = seed + 1_000_000_000
    if not fixed_maps:
        first_seed += (episodes_done // max(games_per_side, 1)) * 10_000
    results = _evaluation_results(weights, opponents, first_seed, games_per_side, 7, executor, hybrid)
    for opponent_index, opponent in enumerate(opponents):
        wins = draws = 0
        margins = []
        own_totals = dict.fromkeys(OWN_SCORE_FIELDS, 0.0)
        component_totals = {key: 0.0 for key in SCORE_COMPONENTS}
        shots = hits = opp_shots = opp_hits = 0
        aim_error_sum = aim_samples = distance_sum = distance_samples = 0.0
        first_hit_sum = first_hit_games = opp_first_hit_sum = opp_first_hit_games = 0
        own_first = enemy_first = win_after_enemy_first = 0
        total_games = 0
        exchanges = []
        for _ in range(2 * games_per_side):
            result = next(results)
            exchanges.append(result)
            wins += result["win"]
            draws += result["draw"]
            margins.append(result["score_diff"])
            total_games += 1
            shots += result["shots"]
            hits += result["hits"]
            opp_shots += result["opp_shots"]
            opp_hits += result["opp_hits"]
            own_first += result["own_first"]
            enemy_first += result["enemy_first"]
            win_after_enemy_first += result["win_after_enemy_first"]
            aim_error_sum += result["aim_error_deg"] * result["aim_samples"]
            aim_samples += result["aim_samples"]
            distance_sum += result["distance"] * result["distance_samples"]
            distance_samples += result["distance_samples"]
            if result["first_hit_seconds"] is not None:
                first_hit_sum += result["first_hit_seconds"]
                first_hit_games += 1
            if result["opp_first_hit_seconds"] is not None:
                opp_first_hit_sum += result["opp_first_hit_seconds"]
                opp_first_hit_games += 1
            for component in SCORE_COMPONENTS:
                component_totals[component] += result[f"{component}_diff"]
            for name in OWN_SCORE_FIELDS:
                own_totals[name] += result[name]
        row = {
            "phase": label,
            "episodes": episodes_done,
            "opponent": opponent["name"],
            "wins": wins,
            "draws": draws,
            "games": total_games,
            "win_rate": wins / max(total_games, 1),
            "score_rate": (wins + draws * 0.5) / max(total_games, 1),
            "shots": shots,
            "hits": hits,
            "hit_rate": hits / max(shots, 1),
            "opp_shots": opp_shots,
            "opp_hits": opp_hits,
            "opp_hit_rate": opp_hits / max(opp_shots, 1),
            "aim_error_deg": aim_error_sum / max(aim_samples, 1),
            "aim_samples": aim_samples,
            "avg_distance": distance_sum / max(distance_samples, 1),
            "first_hit_games": first_hit_games,
            "first_hit_seconds": first_hit_sum / max(first_hit_games, 1),
            "opp_first_hit_games": opp_first_hit_games,
            "opp_first_hit_seconds": opp_first_hit_sum / max(opp_first_hit_games, 1),
            "own_first": own_first,
            "enemy_first": enemy_first,
            "win_after_enemy_first": win_after_enemy_first,
            **exchange_summary(exchanges),
            "score_margin": float(np.mean(margins)) if margins else 0.0,
            **{name: total / total_games for name, total in own_totals.items()},
            **{f"{key}_margin": component_totals[key] / max(total_games, 1) for key in SCORE_COMPONENTS},
        }
        rows.append(row)
        append_csv(
            run_dir / "opponent_eval.csv",
            ["phase", "episodes", "opponent", "wins", "draws", "games", "win_rate", "score_rate", "shots",
             "hits", "hit_rate", "opp_shots", "opp_hits", "opp_hit_rate", "aim_error_deg", "aim_samples",
             "avg_distance", "first_hit_games", "first_hit_seconds", "opp_first_hit_games",
             "opp_first_hit_seconds", "score_margin", "kill_margin", "damage_margin", "survive_margin",
             "time_margin", "passed_90", *OWN_SCORE_FIELDS, *EXCHANGE_FIELDS],
            row,
        )
        if (opponent_index + 1) % 10 == 0 or opponent_index + 1 == len(opponents):
            print(f"  {label}: {opponent_index + 1}/{len(opponents)} versions evaluated.", flush=True)
    return rows


def evaluation_key(rows: list[dict], hybrid: bool = False) -> tuple[float, ...]:
    rates = sorted(row["win_rate"] for row in rows)
    if hybrid:
        return rates[0], float(np.mean(rates[:math.ceil(len(rates) / 5)])), float(np.mean(rates))
    return min(rates), float(np.mean(rates))


def win_rate_summary(rows: list[dict]) -> dict:
    games = sum(row["games"] for row in rows)
    wins = sum(row["wins"] for row in rows)
    average = wins / games
    minimum = min(row["win_rate"] for row in rows)
    return {
        "games": games,
        "wins": wins,
        "draws": sum(row["draws"] for row in rows),
        "average_win_rate": average,
        "minimum_win_rate": minimum,
        "below_50": sum(row["win_rate"] < MINIMUM_WIN_TARGET for row in rows),
        "passed_90": sum(row["win_rate"] >= OVERALL_WIN_TARGET for row in rows),
        "targets_met": average >= OVERALL_WIN_TARGET and minimum >= MINIMUM_WIN_TARGET,
    }


def win_rate_key(metrics: dict, own_score: float) -> tuple[float, ...]:
    average, minimum = metrics["average_win_rate"], metrics["minimum_win_rate"]
    shortfall = max(0.0, OVERALL_WIN_TARGET - average) + 0.5 * max(0.0, MINIMUM_WIN_TARGET - minimum)
    return -shortfall, metrics["passed_90"], average, minimum, own_score


def score_regression(rows, baseline_rows):
    """Largest paired-map drop across opponents, measured in fractions of a component's maximum."""
    maxima = {"win_rate": 1.0, "own_kill": 50, "own_damage": 50, "own_survive": 100, "own_time": 90}
    baseline = {row["opponent"]: row for row in baseline_rows}
    if {row["opponent"] for row in rows} != baseline.keys():
        raise ValueError("score comparison requires matching opponents")
    worst = 0.0
    for row in rows:
        ref = baseline[row["opponent"]]
        if ref["games"] != row["games"]:
            raise ValueError("score comparison requires equal games on the paired maps")
        tolerance = max(0.05, 1 / row["games"])
        for field, full in maxima.items():
            worst = max(worst, (ref[field] - row[field]) / full - tolerance)
    return round(worst, 8)


def record_screen(
    rows: list[dict], run_dir: Path, episode: int,
    hybrid: bool, official_score: bool, reference_score: float | None = None,
    weak_opponent_names: list[str] | None = None,
    win_rate_objective: bool = False,
    baseline_rows: list[dict] | None = None,
) -> tuple[float, ...]:
    win_key = evaluation_key(rows, hybrid)
    own_means = {name: float(np.mean([row[name] for row in rows])) for name in OWN_SCORE_FIELDS}
    metrics = win_rate_summary(rows)
    zero = sum(row["wins"] == 0 for row in rows)
    phase = rows[0]["phase"]
    tail = f", bottom_20%={win_key[1]:.1%}" if hybrid else ""
    comparison = {}
    if baseline_rows is not None:
        regression = score_regression(rows, baseline_rows)
        comparison["component_regression"] = regression
        tail += f", worst_drop_beyond_tolerance={regression:.1%}"
    if reference_score is not None:
        delta = own_means["own_score"] - reference_score
        comparison.update(reference_score=reference_score, vs_reference=delta)
        tail += f", reference={reference_score:.2f}, vs_reference={delta:+.2f}"
    if weak_opponent_names:
        weak_rows = [row for row in rows if row["opponent"] in weak_opponent_names]
        weak_games = sum(row["games"] for row in weak_rows)
        weak_wins = sum(row["wins"] for row in weak_rows)
        weak_own_first = sum(row["own_first"] for row in weak_rows)
        weak_enemy_first = sum(row["enemy_first"] for row in weak_rows)
        weak_recovered = sum(row["win_after_enemy_first"] for row in weak_rows)
        tail += (f", weak_wins={weak_wins}/{weak_games}, weak_first={weak_own_first}/{weak_games}, "
                 f"weak_recovered={weak_recovered}/{weak_enemy_first}")
        comparison.update(weak_games=weak_games, weak_wins=weak_wins, weak_first=weak_own_first,
                          weak_enemy_first=weak_enemy_first, weak_recovered=weak_recovered)
    print(
        f"{phase.capitalize()} at {episode:,} ({metrics['games']:,} games): own_score={own_means['own_score']:.2f}/game, "
        f"min_win={metrics['minimum_win_rate']:.1%}, avg_win={metrics['average_win_rate']:.1%}{tail}, "
        f"below_50={metrics['below_50']}, versions_at_90={metrics['passed_90']}/{len(rows)}.", flush=True,
    )
    append_jsonl(run_dir / "progress.jsonl", {
        "type": "screen_evaluation", "episodes": episode, **own_means, **comparison, **metrics,
        "phase": phase, "maps_per_side": rows[0]["games"] // 2,
        "zero_win_opponents": zero, "opponents": len(rows),
    })
    if win_rate_objective:
        return win_rate_key(metrics, own_means["own_score"])
    if baseline_rows is not None:
        # The released policy is the guardrail. Among candidates that do not
        # exceed the per-opponent component regression tolerance, maximize the
        # actual mean official score rather than optimizing the worst component.
        return float(regression <= 0.0), own_means["own_score"]
    return (own_means["own_score"],) if official_score else win_key


def win_sampling_probabilities(names: list[str], rates: dict[str, float]) -> np.ndarray:
    win_rates = np.array([rates.get(name, MINIMUM_WIN_TARGET) for name in names])
    floor_gap = np.maximum(0.0, MINIMUM_WIN_TARGET - win_rates)
    target_gap = np.maximum(0.0, OVERALL_WIN_TARGET - win_rates)
    uniform = np.full(len(names), 1.0 / len(names))
    target_pool = target_gap / target_gap.sum() if target_gap.any() else uniform
    floor_pool = floor_gap / floor_gap.sum() if floor_gap.any() else target_pool
    requested = 0.25 * uniform + 0.50 * floor_pool + 0.25 * target_pool
    # Redistribute excess probability so one lagging opponent cannot consume most rollouts.
    cap = 2.5 / len(names)
    capped = np.minimum(requested, cap)
    room = cap - capped
    return capped + (1.0 - capped.sum()) * room / room.sum()


def sample_opponent_index(opponents: list[dict], rates: dict[str, float], rng: np.random.Generator) -> int:
    difficulty_weights = []
    for opponent in opponents:
        estimated_win_rate = rates.get(opponent["name"], 0.5)
        difficulty_weights.append(max(0.05, (1.0 - estimated_win_rate) ** 1.5))
    difficulty_probabilities = np.asarray(difficulty_weights, dtype=np.float64)
    difficulty_probabilities /= difficulty_probabilities.sum()
    probabilities = 0.5 / len(opponents) + 0.5 * difficulty_probabilities
    return int(rng.choice(len(opponents), p=probabilities))


def score_sampling_weights(rows, opening_names):
    weights = {}
    for opening, share, fields in (
        (True, 0.40, (("own_time", 90), ("own_survive", 100))),
        (False, 0.60, (("own_kill", 50), ("own_survive", 100))),
    ):
        gaps = {
            row["opponent"]: 0.25 + sum(1 - row[field] / cap for field, cap in fields) / len(fields)
            for row in rows if (row["opponent"] in opening_names) == opening
        }
        total = sum(gaps.values())
        weights.update({name: share * value / total for name, value in gaps.items()})
    return weights


def run_final_evaluation(
    weights: dict[str, np.ndarray],
    opponents: list[dict],
    maps_per_side: int,
    seed: int,
    episodes_done: int,
    run_dir: Path,
    executor: ProcessPoolExecutor | None = None,
    hybrid: bool = False,
    *,
    gunnery_type: type[ClassicLeagueGunnery] | None = None,
) -> dict:
    if maps_per_side <= 0:
        return {"skipped": True, "maps_per_side": maps_per_side}
    print(
        f"Final evaluation: {len(opponents)} versions, {maps_per_side} held-out maps and "
        f"{2 * maps_per_side} side-swapped games per version.",
        flush=True,
    )
    rows = []
    passed = 0
    games_total = 2 * maps_per_side
    results = _evaluation_results(weights, opponents, seed + 2_000_000_000, maps_per_side, 11, executor,
                                  hybrid, gunnery_type)
    for opponent_index, opponent in enumerate(opponents):
        wins = draws = 0
        margins = []
        own_totals = dict.fromkeys(OWN_SCORE_FIELDS, 0.0)
        component_totals = {key: 0.0 for key in SCORE_COMPONENTS}
        shots = hits = opp_shots = opp_hits = 0
        aim_error_sum = aim_samples = distance_sum = distance_samples = 0.0
        first_hit_sum = first_hit_games = opp_first_hit_sum = opp_first_hit_games = 0
        own_first = enemy_first = win_after_enemy_first = 0
        exchanges = []
        for map_index in range(maps_per_side):
            for _ in range(2):
                result = next(results)
                exchanges.append(result)
                wins += result["win"]
                draws += result["draw"]
                margins.append(result["score_diff"])
                shots += result["shots"]
                hits += result["hits"]
                opp_shots += result["opp_shots"]
                opp_hits += result["opp_hits"]
                own_first += result["own_first"]
                enemy_first += result["enemy_first"]
                win_after_enemy_first += result["win_after_enemy_first"]
                aim_error_sum += result["aim_error_deg"] * result["aim_samples"]
                aim_samples += result["aim_samples"]
                distance_sum += result["distance"] * result["distance_samples"]
                distance_samples += result["distance_samples"]
                if result["first_hit_seconds"] is not None:
                    first_hit_sum += result["first_hit_seconds"]
                    first_hit_games += 1
                if result["opp_first_hit_seconds"] is not None:
                    opp_first_hit_sum += result["opp_first_hit_seconds"]
                    opp_first_hit_games += 1
                for component in SCORE_COMPONENTS:
                    component_totals[component] += result[f"{component}_diff"]
                for name in OWN_SCORE_FIELDS:
                    own_totals[name] += result[name]
            if (map_index + 1) % 25 == 0:
                print(
                    f"  {opponent['name']}: maps {map_index + 1}/{maps_per_side}, "
                    f"current win rate {wins / (2 * (map_index + 1)):.1%}",
                    flush=True,
                )
        rate = wins / games_total
        row = {
            "phase": "final",
            "episodes": episodes_done,
            "opponent": opponent["name"],
            "wins": wins,
            "draws": draws,
            "games": games_total,
            "win_rate": rate,
            "score_rate": (wins + 0.5 * draws) / games_total,
            "shots": shots,
            "hits": hits,
            "hit_rate": hits / max(shots, 1),
            "opp_shots": opp_shots,
            "opp_hits": opp_hits,
            "opp_hit_rate": opp_hits / max(opp_shots, 1),
            "aim_error_deg": aim_error_sum / max(aim_samples, 1),
            "aim_samples": aim_samples,
            "avg_distance": distance_sum / max(distance_samples, 1),
            "first_hit_games": first_hit_games,
            "first_hit_seconds": first_hit_sum / max(first_hit_games, 1),
            "opp_first_hit_games": opp_first_hit_games,
            "opp_first_hit_seconds": opp_first_hit_sum / max(opp_first_hit_games, 1),
            "own_first": own_first,
            "enemy_first": enemy_first,
            "win_after_enemy_first": win_after_enemy_first,
            **exchange_summary(exchanges),
            "score_margin": float(np.mean(margins)) if margins else 0.0,
            **{name: total / games_total for name, total in own_totals.items()},
            **{f"{key}_margin": component_totals[key] / games_total for key in SCORE_COMPONENTS},
            "passed_90": rate >= OVERALL_WIN_TARGET,
        }
        passed += int(row["passed_90"])
        rows.append(row)
        append_csv(
            run_dir / "opponent_eval.csv",
            ["phase", "episodes", "opponent", "wins", "draws", "games", "win_rate", "score_rate", "shots",
             "hits", "hit_rate", "opp_shots", "opp_hits", "opp_hit_rate", "aim_error_deg", "aim_samples",
             "avg_distance", "first_hit_games", "first_hit_seconds", "opp_first_hit_games",
             "opp_first_hit_seconds", "score_margin", "kill_margin", "damage_margin", "survive_margin",
             "time_margin", "passed_90", *OWN_SCORE_FIELDS, *EXCHANGE_FIELDS],
            row,
        )
        minimum = min(item["win_rate"] for item in rows)
        print(
            f"Final {opponent_index + 1}/{len(opponents)} {opponent['name']}: "
            f"wins={wins}/{games_total} ({rate:.1%}), draws={draws}, "
            f"score_margin={row['score_margin']:+.1f}, hit={row['hit_rate']:.2%}, "
            f"opp_hit={row['opp_hit_rate']:.2%}, aim_error={row['aim_error_deg']:.1f}deg, "
            f"first_safe={row['first_safe_shot_seconds']}, first_shot={row['first_shot_seconds']}, "
            f"first_hit={row['first_hit_seconds']:.1f}s, passed={passed}/{opponent_index + 1}, "
            f"minimum={minimum:.1%}",
            flush=True,
        )
    summary = {
        "episodes": episodes_done,
        "evaluation_seed": seed,
        "maps_per_side": maps_per_side,
        "games_per_opponent": games_total,
        "opponents": len(opponents),
        "passed": passed,
        "required": len(opponents),
        **{name: float(np.mean([row[name] for row in rows])) for name in OWN_SCORE_FIELDS},
        **win_rate_summary(rows),
        "all_passed": bool(rows) and passed == len(rows),
        "results": rows,
    }
    (run_dir / "final_evaluation.json").write_text(
        json.dumps(summary, indent=2, ensure_ascii=False), encoding="utf-8"
    )
    print(
        f"Final result: {summary['wins']:,}/{summary['games']:,} wins ({summary['average_win_rate']:.2%}), "
        f"minimum {summary['minimum_win_rate']:.1%}, below_50={summary['below_50']}, "
        f"versions_at_90={passed}/{len(rows)}, own_score={summary['own_score']:.2f}/game, "
        f"targets_met={summary['targets_met']}.",
        flush=True,
    )
    return summary


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Against archived C++ bots, train and evaluate a SeedCup neural policy.")
    parser.add_argument("--episodes", type=int, default=100_000, help="total PPO games to reach, including previous resume progress")
    parser.add_argument("--training-hours", type=float, help="PPO wall-clock budget for this invocation, before final evaluation")
    parser.add_argument("--batch-games", type=int, default=32, help="games collected before each PPO update")
    parser.add_argument("--workers", type=int, default=min(8, max(1, (os.cpu_count() or 2) - 2)))
    parser.add_argument("--device", choices=("cpu", "cuda"), default="cuda")
    parser.add_argument("--seed", type=int, default=20261126)
    parser.add_argument("--rollout-seed", type=int, help="change training matches independently of evaluation maps")
    parser.add_argument("--rollout-temperature", type=float,
                        help="temperature for sampled actions and PPO likelihoods (default 1, or the saved value)")
    parser.add_argument("--learning-rate", type=float, help="PPO Adam step size (default: 0.0003 or the saved optimizer value)")
    parser.add_argument("--reference-kl-coef", type=float, default=0.05,
                        help="penalize drift from the run's initial policy to preserve its useful behavior")
    parser.add_argument(
        "--opponents",
        nargs="+",
        type=Path,
        help="opponent ZIPs; default scans league_training/opponents/archives "
        "and ladder_bot/packages",
    )
    parser.add_argument("--compiler", default="g++")
    parser.add_argument("--build-dir", type=Path, default=HERE / ".cache" / "opponents")
    parser.add_argument("--run-dir", type=Path, default=HERE / "runs" / "default")
    parser.add_argument("--resume", action="store_true")
    parser.add_argument("--initial-weights", type=Path, help="initialize a new run from an existing policy; legacy feature weights are expanded")
    parser.add_argument("--imitation-games", type=int, default=128)
    parser.add_argument("--hybrid", action="store_true", help="use physics-based shooting and learn manoeuvres")
    parser.add_argument("--official-score", action="store_true",
                        help="train on the learner's four official scoring items and select by mean points per game")
    parser.add_argument("--score-teacher", type=Path, help="C++ teacher ZIP for official-score practice supervision")
    parser.add_argument("--practice-data", type=Path, help="practice frames labelled by this teacher")
    parser.add_argument("--practice-focus", choices=("opening", "duel", "both"),
                        help="add separate replay supervision for fast starts and joint close-range moves")
    parser.add_argument("--score-opening-opponents", nargs="+", default=[],
                        help="reserve part of the score-training pool for these weaker practice opponents")
    parser.add_argument("--score-tempo", action="store_true",
                        help="train on early hits and damage exchanges, with teacher labels near these events")
    parser.add_argument("--practice-warmup", type=int, default=0, help="teacher updates on practice maps before PPO")
    parser.add_argument("--sdk-rookie", action="store_true", help="include the public SDK rookie in the opponent pool")
    parser.add_argument("--win-rate-objective", action="store_true",
                        help="train for 90%% overall wins, 50%% per opponent and more opponents at 90%%")
    parser.add_argument("--win-bonus-points", type=float, default=0.0,
                        help="add/subtract this many official-score points at match end for a win/loss; requires --official-score")
    parser.add_argument("--reference-run", type=Path, help="report fixed-map score gains over this official-score run's best checkpoint")
    parser.add_argument("--reference-episode", type=int, help="use this screened checkpoint from the reference run")
    parser.add_argument("--gae-lambda", type=float,
                        help="per-frame GAE lambda (default: 0.95, or the saved value when resuming)")
    parser.add_argument("--self-play-checkpoints", type=Path, nargs="+", default=[], help="previous policy weights (.npz) or frozen Python packages (.zip)")
    parser.add_argument("--opponent-prior", type=Path, help="previous final_evaluation.json for initial difficulty sampling")
    parser.add_argument("--weak-opponents", nargs="+", help="archive names for the 20%% targeted share of training games")
    parser.add_argument("--report-every", type=int, default=250)
    parser.add_argument("--eval-every", type=int, default=5_000, help="interim all-opponent evaluation interval, 0 disables it")
    parser.add_argument("--screen-games", type=int,
                        help="maps per side and opponent in interim evaluation (fresh runs: 5 with --official-score, otherwise 1)")
    parser.add_argument("--max-screen-regressions", type=int, default=0,
                        help="restore best weights after rejected official-score screens and stop after this many consecutive rejections; 0 disables rollback")
    parser.add_argument("--rollback-patience", type=int, default=0,
                        help="keep training through rejected screens, then restore the incumbent after this many in a row and continue")
    parser.add_argument("--screen-lr-decay", type=float, default=0.5,
                        help="multiply the learning rate by this value after a rejected checkpoint when rollback is enabled")
    parser.add_argument("--min-learning-rate", type=float, default=5e-6,
                        help="learning-rate floor after rejected checkpoints when rollback is enabled")
    parser.add_argument("--paired-fresh-screens", action="store_true",
                        help="compare each candidate with the current best on the same newly generated map panel")
    parser.add_argument("--final-eval-games", type=int, default=200, help="held-out maps per side and opponent after training, 0 disables it")
    parser.add_argument("--evaluate-only", action="store_true")
    parser.add_argument("--evaluation-weights", type=Path, help="weights for --evaluate-only; defaults to run-dir/best.npz then latest.npz")
    args = parser.parse_args()
    if args.win_rate_objective:
        args.official_score = True
    if bool(args.score_teacher) != bool(args.practice_data):
        parser.error("--score-teacher and --practice-data must be supplied together")
    if (args.practice_focus or args.score_opening_opponents) and not args.score_teacher:
        parser.error("practice-focus and score-opening-opponents require score-teacher")
    if args.score_opening_opponents and not args.eval_every:
        parser.error("score-opening-opponents requires a positive evaluation interval")
    if args.score_tempo and not (args.score_teacher and args.score_opening_opponents and args.hybrid):
        parser.error("score-tempo requires hybrid score training and named opening opponents")
    if args.practice_warmup < 0 or (args.practice_warmup and not args.practice_data):
        parser.error("--practice-warmup requires practice data and a non-negative update count")
    if args.score_teacher:
        if args.win_bonus_points and not args.win_rate_objective:
            parser.error("--score-teacher can use --win-bonus-points with --win-rate-objective")
        args.official_score = args.sdk_rookie = True
    if args.episodes < 0 or args.batch_games <= 0 or args.workers <= 0 or args.imitation_games < 0:
        parser.error("episode and imitation counts must be non-negative, batch-games and workers must be positive")
    if args.resume and args.initial_weights is not None:
        parser.error("--initial-weights cannot be combined with --resume")
    if args.training_hours is not None and (not math.isfinite(args.training_hours) or args.training_hours <= 0):
        parser.error("training-hours must be finite and positive")
    if args.gae_lambda is not None and not 0.0 <= args.gae_lambda <= 1.0:
        parser.error("gae-lambda must be between 0 and 1 inclusive")
    if args.learning_rate is not None and (not math.isfinite(args.learning_rate) or args.learning_rate <= 0):
        parser.error("learning-rate must be finite and positive")
    if not math.isfinite(args.reference_kl_coef) or args.reference_kl_coef < 0:
        parser.error("reference-kl-coef must be finite and non-negative")
    if args.max_screen_regressions < 0:
        parser.error("max-screen-regressions must be non-negative")
    if args.rollback_patience < 0 or (args.rollback_patience and (args.max_screen_regressions or not args.paired_fresh_screens)):
        parser.error("rollback-patience must be non-negative and requires paired-fresh-screens without max-screen-regressions")
    if not 0.0 < args.screen_lr_decay < 1.0:
        parser.error("screen-lr-decay must be between 0 and 1 exclusive")
    if not math.isfinite(args.min_learning_rate) or args.min_learning_rate <= 0:
        parser.error("min-learning-rate must be finite and positive")
    if args.max_screen_regressions and not args.official_score:
        parser.error("max-screen-regressions requires --official-score")
    if args.paired_fresh_screens and not (args.official_score and args.eval_every):
        parser.error("paired-fresh-screens requires --official-score and a positive evaluation interval")
    if args.rollout_seed is not None and args.rollout_seed < 0:
        parser.error("rollout-seed must be non-negative")
    if args.rollout_temperature is not None and (not math.isfinite(args.rollout_temperature) or args.rollout_temperature <= 0):
        parser.error("rollout-temperature must be finite and positive")
    if args.reference_run and not args.official_score:
        parser.error("--reference-run requires --official-score")
    if not math.isfinite(args.win_bonus_points) or args.win_bonus_points < 0:
        parser.error("--win-bonus-points must be finite and non-negative")
    if args.win_bonus_points and not args.official_score:
        parser.error("--win-bonus-points requires --official-score")
    if args.reference_episode is not None and (not args.reference_run or args.reference_episode < 0):
        parser.error("--reference-episode requires --reference-run and a non-negative episode")
    if (args.report_every <= 0 or args.eval_every < 0 or args.final_eval_games < 0
            or (args.screen_games is not None and args.screen_games <= 0)):
        parser.error("report-every must be positive, eval intervals and game counts must be non-negative")
    return args


def main() -> None:
    args = parse_args()
    if args.device == "cuda" and not torch.cuda.is_available():
        raise SystemExit(
            "CUDA was requested, but this Python environment has a CPU-only or unavailable PyTorch build. "
            "Install a CUDA-enabled PyTorch build, then retry with --device cuda."
        )
    device = torch.device(args.device)
    cpu_threads = min(args.workers, os.cpu_count() or 1) if device.type == "cpu" else 1
    torch.set_num_threads(cpu_threads)
    torch.manual_seed(args.seed)
    np.random.seed(args.seed)
    print(
        f"Training device={device}, PyTorch={torch.__version__}, "
        f"CUDA available={torch.cuda.is_available()}, workers={args.workers}, CPU update threads={cpu_threads}, "
        f"rules={RULES_VERSION}.",
        flush=True,
    )
    if args.win_rate_objective:
        print("Win-rate objective: 90% overall, 50% per opponent, then most opponents at 90%. "
              "Reward uses the official score margin, uncapped damage margin, and first-hit advantage. "
              f"Terminal win bonus={args.win_bonus_points:g} points.", flush=True)
    elif args.official_score:
        print("Official-score reward: own kill + damage + survive + time, "
              f"100 points per reward unit, terminal win bonus={args.win_bonus_points:g} points, gamma=1.", flush=True)

    archives = [path if path.is_absolute() else (Path.cwd() / path) for path in args.opponents] if args.opponents else default_archives()
    archives = sorted({path.resolve() for path in archives})
    if not archives:
        raise SystemExit("no opponent ZIPs found; pass one or more with --opponents")
    build_dir = args.build_dir if args.build_dir.is_absolute() else ROOT / args.build_dir
    opponents = compile_opponents(archives, args.compiler, build_dir.resolve(), args.workers)
    if args.sdk_rookie:
        opponents.append({"name": "sdk-rookie", "executable": SDK_ROOKIE})
    opponent_names = [opponent["name"] for opponent in opponents]
    opening_names = set(args.score_opening_opponents)
    if opening_names and not opening_names < set(opponent_names):
        raise SystemExit("score-opening-opponents must name a proper subset of the training opponents")
    run_dir = args.run_dir if args.run_dir.is_absolute() else ROOT / args.run_dir
    run_dir = run_dir.resolve()

    if args.evaluate_only:
        weight_path = args.evaluation_weights
        if weight_path is None:
            choices = (run_dir / "best.npz", run_dir / "latest.npz")
            weight_path = next((path for path in choices if path.is_file()), None)
        if weight_path is None:
            raise SystemExit("no best.npz or latest.npz found; pass --evaluation-weights")
        weights = load_weights(weight_path)
        if weights is None:
            raise SystemExit(f"invalid policy weights: {weight_path}")
        run_dir.mkdir(parents=True, exist_ok=True)
        evaluation_episode = args.episodes
        state_path = run_dir / "latest.pt"
        if args.evaluation_weights is None and state_path.is_file():
            state = torch.load(state_path, map_location="cpu", weights_only=False)
            if weight_path.name == "best.npz":
                evaluation_episode = int(state.get("best_episode", evaluation_episode))
            else:
                evaluation_episode = int(state.get("episodes_done", evaluation_episode))
        with _worker_pool(args.workers) as executor:
            run_final_evaluation(weights, opponents, args.final_eval_games, args.seed, evaluation_episode, run_dir, executor, args.hybrid)
        return

    practice = None
    teacher = None
    if args.score_teacher:
        practice = PracticeExamples(args.practice_data, args.score_teacher, device, args.practice_focus)
        teacher = compile_opponents([args.score_teacher], args.compiler, build_dir.resolve())[0]["executable"]
        if args.score_tempo:
            practice.signature["score_tempo"] = True
            print("Score tempo training: credit uncapped hits and faster first hits, "
                  "penalize actual damage taken, and label the lead-in to opening and reload hits.", flush=True)
        if opening_names:
            practice.signature["opening_opponents"] = sorted(opening_names)
            mix = "40% opening opponents by speed and health, 60% stronger opponents by kills and health"
        else:
            mix = "half uniform and half weighted by opponent difficulty" if practice.duel else "uniform"
        if args.win_rate_objective:
            mix = "adaptive by per-opponent win-rate shortfall"
        print(f"Score training pool: {', '.join(opponent_names)}. Sampling: {mix}. "
              "The teacher labels 1 in 4 rollout games.", flush=True)
    duel_training = practice is not None and practice.duel
    if duel_training and not args.win_rate_objective:
        print("Selection compares each opponent's win rate and four scores against the released policy on paired maps.",
              flush=True)
    archive_paths = {path.resolve() for path in args.self_play_checkpoints if path.suffix.lower() == ".zip"}
    if args.hybrid and practice is None:
        for previous_run in run_dir.parent.glob("league_*"):
            archive = previous_run / f"{previous_run.name}.zip"
            if previous_run.resolve() != run_dir and archive.is_file():
                archive_paths.add(archive.resolve())

    frozen_policies: list[tuple[dict[str, np.ndarray], bool]] = []
    for path in args.self_play_checkpoints:
        if path.suffix.lower() == ".zip":
            continue
        weights = load_weights(path, allow_legacy=True)
        if weights is None:
            raise SystemExit(f"invalid self-play checkpoint: {path}")
        frozen_policies.append((weights, False))
    self_play_enabled = bool(frozen_policies or archive_paths)
    self_play_rate = 0.20 if archive_paths else 0.15
    snapshot_dir = run_dir / "self_play"
    recent_policies = []

    state_path = run_dir / "latest.pt"
    state = {}
    if args.resume:
        if not state_path.is_file():
            raise SystemExit(f"cannot resume because {state_path} does not exist")
        # RNG generators expect CPU byte tensors, including the CUDA generator.
        state = torch.load(state_path, map_location="cpu", weights_only=False)
        if state.get("opponent_names") != opponent_names:
            raise SystemExit("opponent list differs from this run. Use the same --opponents list to resume.")
        if state.get("hybrid", False) != args.hybrid:
            raise SystemExit("resume with the same --hybrid setting as the saved state")
        if state.get("official_score", False) != args.official_score:
            raise SystemExit("resume with the same --official-score setting as the saved state")
        if state.get("win_rate_objective", False) != args.win_rate_objective:
            raise SystemExit("resume with the same --win-rate-objective setting as the saved state")
        if state.get("score_teacher") != (practice.signature if practice is not None else None):
            raise SystemExit("resume with the same teacher and labelled practice dataset")
        if not math.isclose(float(state.get("win_bonus_points", 0.0)), args.win_bonus_points):
            raise SystemExit("resume with the same --win-bonus-points setting as the saved state")
        if ("reference_kl_coef" in state
                and not math.isclose(float(state["reference_kl_coef"]), args.reference_kl_coef)):
            raise SystemExit("resume with the same --reference-kl-coef setting as the saved state")
        if int(state.get("max_screen_regressions", 0)) != args.max_screen_regressions:
            raise SystemExit("resume with the same --max-screen-regressions setting as saved state")
        if int(state.get("rollback_patience", 0)) != args.rollback_patience:
            raise SystemExit("resume with the same --rollback-patience setting as saved state")
        if not math.isclose(float(state.get("screen_lr_decay", 0.5)), args.screen_lr_decay):
            raise SystemExit("resume with the same --screen-lr-decay setting as saved state")
        if not math.isclose(float(state.get("min_learning_rate", 5e-6)), args.min_learning_rate):
            raise SystemExit("resume with the same --min-learning-rate setting as saved state")
        if bool(state.get("paired_fresh_screens", False)) != args.paired_fresh_screens:
            raise SystemExit("resume with the same --paired-fresh-screens setting as saved state")
        if args.rollout_temperature is not None and args.rollout_temperature != state.get("rollout_temperature", 1.0):
            raise SystemExit("resume with the same --rollout-temperature setting as saved state")
        model = PPOModel({name: tensor.numpy() for name, tensor in state["model"].items()}).to(device)
        optimizer = torch.optim.Adam(model.parameters(), lr=3e-4)
        optimizer.load_state_dict(state["optimizer"])
        if "torch_rng_state" in state:
            torch.set_rng_state(state["torch_rng_state"].cpu())
        if device.type == "cuda" and state.get("cuda_rng_state"):
            torch.cuda.set_rng_state_all(state["cuda_rng_state"])
        episodes_done = int(state["episodes_done"])
        opponent_rates = dict(state.get("opponent_rates", {}))
        best_key = tuple(state["best_key"]) if state.get("best_key") is not None else None
        best_episode = int(state.get("best_episode", 0))
        screen_failures = int(state.get("screen_failures", 0))
    else:
        if run_dir.exists() and any(run_dir.iterdir()):
            raise SystemExit(f"run directory is not empty: {run_dir}. Choose another --run-dir or pass --resume.")
        run_dir.mkdir(parents=True, exist_ok=True)
        initial_weights = None
        if args.initial_weights is not None:
            initial_path = args.initial_weights if args.initial_weights.is_absolute() else Path.cwd() / args.initial_weights
            initial_weights = load_weights(initial_path.resolve(), allow_legacy=True)
            if initial_weights is None:
                raise SystemExit(f"invalid or incompatible initial policy weights: {initial_path}")
            print(f"Initializing policy from {initial_path.resolve()}.", flush=True)
        initial_weights = initial_weights or init_weights(args.seed)
        if duel_training:
            save_weights_atomic(run_dir / "release_baseline.npz", initial_weights)
            extra = DUEL_OBS_SIZE - initial_weights["w1"].shape[0]
            initial_weights["w1"] = np.pad(initial_weights["w1"], ((0, extra), (0, 0)))
        if practice is not None and practice.observations.shape[1] != initial_weights["w1"].shape[0]:
            raise SystemExit("practice feature width must match the learner")
        model = PPOModel(initial_weights).to(device)
        optimizer = torch.optim.Adam(model.parameters(), lr=3e-4)
        episodes_done = 0
        opponent_rates = {}
        if args.opponent_prior:
            prior = json.loads(args.opponent_prior.read_text(encoding="utf-8"))
            opponent_rates = {
                row["opponent"]: row["wins"] / row["games"] if args.win_rate_objective
                else (row["wins"] + 2) / (row["games"] + 4)
                for row in prior["results"]
            }
        best_key = None
        best_episode = 0
        screen_failures = 0
        if args.imitation_games:
            expert_pool = [bot for bot in opponents if bot["executable"] != SDK_ROOKIE]
            if args.hybrid and opponent_rates:
                expert_pool = sorted(expert_pool, key=lambda bot: opponent_rates.get(bot["name"], 0.5))
                expert_pool = expert_pool[:max(6, len(expert_pool) // 3)]
            experts = [{"executable": teacher}] if teacher else choose_experts(expert_pool)
            print(
                f"Imitation warmup: {args.imitation_games} games from {len(experts)} historical versions.",
                flush=True,
            )
            demo_observations: list[np.ndarray] = []
            demo_labels: list[int] = []
            for index in range(args.imitation_games):
                expert = experts[index % len(experts)]
                features, labels = collect_demonstration(
                    expert["executable"], args.seed + 50_000_000 + index * 17, index % 2,
                    model.w1.shape[0] == DUEL_OBS_SIZE,
                )
                demo_observations.extend(features)
                demo_labels.extend(labels)
                if (index + 1) % 16 == 0 or index + 1 == args.imitation_games:
                    print(
                        f"  warmup {index + 1}/{args.imitation_games}, "
                        f"collected {len(demo_labels):,} action samples.",
                        flush=True,
                    )
            imitation_loss = fit_imitation(model, demo_observations, demo_labels, device)
            print(f"Imitation warmup complete: samples={len(demo_labels):,}, loss={imitation_loss:.4f}.", flush=True)
            save_weights_atomic(run_dir / "warmstart.npz", model_weights(model))
        if args.practice_warmup:
            practice.warm_start(model, args.practice_warmup)
            save_weights_atomic(run_dir / "warmstart.npz", model_weights(model))

    if args.resume and state.get("reference_model") is not None:
        reference_model = PPOModel(model_weights(model)).to(device)
        reference_model.load_state_dict(state["reference_model"])
    elif duel_training and not args.resume:
        # Regularize against the released policy before the practice warm start.
        reference_model = PPOModel(initial_weights).to(device)
    else:
        reference_model = PPOModel(model_weights(model)).to(device)
    reference_model.eval()
    for parameter in reference_model.parameters():
        parameter.requires_grad_(False)

    gae_lambda = args.gae_lambda
    if gae_lambda is None:
        gae_lambda = state.get("gae_lambda", GAE_LAMBDA)
    screen_games = args.screen_games
    if screen_games is None:
        screen_games = state.get("screen_games", 5 if args.official_score else 1)
    screen_settings = {"maps_per_side": screen_games, "seed": args.seed}
    best_screen = state.get("best_screen")
    weak_opponent_names = sorted(set(args.weak_opponents or state.get("weak_opponent_names") or []))
    opponents_by_name = {opponent["name"]: opponent["executable"] for opponent in opponents}
    if args.win_rate_objective and not args.resume and not weak_opponent_names:
        weak_opponent_names = sorted(
            name for name in opponents_by_name if opponent_rates.get(name, MINIMUM_WIN_TARGET) < MINIMUM_WIN_TARGET
        )
    missing = set(weak_opponent_names) - opponents_by_name.keys()
    if missing:
        raise SystemExit(f"unknown weak opponents: {', '.join(sorted(missing))}")
    weak_pool = []
    if not args.win_rate_objective:
        weak_pool = list(dict.fromkeys(opponents_by_name[name] for name in weak_opponent_names))
    if weak_pool and not self_play_enabled:
        raise SystemExit("--weak-opponents requires archived self-play opponents")
    if args.win_rate_objective:
        self_play_rate = 0.15
        print("Historical opponents: 25% uniform, 50% by deficit to the 50% floor and 25% by deficit to 90%. "
              "Once the floor is met its share moves to the 90% target. "
              "Each opponent is capped at 2.5 times its uniform share.", flush=True)
    elif weak_pool:
        self_play_rate = 0.20
        print(f"Training mix: 20% weak pool, 60% full pool, 20% self-play. "
              f"Weak pool: {', '.join(weak_opponent_names)}.", flush=True)

    rollout_seed = args.rollout_seed if args.rollout_seed is not None else state.get("rollout_seed")
    if rollout_seed is None:
        rollout_seed = args.seed
    rollout_temperature = args.rollout_temperature
    if rollout_temperature is None:
        rollout_temperature = state.get("rollout_temperature", 1.0)
    if args.learning_rate is not None:
        for group in optimizer.param_groups:
            group["lr"] = args.learning_rate
    configured_learning_rate = float(optimizer.param_groups[0]["lr"])
    score_reference = state.get("score_reference")
    if args.reference_run:
        prior = torch.load(args.reference_run / "latest.pt", map_location="cpu", weights_only=False)
        if (not prior.get("official_score") or prior.get("best_screen") != screen_settings
                or prior.get("opponent_names") != opponent_names or not prior.get("best_key")):
            raise SystemExit("reference run must have an official score from the same opponent pool, seed and map count")
        ref_episode = prior["best_episode"]
        ref_score = prior["best_key"][-1]
        if args.reference_episode is not None:
            ref_episode = args.reference_episode
            with (args.reference_run / "progress.jsonl").open(encoding="utf-8") as stream:
                matches = [row for row in map(json.loads, stream)
                           if row.get("type") == "screen_evaluation" and row.get("phase") == "screen"
                           and row["episodes"] == ref_episode and row.get("maps_per_side") == screen_games]
            if not matches:
                raise SystemExit(f"game {ref_episode:,} has no matching reference screen evaluation")
            ref_score = matches[-1]["own_score"]
        score_reference = {"run": args.reference_run.resolve().name, "episode": ref_episode,
                           "score": ref_score, "screen": screen_settings}
    if score_reference and score_reference["screen"] != screen_settings:
        score_reference = None
    reference_score = score_reference["score"] if score_reference else None
    if score_reference:
        print(f"Score reference: {score_reference['run']} game {score_reference['episode']:,}, "
              f"{reference_score:.2f} points/game.", flush=True)
    print(f"PPO from game {episodes_done:,}: GAE lambda={gae_lambda:g} per frame, "
          f"learning_rate={optimizer.param_groups[0]['lr']:g}, rollout_seed={rollout_seed}, "
          f"rollout_temperature={rollout_temperature:g}, "
          f"reference KL coefficient={args.reference_kl_coef:g}, "
          f"screen={screen_games} maps per side and opponent.", flush=True)

    score_weights = state.get("score_opponent_weights") or {}
    score_probabilities = [score_weights[name] for name in opponent_names] if score_weights else None

    stop_training = False

    def save_state():
        save_training_state(
            run_dir, model, optimizer, episodes_done, opponent_names, opponent_rates,
            best_key, best_episode, args.hybrid, args.official_score,
            gae_lambda=gae_lambda, screen_games=screen_games, best_screen=best_screen,
            rollout_seed=rollout_seed, score_reference=score_reference, weak_opponent_names=weak_opponent_names,
            win_bonus_points=args.win_bonus_points, win_rate_objective=args.win_rate_objective,
            score_teacher=practice.signature if practice is not None else None,
            reference_model=reference_model, reference_kl_coef=args.reference_kl_coef,
            score_opponent_weights=score_weights,
            max_screen_regressions=args.max_screen_regressions,
            screen_lr_decay=args.screen_lr_decay,
            min_learning_rate=args.min_learning_rate,
            screen_failures=screen_failures,
            paired_fresh_screens=args.paired_fresh_screens,
            rollout_temperature=rollout_temperature,
            rollback_patience=args.rollback_patience,
        )

    if not args.resume:
        save_state()
    if episodes_done > args.episodes:
        raise SystemExit(
            f"checkpoint already contains {episodes_done} games, above --episodes {args.episodes}; "
            "set a larger total target"
        )
    if args.resume and self_play_enabled:
        saved_snapshots = [path for path in sorted(snapshot_dir.glob("*.npz"))
                           if path.stem.isdecimal() and 0 < int(path.stem) <= episodes_done]
        for path in saved_snapshots[-3:]:
            weights = load_weights(path)
            if weights is not None:
                recent_policies.append((weights, args.hybrid))
    recent = []
    episodes_at_start = episodes_done
    started = time.perf_counter()
    budget_seconds = args.training_hours * 3600 if args.training_hours else math.inf
    deadline = started + budget_seconds
    if args.training_hours:
        print(f"PPO time budget: {args.training_hours:g}h before final evaluation.", flush=True)
    gamma = 1.0 if args.official_score else GAMMA
    games_since_report = 0
    mix_groups = ("below_50", "below_90", "at_90") if args.win_rate_objective else ("weak", "full")
    opponent_mix = dict.fromkeys((*mix_groups, "self_play"), 0)
    losses = []
    next_report = ((episodes_done // args.report_every) + 1) * args.report_every
    next_eval = ((episodes_done // args.eval_every) + 1) * args.eval_every if args.eval_every else math.inf
    last_screen_episode = None

    with tempfile.TemporaryDirectory(prefix="league_opponents_") as archive_root, _worker_pool(args.workers) as executor:
        packaged_policies = [unpack_python_opponent(path, Path(archive_root) / str(index))
                             for index, path in enumerate(sorted(archive_paths))]
        if archive_paths:
            print("Self-play packages: " + ", ".join(path.stem for path in sorted(archive_paths)), flush=True)
        if self_play_enabled:
            print(f"Self-play: {self_play_rate:.0%} of training games against "
                  f"{len(frozen_policies) + len(packaged_policies)} archived versions and recent snapshots.", flush=True)

        baseline_rows = None
        baseline_path = run_dir / "start_screen.json"
        if duel_training and baseline_path.is_file():
            saved_baseline = json.loads(baseline_path.read_text(encoding="utf-8"))
            if saved_baseline["settings"] == screen_settings:
                baseline_rows = saved_baseline["rows"]

        def screen_checkpoint(candidate, *, incumbent=False):
            nonlocal best_key, best_episode, best_screen, last_screen_episode, reference_score, score_reference
            nonlocal baseline_rows, score_weights, score_probabilities
            nonlocal model, optimizer, screen_failures, stop_training
            episode = best_episode if incumbent else episodes_done
            if duel_training and episode == 0:
                candidate = load_weights(run_dir / "release_baseline.npz")
                if candidate is None:
                    raise ValueError("missing release baseline weights")
            if (self_play_enabled or args.win_rate_objective or practice is not None) and not incumbent:
                save_weights_atomic(snapshot_dir / f"{episode:09d}.npz", candidate)
            rows = screen_evaluation(
                candidate, opponents, screen_games, args.seed, episode, run_dir,
                label="screen_incumbent" if incumbent else "screen",
                executor=executor, hybrid=args.hybrid,
                fixed_maps=(args.hybrid or args.official_score) and not args.paired_fresh_screens,
            )
            paired_incumbent_rows = None
            if args.paired_fresh_screens and not incumbent and best_key is not None:
                incumbent_weights = load_weights(run_dir / "best.npz")
                if incumbent_weights is None:
                    raise ValueError("could not reload best.npz for paired fresh-map screening")
                paired_incumbent_rows = screen_evaluation(
                    incumbent_weights, opponents, screen_games, args.seed, episode, run_dir,
                    label="paired_incumbent", executor=executor, hybrid=args.hybrid, fixed_maps=False,
                )
            if duel_training and baseline_rows is None:
                if episode == 0:
                    baseline_rows = rows
                else:
                    baseline = load_weights(run_dir / "release_baseline.npz")
                    if baseline is None:
                        raise ValueError("missing release baseline weights")
                    baseline_rows = screen_evaluation(baseline, opponents, screen_games, args.seed, 0, run_dir,
                                                      "release_baseline", executor, args.hybrid, fixed_maps=True)
                temp = baseline_path.with_suffix(".tmp")
                temp.write_text(json.dumps({"settings": screen_settings, "rows": baseline_rows}), encoding="utf-8")
                temp.replace(baseline_path)
            if opening_names and not incumbent:
                if not args.win_rate_objective:
                    score_weights = score_sampling_weights(rows, opening_names)
                    score_probabilities = [score_weights[name] for name in opponent_names]
                    print("Score training mix: " + ", ".join(
                        f"{name}={score_weights[name]:.1%}" for name in opponent_names
                    ), flush=True)
                if args.score_tempo:
                    opening_rows = [row for row in rows if row["opponent"] in opening_names]
                    duel_rows = [row for row in rows if row["opponent"] not in opening_names]
                    first_hits = sum(row["first_hit_games"] for row in opening_rows)
                    opening_first_hit = sum(row["first_hit_seconds"] * row["first_hit_games"] for row in opening_rows)
                    reload_hits = sum(row["reload_close_hits_taken"] for row in duel_rows)
                    reload_frames = sum(row["reload_close_frames"] for row in duel_rows)
                    print(f"Score drills at {episode:,}: opening first hit={opening_first_hit / max(1, first_hits):.1f}s, "
                          f"opening speed={np.mean([row['own_time'] for row in opening_rows]):.1f}, "
                          f"duel HP={np.mean([row['own_survive'] for row in duel_rows]):.1f}, "
                          f"duel reload hits taken={1000 * reload_hits / max(1, reload_frames):.1f}/1000 close frames.",
                          flush=True)
            comparison_rows = paired_incumbent_rows if paired_incumbent_rows is not None else baseline_rows
            paired_reference_score = (
                float(np.mean([row["own_score"] for row in paired_incumbent_rows]))
                if paired_incumbent_rows is not None else None
            )
            screen_reference_score = paired_reference_score if paired_reference_score is not None else reference_score
            key = record_screen(rows, run_dir, episode, args.hybrid, args.official_score,
                                screen_reference_score, weak_opponent_names, args.win_rate_objective, comparison_rows)
            if practice is not None:
                avg_score = key[-1]
                if episode == 0 and reference_score is None:
                    reference_score = avg_score
                    score_reference = {"run": run_dir.name, "episode": 0, "score": avg_score, "screen": screen_settings}
                # If rescreening an incumbent its weights may differ from the current optimizer model.
                candidate_model = PPOModel(candidate).to(device)
                imitation = practice.validation_loss(candidate_model)
                drive_rate = practice.held_out_drive_rate(candidate_model)
                delta = avg_score - screen_reference_score if screen_reference_score is not None else None
                append_jsonl(run_dir / "progress.jsonl", {
                    "type": "practice_validation", "episodes": episode, "teacher_loss": imitation,
                    "local_score_40": 40 * avg_score, "score_delta_per_game": delta,
                    "held_out_safe_drive_rate": drive_rate,
                })
                comparison = f"vs_reference={40 * delta:+.1f}, " if delta is not None else ""
                print(f"Score screen: local_score_40={40 * avg_score:.1f}, "
                      f"{comparison}held_out_teacher_loss={imitation:.3f}.", flush=True)
                if drive_rate is not None:
                    print(f"Held-out reload frames: {drive_rate:.1%} chose a safe drive at the reference turn.",
                          flush=True)
            improved = incumbent or best_key is None or key > best_key
            sampling_rows = rows
            if paired_incumbent_rows is not None:
                candidate_score = float(np.mean([row["own_score"] for row in rows]))
                regression = score_regression(rows, paired_incumbent_rows)
                comparison_metrics = {}
                win_text = ""
                if args.win_rate_objective:
                    incumbent_metrics = win_rate_summary(paired_incumbent_rows)
                    candidate_metrics = win_rate_summary(rows)
                    incumbent_key = win_rate_key(incumbent_metrics, paired_reference_score)
                    improved = key > incumbent_key
                    decision_objective = "win-rate objective"
                    comparison_metrics = {
                        "candidate_win": candidate_metrics["average_win_rate"],
                        "incumbent_win": incumbent_metrics["average_win_rate"],
                        "candidate_min": candidate_metrics["minimum_win_rate"],
                        "incumbent_min": incumbent_metrics["minimum_win_rate"],
                    }
                    win_text = (f"win {candidate_metrics['average_win_rate']:.1%} vs {incumbent_metrics['average_win_rate']:.1%}, "
                                f"min {candidate_metrics['minimum_win_rate']:.1%} vs {incumbent_metrics['minimum_win_rate']:.1%}, ")
                else:
                    incumbent_key = (float(regression <= 0.0), paired_reference_score)
                    improved = regression <= 0.0 and candidate_score > paired_reference_score
                    decision_objective = "score with component guardrail"
                append_jsonl(run_dir / "progress.jsonl", {
                    "type": "checkpoint_decision", "episodes": episode,
                    "accepted": improved, "candidate_score": candidate_score,
                    "incumbent_score": paired_reference_score,
                    "incumbent_episode": best_episode, **comparison_metrics,
                    "component_regression": regression,
                    "objective": decision_objective,
                    "candidate_key": key,
                    "incumbent_key": incumbent_key,
                })
                print(
                    f"Paired fresh-map comparison at {episode:,}: {win_text}candidate_score={candidate_score:.2f}, "
                    f"incumbent_score={paired_reference_score:.2f} (game {best_episode:,}), "
                    f"objective={decision_objective}, "
                    f"decision={'accepted' if improved else 'rejected'}.",
                    flush=True,
                )
            if improved:
                best_key = key
                best_screen = screen_settings
                if not incumbent:
                    best_episode = episode
                    save_weights_atomic(run_dir / "best.npz", candidate)
                    if screen_failures or args.rollback_patience:
                        for group in optimizer.param_groups:
                            group["lr"] = configured_learning_rate
                    screen_failures = 0
            elif args.max_screen_regressions or args.rollback_patience:
                screen_failures += 1
            restore_after_patience = args.rollback_patience > 0 and screen_failures >= args.rollback_patience
            if not improved and (args.max_screen_regressions or restore_after_patience):
                best_weights = load_weights(run_dir / "best.npz")
                if best_weights is None:
                    raise ValueError("could not reload best.npz after a rejected screen")
                model.load_state_dict(PPOModel(best_weights).state_dict())
                previous_lr = float(optimizer.param_groups[0]["lr"])
                next_lr = min(previous_lr, max(args.min_learning_rate, previous_lr * args.screen_lr_decay))
                optimizer = torch.optim.Adam(model.parameters(), lr=next_lr)
                print(
                    f"Screen rejected at game {episode:,}; restored checkpoint {best_episode:,}, "
                    f"reset Adam, learning_rate={next_lr:g}, "
                    f"consecutive_rejections={screen_failures}/{args.max_screen_regressions or args.rollback_patience}.",
                    flush=True,
                )
                if paired_incumbent_rows is not None:
                    sampling_rows = paired_incumbent_rows
                if opening_names and not args.win_rate_objective and paired_incumbent_rows is not None:
                    score_weights = score_sampling_weights(paired_incumbent_rows, opening_names)
                    score_probabilities = [score_weights[name] for name in opponent_names]
                    print("Restored-policy training mix: " + ", ".join(
                        f"{name}={score_weights[name]:.1%}" for name in opponent_names
                    ), flush=True)
                if restore_after_patience:
                    screen_failures = 0
                elif screen_failures >= args.max_screen_regressions:
                    stop_training = True
                    print("Stopping PPO early after consecutive rejected screens; retaining best.npz.", flush=True)
            if episode == episodes_done:
                for row in sampling_rows:
                    name = row["opponent"]
                    if args.win_rate_objective:
                        rate = row["win_rate"]
                        opponent_rates[name] = (opponent_rates.get(name, rate) + rate) / 2.0
                    else:
                        opponent_rates[name] = (row["wins"] + 2.0) / (row["games"] + 4.0)
                if args.win_rate_objective:
                    probabilities = win_sampling_probabilities(opponent_names, opponent_rates)
                    print("Next opponent mix: " + ", ".join(
                        f"{name}={p:.1%}" for name, p in zip(opponent_names, probabilities)
                    ), flush=True)
                last_screen_episode = episode
            save_state()

        if args.official_score and args.eval_every:
            rescore_best = best_key is not None and best_screen != screen_settings
            if rescore_best:
                incumbent = load_weights(run_dir / "best.npz")
                if incumbent is None:
                    raise SystemExit(f"could not reload best.npz to rescore game {best_episode}")
                screen_checkpoint(incumbent, incumbent=True)
            if best_key is None or (rescore_best and last_screen_episode != episodes_done):
                screen_checkpoint(model_weights(model))
        while episodes_done < args.episodes and time.perf_counter() < deadline and not stop_training:
            count = min(args.batch_games, args.episodes - episodes_done)
            snapshot = model_weights(model)
            sample_rng = np.random.default_rng(rollout_seed + episodes_done * 31 + 5)
            self_play_pool = [*frozen_policies, *packaged_policies, *recent_policies]
            self_share = self_play_rate if self_play_pool else 0.0
            if args.win_rate_objective:
                win_probabilities = win_sampling_probabilities(opponent_names, opponent_rates)
            tasks = []
            for offset in range(count):
                episode_number = episodes_done + offset
                opening_drill = False
                draw = sample_rng.random() if self_play_pool or args.win_rate_objective else 1.0
                if draw < self_share:
                    opponent = self_play_pool[int(sample_rng.integers(len(self_play_pool)))]
                    opponent_mix["self_play"] += 1
                elif weak_pool and draw < self_play_rate + 0.20:
                    opponent = weak_pool[int(sample_rng.integers(len(weak_pool)))]
                    opponent_mix["weak"] += 1
                else:
                    uniform = weak_pool or (practice is not None and not duel_training)
                    if args.win_rate_objective:
                        index = int(sample_rng.choice(len(opponents), p=win_probabilities))
                    elif score_probabilities:
                        index = int(sample_rng.choice(len(opponents), p=score_probabilities))
                    elif uniform:
                        index = int(sample_rng.integers(len(opponents)))
                    else:
                        index = sample_opponent_index(opponents, opponent_rates, sample_rng)
                    name = opponent_names[index]
                    opponent = opponents[index]["executable"]
                    opening_drill = name in opening_names
                    group = "full"
                    if args.win_rate_objective:
                        rate = opponent_rates.get(name, MINIMUM_WIN_TARGET)
                        group = "at_90"
                        if rate < MINIMUM_WIN_TARGET:
                            group = "below_50"
                        elif rate < OVERALL_WIN_TARGET:
                            group = "below_90"
                    opponent_mix[group] += 1
                seed = rollout_seed + 100_000 + episode_number * 9_973
                learner_side = episode_number % 2
                action_seed = rollout_seed + 700_000 + episode_number * 7_919 + learner_side
                tasks.append((snapshot, opponent, seed, learner_side, action_seed, args.hybrid,
                              args.official_score, args.win_bonus_points, args.win_rate_objective,
                              teacher if (episode_number // 2) % 4 == 0 else None, practice is not None,
                              bool(opening_names) and episode_number % 31 == 0,
                              args.score_tempo, opening_drill, rollout_temperature))

            if executor is None:
                batch = [train_episode_worker(task) for task in tasks]
            else:
                batch = list(executor.map(train_episode_worker, tasks, chunksize=1))
            trajectories = [item[0] for item in batch]
            batch_results = [item[1] for item in batch]
            loss = ppo_update(
                model, optimizer, trajectories, device, gamma=gamma, gae_lambda=gae_lambda,
                reference_model=reference_model, reference_kl_coef=args.reference_kl_coef,
                practice=practice,
                teacher_weight=0.15 if args.score_tempo else 0.15 + 0.55 * max(0.0, 1.0 - episodes_done / 8192),
                hybrid=args.hybrid, rollout_temperature=rollout_temperature,
            )
            losses.append(loss)
            recent.extend(batch_results)
            if len(recent) > 1_000:
                del recent[:-1_000]
            episodes_done += count
            games_since_report += count

            now = time.perf_counter()
            should_report = episodes_done >= next_report or episodes_done == args.episodes or now >= deadline
            should_evaluate = args.eval_every and episodes_done >= next_eval
            if should_evaluate:
                candidate = model_weights(model)
                if self_play_enabled:
                    recent_policies = [*recent_policies, (candidate, args.hybrid)][-3:]
                screen_checkpoint(candidate)
                next_eval = (episodes_done // args.eval_every + 1) * args.eval_every

            if should_report:
                window = recent[-min(len(recent), max(games_since_report, 1)):]
                mean = lambda key: float(np.mean([row[key] for row in window])) if window else 0.0
                elapsed = max(now - started, 1e-9)
                completed_this_run = episodes_done - episodes_at_start
                rate = completed_this_run / elapsed
                remaining = max(args.episodes - episodes_done, 0)
                eta_seconds = min(remaining / max(rate, 1e-9), max(0.0, deadline - now))
                estimated_target = episodes_done + round(eta_seconds * rate)
                progress = f"{episodes_done:,}/{args.episodes:,} games ({episodes_done / max(args.episodes, 1):.1%})"
                if args.training_hours:
                    progress = (f"{episodes_done:,} games, {elapsed / 3600:.2f}/{args.training_hours:g}h "
                                f"({min(1, elapsed / budget_seconds):.1%}), projected {estimated_target:,} games")
                eval_text = "not evaluated"
                if best_key is not None:
                    if args.win_rate_objective:
                        _, passed, average, minimum, score = best_key
                        eval_text = (f"best screen avg={average:.1%}, min={minimum:.1%}, "
                                     f"@90={passed}/{len(opponents)}, own_score={score:.2f}/game, "
                                     f"checkpoint_game={best_episode}")
                    elif args.official_score:
                        eval_text = f"best screen own_score={best_key[-1]:.2f}/game, checkpoint_game={best_episode}"
                        if practice is not None:
                            eval_text += f", best_local_score_40={40 * best_key[-1]:.1f}"
                        if reference_score is not None:
                            eval_text += f", reference={reference_score:.2f}, best_vs_reference={best_key[-1] - reference_score:+.2f}"
                    else:
                        eval_text = (f"best screen min={best_key[0]:.1%}, avg={best_key[-1]:.1%}, "
                                     f"checkpoint_game={best_episode}")
                recent_wins = sum(row["win"] for row in window)
                recent_draws = sum(row["draw"] for row in window)
                aim_samples = sum(row["aim_samples"] for row in window)
                aim_error = sum(row["aim_error_deg"] * row["aim_samples"] for row in window) / max(aim_samples, 1)
                distance_samples = sum(row["distance_samples"] for row in window)
                avg_distance = sum(row["distance"] * row["distance_samples"] for row in window) / max(distance_samples, 1)
                first_hits = [row["first_hit_seconds"] for row in window if row["first_hit_seconds"] is not None]
                first_hit = float(np.mean(first_hits)) if first_hits else 0.0
                first_shots = [row["first_shot_seconds"] for row in window if row["first_shot_seconds"] is not None]
                first_shot = float(np.mean(first_shots)) if first_shots else 0.0
                safe_shots = [row["first_safe_shot_seconds"] for row in window if row["first_safe_shot_seconds"] is not None]
                first_safe_shot = float(np.mean(safe_shots)) if safe_shots else None
                safe_shot_text = f"first_safe≈{first_safe_shot:.1f}s " if first_safe_shot is not None else ""
                opponent_first_hits = [
                    row["opp_first_hit_seconds"] for row in window if row["opp_first_hit_seconds"] is not None
                ]
                opponent_first_hit = float(np.mean(opponent_first_hits)) if opponent_first_hits else 0.0
                generation = math.ceil(episodes_done / args.batch_games)
                total_generations = math.ceil(args.episodes / args.batch_games)
                own_means = {name: mean(name) for name in OWN_SCORE_FIELDS}
                damage_taken = mean("damage_received")
                reload_hits = mean("reload_close_hits_taken")
                exchange_text = (f"damage_taken={damage_taken:.1f}HP close_reload_hits_taken={reload_hits:.2f}/game "
                                 if args.score_tempo else "")
                if args.official_score:
                    score_text = " ".join(f"{name}={value:.1f}" for name, value in own_means.items())
                else:
                    score_text = (f"score={mean('score_diff'):+.1f} kill={mean('kill_diff'):+.1f} "
                                  f"damage={mean('damage_diff'):+.1f} hp={mean('survive_diff'):+.1f} "
                                  f"speed={mean('time_diff'):+.1f}")
                line = (
                    f"Training {progress} "
                    f"update={generation}/{total_generations} "
                    f"recent W/D={recent_wins}/{recent_draws} ({recent_wins / max(len(window), 1):.1%}) "
                    f"{score_text} hit={sum(row['hits'] for row in window) / max(sum(row['shots'] for row in window), 1):.1%} "
                    f"aim={aim_error:.1f}deg dist={avg_distance:.1f} "
                    f"{safe_shot_text}first_shot={first_shot:.1f}s first_hit={first_hit:.1f}s opp_first={opponent_first_hit:.1f}s "
                    f"{exchange_text}loss={float(np.mean(losses)) if losses else 0.0:.4f} "
                    f"rate={rate:.2f} games/s ETA={eta_seconds / 3600:.1f}h; {eval_text}"
                )
                print(line, flush=True)
                row = {
                    "episodes": episodes_done,
                    "target": estimated_target if args.training_hours else args.episodes,
                    "win_rate": recent_wins / max(len(window), 1),
                    "draw_rate": recent_draws / max(len(window), 1),
                    **own_means,
                    "score_margin": mean("score_diff"),
                    "kill_margin": mean("kill_diff"),
                    "damage_margin": mean("damage_diff"),
                    "survive_margin": mean("survive_diff"),
                    "time_margin": mean("time_diff"),
                    "hit_rate": sum(item["hits"] for item in window) / max(sum(item["shots"] for item in window), 1),
                    "aim_error_deg": aim_error,
                    "avg_distance": avg_distance,
                    "first_hit_seconds": first_hit,
                    "opp_first_hit_seconds": opponent_first_hit,
                    "loss": float(np.mean(losses)) if losses else 0.0,
                    "games_per_second": rate,
                    "eta_seconds": eta_seconds,
                    "evaluation": eval_text,
                }
                append_csv(
                    run_dir / "progress.csv",
                    ["episodes", "target", "win_rate", "draw_rate", "score_margin", "kill_margin",
                     "damage_margin", "survive_margin", "time_margin", "hit_rate", "aim_error_deg",
                     "avg_distance", "first_hit_seconds", "opp_first_hit_seconds", "loss",
                     "games_per_second", "eta_seconds", "evaluation", *OWN_SCORE_FIELDS],
                    row,
                )
                append_jsonl(run_dir / "progress.jsonl", {
                    "type": "training", "gae_lambda": gae_lambda, "opponent_mix": opponent_mix,
                    "first_shot_seconds": first_shot, "first_safe_shot_seconds": first_safe_shot,
                    "avg_damage_taken": damage_taken, "avg_close_reload_hits_taken": reload_hits, **row,
                })
                save_state()
                opponent_mix = dict.fromkeys(opponent_mix, 0)
                games_since_report = 0
                losses.clear()
                next_report = ((episodes_done // args.report_every) + 1) * args.report_every

        save_state()
        if args.eval_every and (best_key is None or last_screen_episode != episodes_done):
            screen_checkpoint(model_weights(model))

        if args.final_eval_games:
            candidate_path = run_dir / "best.npz"
            if not candidate_path.is_file():
                candidate_path = run_dir / "latest.npz"
            candidate_weights = load_weights(candidate_path)
            if candidate_weights is None:
                raise SystemExit(f"could not reload candidate policy weights from {candidate_path}")
            candidate_episode = best_episode if candidate_path.name == "best.npz" else episodes_done
            result = run_final_evaluation(
                candidate_weights, opponents, args.final_eval_games, args.seed, candidate_episode, run_dir, executor, args.hybrid
            )
            result["checkpoint"] = str(candidate_path)
            (run_dir / "final_evaluation.json").write_text(
                json.dumps(result, indent=2, ensure_ascii=False), encoding="utf-8"
            )
            if args.hybrid and args.eval_every:
                baselines = [("rules_baseline", None)]
                if frozen_policies:
                    baselines.append(("previous_baseline", frozen_policies[0][0]))
                for label, weights in baselines:
                    rows = screen_evaluation(weights, opponents, screen_games, args.seed, 0, run_dir,
                                             label=label, executor=executor, fixed_maps=True)
                    print(f"{label}: avg_win={evaluation_key(rows)[-1]:.1%}, "
                          f"zero_wins={sum(row['wins'] == 0 for row in rows)}.", flush=True)


if __name__ == "__main__":
    main()
