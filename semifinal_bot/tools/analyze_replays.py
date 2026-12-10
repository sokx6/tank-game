"""Summarize a downloaded semifinal BO11 replay bundle."""

from __future__ import annotations

import argparse
import json
import math
import zipfile
from collections import Counter
from pathlib import Path


def analyze(game: dict) -> dict:
    records = game["frames"]
    first = records[0]
    frames = [record["frame"] for record in records]
    sides = {str(member["side"]): member["name"] for member in first["members"]}
    side_names = {int(member["side"]): member["name"] for member in first["members"]}
    tower_positions = {
        int(tower["side"]): (tower["x"], tower["y"])
        for tower in frames[0]["towers"]
    }
    shots: Counter[int] = Counter()
    team_shots: Counter[str] = Counter()
    team_tank_hits: Counter[str] = Counter()
    team_tower_hits: Counter[str] = Counter()
    previous: dict[int, dict] = {}
    current_streak: Counter[int] = Counter()
    longest_streak: Counter[int] = Counter()
    stalled: Counter[int] = Counter()
    roles = {}
    for frame in frames:
        tanks = frame["tanks"]
        for event in frame.get("fx", []):
            if event[0] == "fire" and len(event) >= 5 and isinstance(event[4], int):
                shooter_side = int(event[1])
                shots[event[4]] += 1
                team_shots[side_names[shooter_side]] += 1
            elif event[0] == "hit" and len(event) >= 4:
                shooter_side = 1 - int(event[1])
                team_tank_hits[side_names[shooter_side]] += 1
            elif event[0] == "tower_hit" and len(event) >= 4:
                x, y = float(event[2]), float(event[3])
                target_side = min(
                    tower_positions,
                    key=lambda tower_side: (
                        (tower_positions[tower_side][0] - x) ** 2
                        + (tower_positions[tower_side][1] - y) ** 2
                    ),
                )
                shooter_side = 1 - target_side
                team_tower_hits[side_names[shooter_side]] += 1
        for tank in tanks:
            ident = tank["id"]
            roles[ident] = f'{tank["side"]}:{tank["role"]}'
            old = previous.get(ident)
            if tank["hp"] <= 0 or old is None or old["hp"] <= 0:
                current_streak[ident] = 0
            else:
                moved = math.hypot(tank["x"] - old["x"], tank["y"] - old["y"])
                near_enemy = any(
                    other["side"] != tank["side"] and other["hp"] > 0
                    and math.hypot(tank["x"] - other["x"], tank["y"] - other["y"]) < 1.5
                    for other in tanks
                )
                if moved < 0.02 and near_enemy:
                    stalled[ident] += 1
                    current_streak[ident] += 1
                    longest_streak[ident] = max(longest_streak[ident], current_streak[ident])
                else:
                    current_streak[ident] = 0
            previous[ident] = tank
    result = frames[-1].get("result")
    team_combat = {}
    for team in side_names.values():
        fired = team_shots[team]
        team_combat[team] = {
            "shots": fired,
            "enemy_tank_hits": team_tank_hits[team],
            "tank_hits_per_100_shots": round(100 * team_tank_hits[team] / fired, 1) if fired else 0.0,
            "tower_hits": team_tower_hits[team],
        }
    return {
        "map": first.get("map", {}).get("name"),
        "sides": sides,
        "seconds": round(frames[-1]["tick"] / game.get("hz", 10), 1),
        "result": result,
        "winner_team": sides.get(str(result.get("winner"))) if result and result.get("winner") is not None else None,
        "tower_hp_by_team": {
            side_names[int(tower["side"])]: tower["hp"] for tower in frames[-1]["towers"]
        },
        "team_combat": team_combat,
        "shots": {f"{roles[ident]}#{ident}": shots[ident] for ident in sorted(roles)},
        "near_enemy_still_seconds": {
            f"{roles[ident]}#{ident}": round(count / game.get("hz", 10), 1)
            for ident, count in sorted(stalled.items()) if count >= 10
        },
        "longest_near_enemy_still_seconds": {
            f"{roles[ident]}#{ident}": round(count / game.get("hz", 10), 1)
            for ident, count in sorted(longest_streak.items()) if count >= 10
        },
    }


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    args = parser.parse_args()
    totals: dict[str, Counter] = {}
    completed = 0
    incomplete = 0
    with zipfile.ZipFile(args.archive) as archive:
        for name in sorted(archive.namelist()):
            if name.endswith(".json"):
                report = analyze(json.loads(archive.read(name)))
                print(json.dumps({"game": name, **report}, ensure_ascii=False))
                result = report["result"]
                finished = result is not None and not result.get("cancelled")
                completed += int(finished)
                incomplete += int(not finished)
                for team, stats in report["team_combat"].items():
                    total = totals.setdefault(team, Counter())
                    if not finished:
                        continue
                    total["shots"] += stats["shots"]
                    total["enemy_tank_hits"] += stats["enemy_tank_hits"]
                    total["tower_hits"] += stats["tower_hits"]
                    total["remaining_tower_hp"] += report["tower_hp_by_team"][team]
                    if report["winner_team"] is None:
                        total["draws"] += 1
                    elif report["winner_team"] == team:
                        total["wins"] += 1
                    else:
                        total["losses"] += 1

    teams = {}
    for team, total in totals.items():
        summary = {key: total[key] for key in (
            "wins", "draws", "losses", "shots", "enemy_tank_hits", "tower_hits",
            "remaining_tower_hp",
        )}
        summary["tank_hits_per_100_shots"] = (
            round(100 * total["enemy_tank_hits"] / total["shots"], 1) if total["shots"] else 0.0
        )
        summary["mean_remaining_tower_hp"] = (
            round(total["remaining_tower_hp"] / completed, 2) if completed else 0.0
        )
        teams[team] = summary
    print(json.dumps({"completed_games": completed, "incomplete_games": incomplete, "teams": teams}, ensure_ascii=False))


if __name__ == "__main__":
    main()
