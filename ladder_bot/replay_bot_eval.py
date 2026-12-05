"""Replay a recorded match through a native bot and score hypothetical shots."""

from __future__ import annotations

import argparse
import json
import math
import subprocess
import sys
from pathlib import Path
from typing import Any

competition_sdk = Path(__file__).resolve().parents[1] / ".local" / "seedcup-0.4.5-py3-none-any.whl"
if competition_sdk.is_file():
    sys.path.insert(0, str(competition_sdk))
from seedcup.game import engine
from seedcup.game.engine import Game
from seedcup.game.maps import GameMap

from analyze_ladder_replay import SUBSTEPS, cell_x, load, zone_radius


def tank_json(tank: list[float], tick_hz: int) -> dict[str, Any]:
    return {
        "x": tank[0],
        "y": tank[1],
        "heading": tank[2],
        "hp": tank[3],
        "alive": bool(tank[4]),
        "reload": tank[5] / tick_hz,
    }


def firing_pose(
    game: Game, rules: dict[str, Any], own: list[float], enemy: list[float],
    next_enemy: list[float], action: dict[str, Any],
) -> tuple[float, float, float]:
    """Apply the candidate action for one frame from the observed position."""
    x, y = own[:2]
    tick_hz = rules["tick_hz"]
    angle = math.radians(own[2] + action["turn"] * rules["turn_rate"] / tick_hz)
    advance = action["forward"] * rules["speed"] / tick_hz
    nx, ny = x + advance * math.cos(angle), y + advance * math.sin(angle)
    if rules.get("version", "").startswith("2.7") and hasattr(engine, "segment_distance_sq"):
        for px, py in ((nx, ny), (nx, y), (x, ny)):
            if not game._free(px, py, start=(x, y)):
                continue
            if enemy[4] and engine.segment_distance_sq(
                x - enemy[0], y - enemy[1], px - next_enemy[0], py - next_enemy[1], 0, 0
            ) < (2 * rules["radius"]) ** 2 - engine.WALL_EPS:
                break
            return px, py, angle
        return x, y, angle
    other = game.tanks[1]
    other.x, other.y, other.alive = enemy[0], enemy[1], bool(enemy[4])
    for px, py in ((nx, ny), (nx, y), (x, ny)):
        if game._free(px, py, other):
            if next_enemy[4] and math.hypot(px - next_enemy[0], py - next_enemy[1]) < 2 * rules["radius"]:
                break
            return px, py, angle
    return x, y, angle


def hypothetical_hit(
    game_map: GameMap,
    rules: dict[str, Any],
    frames: dict[int, list[Any]],
    tick: int,
    enemy_side: int,
    pose: tuple[float, float, float],
) -> tuple[bool, float]:
    x, y, angle = pose
    direction = [math.cos(angle), math.sin(angle)]
    continuous = rules.get("version", "").startswith("2.7") and hasattr(engine, "wall_contact")
    if continuous and engine.wall_contact(game_map, x, y, *direction, rules["muzzle_offset"]) is not None:
        return False, float("inf")
    x += rules["muzzle_offset"] * direction[0]
    y += rules["muzzle_offset"] * direction[1]
    step = rules["shell_speed"] / rules["tick_hz"] / SUBSTEPS
    nearest = float("inf")
    for offset in range(35):
        target_frame = frames.get(tick + offset)
        if target_frame is None:
            break
        target = target_frame[1 + enemy_side]
        if not target[4] and not any(event[0] == "hit" and event[1] == enemy_side for event in target_frame[4]):
            break
        if continuous:
            travel = step * SUBSTEPS
            wall = engine.wall_contact(game_map, x, y, *direction, travel)
            end = travel if wall is None else wall
            projection = (target[0] - x) * direction[0] + (target[1] - y) * direction[1]
            along = max(0.0, min(end, projection))
            nearest = min(nearest, math.hypot(x + along * direction[0] - target[0],
                                              y + along * direction[1] - target[1]))
            hit = engine.ray_circle(x, y, *direction, *target[:2], rules["hit_radius"])
            if wall is not None and wall <= hit + engine.WALL_EPS:
                return False, nearest
            if hit <= travel + engine.WALL_EPS:
                return True, nearest
            x += travel * direction[0]
            y += travel * direction[1]
            continue
        for _ in range(SUBSTEPS):
            x += step * direction[0]
            y += step * direction[1]
            if game_map.is_wall(cell_x(x, rules["map"]["width"]), math.floor(y)):
                return False, nearest
            gap = math.hypot(x - target[0], y - target[1])
            nearest = min(nearest, gap)
            if gap <= rules["hit_radius"]:
                return True, nearest
    return False, nearest


