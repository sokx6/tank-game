"""Read our published semifinal evaluation and cache selected official replays."""

import argparse
import json
import math
import re
from datetime import datetime, timedelta, timezone
from urllib.parse import urlencode

from review_ranked import CACHE, attack_stats, load_game
from site_ops import connect, get_json


def results(session, number=None):
    board = get_json(session, "/api/public/semifinal/evaluation")
    name = get_json(session, "/api/team/semifinal")["name"]
    team, = [r for r in board["rows"] if r["name"] == name]
    completed = {r["round"]: r for r in board["rounds"]
                 if r["state"] == "completed" and str(r["round"]) in team["days"]}
    if not completed or (number is not None and number not in completed):
        raise ValueError("本队还没有该轮已公布的成绩")
    if number is None:
        number = max(completed)
    query = urlencode({"account": team["account"]})
    data = get_json(session, f"/api/team/semifinal/evaluation/{number}/results?{query}")
    return team, completed[number], data


def summarize(records, name):
    side = records[0]["names"].index(name)
    result = records[-1]["frame"]["result"]
    # In the public player the roster can be empty. Red and blue swap
    # throughout the series, so read the names again for every game.
    winner = result["winner"]
    stats = {"map": records[0]["map"]["name"], "side": side,
             "outcome": "win" if winner == side else "loss" if winner == 1-side else "draw",
             "margin": round(result["tower_hp"][side] - result["tower_hp"][1-side], 2)}
    for label, owner in (("us", side), ("them", 1-side)):
        a = attack_stats(records, owner)
        contact = set()
        for record in records:
            frame = record["frame"]
            if not 0 < frame["tick"] <= 190:
                continue
            units = {(u["side"], u["role"]): u for u in frame["tanks"] if u["hp"] > 0}
            runner = units.get((owner, "assault"))
            scout = units.get((1-owner, "scout"))
            if runner and scout and math.hypot(runner["x"]-scout["x"], runner["y"]-scout["y"]) <= 1.35:
                contact.add(frame["tick"])
        stats[label] = {"first_hit": a["first_hit"], "locks": a["locks"],
                        "contact_ticks": len(contact), "roles": a["roles"]}
    return stats


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--round", type=int, help="默认最新已公布轮次")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--losses", action="store_true", help="读取失利系列的所有小局")
    group.add_argument("--all-losses", action="store_true",
                       help="读取所有至少输过一局的系列，包含系列获胜后的败局")
    group.add_argument("--ranks", type=int, nargs="+", help="按对方当轮名次选择系列")
    args = parser.parse_args()
    with connect() as session:
        team, info, data = results(session, args.round)
        number = info["round"]
        when = datetime.fromtimestamp(info["locked_at"], timezone(timedelta(hours=8)))
        print(f"第 {number} 轮锁版 {when:%Y-%m-%d %H:%M} 北京时间，累计第 {team['rank']}")
        print(data["day"])
        if args.ranks and set(args.ranks) - {row["opponent_rank"] for row in data["rows"]}:
            parser.error("指定名次不在本轮对手列表中")
        for row in data["rows"]:
            rank = row["opponent_rank"]
            print(rank, row["opponent"], row["outcome"], row["wins"], row["losses"], row["draws"], flush=True)
            selected = ((args.losses and row["outcome"] == "loss") or
                        (args.all_losses and row["losses"] > 0) or
                        (args.ranks and rank in args.ranks))
            if not selected:
                continue
            if not row["can_watch"] or not row["games"]:
                print("该系列暂无可见回放")
                continue
            key = row["replay"]
            if not re.fullmatch(r"e\d+-[a-f0-9]{32}", key):
                raise ValueError("无法识别正式回放编号")
            row["review"] = []
            for game in row["games"]:
                records = load_game(session, key, game)
                summary = summarize(records, team["name"])
                row["review"].append({"game": game, **summary})
                print(" ", game, summary["map"], summary["margin"], summary["us"]["locks"],
                      summary["them"]["locks"], flush=True)
    if args.ranks or args.losses or args.all_losses:
        tag = "all-losses" if args.all_losses else (
            "losses" if args.losses else "-".join(map(str, args.ranks)))
        folder = CACHE.parent / "evaluation-reviews"
        folder.mkdir(exist_ok=True, parents=True)
        path = folder / f"round-{number}-{tag}.json"
        path.write_text(json.dumps({"round": info, **data}, ensure_ascii=False, indent=2), encoding="utf-8")
        print(path)


if __name__ == "__main__":
    main()
