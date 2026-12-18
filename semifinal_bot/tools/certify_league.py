"""Freeze the completed V0..V440 local league without changing its files.

    python -X utf8 semifinal_bot/tools/certify_league.py

The legacy baseline and latest working tree are separate from this selection.
"""

import argparse
from contextlib import closing
import hashlib
import json
import math
import os
from pathlib import Path
import sqlite3
from tempfile import NamedTemporaryFile

from build import BUILD, ROOT
from local_tournament import MAPS, configuration, standings
from report_local_tournament import check_results


LAST = 440
NAME = f"baseline-v0-v{LAST}.json"
RUN = BUILD.parent / f"league-v0-v{LAST}"


def fingerprint(obj):
    body = json.dumps(obj, sort_keys=True, separators=(",", ":"), allow_nan=False)
    return hashlib.sha256(body.encode()).hexdigest()


def same_standings(recorded, board):
    # Floating-point sums may arrive in a different order after a resume.
    if len(recorded) != len(board):
        return False
    for saved, row in zip(recorded, board):
        for key, value in row.items():
            if isinstance(value, float):
                if not math.isclose(value, saved[key], rel_tol=1e-10, abs_tol=1e-8):
                    return False
            elif value != saved[key]:
                return False
    return True


def certify(directory):
    """Verify a completed, checkpointed run. Never create a DB, WAL or lock file."""
    from historical_league import BLOCK
    versions = [f"v{i}" for i in range(LAST + 1)]
    games = len(versions) * LAST * MAPS
    per_version = 2 * LAST * MAPS
    path = directory / "status.json"
    raw = path.read_bytes()
    status = json.loads(raw)
    if (status.get("state") != "complete" or status.get("total_games") != games
            or status.get("completed_games") != games
            or status.get("minimum_games_per_version") != per_version
            or status.get("maximum_games_per_version") != per_version):
        raise ValueError("全量联赛尚未完整结算，不能使用临时排名")

    database = directory / "games.sqlite3"
    wal = Path(str(database) + "-wal")
    if wal.exists() and wal.stat().st_size:
        raise ValueError("联赛数据库还有未归档日志，请等主进程退出")
    uri = database.resolve().as_uri() + "?mode=ro&immutable=1"
    with closing(sqlite3.connect(uri, uri=True)) as db:
        metadata = db.execute("SELECT value FROM meta WHERE key='configuration'").fetchone()
        expected = dict(configuration(versions, "native-batch"), block=BLOCK)
        if not metadata or json.loads(metadata[0]) != expected:
            raise ValueError("联赛版本、源码、编译产物或对练环境与记录不符")
        # check_results verifies membership, outcomes and key ranges. Its
        # count proves completeness only with this exact integer key domain.
        keys = {r[1]: r[5] for r in db.execute("PRAGMA table_info(games)") if r[5]}
        if (keys != {"red": 1, "blue": 2, "map_index": 3} or
                db.execute("SELECT 1 FROM games WHERE typeof(map_index) != 'integer' "
                           "OR typeof(ticks) != 'integer' OR ticks > 1200 "
                           "OR red_hp > 300 OR blue_hp > 300 LIMIT 1").fetchone()
                or check_results(db, versions, MAPS) != games):
            raise ValueError("数据库缺少完整的十图换边赛程或含无效赛果")
        board = standings(db, versions)
    for row in board:
        if (row["maps"] != [2 * LAST] * MAPS or row["games"] != per_version
                or row["red_games"] != LAST * MAPS or row["blue_games"] != LAST * MAPS):
            raise ValueError(f"{row['version']} 的十图换边记录不完整")
    if (not same_standings(status["standings"], board)
            or status.get("winner") != board[0]["version"] or path.read_bytes() != raw):
        raise ValueError("联赛状态或排名与数据库重算结果不符")
    winner = board[0]
    data = dict(first=0, last=LAST, maps=MAPS, games=games, state="complete",
                winner=winner, source_sha256=expected["native_sources"][winner["version"]],
                configuration_sha256=fingerprint(expected), standings_sha256=fingerprint(board))
    return dict(data, record_sha256=fingerprint(data))


def freeze(path, data):
    """Publish a complete certificate once, rejecting different replacements."""
    with NamedTemporaryFile(dir=path.parent, delete=False) as output:
        temp = Path(output.name)
        output.write((json.dumps(data, indent=2, ensure_ascii=False) + "\n").encode())
    try:
        try:
            os.link(temp, path)
        except FileExistsError:
            if json.loads(path.read_bytes()) != data:
                raise ValueError(f"已有不同的认证基线，未覆盖 {path}") from None
    finally:
        temp.unlink()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="仅校验，不保存新基线")
    args = parser.parse_args()
    try:
        data = certify(RUN)
        if not args.check:
            freeze(ROOT / NAME, data)
    except (OSError, sqlite3.Error, KeyError, ValueError, TypeError) as exc:
        raise SystemExit(f"基线认证失败，{exc}") from exc
    print(f"已验证 {data['games']:,} 局，冠军 {data['winner']['version']}。")
    if not args.check:
        print(ROOT / NAME)


if __name__ == "__main__":
    main()
