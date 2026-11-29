"""Summarize authenticated ladder replays with an explicit team identity.

The public replay payload marks both ladder participants as ``bot: false``.
The team id is therefore the only reliable way to select our side.
"""

from __future__ import annotations

import argparse
import gzip
import json
import math
from pathlib import Path
from typing import Any


SUBSTEPS = 6


def load(path: Path) -> dict[str, Any]:
    data = path.read_bytes()
    return json.loads(gzip.decompress(data) if data.startswith(b"\x1f\x8b") else data)


def zone_radius(frame: int, rules: dict[str, Any]) -> float:
    zone = rules["zone"]
    elapsed = frame / rules["tick_hz"]
    fraction = max(0.0, min(1.0, (elapsed - zone["shrink_start"]) /
                            (zone["shrink_end"] - zone["shrink_start"])))
    return zone["start_radius"] + fraction * (zone["final_radius"] - zone["start_radius"])


def distance(a: list[float], b: list[float]) -> float:
    return math.hypot(a[0] - b[0], a[1] - b[1])


def cell_x(x: float, width: int) -> int:
    edge = round(x)
    if abs(x - edge) < 1e-9:
        return edge if edge < width / 2.0 else edge - 1
    return math.floor(x)


def shot_hit(
    data: dict[str, Any],
    frames: dict[int, list[Any]],
    tick: int,
    shooter: int,
    target: int,
    event: list[Any],
) -> tuple[bool, float, float, int | None]:
    """Match recorded impact events to a shot and estimate clearance for misses."""
    width = int(data["map"]["width"])
    height = int(data["map"]["height"])
    grid = data["map"]["grid"]
    current = frames[tick]
    shooter_pose = current[1 + shooter]
    angle = math.radians(shooter_pose[2])
    direction = [math.cos(angle), math.sin(angle)]
    step = data["rules"]["shell_speed"] / data["rules"]["tick_hz"] / SUBSTEPS
    x, y = float(event[2]), float(event[3])
    nearest = float("inf")
    nearest_lateral = 0.0
    hit_tick = None
    # A rounded muzzle or heading can place the reconstructed path on the
    # wrong side of a grid boundary. Server hit events settle attribution.
    for offset in range(35):
        snapshot = frames.get(tick + offset)
        if snapshot is None:
            break
        for impact in snapshot[4]:
            if impact[0] != "hit" or int(impact[1]) != target:
                continue
            dx, dy = impact[2] - x, impact[3] - y
            travel = dx * direction[0] + dy * direction[1]
            lateral = dx * direction[1] - dy * direction[0]
            # The replay impact is recorded on the collision boundary and its
            # position is rounded. It can lie between projectile substeps or
            # almost exactly at either end of this frame's travel.
            frame_start = offset * SUBSTEPS * step
            frame_end = (offset + 1) * SUBSTEPS * step
            if frame_start - 0.04 <= travel <= frame_end + 0.04 and abs(lateral) < 0.07:
                hit_tick = tick + offset
                break
        if hit_tick is not None:
            break
    for offset in range(35):
        snapshot = frames.get(tick + offset)
        if snapshot is None:
            break
        target_pose = snapshot[1 + target]
        if not target_pose[4] and tick + offset != hit_tick:
            break
        for _ in range(SUBSTEPS):
            x += direction[0] * step
            y += direction[1] * step
            col = cell_x(x, width)
            row = math.floor(y)
            if col < 0 or row < 0 or col >= width or row >= height or grid[row * width + col] == "1":
                return hit_tick is not None, nearest, nearest_lateral, hit_tick
            gap = distance([x, y], target_pose)
            if gap < nearest:
                nearest = gap
                nearest_lateral = (target_pose[0] - x) * direction[1] - (target_pose[1] - y) * direction[0]
            if tick + offset == hit_tick and gap <= data["rules"]["hit_radius"] + 0.02:
                return True, nearest, nearest_lateral, tick + offset
    return hit_tick is not None, nearest, nearest_lateral, hit_tick


