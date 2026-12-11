"""Export early, sustained tower-firing positions and approach paths from official BO11 replays."""

import argparse
from collections import defaultdict
import json
import math
from pathlib import Path
from statistics import median

from site_ops import ROOT, connect, request
from tower_timeline import player_frames


def collect_game(frames, winner):
    traces = defaultdict(list)
    shots = defaultdict(list)
    for record in frames:
        frame = record["frame"]
        tick = frame["tick"]
        if "map" in record:
            field = record["map"]["name"]
        names = {member["side"]: member["name"] for member in record["members"]}
        fires = {event[4] for event in frame.get("fx", []) if event[0] == "fire" and len(event) > 4}
        towers = {tower["side"]: tower for tower in frame["towers"]}
        for tank in frame["tanks"]:
            if tank["hp"] <= 0:
                continue
            side, role = tank["side"], tank["role"]
            sample = [tick, tank["x"], tank["y"]]
            if tick <= 180 and tick % 10 == 0:
                traces[side, role].append(sample)
            if tank["id"] not in fires:
                continue
            tower = towers[1 - side]
            dx, dy = tower["x"] - tank["x"], tower["y"] - tank["y"]
            gap = math.hypot(dx, dy)
            reach, radius = (11.5, 2.5) if role == "heavy" else (13.85, 1.35)
            turn = abs(math.remainder(math.atan2(dy, dx) - math.radians(tank["turret_heading"]), math.tau))
            if gap <= reach and turn < math.asin(min(1, radius / max(1, gap))) + 0.012:
                shots[side, role].append(sample)
    return [{"team": names[side], "role": role, "side": side, "map": field,
             "trace": path, "shots": shots[side, role], "winner": winner == side}
            for (side, role), path in traces.items()]


def normalize(sample, side, field):
    _, x, y = sample
    if side:
        x = field["width"] - x
        if field["resource_points"][0][1] != field["resource_points"][1][1]:
            y = field["height"] - y
    return x, y


def opening(record, field):
    def position(sample):
        return normalize(sample, record["side"], field)

    shots = record["shots"]
    for index, shot in enumerate(shots):
        tick = shot[0]
        if tick > 160:
            break
        # Require several shots from the same area across more than one reload.
        group = [p for p in shots[index:] if p[0] <= tick + 105 and math.dist(position(shot), position(p)) <= 2.7]
        if len(group) < 3 or sum(p[0] <= tick + 70 for p in group) < 2:
            continue
        center = tuple(median(values) for values in zip(*map(position, group)))
        reference = min(group, key=lambda p: math.dist(position(p), center))
        trace = record["trace"]
        path = [position(min(trace, key=lambda p: abs(p[0] - tick * fraction))) for fraction in (0, 0.36, 0.67)]
        score = tick - 2.5 * min(6, len(group))
        if record["role"] == "heavy":
            score += 4 * max(0, math.dist(center, (30, 12)) - 9.5)
        return score, path, position(reference), record["team"]
    return None


def export(files, output):
    fields = json.loads((ROOT / "semifinal_bot/testdata/maps.json").read_text(encoding="utf-8"))["maps"]
    fields = {field["name"]: field for field in fields}
    samples = defaultdict(list)
    for path in sorted(set(files)):
        for rec in json.loads(path.read_text(encoding="utf-8")):
            if rec["winner"] and (lane := opening(rec, fields[rec["map"]])) is not None:
                samples[rec["map"], rec["role"]].append(lane)
    if not samples:
        raise ValueError("No sustained tower shots were found in the selected replays")
    lines = ["// Generated from early, repeated tower shots in online BO11 replays.",
             "struct OpeningLane { const char* field; const char* role; Vec points[4]; };",
             "constexpr OpeningLane opening_lanes[] = {"]
    for (field, role), observations in sorted(samples.items()):
        chosen = []
        for score, path, station, _team in sorted(observations):
            if chosen and score > chosen[0][0] + 34:
                break
            if any(math.dist(station, other) < 3.5 for _, other in chosen):
                continue
            points = ", ".join("{%.2f, %.2f}" % p for p in [*path, station])
            lines.append("    {u8" + json.dumps(field) + ', "' + role + '", {' + points + "}},")
            chosen.append((score, station))
            if len(chosen) == 2:
                break
    output.write_text("\n".join([*lines, "};", ""]), encoding="utf-8")
    print(f"{len(samples)} map/role groups, {len(lines) - 3} opening lanes saved to {output}")


