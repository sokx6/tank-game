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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("matches", nargs="+", help="Official match IDs")
    parser.add_argument("--output", required=True, type=Path)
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
    export(files, args.output)


if __name__ == "__main__":
    main()
