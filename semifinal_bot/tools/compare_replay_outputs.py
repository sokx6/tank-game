"""Compare two built strategies on the same cached spectator replay frames.

The replay is a shared input for detecting behavior changes. Spectator frames
are not complete team observations, so this does not measure match strength.
"""

from __future__ import annotations

import argparse
from contextlib import ExitStack
import glob
import json
import subprocess
from pathlib import Path

from build import BUILD


class Strategy:
    def __init__(self, executable: Path):
        self.process = subprocess.Popen(
            [str(executable)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            text=True, encoding="utf-8", bufsize=1,
        )

    def decide(self, message: dict) -> dict:
        assert self.process.stdin is not None and self.process.stdout is not None
        self.process.stdin.write(json.dumps(message, ensure_ascii=False, separators=(",", ":")) + "\n")
        self.process.stdin.flush()
        line = self.process.stdout.readline()
        if not line:
            raise RuntimeError(f"Strategy exited without a reply (exit={self.process.poll()})")
        result = json.loads(line)
        if result.get("type") != "action" or result.get("frame") != message["frame"]:
            raise ValueError(f"Invalid strategy reply for frame {message['frame']}")
        return result

    def close(self) -> None:
        if self.process.stdin:
            self.process.stdin.close()
        try:
            self.process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.wait()
            raise RuntimeError("Strategy did not exit after its input closed")
        finally:
            if self.process.stdout:
                self.process.stdout.close()


def compare_file(path: Path, binaries: list[Path], side: int, max_frames: int) -> dict:
    records = json.loads(path.read_bytes())
    if not records:
        raise ValueError(f"Replay has no frames: {path}")
    checked = 0
    mismatches = 0
    first = None
    previous_map = None
    with ExitStack() as stack:
        players = []
        for binary in binaries:
            player = Strategy(binary)
            stack.callback(player.close)
            players.append(player)
        for record in records:
            state = record["frame"]
            message = {"type": "state", "frame": state["tick"], "side": side, "state": state}
            field = record.get("map")
            if field is not None and field != previous_map:
                message["map"] = field
                previous_map = field
            if previous_map is None:
                raise ValueError(f"Replay is missing its initial map: {path}")
            replies = [player.decide(message) for player in players]
            checked += 1
            if replies[0] != replies[1]:
                mismatches += 1
                if first is None:
                    first = {"tick": state["tick"], "left": replies[0], "right": replies[1]}
            if max_frames and checked >= max_frames:
                break
    return {"file": str(path), "side": side, "frames": checked,
            "different_frames": mismatches, "first_difference": first}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("left", help="First built version, for example v98")
    parser.add_argument("right", help="Second built version, for example v99")
    parser.add_argument("replays", nargs="+", help="Cached replay JSON paths or glob patterns")
    parser.add_argument("--side", choices=("0", "1", "both"), default="both")
    parser.add_argument("--max-frames", type=int, default=0, help="Per side and game, 0 means all")
    args = parser.parse_args()
    if args.max_frames < 0:
        parser.error("--max-frames cannot be negative")
    binaries = [BUILD / f"{version}.exe" for version in (args.left, args.right)]
    if any(not binary.is_file() for binary in binaries):
        parser.error("Both versions must be compiled with build.py first")
    paths = sorted({Path(path) for pattern in args.replays for path in glob.glob(pattern)})
    if not paths:
        parser.error("No replay files matched")
    sides = (0, 1) if args.side == "both" else (int(args.side),)
    frames = mismatches = 0
    for path in paths:
        for side in sides:
            result = compare_file(path, binaries, side, args.max_frames)
            print(json.dumps(result, ensure_ascii=False), flush=True)
            frames += result["frames"]
            mismatches += result["different_frames"]
    print(f"Compared {frames} frames, {mismatches} differed.", flush=True)
    raise SystemExit(1 if mismatches else 0)


if __name__ == "__main__":
    main()
