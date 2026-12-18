"""Run a resumable, side-balanced local tournament of semifinal versions."""

from __future__ import annotations

import argparse
import concurrent.futures
import csv
import hashlib
import json
import os
import random
import re
import sqlite3
import subprocess
import sys
import time
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
BOT = ROOT / "semifinal_bot"
BUILD = ROOT / ".local" / "semifinal" / "build"
DEFAULT_RUN = ROOT / ".local" / "semifinal" / "tournament-v0-v100"
NATIVE_RUN = ROOT / ".local" / "semifinal" / "tournament-v0-v100-final"
MATCH = BOT / "tools" / "local_match.py"
ENGINE = ROOT / ".local" / "semifinal" / "example" / "arena"
MAPS = 10
SEED = 20261213


def available_versions() -> list[str]:
    return sorted(
        (p.name for p in BOT.iterdir() if p.is_dir() and re.fullmatch(r"v\d+", p.name)
         and (p / "submission.json").is_file()),
        key=lambda name: int(name[1:]),
    )


def run_versions(directory: Path) -> list[str]:
    """A new candidate built during a tournament must not change its schedule."""
    path = directory / "games.sqlite3"
    if path.is_file():
        connection = sqlite3.connect(path.resolve().as_uri() + "?mode=ro", uri=True)
        try:
            if connection.execute("SELECT 1 FROM sqlite_master WHERE name='meta'").fetchone():
                row = connection.execute("SELECT value FROM meta WHERE key='configuration'").fetchone()
                if row:
                    names = json.loads(row[0])["versions"]
                    if not all(re.fullmatch(r"v\d+", v) for v in names):
                        raise ValueError("Invalid stored roster")
                    return names
        finally:
            connection.close()
    return available_versions()


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def configuration(versions: list[str], backend: str = "process") -> dict:
    paths = [MATCH, *sorted(ENGINE.glob("*.py"))]
    if backend == "native-batch":
        paths.append(Path(__file__).with_name("batch_matches.py"))
    else:
        paths.extend(BUILD / (v + ".exe") for v in versions)
    missing = [str(path) for path in paths if not path.is_file()]
    if missing:
        raise FileNotFoundError("Missing engine or compiled version: " + ", ".join(missing))
    config = {
        "schema": 1,
        "seed": SEED,
        "versions": versions,
        "maps": MAPS,
        "files": {str(path.relative_to(ROOT)): digest(path) for path in paths},
    }
    if backend in ("native", "native-batch"):
        from local_native import NATIVE, source_fingerprint
        config["backend"] = backend
        config["native_sources"] = {version: source_fingerprint(version) for version in versions}
        config["native_libraries"] = {version: digest(NATIVE / (version + (".dll" if os.name == "nt" else ".so")))
                                      for version in versions}
        config["native_adapter"] = digest(Path(__file__).with_name("local_native.py"))
    return config


