# /// script
# dependencies = ["numpy==2.3.2", "scikit-learn==1.7.1"]
# ///
"""Retrain MotionForecast.h from completed ladder replays and hold out opponents."""

from __future__ import annotations

import argparse
import collections
import math
import re
import sys
from pathlib import Path

import numpy as np
from sklearn.ensemble import ExtraTreesRegressor
from sklearn.model_selection import GroupKFold

from analyze_ladder_replay import load


TREE_COUNT = 24
TREE_DEPTH = 14
MIN_LEAF = 24
FOLDS = 5
FRAME_STRIDE = 3
TEAM_RULE_VERSION = "2.7-prelim"


def unit(degrees: float) -> tuple[float, float]:
    angle = math.radians(degrees)
    return math.cos(angle), -math.sin(angle)


def dot(a: tuple[float, float], b: tuple[float, float]) -> float:
    return a[0] * b[0] + a[1] * b[1]


def cross(a: tuple[float, float], b: tuple[float, float]) -> float:
    return a[0] * b[1] - a[1] * b[0]


def extract_game(replay: dict, team_id: int, target_id: int | None = None) -> tuple[np.ndarray, np.ndarray, int] | None:
    match = replay["match"]
    if (match.get("kind") != "ladder" or
            replay["rules"].get("version") != TEAM_RULE_VERSION or
            replay["result"].get("reason") == "forfeit"):
        return None

    sides = [int(match[color]["id"]) if match[color].get("id") is not None else None
             for color in ("red", "blue")]
    capture = replay.get("watch_capture", {})
    ranked_at_start = capture.get("ranked_at_start", [])
    if target_id is None and ranked_at_start:
        target_id = int(min(ranked_at_start, key=lambda row: int(row["rank"]))["team_id"])
    if target_id is not None:
        if target_id not in sides:
            return None
        side = 1 - sides.index(target_id)
    elif team_id in sides:
        side = sides.index(team_id)
    else:
        return None
    frames = replay["frames"]
    width = int(replay["map"]["width"])
    height = int(replay["map"]["height"])
    grid = replay["map"]["grid"]
    rows: list[list[float]] = []
    targets: list[list[float]] = []
    enemy_shot_frame = -100
    self_shot_frame = -100
    for index in range(len(frames)):
        frame = frames[index]
        tick = int(frame[0])
        me = frame[1 + side]
        enemy = frame[2 - side]
        # After a gap allow the shot-history features (up to 20 ticks) to warm
        # up on observed frames instead of guessing the time of a missed shot.
        if index == 0 or frames[index - 1][0] != tick - 1:
            history_ready = tick + 20 if tick > 0 else tick
            enemy_shot_frame = self_shot_frame = -100
        enemy_angle = -float(enemy[2])
        axis = unit(enemy_angle)
        own_angle = -float(me[2])
        us = unit(own_angle)
        view = (float(me[0]) - float(enemy[0]), float(me[1]) - float(enemy[1]))
        gap = math.hypot(*view)
        if gap < 0.001:
            continue
        sign = 1.0 if cross(axis, view) >= 0 else -1.0

        for shell in frame[3]:
            if int(shell[4]) != 1 - side:
                continue
            direction = (float(shell[2]), float(shell[3]))
            from_enemy = (float(shell[0]) - float(enemy[0]),
                          float(shell[1]) - float(enemy[1]))
            along = dot(from_enemy, direction)
            if (abs(along - 1.7) < 0.025 and
                    abs(cross(from_enemy, direction)) < 0.025):
                enemy_shot_frame = tick
                break

        if index > 0 and frames[index - 1][0] == tick - 1:
            previous_me = frames[index - 1][1 + side]
            previous_enemy = frames[index - 1][2 - side]
            took_damage = float(previous_me[3]) - float(me[3]) > 5.0
            if took_damage and tick - enemy_shot_frame >= 15 and gap < 3.0:
                enemy_shot_frame = tick

        if float(me[5]) / 10.0 > 1.4:
            self_shot_frame = tick

        if not (float(me[4]) and float(enemy[4]) and 0.001 <= gap < 10.0):
            continue
        if index == 0 or tick < history_ready or frames[index - 1][0] != tick - 1:
            continue

        previous_me = frames[index - 1][1 + side]
        previous_enemy = frames[index - 1][2 - side]
        velocity = (float(enemy[0]) - float(previous_enemy[0]),
                    float(enemy[1]) - float(previous_enemy[1]))
        own_velocity = (float(me[0]) - float(previous_me[0]),
                        float(me[1]) - float(previous_me[1]))
        enemy_turn = math.remainder(-float(enemy[2]) + float(previous_enemy[2]), 360.0)
        projectiles = []
        for shell in frame[3]:
            if int(shell[4]) == side:
                projectiles.append((float(shell[0]), float(shell[1]),
                                    (float(shell[2]), float(shell[3]))))

        arrival, shell_side, shell_direction = 20.0, 2.0, 0.0
        for x, y, direction in projectiles:
            relative = (float(enemy[0]) - x, float(enemy[1]) - y)
            along = dot(relative, direction)
            lateral = cross(direction, relative)
            if along < 0.0 or abs(lateral) > 1.1 or along / 1.2 >= arrival:
                continue
            arrival = along / 1.2
            shell_side = lateral * sign
            shell_direction = cross(axis, direction) * sign

        features = [
            gap,
            dot(axis, view) / gap,
            cross(axis, view) * sign / gap,
            dot(axis, us),
            cross(axis, us) * sign,
            dot(axis, velocity),
            cross(axis, velocity) * sign,
            dot(axis, own_velocity),
            cross(axis, own_velocity) * sign,
            -enemy_turn * sign / 18.0,
            min(15, max(0, 15 - (tick - enemy_shot_frame))) / 15.0,
            min(20, tick - self_shot_frame) / 15.0,
            arrival,
            shell_side,
            shell_direction,
        ]
        for angle in (0.0, 45.0, -45.0, 90.0, -90.0, 180.0):
            direction = unit(enemy_angle - angle * sign)
            blocked = 2.0
            for distance in (0.5, 1.0, 1.5):
                x = float(enemy[0]) + distance * direction[0]
                y = float(enemy[1]) + distance * direction[1]
                column, row = math.floor(x), math.floor(y)
                if (column < 0 or row < 0 or column >= width or row >= height or
                        grid[row * width + column] == "1"):
                    blocked = distance
                    break
            features.append(blocked)

        future_positions = []
        for step in range(1, 5):
            future_index = index + step
            if future_index >= len(frames) or frames[future_index][0] != tick + step:
                future_positions = []
                break
            future = frames[future_index][2 - side]
            if not float(future[4]):
                future_positions = []
                break
            future_positions.append((float(future[0]), float(future[1])))
        if len(future_positions) != 4:
            continue

        if tick % FRAME_STRIDE != int(match["id"]) % FRAME_STRIDE:
            continue

        target: list[float] = []
        origin = (float(enemy[0]), float(enemy[1]))
        for future in future_positions:
            displacement = (future[0] - origin[0], future[1] - origin[1])
            target.extend((dot(axis, displacement), cross(axis, displacement) * sign))
        rows.append(features)
        targets.append(target)

    if not rows:
        return None
    return np.asarray(rows, dtype=np.float32), np.asarray(targets, dtype=np.float32), sides[1 - side]


