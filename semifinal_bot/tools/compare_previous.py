"""Play all ten maps on both sides before publishing a semifinal candidate.

    python semifinal_bot/tools/compare_previous.py v422

The previous snapshot and the frozen V100..V421 champion each have to
lose more games than they win. Count a shared opponent only once.
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
import re
from zipfile import ZipFile

from build import BUILD, ROOT, build
from local_tournament import MAPS, available_versions, configuration, digest, run_game


def champion():
    from local_native import source_fingerprint
    path = ROOT / "baseline.json"
    if not path.is_file():
        raise ValueError("V100–V421 全量循环赛尚未选出基线")
    data = json.loads(path.read_bytes())
    row = data["winner"]
    version = row["version"]
    if (not re.fullmatch(r"v[1-9][0-9]*", version) or not 100 <= int(version[1:]) <= 421
            or (data["first"], data["last"], data["maps"], data["games"]) != (100, 421, MAPS, 322*321*MAPS)
            or row["games"] != 2*321*MAPS or row["maps"] != [2*321]*MAPS
            or row["red_games"] != row["blue_games"] or row["red_games"] != 321*MAPS
            or source_fingerprint(version) != data["source_sha256"]):
        raise ValueError("最强基线记录不完整或源码已改变")
    return version


def required_opponents(candidate):
    return list(dict.fromkeys([f"v{int(candidate[1:])-1}", champion()]))


def record(games, candidate, opponent):
    expected = {(r, b, i) for i in range(MAPS)
                for r, b in ((candidate, opponent), (opponent, candidate))}
    margins = [[None, None] for _ in range(MAPS)]
    wins = losses = 0
    for game in games:
        key = game["red"], game["blue"], game["map_index"]
        if key not in expected or game["winner"] not in (0, 1, None):
            raise ValueError(f"重复或无效的对局 {key}")
        expected.remove(key)
        side = int(game["blue"] == candidate)
        wins += game["winner"] == side
        losses += game["winner"] == 1 - side
        margins[key[2]][side] = round((game["red_hp"] - game["blue_hp"]) * (1 - 2*side), 2)
    if expected:
        raise ValueError(f"缺少 {len(expected)} 局，不能判定版本强弱")
    return dict(opponent=opponent, wins=wins, draws=2*MAPS-wins-losses,
                losses=losses, margins=margins, passed=wins > losses)


def matches_source(version, archive):
    source = ROOT / version
    files = {p.relative_to(ROOT).as_posix(): p for p in source.rglob("*")
             if p.is_file() and p.name != "submission.json"}
    files.update({"submission.json": source / "submission.json",
                  "common/picojson.h": ROOT / "common/picojson.h"})
    with ZipFile(archive) as package:
        return (len(files) == len(package.namelist()) and set(files) == set(package.namelist())
                and all(package.read(name) == path.read_bytes() for name, path in files.items()))


def ensure_build(version):
    exe = BUILD / f"{version}.exe"
    archive = BUILD / f"semifinal-{version}.zip"
    if not (exe.exists() and archive.exists() and matches_source(version, archive)):
        build(version)


def require_win(archive):
    """Check the actual games and exact artifacts again before uploading."""
    with ZipFile(archive) as package:
        entrypoint = json.loads(package.read("submission.json"))["entrypoint"]
    match = re.fullmatch(r"(v([1-9][0-9]*))/main\.cpp", entrypoint)
    if not match:
        raise ValueError(f"无法确定候选版本 {entrypoint}")
    candidate = match[1]
    fingerprint = digest(archive)
    path = BUILD.parent / "comparisons" / f"{candidate}-{fingerprint}.json"
    if not path.is_file():
        raise ValueError(f"此包未对练，请先运行 python semifinal_bot/tools/compare_previous.py {candidate}")
    report = json.loads(path.read_bytes())
    versions = report["configuration"]["versions"]
    opponents = required_opponents(candidate)
    if versions != [candidate, *opponents] or len(report["results"]) != len(opponents):
        raise ValueError("需要分别与上一版和最强基线完成十图换边对练")
    if (report["candidate"] != candidate or report["sha256"] != fingerprint
            or not matches_source(candidate, archive)
            or not all(matches_source(v, BUILD / f"semifinal-{v}.zip") for v in opponents)
            or configuration(versions) != report["configuration"]):
        raise ValueError("源码、程序或对练环境已改变，请重新对练")
    verified = {}
    for opponent, games in zip(opponents, report["results"]):
        result = record(games["games"], candidate, opponent)
        if not result["passed"]:
            raise ValueError(f"{candidate} 未胜过 {opponent}，请继续迭代")
        verified[opponent] = result
    return verified


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("candidate")
    parser.add_argument("--workers", type=int, default=min(12, os.cpu_count() or 1))
    args = parser.parse_args()
    candidate = args.candidate
    if not re.fullmatch(r"v[1-9][0-9]*", candidate):
        parser.error("请指定候选版本，例如 v422")
    try:
        opponents = required_opponents(candidate)
    except ValueError as exc:
        parser.error(str(exc))
    versions = [candidate, *opponents]
    if candidate in opponents or not set(versions).issubset(available_versions()):
        parser.error("候选与历史目录必须存在，不能与自己对练")
    for version in versions:
        ensure_build(version)
    start = configuration(versions)
    package = BUILD / f"semifinal-{candidate}.zip"
    fingerprint = digest(package)
    results = []
    with ThreadPoolExecutor(max_workers=args.workers) as pool:
        for opponent in opponents:
            jobs = [(r, b, i) for i in range(MAPS)
                    for r, b in ((candidate, opponent), (opponent, candidate))]
            games = list(pool.map(lambda job: run_game(job, 60), jobs))
            result = record(games, candidate, opponent)
            results.append(dict(**result, games=games))
            print(candidate, opponent, "胜/平/负",
                  f"{result['wins']}/{result['draws']}/{result['losses']}",
                  "各图净塔血 [红,蓝]", result["margins"], flush=True)
    if configuration(versions) != start or digest(package) != fingerprint:
        raise RuntimeError("测试过程中程序或压缩包有变动，请重新对练")
    directory = BUILD.parent / "comparisons"
    directory.mkdir(exist_ok=True)
    output = directory / f"{candidate}-{fingerprint}.json"
    output.write_text(json.dumps(dict(candidate=candidate, sha256=fingerprint,
                                      configuration=start, results=results),
                                 indent=2, ensure_ascii=False), encoding="utf-8")
    print(output)
    try:
        require_win(package)
    except ValueError as exc:
        raise SystemExit(str(exc)) from exc
    print(f"{candidate} 已分别胜过上一版和历史最强基线")


if __name__ == "__main__":
    main()
