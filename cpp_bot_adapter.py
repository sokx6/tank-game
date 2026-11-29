"""Run a line-oriented C++ SeedCup bot through the Python client SDK."""

from __future__ import annotations

import json
import os
import subprocess

from seedcup import Bot


class CppBotAdapter(Bot):
    def __init__(self):
        self.executable = os.environ.get("SEEDCUP_CPP_BOT")
        self.process: subprocess.Popen[str] | None = None

    def on_match_start(self, info: dict) -> None:
        if not self.executable:
            raise RuntimeError("SEEDCUP_CPP_BOT must point to the C++ bot executable")
        self.process = subprocess.Popen(
            [self.executable],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            text=True,
            encoding="utf-8",
            bufsize=1,
        )
        if "type" not in info:
            info = {"type": "match_start", **info}
        self._exchange(info, expect_action=False)

    def decide(self, obs: dict) -> dict:
        if "type" not in obs:
            obs = {"type": "obs", **obs}
        return self._exchange(obs, expect_action=True)

    def on_match_end(self, result: dict) -> None:
        process, self.process = self.process, None
        if process is None:
            return
        if process.poll() is None:
            process.stdin.write('{"type":"match_end"}\n')
            process.stdin.close()
            process.wait(timeout=5)

    def _exchange(self, message: dict, expect_action: bool) -> dict:
        process = self.process
        if process is None or process.poll() is not None:
            raise RuntimeError("C++ bot process is not running")
        process.stdin.write(json.dumps(message, separators=(",", ":")) + "\n")
        process.stdin.flush()
        if not expect_action:
            return {}
        line = process.stdout.readline()
        if not line:
            raise RuntimeError("C++ bot exited without returning an action")
        action = json.loads(line)
        return {key: action[key] for key in ("forward", "turn", "fire")}