def export_approaches(files, output):
    fields = json.loads((ROOT / "semifinal_bot/testdata/maps.json").read_text(encoding="utf-8"))["maps"]
    fields = {field["name"]: field for field in fields}
    candidates = defaultdict(list)
    for source in sorted(set(files)):
        for record in json.loads(source.read_text(encoding="utf-8")):
            if not record["winner"]:
                continue
            def point(sample):
                return normalize(sample, record["side"], fields[record["map"]])
            shots = record["shots"]
            for index, shot in enumerate(shots):
                tick = shot[0]
                if tick > 155:
                    break
                group = [p for p in shots[index:] if p[0] <= tick + 110 and math.dist(point(shot), point(p)) < 3]
                if len(group) < 3:
                    continue
                cost = 0.65 * tick + 0.35 * group[2][0] - 2.2 * min(5, len(group))
                trace = record["trace"]
                end = min(trace, key=lambda p: abs(tick - p[0]))
                path = [point(p) for p in trace if p[0] < end[0]] + [point(shot)]
                if len(path) >= 4:
                    candidates[record["map"], record["role"]].append((cost, path, record["team"], source.stem))
                    break
    if not candidates:
        raise ValueError("No successful opening trajectories were found")
    lines = ["// Online winning opening trajectories normalized to the red spawn.",
             "struct Approach { const char* field; const char* role; int length; Vec points[18]; };",
             "constexpr Approach approaches[] = {"]
    for (field, role), paths in sorted(candidates.items()):
        chosen = []
        for cost, path, _team, _source in sorted(paths):
            if len(chosen) == 3 or (chosen and cost > chosen[0][0] + 35):
                break
            if any(math.dist(old[-1], path[-1]) < 2.8 and
                   math.dist(old[len(old) // 2], path[len(path) // 2]) < 3 for _, old in chosen):
                continue
            vertices = ", ".join("{%.2f, %.2f}" % p for p in path)
            lines.append("    {u8" + json.dumps(field) + ', "' + role + '", ' + str(len(path)) + ", {" + vertices + "}},")
            chosen.append((cost, path))
    output.write_text("\n".join([*lines, "};", ""]), encoding="utf-8")
    print(f"{len(candidates)} map/role groups, {len(lines) - 3} approaches saved to {output}")


def export_team_approaches(files, output):
    fields = json.loads((ROOT / "semifinal_bot/testdata/maps.json").read_text(encoding="utf-8"))["maps"]
    fields = {field["name"]: field for field in fields}
    roles = ("scout", "assault", "heavy")
    plans = defaultdict(list)
    for source in sorted(set(files)):
        paths = {}
        records = json.loads(source.read_text(encoding="utf-8"))
        for record in records:
            if not record["winner"] or record["role"] not in roles:
                continue
            field = fields[record["map"]]
            shots = record["shots"]
            for i, shot in enumerate(shots):
                if shot[0] > 155:
                    break
                group = [p for p in shots[i:] if p[0] <= shot[0] + 110
                         and math.dist(p[1:], shot[1:]) < 3]
                if len(group) < 3:
                    continue
                # Keep a simultaneous route from the same team and actual game.
                points = [p for p in record["trace"] if p[0] < shot[0]] + [shot]
                if not 4 <= len(points) <= 18:
                    continue
                paths[record["role"]] = (shot[0], group[2][0],
                                          [normalize(p, record["side"], field) for p in points])
                break
        if len(paths) != len(roles):
            continue
        first = [paths[r][0] for r in roles]
        # A single early scout hit is less valuable than sustained assault and mortar fire.
        cost = 0.4 * max(first) + 0.3 * sum(first) / 3 + 0.3 * max(paths[r][1] for r in roles[1:])
        plans[field["name"]].append((cost, source.stem, paths))
    if not plans:
        raise ValueError("No winning team had three sustained firing lanes")
    lines = ["// All three routes for each map were driven in the same online win.",
             "constexpr Approach team_approaches[] = {"]
    for field, pool in sorted(plans.items()):
        _, game, paths = min(pool, key=lambda option: (option[0], option[1]))
        lines.append("    // " + game)
        for role in roles:
            points = paths[role][2]
            vertices = ", ".join("{%.2f, %.2f}" % p for p in points)
            lines.append("    {u8" + json.dumps(field) + ', "' + role + '", ' + str(len(points))
                         + ", {" + vertices + "}},")
    output.write_text("\n".join([*lines, "};", ""]), encoding="utf-8")
    print(f"{len(plans)} maps with complete team approaches saved to {output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("matches", nargs="+", help="Official match IDs")
    parser.add_argument("--output", required=True, type=Path)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--approaches", action="store_true", help="Keep the approach sampled at one-second intervals")
    modes.add_argument("--team-approaches", action="store_true", help="Select all three trajectories from the same winning game")
    parser.add_argument("--cache", type=Path, default=ROOT / ".local/semifinal/lanes")
    args = parser.parse_args()
    args.cache.mkdir(parents=True, exist_ok=True)
    session = connect()
    token = session.headers["Authorization"].removeprefix("Bearer ")
    files = []
    for match in args.matches:
        if len(match) != 32 or any(c not in "0123456789abcdef" for c in match):
            parser.error(f"Invalid match ID: {match}")
        detail = request(session, "GET", "/api/team/semifinal/matches/" + match).json()
        for game in detail["rounds"]:
            if not game.get("replay"):
                continue
            index = game["game"]
            path = args.cache / f"{match}-{index}.json"
            if not path.is_file():
                data = collect_game(player_frames(token, match, index), game["winner"])
                path.write_text(json.dumps(data, ensure_ascii=False), encoding="utf-8")
            files.append(path)
    if args.team_approaches:
        export_team_approaches(files, args.output)
    elif args.approaches:
        export_approaches(files, args.output)
    else:
        export(files, args.output)


if __name__ == "__main__":
    main()