def load_old_forest(path: Path) -> tuple[list[tuple[int, int, int, float]], np.ndarray, list[int]]:
    source = path.read_text(encoding="utf-8")
    node_start = source.index("static constexpr ForecastNode forecastNodes[] = {")
    node_end = source.index("\n};", node_start)
    node_text = source[node_start:node_end]
    node_pattern = re.compile(
        r"\{\s*(-?\d+)\s*,\s*(-?\d+)\s*,\s*(-?\d+)\s*,\s*([+\-0-9.eE]+)\s*\}"
    )
    nodes = [(int(a), int(b), int(c), float(d)) for a, b, c, d in node_pattern.findall(node_text)]

    roots_text = re.search(r"forecastRoots\[\]\s*=\s*\{(.*?)\};", source, re.S)
    if roots_text is None:
        raise ValueError(f"Could not read forecast roots from {path}")
    roots = [int(item) for item in roots_text.group(1).split(",") if item.strip()]

    leaves_start = source.index("static constexpr float forecastLeaves[][8]={")
    leaves_end = source.index("\n};", leaves_start)
    leaf_rows = re.findall(r"\{([^{}]+)\}", source[leaves_start:leaves_end])
    leaves = np.asarray([[float(item.strip().removesuffix("f")) for item in row.split(",")]
                         for row in leaf_rows], dtype=np.float32)
    if leaves.shape[1] != 8 or not roots or not nodes:
        raise ValueError(f"Could not parse the existing MotionForecast forest in {path}")
    return nodes, leaves, roots


