"""Choose the V100..V421 baseline by a complete local round robin. No network."""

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
                              standings, update_table, write_status)
from report_local_tournament import check_results, report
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
    (directory / "status.tmp.json").replace(directory / "status.json")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--workers", type=int, default=os.cpu_count() or 1)
    parser.add_argument("--build-workers", type=int, default=4)
    args = parser.parse_args()
    if min(args.workers, args.build_workers) < 1:
        parser.error("worker counts must be positive")
    RUN.mkdir(parents=True, exist_ok=True)
    # This lock is released by the OS if the coordinator crashes. Keep it
    # separate from the results DB, which must stay readable during play.
    with closing(sqlite3.connect(RUN / "lock.sqlite3", timeout=0)) as lock:
        try:
            lock.execute("BEGIN EXCLUSIVE")
        except sqlite3.OperationalError as exc:
            raise SystemExit("The historical tournament is already running") from exc
        execute(args)


def execute(args):
    pid = RUN / "pid.json"
    pid.write_text(json.dumps(dict(pid=os.getpid(), workers=args.workers)), encoding="utf-8")
    print(f"Checking {len(VERSIONS)} versions, {args.workers} workers", flush=True)
    with ThreadPoolExecutor(max_workers=args.build_workers) as builders:
        list(builders.map(build_native, VERSIONS))
    config = configuration(VERSIONS, "native-batch")
    db = connect_db(RUN / "games.sqlite3", dict(config, block=BLOCK))
    try:
        if play(db, RUN, VERSIONS, args.workers):
            finish(db, RUN, config)
    finally:
        db.close()


if __name__ == "__main__":
    main()
