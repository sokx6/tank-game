"""Run the frozen baseline league or a separate V0..VN full round robin."""

import argparse
from concurrent.futures import FIRST_COMPLETED, ProcessPoolExecutor, ThreadPoolExecutor, wait
import json
import os
from contextlib import closing
import sqlite3
import time

from batch_matches import run_block
from local_native import build_native
from local_tournament import (BOT, BUILD, MAPS, configuration, connect_db, empty_table,
                              publish_file, standings, update_table, write_status)
from report_local_tournament import check_results, pool_summary, report
from versioning import copy_version


RUN = BUILD.parent / "tournament-v100-v421-final"
VERSIONS = [f"v{i}" for i in range(100, 422)]
BLOCK = 23


def schedule(versions, size=BLOCK):
    blocks = [versions[i:i+size] for i in range(0, len(versions), size)]
    count = len(blocks)
    for sweep in range(MAPS):
        # Cycle opponents, pairing both colors on the same map.
        for gap in [*range(1, count // 2 + 1), count]:
            for i in range(count):
                j = (i + gap) % count
                if (gap * 2 == count and i > j) or (i == j and len(blocks[i]) == 1):
                    continue
                m = (i + gap + sweep) % MAPS
                yield blocks[i], blocks[j], m
                if i != j:
                    yield blocks[j], blocks[i], m


def run_job(job):
    start = time.monotonic()
    games = run_block(job)
    return games, time.monotonic() - start


def save_block(db, table, number, m, games, seconds):
    rows = []
    for red, blue, details in games:
        result = details["result"]
        rows.append((red, blue, m, m, number, result["winner"], *result["tower_hp"],
                     details["ticks"], seconds / len(games), json.dumps(details, ensure_ascii=False)))
    # An interrupted block leaves either every match or none in the database.
    with db:
        db.executemany("INSERT INTO games VALUES (?,?,?,?,?,?,?,?,?,?,?)", rows)
    update_table(table, (r[:3] + r[5:9] for r in rows))


def play(db, directory, versions, workers):
    table = empty_table(versions)
    update_table(table, db.execute("SELECT red,blue,map_index,winner,red_hp,blue_hp,ticks FROM games"))
    done = dict(db.execute("SELECT round_number,COUNT(*) FROM games GROUP BY round_number"))
    initial = completed = sum(done.values())
    started = last = time.monotonic()
    total = len(versions) * (len(versions)-1) * MAPS
    pending = []
    for n, (reds, blues, m) in enumerate(schedule(versions)):
        if n not in done:
            pending.append((n, (reds, blues, m)))
        elif done.pop(n) != len(reds)*len(blues) - len(set(reds) & set(blues)):
            raise ValueError(f"Incomplete block {n}")
    if done:
        raise ValueError("Unknown blocks in database")
    todo = iter(pending)

    def publish(state):
        write_status(directory, db, versions, total, started, initial, state, table=table)

    publish("running")
    error_message = None
    try:
        with ProcessPoolExecutor(max_workers=workers) as pool:
            futures = {}
            while True:
                stopping = bool(error_message) or (directory / "stop").exists()
                while not stopping and len(futures) < workers:
                    item = next(todo, None)
                    if item is None:
                        break
                    n, job = item
                    futures[pool.submit(run_job, job)] = n, job
                if not futures:
                    break
                ready, _ = wait(futures, timeout=3, return_when=FIRST_COMPLETED)
                for future in ready:
                    number, (reds, blues, m) = futures.pop(future)
                    try:
                        games, seconds = future.result()
                        save_block(db, table, number, m, games, seconds)
                    except Exception as error:
                        error_message = f"block {number}: {error}"
                        with db:
                            db.execute("INSERT INTO failures VALUES (?,?,?,?,?)",
                                       (reds[0], blues[0], m, time.time(), error_message))
                        print(error_message, flush=True)
                        publish("stopping")
                        continue
                    completed += len(games)
                if time.monotonic() - last >= 15:
                    publish("stopping" if stopping else "running")
                    last = time.monotonic()
        if error_message:
            raise RuntimeError(error_message)
    except BaseException:
        publish("failed")
        raise
    if completed != total:
        publish("paused")
        return False
    publish("verifying")
    return True


def certified_winner(db, versions):
    total = len(versions)*(len(versions)-1)*MAPS
    if check_results(db, versions, MAPS) != total:
        raise ValueError("A baseline requires the entire schedule")
    board = standings(db, versions)
    for row in board:
        if (row["red_games"] != row["blue_games"] or
                row["maps"] != [2*(len(versions)-1)]*MAPS):
            raise ValueError(f"Missing sides or maps for {row['version']}")
    return board[0]


def finish(db, directory, config):
    if configuration(VERSIONS, "native-batch") != config:
        raise RuntimeError("Tournament inputs changed during the run")
    winner = certified_winner(db, VERSIONS)
    best = winner["version"]
    summary = dict(first=100, last=421, maps=MAPS, games=len(VERSIONS)*(len(VERSIONS)-1)*MAPS,
                   winner=winner, source_sha256=config["native_sources"][best])
    selection = BOT / "baseline.json"
    if selection.exists() and json.loads(selection.read_bytes()) != summary:
        raise ValueError("A different baseline is already recorded")
    if not (BOT / "latest").exists():
        copy_version(BOT / best, BOT / "latest")
    if not selection.exists():
        with selection.open("x", encoding="utf-8") as file:
            file.write(json.dumps(summary, indent=2, ensure_ascii=False) + "\n")
    print("Baseline", best, winner, flush=True)
    (directory / "report.md").write_text(report(directory), encoding="utf-8")
    status = json.loads((directory / "status.json").read_bytes())
    status.update(state="complete", baseline=best, estimated_remaining_seconds=0)
    (directory / "status.tmp.json").write_text(json.dumps(status, indent=2), encoding="utf-8")
    publish_file(directory / "status.tmp.json", directory / "status.json")


def finish_all(db, directory, config):
    versions = config["versions"]
    if configuration(versions, "native-batch") != config:
        raise RuntimeError("Tournament inputs changed during the run")
    winner = certified_winner(db, versions)
    board = standings(db, versions)
    status = json.loads((directory / "status.json").read_bytes())
    best = winner["version"]
    lines = [f"# {versions[0].upper()} 至 {versions[-1].upper()} 全量对练",
             "", f"冠军为 {best.upper()}。胜计 1 分，平计 0.5 分，负计 0 分。",
             "", *pool_summary(board)]
    (directory / "report.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    status.update(state="complete", winner=best, estimated_remaining_seconds=0)
    (directory / "status.tmp.json").write_text(json.dumps(status, indent=2), encoding="utf-8")
    publish_file(directory / "status.tmp.json", directory / "status.json")
    print(f"冠军 {best.upper()}  {winner['wins']} 胜 {winner['draws']} 平 "
          f"{winner['losses']} 负  得分率 {winner['point_rate']:.2%}", flush=True)
    print(directory / "report.md", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--workers", type=int, default=os.cpu_count() or 1)
    parser.add_argument("--build-workers", type=int, default=4)
    parser.add_argument("--through", type=int, help="Rank V0 through this version in a separate directory")
    parser.add_argument("--plan", action="store_true", help="Check roster and schedule without starting games")
    args = parser.parse_args()
    if min(args.workers, args.build_workers) < 1:
        parser.error("worker counts must be positive")
    versions, directory = VERSIONS, RUN
    if args.through is not None:
        if args.through < 1:
            parser.error("--through must be at least 1")
        versions = [f"v{i}" for i in range(args.through + 1)]
        directory = BUILD.parent / f"league-v0-v{args.through}"
    for version in versions:
        manifest = json.loads((BOT / version / "submission.json").read_bytes())
        for name in [manifest["entrypoint"], *manifest.get("sources", [])]:
            if not (BOT / name).is_file():
                parser.error(f"Missing {version} source: {name}")
    total = sum(len(a)*len(b)-len(set(a) & set(b)) for a,b,_ in schedule(versions))
    if total != len(versions)*(len(versions)-1)*MAPS:
        raise RuntimeError("Incorrect tournament length")
    print(f"{versions[0]}..{versions[-1]}  {len(versions)} 个版本  {total:,} 局  "
          f"每版 {2*(len(versions)-1)*MAPS:,} 局  {directory}", flush=True)
    if args.plan:
        return
    directory.mkdir(parents=True, exist_ok=True)
    # This lock is released by the OS if the coordinator crashes. Keep it
    # separate from the results DB, which must stay readable during play.
    with closing(sqlite3.connect(directory / "lock.sqlite3", timeout=0)) as lock:
        try:
            lock.execute("BEGIN EXCLUSIVE")
        except sqlite3.OperationalError as exc:
            raise SystemExit("The historical tournament is already running") from exc
        execute(args, directory, versions)


def execute(args, directory, versions):
    pid = directory / "pid.json"
    pid.write_text(json.dumps(dict(pid=os.getpid(), workers=args.workers)), encoding="utf-8")
    print(f"Checking {len(versions)} versions, {args.workers} workers", flush=True)
    with ThreadPoolExecutor(max_workers=args.build_workers) as builders:
        for n, _ in enumerate(builders.map(build_native, versions), 1):
            if n % 20 == 0 or n == len(versions):
                print(f"编译检查 {n}/{len(versions)}", flush=True)
    config = configuration(versions, "native-batch")
    db = connect_db(directory / "games.sqlite3", dict(config, block=BLOCK))
    try:
        if play(db, directory, versions, args.workers):
            if args.through is None:
                finish(db, directory, config)
            else:
                finish_all(db, directory, config)
    finally:
        db.close()


if __name__ == "__main__":
    main()
