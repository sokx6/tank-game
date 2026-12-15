"""Compare how often each scout can press the opposing siege vehicles."""

import argparse
from collections import Counter
import json
import math

from replay_race import CACHE, OUTPUT, frames_of


def contact_window(frames, side, end=185, role="assault"):
    """A same-frame hit is an estimate. Concurrent fire may also cause HP loss."""
    result = Counter()
    scout_id = 3 * side
    target_id = 3 * (1 - side) + {"assault": 1, "heavy": 2}[role]
    last = -1
    for tick in range(1, min(len(frames), end + 1)):
        frame = frames[tick]
        units = {unit["id"]: unit for unit in frame["tanks"]}
        scout, target = units[scout_id], units[target_id]
        prior = next(u for u in frames[tick - 1]["tanks"] if u["id"] == target_id)
        if scout["hp"] <= 0 or prior["hp"] <= 0 or target["hp"] > prior["hp"] + 1:
            continue
        gap = math.hypot(scout["x"] - target["x"], scout["y"] - target["y"])
        # 0.5 cells to the muzzle + 1.2 cells per tick + 0.42 hit radius.
        if gap > 2.12:
            continue
        if last == -1:
            result["games_in_contact"] = 1
            result["first_contact_total"] = tick
            result["early_contact"] = int(tick <= 90)
        result["frames"] += 1
        if tick != last + 1:
            result["entries"] += 1
        last = tick
        if gap < 1.3:
            result["touch"] += 1
        if not any(e[0] == "fire" and len(e) > 4 and e[4] == scout_id for e in frame["fx"]):
            continue
        result["shots"] += 1
        if target["hp"] < prior["hp"] and any(
            e[0] in ("hit", "kill") and e[1] == target["side"]
            and math.hypot(e[2] - target["x"], e[3] - target["y"]) < .1 for e in frame["fx"]
        ):
            result["likely_hits"] += 1
    return result


def summarize(rooms, end, role="assault"):
    selected = set(rooms)
    totals = [Counter(), Counter()]
    games = 0
    for path in sorted(OUTPUT.glob("?" * 32 + ".json")):
        report = json.loads(path.read_bytes())
        match = report["match"]
        if match["room"] not in selected or match["kind"] != "ranked":
            continue
        selected.remove(match["room"])
        for row in report["summary"]:
            replay = CACHE / f"{path.stem}-{row['game']}.json"
            records = json.loads(replay.read_bytes())
            frames = frames_of(records)
            side = int(row["color"] == "blue")
            for own, team in enumerate((side, 1 - side)):
                data = contact_window(frames, team, end, role)
                margin = row["margin"] * (-1 if own else 1)
                bucket = "reached" if data["games_in_contact"] else "missed"
                data[bucket + ("_loss" if margin < 0 else "_win" if margin > 0 else "_draw")] += 1
                totals[own].update(data)
            games += 1
    if selected:
        raise ValueError(f"Missing ranked reports for {sorted(selected)}")
    return games, totals


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rooms", nargs="+")
    parser.add_argument("--end", type=int, default=185)
    parser.add_argument("--role", choices=("assault", "heavy"), default="assault")
    args = parser.parse_args()
    if args.end <= 0:
        parser.error("--end must be positive")
    games, totals = summarize(args.rooms, args.end, args.role)
    role = "突击" if args.role == "assault" else "重装"
    print(f"共 {games} 局，每局统计第 1～{args.end} 帧")
    for name, stats in zip(("我方", "对手"), totals):
        shots = stats["shots"]
        rate = f"{stats['likely_hits'] / shots:.1%}" if shots else "无开火"
        reached = stats["games_in_contact"]
        first = f"，首次近身平均在第 {stats['first_contact_total'] / reached:.1f} 帧" if reached else ""
        print(f"{name} 从未近身 {games - reached}/{games} 局，前 {min(args.end, 90)} 帧近身 "
              f"{stats['early_contact']}/{games} 局{first}")
        for group, title in (("reached", "有近身"), ("missed", "未近身")):
            print(f"  {title}时 {stats[group + '_win']} 胜 {stats[group + '_draw']} 平 "
                  f"{stats[group + '_loss']} 负")
        print(f"{name} 近身 {stats['frames']} 帧，分 {stats['entries']} 段，"
              f"其中贴身 {stats['touch']} 帧，近身开火 {shots} 次，"
              f"同帧对方{role}掉血 {stats['likely_hits']} 次，估计命中率 {rate}")


if __name__ == "__main__":
    main()