def summarize(path: Path, team_id: int) -> dict[str, Any]:
    data = load(path)
    match = data["match"]
    sides = [match["red"], match["blue"]]
    own_side = next((i for i, side in enumerate(sides) if side["id"] is not None and int(side["id"]) == team_id), None)
    if own_side is None:
        raise ValueError(f"team {team_id} is not present in {path}")
    enemy_side = 1 - own_side
    frames = {frame[0]: frame for frame in data["frames"]}
    bins = [(0.0, 3.0), (3.0, 4.0), (4.0, 5.0), (5.0, 7.0), (7.0, 99.0)]
    distance_stats = [[0, 0] for _ in bins]
    zone_stats = {"safe": [0, 0], "edge": [0, 0], "outside": [0, 0]}
    rules = data["rules"]
    zone = rules["zone"]
    shot_details: list[dict[str, Any]] = []
    first_hit = None
    last_hit = None
    own_damage = float(data["result"]["stats"][own_side]["damage"])
    own_stats = data["result"]["stats"][own_side]
    enemy_stats = data["result"]["stats"][enemy_side]
    for frame in data["frames"]:
        tick = frame[0]
        own = frame[1 + own_side]
        enemy = frame[1 + enemy_side]
        events = frame[4]
        for event in events:
            if event[0] != "fire" or int(event[1]) != own_side:
                continue
            gap = distance(own, enemy)
            bin_index = next(i for i, (lo, hi) in enumerate(bins) if lo <= gap < hi)
            distance_stats[bin_index][0] += 1
            hit, nearest, lateral_error, hit_tick = shot_hit(data, frames, tick, own_side, enemy_side, event)
            distance_stats[bin_index][1] += int(hit)
            if hit:
                first_hit = tick if first_hit is None else first_hit
                last_hit = tick
            margin = zone_radius(tick, rules) - math.hypot(own[0] - zone["x"], own[1] - zone["y"])
            zone_key = "safe" if margin >= 1.0 else "edge" if margin >= 0.0 else "outside"
            zone_stats[zone_key][0] += 1
            zone_stats[zone_key][1] += int(hit)
            previous = frames.get(tick - 1)
            enemy_velocity = [0.0, 0.0]
            if previous is not None:
                previous_enemy = previous[1 + enemy_side]
                enemy_velocity = [enemy[0] - previous_enemy[0],
                                  enemy[1] - previous_enemy[1]]
            shot_details.append({
                "tick": tick,
                "range": gap,
                "hit": hit,
                "enemy_velocity": enemy_velocity,
                "enemy_heading": enemy[2],
                "own_heading": own[2],
                "zone_margin": margin,
                "nearest": nearest,
                "lateral_error": lateral_error,
                "hit_tick": hit_tick,
            })
    own_hp = float(frames[max(frames)][1 + own_side][3])
    return {
        "match_id": int(match["id"]),
        "game": int(match.get("game", -1)),
        "opponent": sides[enemy_side]["name"],
        "own_side": "red" if own_side == 0 else "blue",
        "winner": data["result"].get("winner_side"),
        "ticks": int(data["result"].get("ticks", max(frames))),
        "damage": own_damage,
        "hp": own_hp,
        "shots": int(own_stats["shots"]),
        "hits": int(own_stats["hits"]),
        "enemy_damage": float(enemy_stats["damage"]),
        "enemy_shots": int(enemy_stats["shots"]),
        "enemy_hits": int(enemy_stats["hits"]),
        "zone_damage": float(own_stats.get("zone_damage", 0)),
        "first_hit_tick": first_hit,
        "last_hit_tick": last_hit,
        "distance": distance_stats,
        "zone": zone_stats,
        "shots_detail": shot_details,
    }


def print_summary(rows: list[dict[str, Any]], details: bool) -> None:
    print(f"games={len(rows)} wins={sum(row['winner'] == row['own_side'] for row in rows)}")
    total_shots = sum(row["shots"] for row in rows)
    total_hits = sum(row["hits"] for row in rows)
    print(f"shots={total_shots} hits={total_hits} accuracy={total_hits / max(1, total_shots):.1%}")
    enemy_shots = sum(row["enemy_shots"] for row in rows)
    enemy_hits = sum(row["enemy_hits"] for row in rows)
    print(f"enemy_shots={enemy_shots} enemy_hits={enemy_hits} enemy_accuracy={enemy_hits / max(1, enemy_shots):.1%} "
          f"zone_damage={sum(row['zone_damage'] for row in rows):.1f}")
    for row in rows:
        print(
            f"match={row['match_id']} game={row['game']} result={row['winner']} "
            f"damage={row['damage']:.1f} enemy_damage={row['enemy_damage']:.1f} "
            f"hp={row['hp']:.1f} shots={row['shots']} hits={row['hits']} "
            f"first_hit={row['first_hit_tick']} last_hit={row['last_hit_tick']}"
        )
        labels = ("0-3", "3-4", "4-5", "5-7", "7+")
        print("  distance=" + ", ".join(
            f"{label}:{hits}/{shots}={hits / max(1, shots):.1%}"
            for label, (shots, hits) in zip(labels, row["distance"])
        ))
        print("  zone=" + ", ".join(
            f"{key}:{hits}/{shots}={hits / max(1, shots):.1%}"
            for key, (shots, hits) in row["zone"].items()
        ))
        attributed = sum(hits for _, hits in row["distance"])
        if attributed != row["hits"]:
            print(f"  attributed_hits={attributed} recorded_hits={row['hits']}")
        if details:
            for shot in row["shots_detail"]:
                velocity = shot["enemy_velocity"]
                print(
                    f"  shot tick={shot['tick']} range={shot['range']:.2f} "
                    f"{'HIT' if shot['hit'] else 'MISS'} "
                    f"nearest={shot['nearest']:.2f} "
                    f"lateral={shot['lateral_error']:.2f} "
                    f"enemy_v=({velocity[0]:.2f},{velocity[1]:.2f}) "
                    f"enemy_angle={shot['enemy_heading']:.1f} own_angle={shot['own_heading']:.1f} "
                    f"zone_margin={shot['zone_margin']:.2f}"
                )


