"""Compare tower races by map and actual spawn side in cached official games."""

import argparse
from collections import Counter, defaultdict
import json
from math import hypot
from statistics import median

from loss_retests import DEFENSE_SUBMISSION, PROGRESS, check_receipt, targets


DATA = PROGRESS.parents[1]
PHASES = ("首击", "225", "150", "75")


def game(records, opponent):
    names = [name.strip(" \u200b") for name in records[0]["names"]]
    opponent = opponent.strip(" \u200b")
    if len(names) != 2 or names.count(opponent) != 1:
        raise ValueError(f"无法核对对手和实际阵营 {names!r}, {opponent!r}")
    side = 1 - names.index(opponent)
    result = records[-1]["frame"].get("result")
    if not result or "winner" not in result:
        raise ValueError("缺少终局帧")
    # Use side, not array order. A shot by red damages the blue tower.
    hits = [[], []]
    for row in records:
        frame = row["frame"]
        for tower in frame["towers"]:
            times = hits[1 - tower["side"]]
            if not times and tower["hp"] < 300:
                times.append(frame["tick"])
            if 1 <= len(times) < 4 and tower["hp"] <= 300 - 75 * len(times):
                times.append(frame["tick"])
    clocks = [tuple(t + [None] * (4 - len(t))) for t in hits]
    outcome = "胜" if result["winner"] == side else "负" if result["winner"] == 1-side else "平"
    return records[0]["map"]["name"], "红蓝"[side], outcome, clocks[side], clocks[1-side]


def lead(ours, theirs):
    if ours is None and theirs is None:
        return "均未到"
    if ours is None:
        return "后"
    if theirs is None:
        return "先"
    return "先" if ours < theirs else "后" if ours > theirs else "同"


def mortar_at_open(records, side, last_lock):
    """Where was our heavy when the last shield actually expired?"""
    if last_lock is None:
        return "未破"
    for row in records:
        frame = row["frame"]
        if frame["tick"] < last_lock:
            continue
        tower = next(t for t in frame["towers"] if t["side"] != side)
        if tower["shield_ticks"] > 0:
            continue
        heavy = next((t for t in frame["tanks"]
                      if t["side"] == side and t["role"] == "heavy"), None)
        if heavy is None:
            return "未知"
        if heavy["hp"] <= 0:
            return "阵亡"
        gap = hypot(heavy["x"] - tower["x"], heavy["y"] - tower["y"])
        return "九格内" if gap <= 9 else "溅射" if gap <= 11.5 else "射程外"
    return "未解盾"


def finish_report(rows):
    # Count repeated maps and identical races once per opponent, so a
    # duplicated game 11 does not overweight the same failed opening.
    unique = set(rows)
    counts = Counter((color, lead(us[3], them[3]), heavy, result)
                     for _, _, color, result, us, them, heavy in unique)
    print(f"末盾解除时的重装位置。{len(rows)} 局按对手、地图、阵营、攻塔时序、结果和位置分类去重后 {len(unique)} 局")
    for color, turn in sorted({key[:2] for key in counts}):
        parts = []
        for state in sorted({h for c, t, h, _ in counts if (c, t) == (color, turn)}):
            record = "/".join(str(counts[color, turn, state, k]) for k in "胜平负")
            parts.append(f"{state} {record}")
        print(color, turn, "胜/平/负", *parts)


def sources(args):
    if args.evaluation:
        path = DATA / "evaluation-reviews" / f"round-{args.evaluation}-losses.json"
        for row in json.loads(path.read_bytes())["rows"]:
            for number in row["games"]:
                yield row["opponent"], row["replay"], number, row["replay"][:9]
        return
    roster = targets()
    for entry in json.loads(PROGRESS.read_bytes())["series"]:
        if entry.get("defense", entry["submission"] == DEFENSE_SUBMISSION) != args.defense:
            continue
        if args.submission and entry["submission"] != args.submission:
            continue
        check_receipt(entry)
        key = entry["match"]
        path = DATA / "daily-reviews" / f"{key}.json"
        if path.is_file():
            m = json.loads(path.read_bytes())["match"]
            opponent = m["name_b"] if m["team_b"] == entry["opponent"] else m["name_a"]
            total = m["games"]
        else:
            # Some older series have replay files but no compact report.
            opponent = roster[entry["opponent"]]["name"]
            numbers = [int(p.stem.rsplit("-", 1)[1]) for p in
                       (DATA / "review").glob(f"{key}-*.json") if p.stem.rsplit("-", 1)[1].isdigit()]
            total = max([entry["wins"] + entry["losses"], *numbers])
        for n in range(1, total + 1):
            yield opponent, key, n, f"{entry['room']}/{entry['submission']}"


def report(rows):
    groups = defaultdict(list)
    for name, side, outcome, us, them in rows:
        groups[name, side].append((outcome, us, them))
    print("地图 阵营 胜/平/负  各阶段先到胜/局、后到胜/局、同帧胜/局、均未到局数、双方均到时领先帧中位数")
    for (name, side), games in sorted(groups.items()):
        counts = Counter(g[0] for g in games)
        text = [name, side, "/".join(str(counts[k]) for k in "胜平负")]
        for i, label in enumerate(PHASES):
            visits = Counter()
            wins = Counter()
            deltas = []
            for outcome, us, them in games:
                first = lead(us[i], them[i])
                visits[first] += 1
                wins[first] += int(outcome == "胜")
                if None not in (us[i], them[i]):
                    deltas.append(them[i] - us[i])
            parts = [f"{k}{wins[k]}/{visits[k]}" for k in ("先", "后", "同") if visits[k]]
            if visits["均未到"]:
                parts.append(f"未{visits['均未到']}")
            if deltas:
                parts.append(f"{median(deltas):+g}帧")
            text.append(f"{label}({','.join(parts)})")
        print(*text)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    selection = parser.add_mutually_exclusive_group()
    selection.add_argument("--evaluation", type=int, help="指定正式轮次，默认只看已登记的主动复测")
    selection.add_argument("--defense", action="store_true", help="只看 V350 防守")
    selection.add_argument("--submission", type=int, help="只看指定的主动提交")
    parser.add_argument("--opponent", help="对方名称的子串")
    parser.add_argument("--map", help="地图名称的子串")
    parser.add_argument("--details", action="store_true")
    parser.add_argument("--finish", action="store_true", help="比较末锁先后和重装解盾时的位置")
    args = parser.parse_args()
    rows = []
    finish = []
    missing = 0
    for opponent, key, number, tag in sources(args):
        if args.opponent and args.opponent not in opponent:
            continue
        path = DATA / "review" / f"{key}-{number}.json"
        if not path.is_file():
            missing += 1
            continue
        records = json.loads(path.read_bytes())
        row = game(records, opponent)
        if args.map and args.map not in row[0]:
            continue
        if args.details:
            print(tag, number, opponent, *row)
        if args.finish:
            heavy = mortar_at_open(records, "红蓝".index(row[1]), row[3][3])
            finish.append((opponent, *row, heavy))
        rows.append(row)
    print(f"选中 {len(rows)} 局，缺回放 {missing} 局（地图过滤前）。只统计已缓存样本。")
    report(rows)
    if args.finish:
        finish_report(finish)


if __name__ == "__main__":
    main()
