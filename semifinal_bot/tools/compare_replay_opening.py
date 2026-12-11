"""Compare a ranked replay with candidate binaries before either team makes contact."""

import argparse
from contextlib import closing
import json
import math
from statistics import mean

from local_match import Arena, ProcessPlayer, ROOT
from site_ops import connect, request
from tower_timeline import player_frames


def opening(token, match_id, game, team, ticks):
    positions = []
    with closing(player_frames(token, match_id, game)) as frames:
        for record in frames:
            frame = record["frame"]
            if not positions:
                name = record["map"]["name"]
                side = next(member["side"] for member in record["members"] if member["name"] == team)
            ours = [v for v in frame["tanks"] if v["side"] == side and v["hp"] > 0]
            theirs = [v for v in frame["tanks"] if v["side"] != side and v["hp"] > 0]
            if frame["tick"] != len(positions):
                raise ValueError("Missing opening frame")
            if any(math.hypot(a["x"] - b["x"], a["y"] - b["y"]) <= max(a["vision"], b["vision"]) + 0.4
                   for a in ours for b in theirs):
                break
            if any(shot[2] != side for shot in frame.get("shots", [])):
                break
            if any(v["hp"] < v["max_hp"] for v in ours):
                break
            positions.append({v["id"]: (v["x"], v["y"]) for v in ours})
            if frame["tick"] >= ticks:
                break
    if len(positions) < 2:
        raise ValueError("Too few uncontested opening frames")
    return name, side, positions


def compare(version, index, side, observations):
    binary = ROOT / ".local/semifinal/build" / (version + ".exe")
    arena = Arena("zone", index, 2, revised_skills=True, grass_cover=True,
                  resource_points=True, destructible_cover=True)
    player = ProcessPlayer(binary, side)
    errors = []
    try:
        for i, positions in enumerate(observations):
            for tank in arena.tanks:
                if tank.id in positions:
                    errors.append(math.dist((tank.x, tank.y), positions[tank.id]))
            if i + 1 < len(observations):
                arena.step(player.decide(arena))
    finally:
        player.close()
    return {"mean_error": round(mean(errors), 5), "max_error": round(max(errors), 5)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("match_id")
    parser.add_argument("versions", nargs="+", help="Built candidate versions such as v16 v20")
    parser.add_argument("--games", nargs="+", type=int, required=True)
    parser.add_argument("--ticks", type=int, default=35, choices=range(1, 61), metavar="1..60")
    args = parser.parse_args()
    if any(not v.startswith("v") or not v[1:].isdigit() for v in args.versions):
        parser.error("Expected version names such as v16")
    session = connect()
    team = request(session, "GET", "/api/team/rehearsal/status").json()["name"]
    token = session.headers["Authorization"].removeprefix("Bearer ")
    maps = json.loads((ROOT / "semifinal_bot/testdata/maps.json").read_text(encoding="utf-8"))["maps"]
    for game in args.games:
        name, side, positions = opening(token, args.match_id, game, team, args.ticks)
        index = next(field["id"] for field in maps if field["name"] == name)
        result = {v: compare(v, index, side, positions) for v in args.versions}
        print(json.dumps({"game": game, "map": name, "side": side, "frames": len(positions),
                          "position_errors": result}, ensure_ascii=False), flush=True)


if __name__ == "__main__":
    main()