def predict_old(x: np.ndarray, forest) -> np.ndarray:
    nodes, leaves, roots = forest
    predictions = np.zeros((len(x), 8), dtype=np.float32)
    indices = np.arange(len(x))
    for root in roots:
        pending = [(root, indices)]
        while pending:
            node_index, sample_indices = pending.pop()
            if not sample_indices.size:
                continue
            feature, left, right, threshold = nodes[node_index]
            if feature < 0:
                predictions[sample_indices] += leaves[left]
                continue
            go_left = x[sample_indices, feature] <= threshold
            pending.append((right, sample_indices[~go_left]))
            pending.append((left, sample_indices[go_left]))
    predictions /= len(roots)
    return predictions


def scores(predicted: np.ndarray, target: np.ndarray, gap: np.ndarray) -> dict:
    result = {}
    bands = {
        "0-3": (gap >= 0.001) & (gap < 3.0),
        "3-5": (gap >= 3.0) & (gap < 5.0),
        "5-8": (gap >= 5.0) & (gap < 8.0),
        "8-10": (gap >= 8.0) & (gap < 10.0),
    }
    for band_name, band in {"all": np.ones(len(gap), dtype=bool), **bands}.items():
        if not np.any(band):
            continue
        horizon_scores = []
        for step in range(4):
            delta = predicted[band, step * 2:step * 2 + 2] - target[band, step * 2:step * 2 + 2]
            distance = np.linalg.norm(delta, axis=1)
            horizon_scores.append({
                "mean_error": float(distance.mean()),
                "rmse": float(np.sqrt(np.mean(distance * distance))),
                "within_hit_radius": float(np.mean(distance <= 0.42)),
            })
        result[band_name] = horizon_scores
    return result


def report_scores(label: str, result: dict, count: int) -> None:
    print(f"{label}, {count:,} opponent-held-out states", flush=True)
    print("  range   horizon   mean error   RMSE    within 0.42 cells", flush=True)
    for band in ("all", "0-3", "3-5", "5-8", "8-10"):
        for step, row in enumerate(result.get(band, []), 1):
            print(f"  {band:<7} +{step:<7} {row['mean_error']:>9.4f}  "
                  f"{row['rmse']:>8.4f}      {row['within_hit_radius']:>7.1%}", flush=True)


