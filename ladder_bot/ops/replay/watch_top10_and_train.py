# /// script
# dependencies = ["numpy==2.3.2", "scikit-learn==1.7.1", "websockets==15.0.1"]
# ///
"""Capture public top-rank ladder streams and retrain MotionForecast on new games."""

from __future__ import annotations

import argparse
import asyncio
import gzip
import json
import os
import subprocess
import sys
import time
from contextlib import asynccontextmanager
from dataclasses import dataclass, field
from datetime import datetime
from pathlib import Path
from urllib.request import Request, urlopen

import websockets
from websockets.exceptions import ConnectionClosed


ROOT = Path(__file__).resolve().parents[3]
TRAINER = ROOT / "ladder_bot" / "train_motion_forecast.py"
DEFAULT_TOKEN_FILE = ROOT / ".local" / "api.txt"
DEFAULT_REPLAYS = ROOT / "ladder_bot" / "results" / "online_replays"
DEFAULT_BASELINE = ROOT / "ladder_bot" / "v164" / "MotionForecast.h"
DEFAULT_OUTPUT_ROOT = ROOT / ".local" / "motionforecast" / "live_top10"
BASE_URL = "https://tank.dian.org.cn"
WATCH_URL = "wss://tank.dian.org.cn/ws/watch"
RULE_VERSION = "2.7-prelim"


def read_token(path: Path) -> str:
    import re

    text = path.read_text(encoding="utf-8")
    matches = re.findall(r"(?i)Authorization:\s*Bearer\s+([A-Za-z0-9._~-]+)", text)
    if not matches:
        raise RuntimeError(f"No Bearer token found in {path}")
    return matches[-1]


def load_rankings(token: str, top_count: int) -> list[dict]:
    request = Request(
        BASE_URL + "/api/rank-challenge",
        headers={"Authorization": f"Bearer {token}", "Cookie": f"seedcup_session={token}"},
    )
    with urlopen(request, timeout=20) as response:
        data = json.load(response)
    rankings = sorted(data["rankings"], key=lambda row: int(row["rank"]))
    return [row for row in rankings if int(row["rank"]) <= top_count]


@dataclass
class MatchCapture:
    match: dict
    game_map: dict
    ranked_at_start: list[dict]
    started_at: str
    frames: list[list] = field(default_factory=list)
    last_tick: int | None = None
    gaps: int = 0

    def add_frame(self, frame: list) -> None:
        tick = int(frame[0])
        if self.last_tick is not None:
            if tick <= self.last_tick:
                return
            if tick != self.last_tick + 1:
                self.gaps += 1
        self.frames.append(frame)
        self.last_tick = tick

    def replay(self, rules: dict, result: dict, delay: float) -> dict | None:
        last_tick = int(result.get("ticks", -1))
        if self.last_tick is None or self.last_tick > last_tick:
            return None
        # A sample needs the previous frame and all four future frames.
        if not any(b[0] - a[0] == 5 for a, b in zip(self.frames, self.frames[5:])):
            return None
        start_tick = int(self.frames[0][0])
        partial = start_tick > 0 or self.last_tick != last_tick or self.gaps > 0
        return {
            "format": 1,
            "rules": rules,
            "match": self.match,
            "map": self.game_map,
            "result": result,
            "frames": self.frames,
            "watch_capture": {
                "captured_at": datetime.now().astimezone().isoformat(timespec="seconds"),
                "started_at": self.started_at,
                "first_tick": start_tick,
                "last_tick": self.last_tick,
                "gaps": self.gaps,
                "partial": partial,
                "ranked_at_start": self.ranked_at_start,
                "public_stream_delay_seconds": delay,
            },
        }


