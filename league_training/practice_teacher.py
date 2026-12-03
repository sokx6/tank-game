"""Label the team's practice-room observations with its own high-scoring teacher."""

import argparse
import hashlib
import json
import math
import os
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np
from seedcup.game.engine import Game, Shell
from seedcup.game.maps import GameMap, cell_x, generate_map
from seedcup.game.replay import load
from seedcup.game.rules import RELOAD_TICKS

from league_training.build_opponents import compile_opponents
from rl_policy import ACTIONS, FORWARD_VALUES, TURN_VALUES
from tactical_bot import HIT_RADIUS, MUZZLE, SHELL_STEP, TURN_STEP, TacticalBot
from league_training.policy import DuelHistory, action_label, close_exchange, encode_for_side, track_enemy_motion
from league_training.official_targets import TARGETS
from league_training.replay_movement import duel_manoeuvres, opening_action, safe_drives
from league_training.train import HERE, OpponentProcess, _match_info, collect_demonstration


TIERS = ("入门", "基础", "进阶", "终极")


def recorded_release(physics, obs, side, label, future):
    """Keep the teacher's movement and firing intent. Use the smallest accurate nearby turn."""
    me, enemy = obs["self"], obs["enemy"]
    forward, teacher_turn, _ = ACTIONS[label]
    mirror = -1 if side else 1
    target = (enemy["x"], enemy["y"])
    candidates = sorted(range(len(TURN_VALUES)), key=lambda i: abs(TURN_VALUES[i] - teacher_turn))
    for index in candidates:
        turn = TURN_VALUES[index]
        if abs(turn - teacher_turn) > 0.40001:
            break
        heading = me["heading"] + mirror * turn * TURN_STEP
        x, y = physics.advance(me["x"], me["y"], heading, forward, target)
        nx, ny = future[0][:2]
        if (x - nx) ** 2 + (y - ny) ** 2 < 0.76 ** 2:
            x, y = me["x"], me["y"]
        angle = math.radians(heading)
        dx, dy = math.cos(angle), math.sin(angle)
        sx, sy = x + MUZZLE * dx, y + MUZZLE * dy
        blocked = False
        for tank in future:
            for _ in range(6):
                sx += dx * SHELL_STEP
                sy += dy * SHELL_STEP
                if physics.is_wall(cell_x(sx), math.floor(sy)):
                    blocked = True
                    break
                if (sx - tank[0]) ** 2 + (sy - tank[1]) ** 2 <= (HIT_RADIUS - 0.02) ** 2:
                    return label + (index - (label // 2) % len(TURN_VALUES)) * 2
            if blocked:
                break
    return label


def label_match(job):
    path, executable, team_id, duel_control, replay_aim, replay_movement, replay_duel = job
    replay = load(path)
    match = replay["match"]
    sides = [match["red"], match["blue"]]
    side = next((i for i, player in enumerate(sides) if player.get("id") == team_id), None)
    if match["kind"] != "room" or side is None or not sides[1 - side].get("bot"):
        return None
    tier = next((i for i, name in enumerate(TIERS) if sides[1 - side]["name"].startswith(name)), None)
    if tier is None:
        return None
    game_map = GameMap.from_dict(replay["map"] | {"seed": 0})
    game = Game(game_map)
    grid = game_map.rows()
    oriented = grid if side == 0 else [row[::-1] for row in grid]
    map_key = hashlib.sha256(game_map.grid).hexdigest()
    teacher = OpponentProcess(executable)
    teacher.start(side, game_map, grid)
    features, actions = [], []
    track = None
    duel = DuelHistory() if duel_control else None
    physics = TacticalBot() if replay_aim or replay_movement else None
    if physics:
        physics.on_match_start(_match_info(0, game_map, grid))
    checked = corrected = 0
    frames = replay["frames"]
    drive_masks = np.zeros((len(frames) - 1, len(FORWARD_VALUES)), dtype=bool)
    openings = np.zeros(len(frames) - 1, dtype=bool)
    duel_moves = np.zeros((len(frames) - 1, len(FORWARD_VALUES) * len(TURN_VALUES)), dtype=bool) if replay_duel else None
    score = replay["result"]["scores"][side]
    speed_goal = TARGETS[("rookie", "mid", "strong", "boss")[tier]][4] / 10
    opening = (replay_movement and tier < 2 and score["kill"] == 50
               and score["survive"] == 100 and score["time"] >= speed_goal)
    try:
        for i, frame in enumerate(frames[:-1]):
            game.tick, red, blue, shells = frame[:4]
            for tank, snapshot in zip(game.tanks, (red, blue)):
                tank.x, tank.y, tank.h, tank.hp = snapshot[:4]
                tank.alive, tank.reload, tank.still, tank.repairing = (
                    bool(snapshot[4]), snapshot[5], snapshot[6], bool(snapshot[7])
                )
            game.shells = [Shell(i, owner, x, y, dx, dy) for i, (x, y, dx, dy, owner) in enumerate(shells)]
            # Game.observe exposes only the learner's own reload state. Compact replays
            # don't record the collision flag or last command, so leave these at defaults.
            obs = game.observe(side)
            tracked, track = track_enemy_motion(obs, track)
            features.append(encode_for_side(tracked, grid, side, oriented, duel))
            label = action_label(teacher.decide(obs), side)
            if opening:
                opening = not any(event[:2] == ["hit", 1 - side] for event in frame[4])
                if opening:
                    observed = opening_action(physics, obs, side, frames[i + 1])
                    if observed is not None:
                        label = observed
                        openings[i] = True
            if replay_aim and label % 2 and obs["self"]["reload"] <= 0.1 and close_exchange(obs):
                future = [f[2 - side] for f in frames[i + 1:i + 7]]
                checked += 1
                adjusted = recorded_release(physics, obs, side, label, future)
                corrected += adjusted != label
                label = adjusted
            if replay_movement and obs["self"]["reload"] > 0.1:
                mask = safe_drives(physics, obs, side, label, frames[i + 1:i + 5])
                if mask is not None:
                    drive_masks[i] = mask
            if replay_duel and tier >= 2 and close_exchange(obs):
                # A reply can arrive just after our own shot. Include the
                # entire reload and the flight of our next round in its label.
                mask = duel_manoeuvres(game, side, label, frame, frames[i + 1:i + RELOAD_TICKS + 5])
                if mask is not None:
                    duel_moves[i] = mask
            actions.append(label)
    finally:
        teacher.close()
    return (match["id"], map_key, tier, np.asarray(features, dtype=np.float32),
            np.asarray(actions, dtype=np.int64), checked, corrected, drive_masks, openings, duel_moves)


def rookie_opening(job):
    executable, seed, side = job
    obs, actions = collect_demonstration(executable, seed, side, True, opening_time_target=TARGETS["rookie"][4] / 10)
    if not actions:
        return None
    key = hashlib.sha256(generate_map(seed).grid).hexdigest()
    return (-(seed * 2 + side + 1), key, 0, np.asarray(obs, dtype=np.float32), np.asarray(actions, dtype=np.int64),
            0, 0, np.zeros((len(actions), len(FORWARD_VALUES)), dtype=bool), np.ones(len(actions), dtype=bool), None)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--replays", type=Path, action="append", required=True)
    parser.add_argument("--teacher", type=Path, required=True)
    parser.add_argument("--team-id", type=int, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--workers", type=int, default=8)
    parser.add_argument("--duel-control", action="store_true", help="label observations for direct close combat")
    parser.add_argument("--replay-aim", action="store_true", help="correct near release labels using real future positions")
    parser.add_argument("--replay-movement", action="store_true",
                        help="label shell-safe drives during reload and actions from full-HP fast openings")
    parser.add_argument("--replay-duel", action="store_true",
                        help="test joint drive and turn in SDK rollouts through the next shot")
    parser.add_argument("--opening-maps", type=int, default=0, help="additional side-swapped V112/SDK rookie maps")
    args = parser.parse_args()
    if args.opening_maps < 0 or (args.opening_maps and not (args.duel_control and args.replay_movement)):
        parser.error("opening-maps must be non-negative and requires duel-control and replay-movement when enabled")
    if args.replay_duel and not (args.duel_control and args.replay_movement):
        parser.error("replay-duel requires duel-control and replay-movement")
    executable = compile_opponents([args.teacher], "g++", HERE / ".cache" / "opponents")[0]["executable"]
    paths = sorted({path.name: path for folder in args.replays for path in folder.glob("*.json.gz")}.values())
    records = {}
    with ProcessPoolExecutor(max_workers=args.workers) as pool:
        jobs = ((path, executable, args.team_id, args.duel_control, args.replay_aim, args.replay_movement, args.replay_duel)
                for path in paths)
        for i, record in enumerate(pool.map(label_match, jobs), 1):
            if record is not None and len(record[4]):
                records.setdefault(record[0], record)
            if i % 50 == 0 or i == len(paths):
                print(f"Teacher labelled practice replays {i}/{len(paths)}.", flush=True)
        online_matches = len(records)
        jobs = ((executable, 341_219_000 + i, side) for i in range(args.opening_maps) for side in (0, 1))
        for record in pool.map(rookie_opening, jobs):
            if record is not None:
                records[record[0]] = record
        if args.opening_maps:
            print(f"Additional SDK rookie openings: {len(records) - online_matches}/{2 * args.opening_maps} "
                  "games met the full-HP speed target.", flush=True)
    # Hold out complete maps across all tiers. Include at least one map from each
    # tier while retaining examples from every tier for training.
    tier_maps = [{r[1] for r in records.values() if r[2] == tier} for tier in range(len(TIERS))]
    split_groups = tier_maps.copy()
    if args.replay_movement:
        for tier in (0, 1):
            fast_maps = {r[1] for r in records.values() if r[2] == tier and r[8].any()}
            if len(fast_maps) >= 2:
                split_groups.append(fast_maps)
        online_rookie = {r[1] for r in records.values() if r[0] >= 0 and r[2] == 0}
        if args.opening_maps and len(online_rookie) >= 2:
            split_groups.append(online_rookie)
    if args.replay_duel:
        duel_maps = {row[1] for row in records.values() if row[9] is not None and row[9].any()}
        if len(duel_maps) >= 2:
            split_groups.append(duel_maps)
    held_out = set()
    for maps in sorted(split_groups, key=len):
        if len(maps) < 2:
            raise ValueError("need at least two practice maps per tier")
        for key in sorted(maps):
            if len(held_out & maps) >= max(1, len(maps) // 8):
                break
            if all(group - held_out - {key} for group in split_groups):
                held_out.add(key)
    if not all(group & held_out for group in split_groups):
        raise ValueError("could not reserve a practice map in every tier")
    rows = list(records.values())
    features = np.concatenate([r[3] for r in rows])
    labels = np.concatenate([r[4] for r in rows])
    tiers = np.concatenate([np.full(len(r[4]), r[2], dtype=np.uint8) for r in rows])
    validation = np.concatenate([np.full(len(r[4]), r[1] in held_out, dtype=bool) for r in rows])
    map_ids = np.concatenate([np.full(len(r[4]), bytes.fromhex(r[1]), dtype="S32") for r in rows])
    extra = {}
    if args.replay_movement:
        extra = {"safe_drives": np.concatenate([r[7] for r in rows]),
                 "fast_openings": np.concatenate([r[8] for r in rows])}
        relevant = extra["safe_drives"].any(axis=1)
        for i, tier_name in enumerate(TIERS):
            train = (tiers == i) & ~validation
            valid = (tiers == i) & validation
            print(f"{tier_name}: dodge train/held-out={(train & relevant).sum()}/{(valid & relevant).sum()}, "
                  f"fast opening train/held-out={(train & extra['fast_openings']).sum()}/"
                  f"{(valid & extra['fast_openings']).sum()}.", flush=True)
    if args.replay_duel:
        masks = np.concatenate([
            row[9] if row[9] is not None else np.zeros((len(row[4]), len(FORWARD_VALUES) * len(TURN_VALUES)), dtype=bool)
            for row in rows
        ])
        extra["duel_moves"] = masks
        labelled = masks.any(axis=1)
        print(f"Joint combat moves: {(labelled & ~validation).sum():,} training and "
              f"{(labelled & validation).sum():,} held-out frames.", flush=True)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    tmp = args.output.with_suffix(".tmp")
    with tmp.open("wb") as stream:
        np.savez_compressed(stream, observations=features, actions=labels, tiers=tiers, validation=validation,
                            map_ids=map_ids, teacher_sha256=hashlib.sha256(args.teacher.read_bytes()).hexdigest(), **extra)
    os.replace(tmp, args.output)
    counts = {tier: int((tiers == i).sum()) for i, tier in enumerate(TIERS)}
    if args.replay_aim:
        train = [r for r in rows if r[1] not in held_out]
        print(f"Trace-checked close releases: {sum(r[5] for r in rows):,}; "
              f"corrected {sum(r[6] for r in rows):,}, including {sum(r[6] for r in train):,} on training maps.",
              flush=True)
    print(f"Practice data: {online_matches} online matches, {len(rows) - online_matches} SDK openings, {len(features):,} frames, "
          f"{validation.sum():,} held out on {len(held_out)} maps. {json.dumps(counts, ensure_ascii=False)}", flush=True)


if __name__ == "__main__":
    main()
