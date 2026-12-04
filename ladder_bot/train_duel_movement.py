# /// script
# dependencies = ["numpy", "scikit-learn"]
# ///
"""Learn close-range tank movement from ladder replays and export a C++ forest."""

import argparse
import math
from collections import Counter
from pathlib import Path

import numpy as np
from sklearn.ensemble import ExtraTreesClassifier
from sklearn.model_selection import GroupKFold

from analyze_ladder_replay import load, zone_radius


def direction(degrees):
    angle = math.radians(degrees)
    return math.cos(angle), math.sin(angle)


def observations(replay, side, *, include_index=False):
    frames = replay["frames"]
    grid = replay["map"]["grid"]
    width, height = replay["map"]["width"], replay["map"]["height"]
    rules = replay["rules"]
    centre = rules["zone"]["x"], rules["zone"]["y"]
    last_foe_shot = -100
    for index, (prev, frame, after) in enumerate(zip(frames, frames[1:], frames[2:]), 1):
        t = frame[0]
        if prev[0] != t - 1 or after[0] != t + 1:
            continue
        me, foe = frame[1 + side], frame[2 - side]
        before, old_foe = prev[1 + side], prev[2 - side]
        nx = after[1 + side]
        if any(shell[4] != side and abs(math.dist(shell[:2], foe[:2]) - 1.7) < 0.025 and
               abs((shell[0] - foe[0]) * shell[3] - (shell[1] - foe[1]) * shell[2]) < 0.025
               for shell in frame[3]):
            last_foe_shot = t
        dx, dy = foe[0] - me[0], foe[1] - me[1]
        gap = math.hypot(dx, dy)
        if t - last_foe_shot >= 15 and gap < 3.0 and before[3] - me[3] > 5.0:
            last_foe_shot = t
        if not (1.15 < gap < 6.4 and nx[4]):
            continue
        dx, dy = dx / gap, dy / gap
        def wall(x, y):
            ix, iy = math.floor(x), math.floor(y)
            return not (0 <= ix < width and 0 <= iy < height) or grid[iy * width + ix] == "1"
        if any(wall(me[0] + k * 0.3 * dx, me[1] + k * 0.3 * dy)
               for k in range(2, math.ceil((gap - 0.3) / 0.3))):
            continue
        hx, hy = direction(me[2])
        ex, ey = direction(foe[2])
        mirror = 1 if hx * dy >= hy * dx else -1
        vx, vy = me[0] - before[0], me[1] - before[1]
        wx, wy = foe[0] - old_foe[0], foe[1] - old_foe[1]
        turn = math.remainder(me[2] - before[2], 360.0) * mirror / 18
        radius = zone_radius(t, rules)
        cx, cy = centre[0] - me[0], centre[1] - me[1]
        arrival, clearance = 10.0, 0.0
        for sx, sy, ux, uy, owner in frame[3]:
            if owner == side:
                continue
            distance = (me[0] - sx) * ux + (me[1] - sy) * uy
            offset = (me[1] - sy) * ux - (me[0] - sx) * uy
            if 0 < distance / 1.2 < arrival and abs(offset) < 1.4:
                arrival, clearance = distance / 1.2, offset * mirror
        features = [gap, hx * dx + hy * dy, (hx * dy - hy * dx) * mirror,
                    ex * dx + ey * dy, (ey * dx - ex * dy) * mirror, vx * hx + vy * hy,
                    (vy * hx - vx * hy) * mirror, wx * dx + wy * dy, (wy * dx - wx * dy) * mirror,
                    turn, math.remainder(foe[2] - old_foe[2], 360.0) * mirror / 18,
                    max(0, me[5] - 1), max(0, 14 - (t - last_foe_shot)), arrival, clearance,
                    min(6.0, radius - math.hypot(cx, cy)), cx * dx + cy * dy, (cy * dx - cx * dy) * mirror]
        for ax, ay in ((hx, hy), (-hx, -hy), (-hy * mirror, hx * mirror), (hy * mirror, -hx * mirror)):
            features.append(next((d for d in (0.5, 1, 1.5, 2.0)
                                  if wall(me[0] + d * ax, me[1] + d * ay)), 2.5))
        axis = direction(nx[2])
        throttle = (nx[0] - me[0]) * axis[0] + (nx[1] - me[1]) * axis[1]
        steer = math.remainder(nx[2] - me[2], 360.0) * mirror / 18
        def action_bin(speed, rotation):
            drive = 0 if speed < -0.085 else 2 if speed > 0.085 else 1
            return 5 * drive + int(np.clip(round(2 * rotation) + 2, 0, 4))
        row = features, action_bin(throttle, steer), action_bin(features[5], turn)
        yield (*row, index) if include_index else row