def center_line_open(a: list[float], b: list[float], game_map: dict[str, Any]) -> bool:
    """Check the line between the two tank centers against closed wall cells."""
    width = game_map["width"]
    dx, dy = b[0] - a[0], b[1] - a[1]
    for y in range(math.floor(min(a[1], b[1])), math.floor(max(a[1], b[1])) + 1):
        for x in range(math.floor(min(a[0], b[0])), math.floor(max(a[0], b[0])) + 1):
            if game_map["grid"][y * width + x] != "1":
                continue
            enter, leave = 0.0, 1.0
            for start, delta, low in ((a[0], dx, x), (a[1], dy, y)):
                if abs(delta) < 1e-10:
                    if not low <= start <= low + 1:
                        enter = 2.0
                    continue
                near, far = sorted(((low - start) / delta, (low + 1 - start) / delta))
                enter, leave = max(enter, near), min(leave, far)
            if enter <= leave:
                return False
    return True


def print_close_duel(paths: list[Path], team_id: int) -> None:
    labels = ("<2", "2-2.5", "2.5-3", "3-4")
    # shots, hits, loaded with a clear center line, outside one turn's aim
    totals = [[[0] * 4 for _ in labels] for _ in range(2)]
    for path in paths:
        replay = load(path)
        participants = [replay["match"][side]["id"] for side in ("red", "blue")]
        ours = participants.index(team_id)
        frames = {f[0]: f for f in replay["frames"]}
        rules = replay["rules"]
        max_turn = rules["turn_rate"] / rules["tick_hz"]
        for frame in frames.values():
            tick = frame[0]
            gap = distance(frame[1], frame[2])
            if gap >= 4.0:
                continue
            band = sum(gap >= threshold for threshold in (2.0, 2.5, 3.0))
            visible = center_line_open(frame[1], frame[2], replay["map"])
            for side in (0, 1):
                values = totals[int(side != ours)][band]
                tank, opponent = frame[1 + side], frame[2 - side]
                for event in frame[4]:
                    if event[:2] == ["fire", side]:
                        values[0] += 1
                        values[1] += shot_hit(replay, frames, tick, side, 1-side, event)[0]
                if tank[5] > 1 or tick + 1 not in frames or not visible:
                    continue
                values[2] += 1
                angle = math.degrees(math.atan2(opponent[1] - tank[1], opponent[0] - tank[0]))
                angular_radius = math.degrees(math.asin(min(1.0, rules["hit_radius"] / max(gap, 1e-9))))
                values[3] += abs(math.remainder(angle - tank[2], 360)) > max_turn + angular_radius
    print("range     team hits/shots   opponent hits/shots   team outside-turn/loaded   opponent outside-turn/loaded")
    for rows in totals:
        rows.append([sum(row[n] for row in rows[:3]) for n in range(4)])
    for label, own, other in zip((*labels, "<3 all"), *totals):
        print(f"{label:8}  {own[1]}/{own[0]:<13}  {other[1]}/{other[0]:<18}  "
              f"{own[3]}/{own[2]:<23}  {other[3]}/{other[2]}")


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("paths", nargs="+", type=Path)
    parser.add_argument("--team-id", type=int, required=True)
    parser.add_argument("--details", action="store_true")
    parser.add_argument("--close-duel", action="store_true",
                        help="Compare both teams at the same range, including lost aiming time")
    args = parser.parse_args()
    if args.close_duel:
        print_close_duel(args.paths, args.team_id)
        return
    print_summary([summarize(path, args.team_id) for path in args.paths], args.details)


if __name__ == "__main__":
    main()
