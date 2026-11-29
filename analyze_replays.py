"""线上回放统计：对比不同版本的我方表现。

用法：python analyze_replays.py results/online/replays/10417.json.gz ...
      python analyze_replays.py --dir results/online/replays --min-id 10800
"""

import argparse
import glob
import gzip
import json
import math
import os
import statistics as st
from pathlib import Path

BINS = (0, 4, 6, 8, 10, 12, 99)


def bin_of(d):
    return next(i for i in range(len(BINS) - 1) if d < BINS[i + 1])


def analyze(paths):
    games = wins = 0
    shots = {"us": 0, "boss": 0}
    hits = {"us": 0, "boss": 0}
    simulated_hits = {"us": 0, "boss": 0}
    by_dist = {k: [[0, 0] for _ in BINS[:-1]] for k in shots}
    perp, radial = [], []
    for path in paths:
        data = json.load(gzip.open(path))
        us = 1 if data["match"]["red"]["bot"] else 0
        boss = 1 - us
        frames = data["frames"]
        F = {f[0]: f for f in frames}
        width, height = data["map"]["width"], data["map"]["height"]
        grid = data["map"]["grid"]
        result = data["result"]
        games += 1
        wins += result["winner"] == us
        for key, side in (("us", us), ("boss", boss)):
            shots[key] += result["stats"][side]["shots"]
            hits[key] += result["stats"][side]["hits"]
        for f in frames:
            t = f[0]
            for e in f[4]:
                if e[0] != "fire":
                    continue
                shooter = e[1]
                target = 1 - shooter
                me, enemy = F[t][1 + shooter], F[t][1 + target]
                d = math.hypot(enemy[0] - me[0], enemy[1] - me[1])
                angle = math.radians(me[2])
                dx, dy = math.cos(angle), math.sin(angle)
                expected_x, expected_y = e[2] + dx * 1.2, e[3] + dy * 1.2
                spawned = [shell for shell in f[3] if shell[4] == shooter]
                if spawned:
                    shell = min(spawned, key=lambda item: math.hypot(
                        item[0] - expected_x, item[1] - expected_y
                    ))
                    if math.hypot(shell[0] - expected_x, shell[1] - expected_y) < 0.05:
                        dx, dy = shell[2], shell[3]
                sx, sy = e[2], e[3]
                did_hit = False
                blocked = False
                for offset in range(31):
                    snapshot = F.get(t + offset)
                    if snapshot is None:
                        break
                    target_tank = snapshot[1 + target]
                    hit_events = [event for event in snapshot[4]
                                  if event[0] == "hit" and event[1] == target]
                    if not target_tank[4] and not hit_events:
                        break
                    for _ in range(6):
                        sx += dx * 0.2
                        sy += dy * 0.2
                        nearest_x = round(sx)
                        if abs(sx - nearest_x) < 1e-9:
                            cx = nearest_x if nearest_x < width / 2 else nearest_x - 1
                        else:
                            cx = math.floor(sx)
                        cy = math.floor(sy)
                        if cx < 0 or cy < 0 or cx >= width or cy >= height or grid[cy * width + cx] == "1":
                            blocked = True
                            break
                        matches_hit_event = any(
                            (sx - event[2]) ** 2 + (sy - event[3]) ** 2 <= 0.08 ** 2
                            for event in hit_events
                        )
                        if matches_hit_event or (
                            target_tank[4]
                            and (sx - target_tank[0]) ** 2 + (sy - target_tank[1]) ** 2 <= 0.42 ** 2
                        ):
                            did_hit = True
                            break
                    if did_hit or blocked:
                        break
                key = "us" if shooter == us else "boss"
                cell = by_dist[key][bin_of(d)]
                cell[0] += 1
                cell[1] += did_hit
                simulated_hits[key] += did_hit
                if shooter == boss:
                    for k in range(1, 9):
                        if t + k - 1 not in F or t + k not in F:
                            break
                        a, b = F[t + k - 1][1 + us], F[t + k][1 + us]
                        q = F[t][1 + boss]
                        ang = math.atan2(b[1] - q[1], b[0] - q[0])
                        vx, vy = (b[0] - a[0]) * 10, (b[1] - a[1]) * 10
                        perp.append(abs(vx * math.sin(ang) - vy * math.cos(ang)))
                        radial.append(abs(vx * math.cos(ang) + vy * math.sin(ang)))
    print(f"对局 {games}，胜 {wins}（{wins / max(1, games):.0%}）")
    for key in shots:
        print(f"{key} 命中 {hits[key]}/{shots[key]} = {hits[key] / max(1, shots[key]):.1%}")
        print(f"   回放弹道复算命中 {simulated_hits[key]}/{shots[key]}")
        print("   按距离:", [(f"{BINS[i]}-{BINS[i + 1]}", c[0], round(c[1] / max(1, c[0]), 2))
                         for i, c in enumerate(by_dist[key])])
    if perp:
        print(f"Boss 炮弹飞行时我方横向速度中位 {st.median(perp):.2f}，纵向 {st.median(radial):.2f}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("files", nargs="*")
    default_replay_dir = Path(__file__).resolve().parent / "results" / "online" / "replays"
    parser.add_argument("--dir", default=str(default_replay_dir))
    parser.add_argument("--min-id", type=int, default=0)
    args = parser.parse_args()
    paths = args.files or [
        p for p in sorted(glob.glob(os.path.join(args.dir, "*.json.gz")))
        if int(os.path.basename(p).split(".")[0]) >= args.min_id
    ]
    if not paths:
        raise SystemExit("没有找到回放文件")
    analyze(paths)


if __name__ == "__main__":
    main()
