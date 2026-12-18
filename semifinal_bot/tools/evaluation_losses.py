"""从本地正式测评缓存汇总所有败局，包含赢下系列时输掉的小局。"""

import argparse
from collections import Counter
import json
from math import hypot
import re

from export_siege_openings import towerside_shot
from side_tempo import DATA, game, mortar_at_open


ROLES = {"scout": "侦", "assault": "突", "heavy": "重"}
SERIES = {"loss": "系列失利", "draw": "系列战平", "win": "系列获胜"}


def sequence(values):
    return "/".join(str(value) if value is not None else "—" for value in values)


def details(records, opponent):
    """Use the actual side each game. Count contact only once per tick."""
    name, color, outcome, ours, theirs = game(records, opponent)
    side = "红蓝".index(color)
    frames = {row["frame"]["tick"]: row["frame"] for row in records}
    end = records[-1]["frame"]["tick"]
    if list(frames) != list(range(end + 1)):
        raise ValueError("帧序列不完整")
    if outcome != "负":
        return outcome, None

    contact, last_fire, previous, deaths = Counter(), {}, {}, []
    opened = delay = None
    for tick, frame in frames.items():
        target = next(t for t in frame["towers"] if t["side"] != side)
        if ours[3] is not None and tick >= ours[3] and not target["shield_ticks"]:
            if opened is None:
                opened = tick
            if delay is None and target["hp"] < 75:
                delay = tick - opened
        scout = next((t for t in frame["tanks"] if t["side"] != side
                      and t["role"] == "scout" and t["hp"] > 0), None)
        fired = {e[4] for e in frame["fx"] if e[0] == "fire" and len(e) > 4}
        for t in frame["tanks"]:
            if t["side"] != side:
                continue
            role = ROLES[t["role"]]
            if t["hp"] <= 0 < previous.get(role, 0):
                deaths.append(f"{role}{tick}")
            previous[role] = t["hp"]
            if t["id"] in fired and towerside_shot(t, target):
                last_fire[role] = tick
            if (0 < tick <= 190 and scout and t["hp"] > 0 and
                    hypot(t["x"] - scout["x"], t["y"] - scout["y"]) <= 1.35):
                contact[role] += 1

    heavy = mortar_at_open(records, side, ours[3])
    if opened is not None:
        heavy += f" +{delay}" if delay is not None else " 未再掉血"
    return outcome, (name.split("·")[-1] + color, sequence(ours), sequence(theirs),
                     " ".join(deaths) or "无", sequence(contact[r] for r in "突重"),
                     sequence(end - last_fire[r] if r in last_fire else None for r in "突重"),
                     heavy, f"{end}/{target['hp']:g}")


def collect(index, cache, ranks=None):
    """Read only series with at least one recorded loss. Report incomplete caches."""
    losses, warnings = [], []
    expected = 0
    number = index["round"]["round"]
    for row in sorted(index["rows"], key=lambda r: r["opponent_rank"]):
        rank, rival = row["opponent_rank"], row["opponent"]
        if row["own"] or not row["losses"] or (ranks and rank not in ranks):
            continue
        expected += row["losses"]
        label = f"第{rank}名 {rival.strip()}"
        key = row["replay"]
        if not re.fullmatch(rf"e{number}-[0-9a-f]{{32}}", key or "") or not row["games"]:
            warnings.append(f"{label} 无回放索引")
            continue
        missing, counts = [], Counter()
        for n in sorted(set(row["games"])):
            path = cache / f"{key}-{n}.json"
            if not path.is_file():
                missing.append(str(n))
                continue
            try:
                records = json.loads(path.read_bytes())
                if not records or records[0]["round"] != n or records[0]["code"] != key.split("-")[1]:
                    raise ValueError("回放与场次不符")
                outcome, values = details(records, rival)
            except (ValueError, KeyError, IndexError, StopIteration) as exc:
                warnings.append(f"{label} 第{n}局回放无效 {exc}")
                continue
            counts[outcome] += 1
            if values:
                losses.append((row["outcome"], label, f"{row['wins']}比{row['losses']}", str(n), *values))
        if missing:
            warnings.append(f"{label} 缺第 {','.join(missing)} 局")
        elif [counts[k] for k in "胜负平"] != [row[k] for k in ("wins", "losses", "draws")]:
            warnings.append(f"{label} 缓存赛果与官网比分不符")
    return expected, losses, warnings


def render(number, expected, losses, warnings, markdown=False):
    title = f"第 {number} 轮正式测评，已定位 {len(losses)}/{expected} 局失利"
    yield ("# " if markdown else "") + title
    yield ""
    yield "时序为首击、首锁、二锁、末锁的帧号。侦、突、重分别表示侦察、突击、重装。"
    yield "贴身为前 190 帧敌侦察距我方突击、重装各不超过 1.35 格的帧数。"
    yield "停火为突击、重装末次朝塔开火至终局的帧数，按炮口方向估算。破盾列记录敌塔末盾解除时我方重装位置与其后首次塔伤间隔。— 表示未发生。"
    header = ("对手", "系列", "局", "地图与我方", "我方时序", "对手时序", "我方阵亡",
              "贴身", "停火", "破盾", "终帧/敌塔血")
    for key, group in SERIES.items():
        rows = [row[1:] for row in losses if row[0] == key]
        if not rows:
            continue
        yield ""
        yield ("## " if markdown else "") + f"{group}中的败局，共 {len(rows)} 局"
        yield ""
        if markdown:
            yield "| " + " | ".join(header) + " |"
            yield "|" + "---|" * len(header)
        else:
            yield "  ".join(header)
        for row in rows:
            if markdown:
                yield "| " + " | ".join(s.replace("|", "&#124;") for s in row) + " |"
            else:
                yield "  ".join(row)
    if warnings:
        yield ""
        yield ("## " if markdown else "") + "待核对"
        yield from ("- " + text for text in warnings)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--round", type=int, required=True, help="正式测评轮次")
    parser.add_argument("--ranks", type=int, nargs="+", help="按当轮对手名次筛选")
    parser.add_argument("--markdown", action="store_true", help="在终端输出 Markdown 表格")
    args = parser.parse_args()
    folder = DATA / "evaluation-reviews"
    path = folder / f"round-{args.round}-index.json"
    if not path.exists():
        path = folder / f"round-{args.round}-losses.json"
    if not path.exists():
        parser.error("找不到本地测评索引")
    index = json.loads(path.read_bytes())
    if args.round != index["round"]["round"]:
        parser.error("索引轮次不符")
    result = collect(index, DATA / "review", args.ranks)
    print("\n".join(render(args.round, *result, markdown=args.markdown)))


if __name__ == "__main__":
    main()
