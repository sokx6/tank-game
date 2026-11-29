"""Download a ladder replay through the authenticated replay WebSocket."""

from __future__ import annotations

import argparse
import asyncio
import gzip
import json
import re
from pathlib import Path

import websockets


TOKEN_RE = re.compile(r"(?i)Authorization:\s*Bearer\s+([A-Za-z0-9._~-]+)")


def read_token(api_log: Path) -> str:
    text = api_log.read_text(encoding="utf-8")
    matches = TOKEN_RE.findall(text)
    if not matches:
        raise RuntimeError(f"No Bearer token found in {api_log}")
    return matches[-1]


async def fetch_replay(match_id: int, token: str) -> dict:
    headers = {
        "Cookie": f"seedcup_session={token}",
        "Authorization": f"Bearer {token}",
    }
    url = f"wss://tank.dian.org.cn/ws/replay/{match_id}"
    metadata: dict | None = None
    frames: list = []
    expected_frames: int | None = None

    try:
        async with websockets.connect(
            url,
            additional_headers=headers,
            max_size=None,
            open_timeout=30,
            close_timeout=5,
        ) as socket:
            async for raw in socket:
                message = json.loads(raw)
                kind = message.get("type")
                if kind == "start":
                    metadata = message["data"]
                    frames.append(message["first"])
                    expected_frames = int(message["frame_count"])
                elif kind == "frames":
                    frames.extend(message.get("frames", []))
                if expected_frames is not None and len(frames) >= expected_frames:
                    await socket.close()
                    break
    except websockets.exceptions.ConnectionClosedOK:
        pass

    if metadata is None:
        raise RuntimeError(f"Replay {match_id} did not return a start message")
    if expected_frames is not None and len(frames) < expected_frames:
        raise RuntimeError(
            f"Replay {match_id} ended early: received {len(frames)}/{expected_frames} frames"
        )
    metadata = {**metadata, "frames": frames}
    return metadata


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--match-id", type=int, required=True)
    default_api_log = Path(__file__).resolve().parents[1] / ".local" / "api.txt"
    parser.add_argument("--api-log", type=Path, default=default_api_log)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()

    token = read_token(args.api_log)
    replay = asyncio.run(fetch_replay(args.match_id, token))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with gzip.open(args.output, "wt", encoding="utf-8") as stream:
        json.dump(replay, stream, ensure_ascii=False, separators=(",", ":"))
    print(f"saved match {args.match_id}: {len(replay['frames'])} frames -> {args.output}")


if __name__ == "__main__":
    main()
