"""Summarize a completed local tournament, including map and strong-pool results."""

from __future__ import annotations

import argparse
import collections
import json
import sqlite3
import time
from pathlib import Path

from local_tournament import NATIVE_RUN as DEFAULT_RUN, standings


def check_results(connection: sqlite3.Connection, versions: list[str], maps: int) -> int:
    """The primary key ensures uniqueness. Check the full key domain and outcomes."""
    pool = set(versions)
    count = 0
    for red, blue, map_index, winner, hp0, hp1, ticks in connection.execute(
            "SELECT red,blue,map_index,winner,red_hp,blue_hp,ticks FROM games"):
        if red not in pool or blue not in pool or red == blue or not 0 <= map_index < maps:
            raise ValueError(f"Unexpected match key: {red}, {blue}, {map_index}")
        if ticks <= 0 or hp0 < 0 or hp1 < 0 or winner != (0 if hp0 > hp1 else 1 if hp1 > hp0 else None):
            raise ValueError(f"Invalid outcome: {red}, {blue}, {map_index}")
        count += 1
    return count


def pool_summary(board: list[dict]) -> list[str]:
    lines = ["| 排名 | 版本 | 对局 | 胜 | 平 | 负 | 胜率 | 得分率 |",
             "| --- | --- | --- | --- | --- | --- | --- | --- |"]
    for rank, row in enumerate(board, 1):
        if row["games"]:
            lines.append(f"| {rank} | {row['version'].upper()} | {row['games']} | {row['wins']} | "
                         f"{row['draws']} | {row['losses']} | {row['wins']/row['games']:.2%} | "
                         f"{row['point_rate']:.2%} |")
    return lines


