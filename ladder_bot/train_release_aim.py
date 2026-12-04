# /// script
# dependencies = ["numpy", "scikit-learn"]
# ///
"""Fit near-range aim to observed ladder dodges at the moment of release."""

import argparse
import math
from collections import Counter
from pathlib import Path

import numpy as np
from sklearn.ensemble import ExtraTreesRegressor
from sklearn.model_selection import GroupKFold

from analyze_ladder_replay import center_line_open, load


OFFSETS = np.arange(-6, 7) * 0.14


def samples(replay, team_id):
    match = replay["match"]
    ids = [match[key]["id"] for key in ("red", "blue")]
    if match.get("kind") != "ladder" or team_id not in ids or replay["result"]["reason"] == "forfeit":
        return
    side = ids.index(team_id)
    frames = replay["frames"]
    enemy_shot = -100
    for index in range(3, len(frames)-1):
        frame = frames[index]
        t = frame[0]
        me, enemy = frame[1+side], frame[2-side]
        old_me, old_enemy = frames[index-1][1+side], frames[index-1][2-side]
        if any(shell[4] != side and
               abs((shell[0]-enemy[0])*shell[2]+(shell[1]-enemy[1])*shell[3]-1.7) < 0.025 and
               abs((shell[0]-enemy[0])*shell[3]-(shell[1]-enemy[1])*shell[2]) < 0.025
               for shell in frame[3]):
            enemy_shot = t
        dx, dy = enemy[0]-me[0], enemy[1]-me[1]
        gap = math.hypot(dx, dy)
        if old_me[3]-me[3] > 5 and gap < 3 and t-enemy_shot >= 15:
            enemy_shot = t
        release = frames[index+1]
        if not (1.7 < gap < 5.0 and release[0] == t+1 and
                any(e[:2] == ["fire", side] for e in release[4]) and
                center_line_open(me, enemy, replay["map"])):
            continue
        ax, ay = dx/gap, dy/gap
        sx, sy = -ay, ax
        heading = math.radians(enemy[2])
        ex, ey = math.cos(heading), math.sin(heading)
        mirror = 1 if ex*sx+ey*sy >= 0 else -1
        vx, vy = enemy[0]-old_enemy[0], enemy[1]-old_enemy[1]
        earlier = frames[index-3][2-side]
        radial = vx*ax+vy*ay
        flight = max(1, min(5, math.ceil((gap-0.5-0.12)/(1.2-radial))))
        if index+flight >= len(frames) or frames[index+flight][0] != t+flight:
            continue
        shooter = math.radians(me[2])
        features = [gap, radial, (vx*sx+vy*sy)*mirror, vx*ex+vy*ey,
                    (enemy[0]-earlier[0])*ex/3+(enemy[1]-earlier[1])*ey/3,
                    ex*ax+ey*ay, (ex*sx+ey*sy)*mirror,
                    math.remainder(enemy[2]-old_enemy[2],360)*mirror/18,
                    min(16, t-enemy_shot), (me[0]-old_me[0])*ax+(me[1]-old_me[1])*ay,
                    math.cos(shooter)*ax+math.sin(shooter)*ay, flight]
        after = frames[index+flight][2-side]
        offset = ((after[0]-enemy[0])*sx+(after[1]-enemy[1])*sy)*mirror
        actual = release[1+side]
        angle = math.radians(actual[2])
        rx, ry = math.cos(angle), math.sin(angle)
        denominator = rx*ax+ry*ay
        if denominator <= 0.5:
            continue
        along = (enemy[0]-actual[0])*ax + (enemy[1]-actual[1])*ay
        observed_aim = ((actual[0]-me[0])*sx+(actual[1]-me[1])*sy +
                        along*(rx*sx+ry*sy)/denominator)*mirror
        yield features, offset, observed_aim, ids[1-side]


def fit(x, payoff, opponents):
    counts = Counter(opponents)
    forest = ExtraTreesRegressor(n_estimators=24, max_depth=10, min_samples_leaf=9,
                                 max_features=0.85, n_jobs=4, random_state=62)
    return forest.fit(x, payoff, sample_weight=[1/math.sqrt(counts[g]) for g in opponents])


def export(model, output):
    nodes, leaves, roots = [], [], []
    for estimator in model.estimators_:
        tree = estimator.tree_
        start = len(nodes)
        roots.append(start)
        for i, feature in enumerate(tree.feature):
            if feature >= 0:
                nodes.append(f"{{{feature},{start+tree.children_left[i]},{start+tree.children_right[i]},{tree.threshold[i]:.8f}f}}")
            else:
                nodes.append(f"{{-1,{len(leaves)},0,0}}")
                votes = np.round(tree.value[i].ravel()*255).astype(int)
                leaves.append("{" + ",".join(map(str,votes)) + "}")
    output.write_text("// Fit to confirmed shot frames in our ladder replays.\n#pragma once\n" +
        "namespace ReleaseAim {\nstruct Node { int feature, left, right; float cut; };\n" +
        "inline constexpr Node nodes[]={\n" + ",\n".join(nodes) + "\n};\n" +
        "inline constexpr unsigned char leaves[][13]={\n" + ",\n".join(leaves) + "\n};\n" +
        "inline constexpr int roots[]={" + ",".join(map(str,roots)) + "};\n}\n", encoding="utf-8")


def main():
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument("--replays", type=Path, required=True)
    args.add_argument("--team-id", type=int, required=True)
    args.add_argument("--output", type=Path, required=True)
    options = args.parse_args()
    rows = [row for path in sorted(options.replays.glob("*.json.gz"))
            for row in samples(load(path), options.team_id)]
    x, offsets, original, opponents = map(np.asarray, zip(*rows))
    errors = abs(offsets[:,None]-OFFSETS)
    payoff = np.clip((0.42-errors)/0.15, 0, 1)
    predictions = np.zeros_like(payoff)
    for train, test in GroupKFold(n_splits=5).split(x, groups=opponents):
        predictions[test] = fit(x[train], payoff[train], opponents[train]).predict(x[test])
    best = np.argmax(predictions-0.015*abs(OFFSETS), axis=1)
    for lo, hi in ((1.7,3), (3,4), (4,5)):
        mask = (x[:,0]>=lo) & (x[:,0]<hi)
        print(f"{lo}-{hi} cells, {mask.sum()} releases: held-out lateral coverage "
              f"{(errors[np.arange(len(x)),best][mask]<=0.42).mean():.1%}, "
              f"original aim {(abs(original-offsets)[mask]<=0.42).mean():.1%}")
    print(f"{len(rows)} actual shots, {len(set(opponents))} distinct opponents.", flush=True)
    export(fit(x, payoff, opponents), options.output)


if __name__ == "__main__":
    main()
