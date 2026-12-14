"""Review every official game in one settled BO11 from our team's perspective."""

import argparse
import json
from statistics import mean

from review_ranked import CACHE, review
from site_ops import connect, get_json
from tower_timeline import timeline


ROLES = ("scout", "assault", "heavy")
OUTPUT = CACHE.parent / "daily-reviews"


def own_color(match, game, team):
    if team not in (match["team_a"], match["team_b"]):
        raise ValueError("This match does not include the specified team")
    name = match["name_a" if match["team_a"] == team else "name_b"]
    colors = [c for c in ("red", "blue") if game[c + "_name"] == name]
    if len(colors) != 1:
        raise ValueError("Could not confirm the recorded side")
    return colors[0]


def compact(report, team):
    match = report["match"]
    games = []
    if not report["rounds"] or len(report["rounds"]) != match["games"]:
        raise ValueError("Incomplete game list")
    for game in report["rounds"]:
        own = own_color(match, game, team)
        other = "blue" if own == "red" else "red"
        if any(c not in game for c in (own, other)):
            raise ValueError(f"Game {game['game']} missing replay frames")
        data = json.loads((CACHE / f"{match['id']}-{game['game']}.json").read_bytes())
        if not data[-1]["frame"].get("result"):
            raise ValueError("Missing terminal frame")
        timing = timeline(iter(data))
        row = {"game": game["game"], "map": game["map_name"], "color": own,
               "duration": timing["seconds"], "margin": round(game[own + "_hp"] - game[other + "_hp"], 2)}
        for key, color in (("us", own), ("them", other)):
            side = game[color]
            roles = side["roles"]
            clock = timing["attack"][game[color + "_name"]]
            row[key] = {
                "hp": game[color + "_hp"], "actual_damage": game[color + "_damage"],
                "first_hit": side["first_hit"], "locks": side["locks"], "blocked": clock["blocked"],
                "shield_delay_seconds": clock["unshield_to_hit_s"],
                "tower_fires": [roles[r]["tower_fires"] for r in ROLES],
                "first_fire": [roles[r]["first_tower_fire"] for r in ROLES],
                "deaths": [roles[r]["deaths"] for r in ROLES],
                "close_damage": [roles[r]["close_damage"] for r in ROLES],
                "scout_hits": sum(x["hits"] for x in side["scout_close_hit_estimates"]),
            }
        games.append(row)
    return games


def show(report, team):
    match = report["match"]
    games = compact(report, team)
    a, b = ("a", "b") if match["team_a"] == team else ("b", "a")
    print(match["room"], match["name_" + b], match["score_" + a], "-", match["score_" + b])
    print("各局依次列出己方/对手的首击帧、朝塔开火、阵亡和侦察近身命中估计。三车顺序为侦察、突击、重装。")
    for game in games:
        def compare(field):
            return str(game["us"][field]) + "/" + str(game["them"][field])
        print(game["game"], game["map"], game["color"], "塔差", game["margin"],
              "首击", compare("first_hit"), "朝塔", compare("tower_fires"),
              "阵亡", compare("deaths"), "近身", compare("scout_hits"))
    for side in ("us", "them"):
        group = [g[side] for g in games]
        print(side, "实际车伤", round(sum(g["actual_damage"] for g in group), 2),
              "朝塔均值", [round(mean(g["tower_fires"][j] for g in group), 2) for j in range(3)],
              "阵亡总计", [sum(g["deaths"][j] for g in group) for j in range(3)],
              "护盾拦截", sum(g["blocked"] for g in group))
    return games


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("room")
    args = parser.parse_args()
    with connect() as session:
        team = get_json(session, "/api/me")["user"]["id"]
        report = review(session, args.room)
    games = show(report, team)
    OUTPUT.mkdir(parents=True, exist_ok=True)
    path = OUTPUT / (report["match"]["id"] + ".json")
    path.write_text(json.dumps(dict(team=team, summary=games, **report), indent=2, ensure_ascii=False),
                    encoding="utf-8")
    print(path)


if __name__ == "__main__":
    main()