def report(directory: Path) -> str:
    connection = sqlite3.connect((directory / "games.sqlite3").resolve().as_uri() + "?mode=ro", uri=True)
    try:
        # Hold a single read snapshot even when the next batch finishes mid-report.
        connection.execute("BEGIN")
        config = json.loads(connection.execute("SELECT value FROM meta WHERE key='configuration'").fetchone()[0])
        versions = config["versions"]
        maps = config["maps"]
        count = check_results(connection, versions, maps)
        expected = len(versions) * (len(versions) - 1) * maps
        complete = count == expected
        board = standings(connection, versions)
        primary = [v for v in versions if v != "v0"]
        if len(primary) < 2:
            primary = versions
        ranked = standings(connection, primary)
        best = ranked[0]["version"]
        strong = [row["version"] for row in ranked[:10]]
        strong_board = standings(connection, strong)
        games = list(connection.execute(
            "SELECT red,blue,map_index,winner,json_extract(details,'$.map') FROM games"))
        without = []
        if complete and maps > 1:
            for m in range(maps):
                reduced = standings(connection, primary, exclude_map=m)
                rank = next(i for i, row in enumerate(reduced, 1) if row["version"] == best)
                without.append((m, reduced[0], rank, reduced[rank-1]))
    finally:
        connection.close()
    per_version = (len(versions) - 1) * maps * 2
    primary_count = sum(row["games"] for row in ranked) // 2
    lines = ["# 复赛历史版本本地对练结果", "",
             f"统计时间为 {time.strftime('%Y-%m-%d %H:%M:%S %z')}。", "",
             f"已完成 {len(games):,}/{expected:,} 局，共 {len(versions)} 个版本。",
             f"完整赛程中，每一对版本在 {maps} 张地图上各交换一次阵营，每个版本共 {per_version:,} 局。", "",
             "## 结果适用范围", "",
             "结果来自本地下载的官方示例引擎，使用当前技能、草丛、资源点与可破坏掩体。策略与游戏规则保持原样，原生适配层减少了进程启动和逐帧管道通信。",
             "本地胜率描述的是这组历史版本之间的表现。线上规则实现、对手和比赛环境可能存在差异，线上强度仍需另行验证。", "",
             "按得分率排名，胜计 1、平计 0.5、负计 0。同分时依次比较平均塔血差与获胜平均帧数。", ""]
    if not complete:
        lines.extend(["**赛程未完成，以下排名为临时结果，尚不能认定最强版本。**", ""])
    if primary != versions:
        lines.extend([f"## 去掉基线 V0 后的 {len(primary)} 个版本", "",
                      f"排除双方任意一方为 V0 的对局后，剩余 {primary_count:,} 局。下文分地图、阵营和前十交手均按此范围统计。", ""])
    if complete:
        first, second = ranked[:2]
        gap = (first["point_rate"] - second["point_rate"]) * 100
        highest = max(ranked, key=lambda row: row["wins"])
        lines.extend([f"**{best.upper()} 得分率第一**，{first['wins']} 胜 {first['draws']} 平 {first['losses']} 负，"
                      f"得分率 {first['point_rate']:.2%}，领先 {second['version'].upper()} {gap:.2f} 个百分点。",
                      f"按胜局数排序，最高为 {highest['version'].upper()}，胜率 {highest['wins']/highest['games']:.2%}。"
                      f"加回 V0 后，综合第一为 {board[0]['version'].upper()}。", ""])
    if primary != versions:
        lines.extend([*pool_summary(ranked[:10]), ""])
    lines.extend(["## 包含全部版本的综合排名", "",
                  "| 排名 | 版本 | 局数 | 胜 | 平 | 负 | 胜率 | 得分率 | 平均塔血差 | 获胜平均秒数 |",
                  "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |"])
    for rank, row in enumerate(board, 1):
        count = row["games"]
        if not count:
            continue
        seconds = f"{row['average_winning_ticks'] / 10:.2f}" if row["average_winning_ticks"] is not None else "—"
        lines.append(f"| {rank} | {row['version'].upper()} | {count} | {row['wins']} | {row['draws']} | "
                     f"{row['losses']} | {row['wins']/count:.2%} | {row['point_rate']:.2%} | "
                     f"{row['average_tower_difference']:.2f} | {seconds} |")
    counts = collections.defaultdict(lambda: [0, 0, 0])
    by_side = collections.defaultdict(lambda: [0, 0, 0])
    map_names = {}
    opponents = collections.defaultdict(lambda: [0, 0, 0])
    members = set(primary)
    for red, blue, map_index, winner, map_name in games:
        map_names[map_index] = map_name
        if best not in (red, blue) or red not in members or blue not in members:
            continue
        side = 0 if red == best else 1
        category = 1 if winner is None else 0 if winner == side else 2
        counts[map_index][category] += 1
        by_side[side][category] += 1
        opponents[blue if side == 0 else red][category] += 1
    lines.extend(["", f"## {best.upper()} 的地图表现", "",
                  "| 地图 | 胜 | 平 | 负 | 得分率 |", "| --- | --- | --- | --- | --- |"])
    for map_index, (wins, draws, losses) in sorted(counts.items()):
        total = wins + draws + losses
        lines.append(f"| {map_index} {map_names[map_index]} | {wins} | {draws} | {losses} | {(wins+draws/2)/total:.2%} |")
    lines.extend(["", f"## {best.upper()} 的阵营表现", "",
                  "| 阵营 | 胜 | 平 | 负 | 得分率 |", "| --- | --- | --- | --- | --- |"])
    for side, (wins, draws, losses) in sorted(by_side.items()):
        lines.append(f"| {'红' if side == 0 else '蓝'} | {wins} | {draws} | {losses} | "
                     f"{(wins+draws/2)/(wins+draws+losses):.2%} |")
    if without:
        lines.extend(["", "## 地图对第一名的影响", "",
                      f"依次去掉一整张地图，重新计算其余地图的排名。{best.upper()} 在 "
                      f"{sum(rank == 1 for _, _, rank, _ in without)}/{maps} 次复算中保持第一。", "",
                      f"| 排除地图 | 第一名 | 第一名得分率 | {best.upper()} 排名 | {best.upper()} 得分率 |",
                      "| --- | --- | --- | --- | --- |"])
        for m, leader, rank, current in without:
            lines.append(f"| {m} {map_names[m]} | {leader['version'].upper()} | {leader['point_rate']:.2%} | "
                         f"{rank} | {current['point_rate']:.2%} |")
    lines.extend(["", "## 综合前十之间的交手", "",
                  f"仅统计前十相互之间的对局，完整赛程中每版为 {(len(strong)-1)*maps*2} 局。",
                  "这些版本由同一批赛果选出，结果可帮助辨别对手构成的影响。", "",
                  *pool_summary(strong_board)])
    reference = strong.copy()
    reference.extend(v for v in ("v98", "v99", "v100") if v not in reference)
    lines.extend(["", f"## {best.upper()} 对主要版本的交手", "",
                  "| 对手 | 胜 | 平 | 负 | 得分率 |", "| --- | --- | --- | --- | --- |"])
    for version in reference:
        if version in opponents:
            wins, draws, losses = opponents[version]
            lines.append(f"| {version.upper()} | {wins} | {draws} | {losses} | {(wins+draws/2)/(wins+draws+losses):.2%} |")
    return "\n".join(lines) + "\n"


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run-dir", type=Path, default=DEFAULT_RUN)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    output = args.output or args.run_dir / "report.md"
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(report(args.run_dir), encoding="utf-8")
    print(output)


if __name__ == "__main__":
    main()