class TopTenCollector:
    def __init__(self, args: argparse.Namespace, token: str, run_directory: Path):
        self.args = args
        self.token = token
        self.run_directory = run_directory
        self.live_replay_directory = run_directory / "replays"
        self.live_replay_directory.mkdir(parents=True, exist_ok=True)
        self.args.replays.mkdir(parents=True, exist_ok=True)
        self.top_ranks: dict[int, dict] = {}
        self.rules: dict | None = None
        self.stream_delay = 0.0
        self.matches: dict[str, MatchCapture] = {}
        self.focus_tasks: dict[str, asyncio.Task] = {}
        self.status_path = run_directory / "status.json"
        saved = json.loads(self.status_path.read_text(encoding="utf-8")) if self.status_path.exists() else {}
        self.start_time = saved.get("started_at") or datetime.now().astimezone().isoformat(timespec="seconds")
        self.end_time = saved.get("ends_at") or datetime.fromtimestamp(
            datetime.fromisoformat(self.start_time).timestamp() + args.hours * 3600
        ).astimezone().isoformat(timespec="seconds")
        self.deadline = time.monotonic() + datetime.fromisoformat(self.end_time).timestamp() - time.time()
        self.captured_ids = {int(p.name.split(".")[0].split("_")[0])
                             for p in self.live_replay_directory.glob("*.json.gz")}
        self.completed_games = len(self.captured_ids)
        self.trained_games = int(saved.get("trained_games", 0))
        self.skipped_games = int(saved.get("skipped_games", 0))
        self.training_number = int(saved.get("training_number", 0))
        self.training_task: asyncio.Task | None = None
        self.last_status = 0.0

    @property
    def pending_games(self) -> int:
        return self.completed_games - self.trained_games

    async def refresh_rankings(self) -> None:
        rankings = await asyncio.to_thread(load_rankings, self.token, self.args.top_count)
        self.top_ranks = {int(row["team_id"]): row for row in rankings}
        concise = ", ".join(f"{row['rank']}:{row['name']}" for row in rankings)
        print(f"Current top {self.args.top_count}: {concise}", flush=True)
        self.write_status()

    def write_status(self) -> None:
        payload = {
            "started_at": self.start_time,
            "ends_at": self.end_time,
            "elapsed_seconds": round(time.time() - datetime.fromisoformat(self.start_time).timestamp()),
            "top_ranks": [self.top_ranks[key] for key in sorted(self.top_ranks, key=lambda item: self.top_ranks[item]["rank"])],
            "active_captures": len(self.matches),
            "completed_games": self.completed_games,
            "skipped_games": self.skipped_games,
            "new_games_since_training": self.pending_games,
            "trained_games": self.trained_games,
            "training_number": self.training_number,
            "rules_version": self.rules.get("version") if self.rules else None,
        }
        temporary = self.status_path.with_suffix(".tmp")
        temporary.write_text(json.dumps(payload, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        os.replace(temporary, self.status_path)

    def handle(self, message: dict) -> str | None:
        kind = message.get("type")
        if kind == "hello":
            self.rules = message.get("rules")
            self.stream_delay = float(message.get("delay", 0.0))
            version = self.rules.get("version") if self.rules else None
            if version != RULE_VERSION:
                print(f"Stream rules are {version}, expected {RULE_VERSION}; no games will be trained.", flush=True)
            else:
                print(f"Public stream connected, delay={self.stream_delay:.1f}s, rules={version}.", flush=True)
            return None

        if kind == "match_start":
            match = message.get("match", {})
            match_id = str(match.get("id", ""))
            if (not match_id or match_id in self.matches or
                    match.get("kind") != "ladder" or
                    self.rules is None or self.rules.get("version") != RULE_VERSION):
                return None
            players = [match.get(side, {}).get("id") for side in ("red", "blue")]
            ranked_ids = [int(team_id) for team_id in players if team_id is not None and int(team_id) in self.top_ranks]
            if not ranked_ids:
                return None
            if int(match_id) in self.captured_ids or (self.args.replays / f"{match_id}.json.gz").exists():
                return None
            ranks = sorted((self.top_ranks[team_id] for team_id in ranked_ids),
                           key=lambda row: int(row["rank"]))
            self.matches[match_id] = MatchCapture(
                match=match,
                game_map=message["map"],
                ranked_at_start=ranks,
                started_at=datetime.now().astimezone().isoformat(timespec="seconds"),
            )
            self.focus_tasks[match_id] = asyncio.create_task(self.follow_match(match_id))
            participants = ", ".join(f"#{row['rank']} {row['name']}" for row in ranks)
            print(f"Watching ladder match {match_id}, series {match.get('series')}, game {match.get('game')}: {participants}.", flush=True)
            return None

        if kind == "match_end":
            match_id = str(message.get("match", {}).get("id", ""))
            if match_id in self.matches:
                # The discovery socket can finish first. Let the focused socket drain.
                asyncio.get_running_loop().call_later(2, self.finish, message)
            return None

        return None

    def finish(self, message: dict) -> None:
        match_id = str(message["match"]["id"])
        capture = self.matches.pop(match_id, None)
        if capture is None:
            return
        worker = self.focus_tasks.pop(match_id)
        if worker is not asyncio.current_task():
            worker.cancel()
        result = message.get("result")
        replay = None
        if isinstance(result, dict) and self.rules and result.get("reason") != "forfeit":
            replay = capture.replay(self.rules, result, self.stream_delay)
        if replay is None:
            self.skipped_games += 1
            print(f"Skipped match {match_id}: {len(capture.frames)} focused frames, "
                  f"reason={result.get('reason') if result else 'missing result'}.", flush=True)
        else:
            filename = (f"{match_id}.json.gz" if replay["watch_capture"]["first_tick"] == 0 else
                        f"{match_id}_from_{replay['watch_capture']['first_tick']}.json.gz")
            output = self.live_replay_directory / filename
            temporary = output.with_suffix(output.suffix + ".tmp")
            with gzip.open(temporary, "wt", encoding="utf-8", compresslevel=6) as stream:
                json.dump(replay, stream, ensure_ascii=False, separators=(",", ":"))
            os.replace(temporary, output)
            self.completed_games += 1
            self.captured_ids.add(int(match_id))
            partial = "partial stream" if replay["watch_capture"]["partial"] else "full game"
            print(f"Captured {partial} {match_id}, frames={len(capture.frames)}, "
                  f"start={capture.frames[0][0]}, gaps={capture.gaps}.", flush=True)
        self.write_status()

    @asynccontextmanager
    async def open_board(self):
        headers = {"Cookie": f"seedcup_session={self.token}", "Authorization": f"Bearer {self.token}"}
        async with websockets.connect(WATCH_URL, additional_headers=headers, max_size=None,
                                      open_timeout=20, close_timeout=5, ping_interval=20) as socket:
            await socket.send(json.dumps({"type": "watch", "token": None, "room": None}))
            yield socket

    async def follow_match(self, match_id: str) -> None:
        capture = self.matches[match_id]
        last_activity = time.monotonic()
        while time.monotonic() < self.deadline and time.monotonic() - last_activity < 60:
            try:
                async with self.open_board() as socket:
                    await socket.send(json.dumps({"type": "focus", "match_id": int(match_id)}))
                    while time.monotonic() < self.deadline and time.monotonic() - last_activity < 60:
                        message = json.loads(await asyncio.wait_for(socket.recv(), timeout=20))
                        if message.get("type") == "tick":
                            frame = message.get("frames", {}).get(match_id)
                            if frame is not None and int(match_id) not in message.get("previews", []):
                                capture.add_frame(frame)
                                last_activity = time.monotonic()
                        elif (message.get("type") == "match_end" and
                              str(message.get("match", {}).get("id")) == match_id):
                            self.finish(message)
                            return
            except (OSError, TimeoutError, websockets.WebSocketException) as error:
                print(f"Focus {match_id} disconnected ({error}); retrying.", flush=True)
                await asyncio.sleep(self.args.reconnect_seconds)
        self.finish({"match": capture.match})

    async def maybe_start_training(self, force: bool = False) -> None:
        if self.training_task is not None and not self.training_task.done():
            return
        if self.training_task is not None:
            error = self.training_task.exception()
            if error is not None:
                print(f"Previous training attempt failed: {error}", flush=True)
            self.training_task = None
        threshold = self.args.min_new_games if force or not self.training_number else self.args.train_every_games
        if self.pending_games < threshold:
            return
        self.training_number += 1
        games_in_snapshot = self.pending_games
        self.training_task = asyncio.create_task(self.train(games_in_snapshot))

    async def train(self, games_in_snapshot: int) -> None:
        self.write_status()
        output = self.run_directory / "MotionForecast.h"
        log_path = self.run_directory / f"training_{self.training_number:03d}.log"
        command = [
            sys.executable,
            str(TRAINER),
            "--replays", str(self.args.replays), str(self.live_replay_directory),
            "--team-id", str(self.args.team_id),
            "--baseline", str(self.args.baseline),
            "--output", str(output),
            "--jobs", str(self.args.training_jobs),
        ]
        print(f"Training MotionForecast checkpoint {self.training_number} with {games_in_snapshot} new top-rank games.", flush=True)
        completed = await asyncio.to_thread(
            subprocess.run,
            command,
            cwd=ROOT,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            check=False,
        )
        log_path.write_text(completed.stdout + completed.stderr, encoding="utf-8")
        if completed.returncode != 0:
            raise RuntimeError(f"Trainer exited with {completed.returncode}; see {log_path}")
        self.trained_games += games_in_snapshot
        print(f"Training checkpoint complete: {output}", flush=True)
        for line in completed.stdout.splitlines():
            if line.startswith(("Loaded ", "Training rows=", "Live capture contribution", "Existing MotionForecast.h", "Ladder-trained candidate", "Exported ")):
                print(line, flush=True)
            elif line.startswith("  all "):
                print(line, flush=True)
        self.write_status()

    async def run(self) -> None:
        self.write_status()
        if time.monotonic() < self.deadline:
            await self.refresh_rankings()
            await self.maybe_start_training()
        next_refresh = time.monotonic() + self.args.rank_refresh_seconds
        reconnect_delay = self.args.reconnect_seconds

        while time.monotonic() < self.deadline:
            if time.monotonic() >= next_refresh:
                try:
                    await self.refresh_rankings()
                except Exception as error:
                    print(f"Rank refresh failed; retaining prior ranking snapshot: {error}", flush=True)
                next_refresh = time.monotonic() + self.args.rank_refresh_seconds

            try:
                async with self.open_board() as socket:
                    print("Connected to the public ladder feed.", flush=True)
                    reconnect_delay = self.args.reconnect_seconds
                    while time.monotonic() < self.deadline:
                        if time.monotonic() >= next_refresh:
                            try:
                                await self.refresh_rankings()
                            except Exception as error:
                                print(f"Rank refresh failed; retaining prior ranking snapshot: {error}", flush=True)
                            next_refresh = time.monotonic() + self.args.rank_refresh_seconds
                        if time.monotonic() - self.last_status >= 60:
                            print(f"Live watch: open={len(self.matches)}, captured={self.completed_games}, "
                                  f"skipped={self.skipped_games}, new since training={self.pending_games}.", flush=True)
                            self.last_status = time.monotonic()
                            self.write_status()
                        wait = min(self.deadline - time.monotonic(), max(0.2, next_refresh - time.monotonic()))
                        try:
                            raw = await asyncio.wait_for(socket.recv(), timeout=wait)
                        except asyncio.TimeoutError:
                            continue
                        message = json.loads(raw)
                        note = self.handle(message)
                        if note:
                            print(note, flush=True)
                        if self.pending_games:
                            await self.maybe_start_training()
            except ConnectionClosed as error:
                if error.code in (4401, 4403):
                    raise RuntimeError(f"Public watch connection rejected with code {error.code}.") from error
                print(f"Watch disconnected ({error.code}); reconnecting in {reconnect_delay}s.", flush=True)
            except (OSError, TimeoutError, websockets.WebSocketException) as error:
                print(f"Watch connection failed ({error}); reconnecting in {reconnect_delay}s.", flush=True)
            remaining = self.deadline - time.monotonic()
            if remaining > 0:
                await asyncio.sleep(min(reconnect_delay, remaining))
                reconnect_delay = min(self.args.max_reconnect_seconds, reconnect_delay * 2)

        workers = list(self.focus_tasks.values())
        for worker in workers:
            worker.cancel()
        await asyncio.gather(*workers, return_exceptions=True)
        self.focus_tasks.clear()
        self.matches.clear()
        if self.training_task is not None:
            await self.training_task
        await self.maybe_start_training(force=True)
        if self.training_task is not None:
            await self.training_task
        self.write_status()
        model_path = self.run_directory / "MotionForecast.h"
        if model_path.is_file():
            print(f"Capture window finished after {self.args.hours:g} hours. Captured {self.completed_games} "
                  f"top-rank games; latest model: {model_path}", flush=True)
        else:
            print(f"Capture window finished after {self.args.hours:g} hours. Captured {self.completed_games} "
                  f"top-rank games; {self.args.min_new_games} are required before training.", flush=True)


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--hours", type=float, default=24)
    parser.add_argument("--top-count", type=int, default=10)
    parser.add_argument("--team-id", type=int, default=80)
    parser.add_argument("--rank-refresh-seconds", type=int, default=30)
    parser.add_argument("--train-every-games", type=int, default=20)
    parser.add_argument("--min-new-games", type=int, default=1)
    parser.add_argument("--training-jobs", type=int, default=4)
    parser.add_argument("--reconnect-seconds", type=int, default=3)
    parser.add_argument("--max-reconnect-seconds", type=int, default=30)
    parser.add_argument("--token-file", type=Path, default=DEFAULT_TOKEN_FILE)
    parser.add_argument("--replays", type=Path, default=DEFAULT_REPLAYS)
    parser.add_argument("--baseline", type=Path, default=DEFAULT_BASELINE)
    parser.add_argument("--output-root", type=Path, default=DEFAULT_OUTPUT_ROOT)
    parser.add_argument("--run-dir", type=Path, help="Resume this directory with its original capture deadline.")
    args = parser.parse_args()
    if args.hours <= 0 or args.top_count <= 0:
        parser.error("--hours and --top-count must be positive")
    if args.train_every_games <= 0 or args.min_new_games <= 0:
        parser.error("training game thresholds must be positive")
    if args.training_jobs <= 0:
        parser.error("--training-jobs must be positive")
    return args


async def main() -> None:
    args = parse_args()
    for path in (args.token_file, args.baseline, TRAINER):
        if not path.is_file():
            raise FileNotFoundError(path)
    run_name = datetime.now().astimezone().strftime("%Y%m%d_%H%M%S_%f")
    run_directory = args.run_dir or args.output_root / run_name
    run_directory.mkdir(parents=True, exist_ok=args.run_dir is not None)
    token = read_token(args.token_file)
    collector = TopTenCollector(args, token, run_directory)
    print(f"Top-rank live capture started for {args.hours:g} hours; output={run_directory}.", flush=True)
    await collector.run()


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        print("Stopped by operator.", flush=True)