def evaluate(executable: Path, replay: dict[str, Any], own_side: int, details: bool,
             omit_match_metadata: bool = False) -> dict[str, list[int]]:
    frames = {frame[0]: frame for frame in replay["frames"]}
    game_map = GameMap.from_dict(replay["map"])
    game = Game(game_map)
    rules = replay["rules"]
    tick_hz = rules["tick_hz"]
    zone = rules["zone"]
    start = {
        "type": "match_start",
        "kind": replay["match"].get("kind"),
        "opponent": replay["match"][("blue", "red")[own_side]].get("name"),
        "map": {
            "width": replay["map"]["width"],
            "height": replay["map"]["height"],
            "grid": game_map.rows(),
        },
    }
    if omit_match_metadata:
        start.pop("kind", None)
        start.pop("opponent", None)
    process = subprocess.Popen(
        [str(executable)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
        text=True, encoding="utf-8", bufsize=1,
    )
    next_shot_tick = 0
    reload_ticks = round(rules["reload_seconds"] * tick_hz)
    enemy_side = 1 - own_side
    by_distance: dict[str, list[int]] = {key: [0, 0] for key in ("0-3", "3-4", "4-5", "5-7", "7+")}
    try:
        assert process.stdin is not None and process.stdout is not None
        process.stdin.write(json.dumps(start, separators=(",", ":")) + "\n")
        process.stdin.flush()
        for frame in replay["frames"]:
            tick = frame[0]
            next_frame = frames.get(tick + 1)
            if next_frame is None:
                continue
            own = frame[1 + own_side]
            enemy = frame[1 + enemy_side]
            shells = [
                {"x": shell[0], "y": shell[1], "dx": shell[2], "dy": shell[3],
                 "mine": int(shell[4]) == own_side}
                for shell in frame[3]
            ]
            enemy_observation = tank_json(enemy, tick_hz)
            enemy_observation.pop("reload")
            message = {
                "type": "obs",
                "frame": tick,
                "self": tank_json(own, tick_hz),
                "enemy": enemy_observation,
                "zone": {"x": zone["x"], "y": zone["y"], "radius": zone_radius(tick, rules)},
                "shells": shells,
            }
            process.stdin.write(json.dumps(message, separators=(",", ":")) + "\n")
            process.stdin.flush()
            action = json.loads(process.stdout.readline())
            if not action.get("fire") or own[5] > 1 or tick < next_shot_tick:
                continue
            next_shot_tick = tick + reload_ticks
            firing_enemy = next_frame[1 + enemy_side]
            pose = firing_pose(game, rules, own, enemy, firing_enemy, action)
            gap = math.hypot(pose[0] - firing_enemy[0], pose[1] - firing_enemy[1])
            label = "0-3" if gap < 3 else "3-4" if gap < 4 else "4-5" if gap < 5 else "5-7" if gap < 7 else "7+"
            bucket = by_distance[label]
            bucket[0] += 1
            hit, nearest = hypothetical_hit(game_map, rules, frames, tick + 1, enemy_side, pose)
            bucket[1] += int(hit)
            if details:
                print(f"tick={tick + 1} range={gap:.2f} {'HIT' if hit else 'MISS'} nearest={nearest:.2f}")
        process.stdin.write('{"type":"match_end"}\n')
        process.stdin.flush()
    finally:
        process.stdin.close()
        process.wait(timeout=5)
    return by_distance


def print_counts(label: str, by_distance: dict[str, list[int]]) -> None:
    shots = sum(counts[0] for counts in by_distance.values())
    hits = sum(counts[1] for counts in by_distance.values())
    print(f"{label}: shots={shots} hypothetical_hits={hits} accuracy={hits / max(1, shots):.1%}")
    print("distance=" + ", ".join(
        f"{key}:{value[1]}/{value[0]}={value[1] / max(1, value[0]):.1%}"
        for key, value in by_distance.items()
    ))


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--replay", type=Path, required=True, nargs="+")
    parser.add_argument("--side", type=int, choices=(0, 1), default=1)
    parser.add_argument("--team-id", type=int)
    parser.add_argument("--details", action="store_true")
    parser.add_argument("--omit-match-metadata", action="store_true",
                        help="Omit optional kind/opponent fields as permitted by the competition protocol")
    args = parser.parse_args()
    aggregate: dict[str, list[int]] = {}
    for path in args.replay:
        replay = load(path)
        if replay["rules"].get("version", "").startswith("2.7") and not hasattr(engine, "wall_contact"):
            print(f"{path.name}: legacy projectile approximation (installed SDK lacks 2.7 geometry)",
                  file=sys.stderr)
        match = replay["match"]
        side = args.side
        if args.team_id is not None:
            ids = [int(match[color]["id"]) if match[color]["id"] is not None else None
                   for color in ("red", "blue")]
            side = ids.index(args.team_id)
        counts = evaluate(args.executable, replay, side, args.details, args.omit_match_metadata)
        print_counts(path.name, counts)
        for name, (shots, hits) in counts.items():
            total = aggregate.setdefault(name, [0, 0])
            total[0] += shots
            total[1] += hits
    print_counts(args.executable.name, aggregate)


if __name__ == "__main__":
    main()
