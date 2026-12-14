"""Compile unmodified C++ strategies as libraries for fast local engine matches."""

from __future__ import annotations

import argparse
import concurrent.futures
import ctypes
import hashlib
import json
import os
import shutil
import subprocess
import time
from pathlib import Path

from local_match import Arena, Action, validate_actions


ROOT = Path(__file__).resolve().parents[2]
BOT = ROOT / "semifinal_bot"
NATIVE = ROOT / ".local" / "semifinal" / "native"
WRAPPER = Path(__file__).with_suffix(".cpp").with_name("native_player.cpp")
_LIBRARIES: dict[str, ctypes.CDLL] = {}
_COMPILER = shutil.which("g++")
_DLL_DIRECTORY = (os.add_dll_directory(str(Path(_COMPILER).parent))
                  if os.name == "nt" and _COMPILER else None)


def source_fingerprint(version: str) -> str:
    files = [WRAPPER, *sorted((BOT / version).rglob("*.cpp")),
             *sorted((BOT / version).rglob("*.hpp")), *sorted((BOT / "common").glob("*")),
             BOT / version / "submission.json"]
    signature = hashlib.sha256(b"c++17-O2-shared-v1")
    for path in files:
        if path.is_file():
            signature.update(str(path.relative_to(ROOT)).encode())
            signature.update(path.read_bytes())
    return signature.hexdigest()


def build_native(version: str) -> Path:
    NATIVE.mkdir(parents=True, exist_ok=True)
    library = NATIVE / (version + (".dll" if os.name == "nt" else ".so"))
    stamp = library.with_suffix(".json")
    fingerprint = source_fingerprint(version)
    if library.is_file() and stamp.is_file():
        if json.loads(stamp.read_text())["source_sha256"] == fingerprint:
            return library
    manifest = json.loads((BOT / version / "submission.json").read_text(encoding="utf-8"))
    compiler = shutil.which("g++")
    if not compiler:
        raise RuntimeError("g++ is required to build local native players")
    command = [compiler, "-std=c++17", "-O2", "-shared",
               '-DZCY_STRATEGY_ENTRY="' + (BOT / manifest["entrypoint"]).as_posix() + '"',
               str(WRAPPER), *(str(BOT / s) for s in manifest.get("sources", [])),
               "-o", str(library)]
    if os.name == "nt":
        command.append("-Wl,--exclude-all-symbols")
    else:
        command.append("-fPIC")
    result = subprocess.run(command, capture_output=True, text=True, encoding="utf-8",
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    if result.returncode:
        raise RuntimeError(f"Native build failed for {version}: {result.stderr[-4000:]}")
    stamp.write_text(json.dumps({"source_sha256": fingerprint, "command": command}, indent=2), encoding="utf-8")
    return library


def library_for(version: str) -> ctypes.CDLL:
    if version not in _LIBRARIES:
        library = ctypes.CDLL(str(NATIVE / (version + (".dll" if os.name == "nt" else ".so"))))
        library.zcy_create.argtypes = []
        library.zcy_create.restype = ctypes.c_void_p
        library.zcy_destroy.argtypes = [ctypes.c_void_p]
        library.zcy_destroy.restype = None
        library.zcy_decide.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
        library.zcy_decide.restype = ctypes.c_char_p
        library.zcy_error.argtypes = [ctypes.c_void_p]
        library.zcy_error.restype = ctypes.c_char_p
        _LIBRARIES[version] = library
    return _LIBRARIES[version]


class NativePlayer:
    def __init__(self, version: str, side: int):
        self.side = side
        self.library = library_for(version)
        self.handle = self.library.zcy_create()
        if not self.handle:
            raise MemoryError(f"Cannot create native player {version}")
        self.revision = None
        self.times: list[float] = []

    def reply(self, message: dict) -> dict:
        raw = self.library.zcy_decide(self.handle, json.dumps(message, separators=(",", ":")).encode("utf-8"))
        if raw is None:
            raise RuntimeError(self.library.zcy_error(self.handle).decode("utf-8", "replace"))
        return json.loads(raw)

    def decide(self, arena: Arena) -> dict:
        field = arena.public_map()
        revision = field.get("cover_revision", 0)
        message = {"type": "state", "frame": arena.tick, "side": self.side, "state": arena.frame(self.side)}
        if self.revision != revision:
            message["map"] = field
            self.revision = revision
        start = time.monotonic()
        reply = self.reply(message)
        self.times.append(time.monotonic() - start)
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
        if self.handle:
            self.library.zcy_destroy(self.handle)
            self.handle = None


def run_native_game(game: tuple[str, str, int], timeout: float = 120) -> dict:
    red, blue, map_index = game
    started = time.monotonic()
    arena = Arena("zone", map_index, 2, revised_skills=True, grass_cover=True,
                  resource_points=True, destructible_cover=True)
    players = []
    try:
        players.append(NativePlayer(red, 0))
        players.append(NativePlayer(blue, 1))
        while arena.result is None:
            if time.monotonic() - started > timeout:
                raise TimeoutError(f"{red} vs {blue} map {map_index}: exceeded {timeout}s")
            actions = {}
            for player in players:
                actions.update(player.decide(arena))
            arena.step(actions)
        details = {
            "map": arena.terrain.name, "result": arena.result, "ticks": arena.tick,
            "shots_fired": [sum(tank.shots for tank in arena.tanks if tank.side == side) for side in (0, 1)],
            "max_reply_seconds": [round(max(p.times), 4) for p in players],
            "backend": "native",
        }
        return {"red": red, "blue": blue, "map_index": map_index, "winner": arena.result["winner"],
                "red_hp": float(arena.result["tower_hp"][0]), "blue_hp": float(arena.result["tower_hp"][1]),
                "ticks": arena.tick, "seconds": time.monotonic() - started, "details": details}
    finally:
        for player in players:
            player.close()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("versions", nargs="+")
    parser.add_argument("--workers", type=int, default=4)
    args = parser.parse_args()
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.workers) as pool:
        futures = {pool.submit(build_native, version): version for version in args.versions}
        for future in concurrent.futures.as_completed(futures):
            print(f"Built {futures[future]}: {future.result()}", flush=True)


if __name__ == "__main__":
    main()
