"""Use real incoming hits to measure when a different move could still have avoided them."""

import argparse
import math
from collections import Counter
from pathlib import Path

from analyze_ladder_replay import distance, load, summarize


def can_move(point, other, game_map, radius):
    x, y = point
    if distance(point, other) < 2 * radius:
        return False
    width, height, grid = game_map["width"], game_map["height"], game_map["grid"]
    for row in range(math.floor(y - radius), math.floor(y + radius) + 1):
        for col in range(math.floor(x - radius), math.floor(x + radius) + 1):
            if 0 <= col < width and 0 <= row < height and grid[row * width + col] != "1":
                continue
            dx = x - min(max(x, col), col + 1)
            dy = y - min(max(y, row), row + 1)
            if dx * dx + dy * dy < radius * radius:
                return False
    return True


def escape_available(replay, frames, target, shot, delay):
    tick = shot["tick"]
    at = tick + delay - 1
    if at >= shot["hit_tick"]:
        return False
    start = frames[at][1 + target]
    fire = next(e for e in frames[tick][4] if e[:2] == ["fire", 1 - target])
    heading = math.radians(frames[tick][2 - target][2])
    dx, dy = math.cos(heading), math.sin(heading)
    rules = replay["rules"]
    shell_step = rules["shell_speed"] / rules["tick_hz"]
    step = rules["speed"] / rules["tick_hz"]
    turn_step = rules["turn_rate"] / rules["tick_hz"]
    radius, hit_radius = rules["radius"], rules["hit_radius"]
    # Continue past the recorded hit until even a tank driving along the ray
    # cannot catch the shell. Extending it through walls is conservative.
    last = math.ceil((shot["range"] + hit_radius + 2 * step) / (shell_step - step)) + 1

    def search(x, y, angle, offset):
        opponent = frames.get(tick + offset - 1)
        other = opponent[2 - target] if opponent else frames[max(frames)][2 - target]
        left = offset * shell_step
        seen = set()
        for steer in (0, -turn_step, turn_step):
            new_angle = angle + steer
            vx = step * math.cos(math.radians(new_angle))
            vy = step * math.sin(math.radians(new_angle))
            for drive in (1, -1, 0):
                ex, ey = x + drive * vx, y + drive * vy
                for pos in ((ex, ey), (ex, y), (x, ey), (x, y)):
                    if pos == (x, y) or can_move(pos, other, replay["map"], radius):
                        break
                state = (*pos, new_angle)
                if state in seen:
                    continue
                seen.add(state)
                px, py = pos[0] - fire[2], pos[1] - fire[3]
                along = min(max(px * dx + py * dy, left), left + shell_step)
                if math.hypot(px - along * dx, py - along * dy) <= hit_radius + 0.012:
                    continue
                if offset == last or search(*state, offset + 1):
                    return True
        return False

    return search(*start[:3], delay)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--team-id", type=int, required=True)
    parser.add_argument("replays", nargs="+", type=Path)
    args = parser.parse_args()
    totals = Counter()
    for path in args.replays:
        replay = load(path)
        if replay["result"]["reason"] == "forfeit":
            continue
        participants = [replay["match"][key]["id"] for key in ("red", "blue")]
        target = participants.index(args.team_id)
        if participants[1 - target] is None:
            continue
        frames = {frame[0]: frame for frame in replay["frames"]}
        for shot in summarize(path, participants[1 - target])["shots_detail"]:
            if not shot["hit"] or shot["range"] > 5 or shot["tick"] - 1 not in frames:
                continue
            band = "<2" if shot["range"] < 2 else "2-3" if shot["range"] < 3 else "3-5"
            if escape_available(replay, frames, target, shot, 1):
                case = "after shell visible"
            elif escape_available(replay, frames, target, shot, 0):
                case = "on launch move"
            else:
                case = "before launch move"
            totals[band, case] += 1
    for band in ("<2", "2-3", "3-5"):
        print(band, {key: totals[band, key] for key in
                     ("after shell visible", "on launch move", "before launch move")})


if __name__ == "__main__":
    main()
