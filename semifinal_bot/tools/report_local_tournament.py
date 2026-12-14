"""Summarize a completed local tournament, including map and strong-pool results."""

from __future__ import annotations

import argparse
import collections
import json
import sqlite3
from pathlib import Path

from local_tournament import standings
from watch_local_tournament import DEFAULT_RUN


def report(directory: Path) -> str:
    connection = sqlite3.connect((directory / "games.sqlite3").resolve().as_uri() + "?mode=ro", uri=True)
    try:
        config = json.loads(connection.execute("SELECT value FROM meta WHERE key='configuration'").fetchone()[0])
        versions = config["versions"]
        board = standings(connection, versions)
        games = list(connection.execute("SELECT red,blue,map_index,winner,red_hp,blue_hp,ticks,details FROM games"))
    finally:
        connection.close()
    expected = len(versions) * (len(versions) - 1) * config["maps"]
    complete = len(games) == expected
    lines = ["# 复赛历史版本本地对练结果", "",
             f"统计时间为 {__import__('time').strftime('%Y-%m-%d %H:%M:%S %z')}。", "",
             f"已完成 {len(games):,}/{expected:,} 局，共 {len(versions)} 个版本。",
             "完整赛程中，每一对版本均在十张地图上各交换一次阵营，每个版本共 2,000 局。", "",
             "## 结果适用范围", "",
             "结果来自本地下载的官方示例引擎，使用当前技能、草丛、资源点与可破坏掩体。策略与游戏规则保持原样，原生适配层减少了进程启动和逐帧管道通信。",
             "本地胜率描述的是这组历史版本之间的表现。线上规则实现、对手和比赛环境可能存在差异，线上强度仍需另行验证。本轮没有修改官网出战提交。", "",
             "按得分率排名，胜计 1、平计 0.5、负计 0。同分时依次比较平均塔血差与获胜平均帧数。", ""]
    if not complete:
        lines.extend(["**赛程未完成，以下排名为临时结果，尚不能认定最强版本。**", ""])
    lines.extend(["## 综合排名", "",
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
    best = board[0]["version"]
    strong = {row["version"] for row in board[:10]}
    counts = collections.defaultdict(lambda: [0, 0, 0])
    map_names = {}
    opponents = collections.defaultdict(lambda: [0, 0, 0])
    strong_counts = collections.defaultdict(lambda: [0, 0, 0])
    for red, blue, map_index, winner, _, _, _, details in games:
        map_names[map_index] = json.loads(details)["map"]
        for side, version, opponent in ((0, red, blue), (1, blue, red)):
            category = 1 if winner is None else 0 if winner == side else 2
            if version == best:
                counts[map_index][category] += 1
                opponents[opponent][category] += 1
            if version in strong and opponent in strong:
                strong_counts[version][category] += 1
    lines.extend(["", f"## {best.upper()} 的地图表现", "",
                  "| 地图 | 胜 | 平 | 负 | 得分率 |", "| --- | --- | --- | --- | --- |"])
    for map_index, (wins, draws, losses) in sorted(counts.items()):
        total = wins + draws + losses
        lines.append(f"| {map_index} {map_names[map_index]} | {wins} | {draws} | {losses} | {(wins+draws/2)/total:.2%} |")
    lines.extend(["", "## 综合前十之间的交手", "",
                  "这一统计单独观察强版本之间的表现，完整赛程中每版为 180 局。", "",
                  "| 版本 | 胜 | 平 | 负 | 得分率 |", "| --- | --- | --- | --- | --- |"])
    strong_board = sorted(strong_counts.items(), key=lambda item: (
        (item[1][0] + item[1][1] / 2) / sum(item[1]), -int(item[0][1:])), reverse=True)
    for version, (wins, draws, losses) in strong_board:
        lines.append(f"| {version.upper()} | {wins} | {draws} | {losses} | {(wins+draws/2)/(wins+draws+losses):.2%} |")
    reference = [row["version"] for row in board[:10]]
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