def export(model, path: Path) -> tuple[int, int]:
    nodes: list[str] = []
    leaves: list[str] = []
    roots: list[int] = []
    for estimator in model.estimators_:
        tree = estimator.tree_
        start = len(nodes)
        roots.append(start)
        for index, feature in enumerate(tree.feature):
            if feature >= 0:
                # With float32 inputs, the largest float32 <= the fitted double
                # threshold makes the same split as scikit-learn.
                threshold = np.float32(tree.threshold[index])
                if float(threshold) > tree.threshold[index]:
                    threshold = np.nextafter(threshold, np.float32(-np.inf))
                nodes.append(
                    f"{{{int(feature)},{start + int(tree.children_left[index])},"
                    f"{start + int(tree.children_right[index])},{threshold:.9g}}}"
                )
            else:
                values = tree.value[index, :, 0]
                if len(values) != 8:
                    raise ValueError(f"Expected four two-dimensional forecasts, got {len(values)} values")
                leaves.append("{" + ",".join(f"{value:.9g}" for value in values) + "}")
                nodes.append(f"{{-1,{len(leaves) - 1},0,0}}")

    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8", newline="\n") as output:
        output.write("// Trained on current-version ladder replays, held out by opponent.\n#pragma once\n")
        output.write("struct ForecastNode { int feature, left, right; float threshold; };\n")
        output.write("static constexpr ForecastNode forecastNodes[] = {\n")
        output.write(",\n".join(nodes) + "\n};\n")
        output.write("static constexpr int forecastRoots[]={" + ",".join(map(str, roots)) + "};\n")
        output.write("static constexpr float forecastLeaves[][8]={\n")
        output.write(",\n".join(leaves) + "\n};\n")
    return len(nodes), len(leaves)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--replays", type=Path, nargs="+", required=True)
    parser.add_argument("--team-id", type=int, required=True)
    parser.add_argument("--baseline", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=2)
    args = parser.parse_args()

    replay_paths = sorted({path for directory in args.replays for path in directory.glob("*.json.gz")})
    feature_chunks = []
    target_chunks = []
    opponent_chunks = []
    series_chunks = []
    game_count = 0
    live_games = live_rows = 0
    rule_counts = collections.Counter()
    for replay_path in replay_paths:
        replay = load(replay_path)
        rule_counts[replay["rules"].get("version", "unknown")] += 1
        ranked = replay.get("watch_capture", {}).get("ranked_at_start", [])
        targets_to_follow = sorted({int(row["team_id"]) for row in ranked}) or [None]
        match = replay["match"]
        series_id = int(match.get("series") or -int(match["id"]))
        used = False
        for target_id in targets_to_follow:
            extracted = extract_game(replay, args.team_id, target_id)
            if extracted is None:
                continue
            features, targets, opponent = extracted
            feature_chunks.append(features)
            target_chunks.append(targets)
            opponent_chunks.append(np.full(len(features), opponent, dtype=np.int32))
            series_chunks.append(np.full(len(features), series_id, dtype=np.int64))
            if ranked:
                live_rows += len(features)
            used = True
        if used:
            game_count += 1
            live_games += bool(ranked)

    if not feature_chunks:
        raise RuntimeError(f"No {TEAM_RULE_VERSION} ladder samples found for team {args.team_id}")
    x = np.concatenate(feature_chunks)
    y = np.concatenate(target_chunks)
    groups = np.concatenate(opponent_chunks)
    series = np.concatenate(series_chunks)
    gap = x[:, 0]
    unique_opponents = np.unique(groups)
    if len(unique_opponents) < FOLDS:
        raise RuntimeError(f"Need at least {FOLDS} different opponents, found {len(unique_opponents)}")

    print(f"Loaded {len(replay_paths):,} replays, {game_count:,} completed {TEAM_RULE_VERSION} ladder games.", flush=True)
    print(f"Training rows={len(x):,}, opponents={len(unique_opponents)}, feature version={x.shape[1]}.", flush=True)
    print(f"Live capture contribution: {live_games:,} games, {live_rows:,} target states.", flush=True)
    print(f"Replay rule versions found={dict(rule_counts)}.", flush=True)

    old_forest = load_old_forest(args.baseline)
    predictions = {"existing": np.empty_like(y), "updated": np.empty_like(y)}
    opponent_counts = collections.Counter(groups.tolist())
    splitter = GroupKFold(n_splits=FOLDS)
    for fold, (train_indices, test_indices) in enumerate(splitter.split(x, y, groups), 1):
        # Both perspectives from a live series must stay out of the training
        # fold when either perspective from that series is in the test set.
        train_indices = train_indices[~np.isin(series[train_indices], np.unique(series[test_indices]))]
        train_groups = groups[train_indices]
        train_counts = collections.Counter(train_groups.tolist())
        weights = np.asarray([1.0 / math.sqrt(train_counts[int(group)]) for group in train_groups],
                             dtype=np.float32)
        model = ExtraTreesRegressor(
            n_estimators=TREE_COUNT,
            max_depth=TREE_DEPTH,
            min_samples_leaf=MIN_LEAF,
            max_features=0.85,
            n_jobs=max(1, args.jobs),
            random_state=20261203 + fold,
        )
        model.fit(x[train_indices], y[train_indices], sample_weight=weights)
        predictions["existing"][test_indices] = predict_old(x[test_indices], old_forest)
        predictions["updated"][test_indices] = model.predict(x[test_indices])
        heldout = sorted(set(groups[test_indices].tolist()))
        print(f"Completed fold {fold}/{FOLDS}, held out {len(heldout)} opponents.", flush=True)

    old_scores = scores(predictions["existing"], y, gap)
    new_scores = scores(predictions["updated"], y, gap)
    report_scores("Existing MotionForecast.h", old_scores, len(x))
    report_scores("Ladder-trained candidate, five-fold opponent holdout", new_scores, len(x))

    model = ExtraTreesRegressor(
        n_estimators=TREE_COUNT,
        max_depth=TREE_DEPTH,
        min_samples_leaf=MIN_LEAF,
        max_features=0.85,
        n_jobs=max(1, args.jobs),
        random_state=20261203,
    ).fit(x, y, sample_weight=np.asarray(
        [1.0 / math.sqrt(opponent_counts[int(group)]) for group in groups], dtype=np.float32))
    temporary = args.output.with_suffix(args.output.suffix + ".tmp")
    counts, leaf_count = export(model, temporary)
    check = x[np.linspace(0, len(x) - 1, min(512, len(x)), dtype=int)]
    np.testing.assert_allclose(predict_old(check, load_old_forest(temporary)), model.predict(check),
                               rtol=1e-5, atol=1e-6)
    temporary.replace(args.output)
    print(f"Exported {TREE_COUNT} trees, {counts:,} nodes, {leaf_count:,} leaves to {args.output}.", flush=True)


if __name__ == "__main__":
    main()