def rounds(versions: list[str]):
    """Each pair plays once per sweep, exchanging sides on one map."""
    participants: list[str | None] = versions.copy()
    random.Random(SEED).shuffle(participants)
    if len(participants) % 2:
        participants.append(None)
    count = len(participants)
    for sweep in range(MAPS):
        ring = participants.copy()
        for round_number in range(count - 1):
            map_index = (round_number + sweep) % MAPS
            games = []
            for i in range(count // 2):
                left, right = ring[i], ring[count - 1 - i]
                if left is not None and right is not None:
                    games.extend(((left, right, map_index), (right, left, map_index)))
            yield sweep, round_number, games
            ring = [ring[0], ring[-1], *ring[1:-1]]


def run_game(game: tuple[str, str, int], timeout: float) -> dict:
    red, blue, map_index = game
    command = [sys.executable, "-X", "utf8", str(MATCH), "--left", str(BUILD / (red + ".exe")),
               "--right", str(BUILD / (blue + ".exe")), "--map", str(map_index)]
    started = time.monotonic()
    process = subprocess.Popen(
        command, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        text=True, encoding="utf-8", errors="replace",
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
    )
    try:
        stdout, stderr = process.communicate(timeout=timeout)
    except subprocess.TimeoutExpired:
        if os.name == "nt":
            subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False,
                           creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        else:
            process.kill()
        process.communicate()
        raise RuntimeError(f"{red} vs {blue} map {map_index}: exceeded {timeout}s")
    if process.returncode != 0:
        raise RuntimeError(f"{red} vs {blue} map {map_index}: exit {process.returncode}: {stderr[-1800:]}")
    try:
        data = json.loads(stdout.strip().splitlines()[-1])
        result = data["result"]
        if result["winner"] not in (0, 1, None) or len(result["tower_hp"]) != 2:
            raise ValueError("unexpected game result")
        return {"red": red, "blue": blue, "map_index": map_index, "winner": result["winner"],
                "red_hp": float(result["tower_hp"][0]), "blue_hp": float(result["tower_hp"][1]),
                "ticks": int(data["ticks"]), "seconds": time.monotonic() - started,
                "reply_seconds": data.get("max_reply_seconds", []), "details": data}
    except (ValueError, KeyError, IndexError, TypeError, json.JSONDecodeError) as exc:
        raise RuntimeError(f"{red} vs {blue} map {map_index}: invalid output: {stdout[-1000:]}") from exc


def connect_db(path: Path, config: dict) -> sqlite3.Connection:
    connection = sqlite3.connect(path, timeout=30)
    connection.execute("PRAGMA journal_mode=WAL")
    connection.executescript("""
        CREATE TABLE IF NOT EXISTS meta (key TEXT PRIMARY KEY, value TEXT NOT NULL);
        CREATE TABLE IF NOT EXISTS games (
            red TEXT NOT NULL, blue TEXT NOT NULL, map_index INTEGER NOT NULL,
            sweep INTEGER NOT NULL, round_number INTEGER NOT NULL, winner INTEGER,
            red_hp REAL NOT NULL, blue_hp REAL NOT NULL, ticks INTEGER NOT NULL,
            seconds REAL NOT NULL, details TEXT NOT NULL,
            PRIMARY KEY (red, blue, map_index)
        );
        CREATE TABLE IF NOT EXISTS failures (
            red TEXT NOT NULL, blue TEXT NOT NULL, map_index INTEGER NOT NULL,
            occurred_at REAL NOT NULL, error TEXT NOT NULL
        );
    """)
    encoded = json.dumps(config, ensure_ascii=False, sort_keys=True)
    old = connection.execute("SELECT value FROM meta WHERE key='configuration'").fetchone()
    if old and old[0] != encoded:
        connection.close()
        raise RuntimeError("Engine, compiled versions or tournament configuration changed; use a new run directory")
    connection.execute("INSERT OR IGNORE INTO meta VALUES ('configuration', ?)", (encoded,))
    connection.commit()
    return connection


def standings(connection: sqlite3.Connection, versions: list[str], *, exclude_map: int | None = None) -> list[dict]:
    """Rank the selected pool using only matches between pool members."""
    table = empty_table(versions)
    update_table(table, connection.execute(
        "SELECT red,blue,map_index,winner,red_hp,blue_hp,ticks FROM games"), exclude_map)
    return ranked_table(table)


def empty_table(versions):
    return {v: {"version": v, "games": 0, "wins": 0, "draws": 0, "losses": 0,
                 "points": 0.0, "tower_difference": 0.0, "win_ticks": 0,
                 "red_games": 0, "blue_games": 0, "maps": [0] * MAPS} for v in versions}


def update_table(table, games, exclude_map=None):
    for red, blue, map_index, winner, red_hp, blue_hp, ticks in games:
        if red not in table or blue not in table or map_index == exclude_map:
            continue
        for side, name, own, other in ((0, red, red_hp, blue_hp), (1, blue, blue_hp, red_hp)):
            row = table[name]
            row["games"] += 1
            row["red_games" if side == 0 else "blue_games"] += 1
            row["maps"][map_index] += 1
            row["tower_difference"] += own - other
            if winner is None:
                row["draws"] += 1
                row["points"] += 0.5
            elif winner == side:
                row["wins"] += 1
                row["points"] += 1
                row["win_ticks"] += ticks
            else:
                row["losses"] += 1


def ranked_table(table):
    for row in table.values():
        count = row["games"]
        row["point_rate"] = row["points"] / count if count else None
        row["average_tower_difference"] = row["tower_difference"] / count if count else None
        row["average_winning_ticks"] = row["win_ticks"] / row["wins"] if row["wins"] else None
    return sorted(table.values(), key=lambda row: (
        row["point_rate"] if row["point_rate"] is not None else -1,
        row["average_tower_difference"] if row["average_tower_difference"] is not None else -1000,
        -(row["average_winning_ticks"] if row["average_winning_ticks"] is not None else 1e9),
        -int(row["version"][1:]),
    ), reverse=True)


def publish_file(temporary: Path, target: Path, *, required: bool = True) -> None:
    """Readers on Windows can briefly deny replacement of a published file."""
    for delay in (0, .02, .05, .1, .25, .5, 1., 2.):
        if delay:
            time.sleep(delay)
        try:
            temporary.replace(target)
            return
        except PermissionError as exc:
            error = exc
    if required:
        raise error
    print(f"Skipping busy {target.name} until the next progress update: {error}",
          file=sys.stderr, flush=True)


def write_status(directory: Path, connection: sqlite3.Connection, versions: list[str],
                 target: int, started: float, session_start: int, state: str, *, table=None) -> None:
    board = standings(connection, versions) if table is None else ranked_table(table)
    completed = sum(row["games"] for row in board) // 2
    elapsed = max(0.001, time.monotonic() - started)
    speed = (completed - session_start) / elapsed
    status = {"state": state, "completed_games": completed, "total_games": target,
              "session_games": completed - session_start, "session_seconds": round(elapsed, 1),
              "games_per_second": round(speed, 3),
              "estimated_remaining_seconds": round((target - completed) / speed, 1) if speed > 0 else None,
              "failure_count": connection.execute("SELECT COUNT(*) FROM failures").fetchone()[0],
              "minimum_games_per_version": min(row["games"] for row in board),
              "maximum_games_per_version": max(row["games"] for row in board),
              "updated_at": time.strftime("%Y-%m-%dT%H:%M:%S%z"),
              "note": "Each pair plays all ten maps with both starting sides. Rankings during the run are provisional.",
              "standings": board}
    temporary = directory / "status.tmp.json"
    temporary.write_text(json.dumps(status, ensure_ascii=False, indent=2), encoding="utf-8")
    publish_file(temporary, directory / "status.json", required=state not in ("running", "stopping"))
    csv_temp = directory / "standings.tmp.csv"
    with csv_temp.open("w", encoding="utf-8-sig", newline="") as stream:
        columns = ("version", "games", "wins", "draws", "losses", "points", "point_rate",
                   "average_tower_difference", "average_winning_ticks", "red_games", "blue_games")
        writer = csv.DictWriter(stream, fieldnames=columns, extrasaction="ignore")
        writer.writeheader()
        writer.writerows(board)
    publish_file(csv_temp, directory / "standings.csv", required=False)
    top = ", ".join(f"{row['version']} {row['point_rate']:.1%} ({row['games']})"
                    for row in board[:5] if row["point_rate"] is not None)
    eta = status["estimated_remaining_seconds"]
    print(f"{state} {completed:,}/{target:,} games, {speed:.2f} games/s, "
          f"ETA {eta / 3600:.2f}h; provisional top: {top}", flush=True) if eta is not None else \
        print(f"{state} {completed:,}/{target:,} games; collecting results", flush=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--workers", type=int, default=os.cpu_count() or 1)
    parser.add_argument("--backend", choices=("process", "native"), default="native")
    parser.add_argument("--build-workers", type=int, default=4)
    parser.add_argument("--run-dir", type=Path)
    parser.add_argument("--timeout", type=float, default=120.0)
    parser.add_argument("--status-seconds", type=float, default=20.0)
    parser.add_argument("--max-games", type=int, help="Stop after this many total completed games")
    args = parser.parse_args()
    if (args.workers < 1 or args.build_workers < 1 or args.status_seconds <= 0 or args.timeout <= 0
            or (args.max_games is not None and args.max_games < 1)):
        parser.error("workers, timeout and max-games must be positive")
    args.run_dir = args.run_dir or (NATIVE_RUN if args.backend == "native" else DEFAULT_RUN)
    versions = run_versions(args.run_dir)
    if len(versions) < 2:
        parser.error("At least two compiled strategy versions are required")
    if args.backend == "native":
        from local_native import build_native, run_native_game
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.build_workers) as builders:
            list(builders.map(build_native, versions))
        game_function = run_native_game
        executor = concurrent.futures.ProcessPoolExecutor
    else:
        game_function = run_game
        executor = concurrent.futures.ThreadPoolExecutor
    config = configuration(versions, args.backend)
    total = len(versions) * (len(versions) - 1) * MAPS
    args.run_dir.mkdir(parents=True, exist_ok=True)
    connection = connect_db(args.run_dir / "games.sqlite3", config)
    done = set(connection.execute("SELECT red,blue,map_index FROM games"))
    initial = len(done)
    started = time.monotonic()
    last_status = started
    print(f"versions={len(versions)} total_games={total:,} workers={args.workers} "
          f"already_completed={initial:,} run_dir={args.run_dir}", flush=True)
    failures = []
    (args.run_dir / "pid.json").write_text(json.dumps({"pid": os.getpid(), "backend": args.backend,
                                                      "workers": args.workers}), encoding="utf-8")
    write_status(args.run_dir, connection, versions, total, started, initial, "running")
    def pending_games():
        for sweep, round_number, games in rounds(versions):
            for game in games:
                if game not in done:
                    yield sweep, round_number, game

    work = iter(pending_games())
    submitted = initial
    interrupted = False
    try:
        with executor(max_workers=args.workers) as pool:
            futures = {}
            def fill_queue():
                nonlocal submitted, interrupted
                if (args.run_dir / "stop").exists():
                    interrupted = True
                    return
                while len(futures) < args.workers * 3:
                    if failures or (args.max_games is not None and submitted >= args.max_games):
                        return
                    item = next(work, None)
                    if item is None:
                        return
                    sweep, round_number, game = item
                    futures[pool.submit(game_function, game, args.timeout)] = item
                    submitted += 1

            fill_queue()
            while futures:
                completed, _ = concurrent.futures.wait(futures, timeout=1,
                    return_when=concurrent.futures.FIRST_COMPLETED)
                for future in completed:
                    sweep, round_number, game = futures.pop(future)
                    try:
                        result = future.result()
                    except Exception as exc:
                        error = str(exc)
                        failures.append((game, error))
                        connection.execute("INSERT INTO failures VALUES (?,?,?,?,?)", (*game, time.time(), error))
                        print("FAILED", error, flush=True)
                        continue
                    connection.execute("INSERT INTO games VALUES (?,?,?,?,?,?,?,?,?,?,?)", (
                        result["red"], result["blue"], result["map_index"], sweep, round_number,
                        result["winner"], result["red_hp"], result["blue_hp"], result["ticks"],
                        result["seconds"], json.dumps(result["details"], ensure_ascii=False)))
                    done.add(game)
                if time.monotonic() - last_status >= args.status_seconds:
                    connection.commit()
                    write_status(args.run_dir, connection, versions, total, started, initial,
                                 "stopping" if interrupted else "running")
                    last_status = time.monotonic()
                fill_queue()
        state = "failed" if failures else "complete" if len(done) == total else "paused"
        write_status(args.run_dir, connection, versions, total, started, initial, state)
        if failures:
            raise SystemExit(f"{len(failures)} games failed; inspect failures before resuming")
    finally:
        connection.commit()
        connection.close()


if __name__ == "__main__":
    main()
