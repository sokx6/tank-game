"""Run a lightweight smoke match against the downloaded official engine."""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
import time
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / ".local" / "semifinal" / "example"))
from arena import Action, Arena  # noqa: E402
from arena.rehearsal import validate_actions  # noqa: E402


class ProcessPlayer:
    def __init__(self, executable: Path, side: int):
        self.side = side
        self.process = subprocess.Popen(
            [str(executable)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            text=True, encoding="utf-8", bufsize=1,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
        self.revision = None
        self.times: list[float] = []

    def decide(self, arena: Arena) -> dict:
        field = arena.public_map()
        revision = field.get("cover_revision", 0)
        message = {"type": "state", "frame": arena.tick, "side": self.side, "state": arena.frame(self.side)}
        if self.revision != revision:
            message["map"] = field
            self.revision = revision
        start = time.monotonic()
        assert self.process.stdin is not None and self.process.stdout is not None
        self.process.stdin.write(json.dumps(message, separators=(",", ":")) + "\n")
        self.process.stdin.flush()
        raw = self.process.stdout.readline()
        self.times.append(time.monotonic() - start)
        if not raw:
            raise RuntimeError(f"Strategy exited with code {self.process.poll()}")
        reply = json.loads(raw)
        if reply.get("type") != "action" or reply.get("frame") != arena.tick:
            raise ValueError("Strategy returned a mismatched action frame")
        actions = {}
        for action in reply.get("actions", []):
            values = dict(action)
            tank_id = values.pop("id")
            if tank_id in actions:
                raise ValueError(f"Duplicate tank ID {tank_id}")
            actions[tank_id] = Action(**values)
        allowed = {tank.id for tank in arena.tanks if tank.side == self.side}
        return validate_actions(actions, allowed)

    def close(self) -> None:
        try:
            if self.process.stdin:
                try:
                    self.process.stdin.close()
                except BrokenPipeError:
                    pass
            try:
                self.process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait(timeout=10)
                raise
        finally:
            if self.process.stdout:
                self.process.stdout.close()


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--left", type=Path, required=True)
    parser.add_argument("--right", type=Path)
    parser.add_argument("--map", type=int, default=0)
    parser.add_argument("--trace", action="store_true")
    args = parser.parse_args()
    arena = Arena("zone", args.map, 2, revised_skills=True, grass_cover=True,
                  resource_points=True, destructible_cover=True)
    players = [ProcessPlayer(args.left, 0)]
    if args.right:
        players.append(ProcessPlayer(args.right, 1))
    try:
        while arena.result is None:
            actions = {}
            for player in players:
                actions.update(player.decide(arena))
            if len(players) == 1:
                actions.update({tank.id: arena.bot(tank) for tank in arena.tanks if tank.side == 1 and tank.alive})
            if args.trace and arena.tick % 100 == 0:
                print(json.dumps({
                    "tick": arena.tick,
                    "towers": [round(tower.hp, 1) for tower in arena.towers],
                    "tanks": [{"id": tank.id, "side": tank.side, "role": tank.role,
                               "pos": [round(tank.x, 1), round(tank.y, 1)], "hp": tank.hp,
                               "shots": tank.shots} for tank in arena.tanks if tank.alive],
                }, ensure_ascii=False), flush=True)
            arena.step(actions)
        print(json.dumps({
            "map": arena.terrain.name,
            "result": arena.result,
            "ticks": arena.tick,
            "shots_fired": [sum(tank.shots for tank in arena.tanks if tank.side == side) for side in (0, 1)],
            "max_reply_seconds": [round(max(player.times), 4) for player in players],
        }, ensure_ascii=False))
    finally:
        for player in players:
            player.close()


if __name__ == "__main__":
    main()