def fit(x, y, groups, wins):
    frequency = Counter(groups)
    weights = [w / math.sqrt(frequency[g]) for g, w in zip(groups, wins)]
    forest = ExtraTreesClassifier(n_estimators=28, max_depth=12, min_samples_leaf=12,
                                  max_features=0.85, n_jobs=-1, random_state=80)
    return forest.fit(x, y, sample_weight=weights)


def export(model, path):
    nodes, leaves, roots = [], [], []
    for estimator in model.estimators_:
        tree = estimator.tree_
        start = len(nodes)
        roots.append(start)
        for i, feature in enumerate(tree.feature):
            if feature < 0:
                votes = np.zeros(15)
                values = tree.value[i, 0]
                votes[model.classes_] = values * 255 / values.sum()
                nodes.append(f"{{-1,{len(leaves)},0,0}}")
                leaves.append("{" + ",".join(map(str, np.rint(votes).astype(int))) + "}")
            else:
                nodes.append(f"{{{feature},{start + tree.children_left[i]},{start + tree.children_right[i]},{tree.threshold[i]:.8g}}}")
    with path.open("w", encoding="ascii", newline="\n") as out:
        out.write("// Generated by train_duel_movement.py from ranked match replays.\n#pragma once\n")
        out.write("namespace TankTrouble::duel_movement {\nstruct Node { int feature, left, right; double cut; };\n")
        out.write("inline constexpr Node nodes[] = {\n" + ",\n".join(nodes) + "\n};\n")
        out.write("inline constexpr unsigned char votes[][15] = {\n" + ",\n".join(leaves) + "\n};\n")
        out.write("inline constexpr int roots[] = {" + ",".join(map(str, roots)) + "};\n}\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--replays", type=Path, required=True)
    parser.add_argument("--team-id", type=int, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--successful-exchanges", action="store_true",
                        help="Fit movement in ranked replays to exchanges that dealt more projectile hits than they took.")
    args = parser.parse_args()
    rows, labels, persistence, groups, weights = [], [], [], [], []
    source_games = 0
    for file in sorted(args.replays.glob("*.json.gz")):
        replay = load(file)
        ids = [replay["match"][colour]["id"] for colour in ("red", "blue")]
        if args.team_id not in ids or replay["result"]["reason"] == "forfeit":
            continue
        side = 1 - ids.index(args.team_id)
        if args.successful_exchanges and (replay["match"].get("kind") != "ladder" or ids[side] is None):
            continue
        source_games += 1
        if args.successful_exchanges:
            balance = [0]
            for frame in replay["frames"]:
                gain = sum(1 if event[1] != side else -1 for event in frame[4] if event[0] == "hit")
                balance.append(balance[-1] + gain)
        for features, action, previous, index in observations(replay, side, include_index=True):
            weight = 1.35 if replay["result"]["winner"] == side else 1.0
            if args.successful_exchanges:
                # The frame at index is already observed when the action is selected.
                stop = min(len(balance) - 1, index + 18)
                net_hits = balance[stop] - balance[index + 1]
                if net_hits <= 0:
                    continue
                weight *= min(net_hits, 2)
            rows.append(features)
            labels.append(action)
            persistence.append(previous)
            groups.append(ids[side])
            weights.append(weight)
    x, y, groups, weights = map(np.asarray, (rows, labels, groups, weights))
    previous = np.asarray(persistence)
    if args.successful_exchanges:
        print(f"{len(x)} actions from favorable exchanges in {source_games} ranked games, "
              f"{len(set(groups))} distinct opponents.", flush=True)
        export(fit(x, y, groups, weights), args.output)
        return
    predicted = np.zeros_like(y)
    for train, test in GroupKFold(n_splits=5).split(x, y, groups):
        model = fit(x[train], y[train], groups[train], weights[train])
        predicted[test] = model.predict(x[test])
    print(f"{len(x)} action samples from {len(set(groups))} opponents.")
    for target, name in ((y, "all"), (previous, "changed")):
        mask = np.ones(len(y), dtype=bool) if name == "all" else y != target
        print(f"{name}: held-out movement agreement {(predicted[mask] == y[mask]).mean():.1%}, "
              f"repeat last action {(previous[mask] == y[mask]).mean():.1%}, samples {mask.sum()}")
    export(fit(x, y, groups, weights), args.output)


if __name__ == "__main__":
    main()
