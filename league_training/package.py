"""Package trained inference files for SeedCup submission."""

from __future__ import annotations

import argparse
import json
import tempfile
import zipfile
from pathlib import Path

from league_training.policy import load_weights

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent


def main() -> None:
    parser = argparse.ArgumentParser(description="Build a tournament ZIP from a trained policy checkpoint.")
    parser.add_argument("--checkpoint", type=Path, required=True)
    parser.add_argument("--output", type=Path, default=HERE / "packages" / "league_policy.zip")
    parser.add_argument("--hybrid", action="store_true", help="include the physics-based gunnery controller")
    args = parser.parse_args()
    checkpoint = args.checkpoint.resolve()
    if load_weights(checkpoint) is None:
        raise SystemExit(f"invalid policy checkpoint: {checkpoint}")

    output = args.output if args.output.is_absolute() else ROOT / args.output
    output.parent.mkdir(parents=True, exist_ok=True)
    files = [
        (ROOT / "rl_policy.py", "rl_policy.py"),
        (HERE / "__init__.py", "league_training/__init__.py"),
        (HERE / "policy.py", "league_training/policy.py"),
        (HERE / "league_bot.py", "league_training/league_bot.py"),
        (checkpoint, "league_training/weights.npz"),
    ]
    manifest = json.loads((HERE / "submission.json").read_text(encoding="utf-8"))
    if args.hybrid:
        manifest["entrypoint"] = "league_training/league_bot.py:HybridLeagueBot"
        files.extend((ROOT / name, name) for name in ("my_bot.py", "tactical_bot.py", "league_training/gunnery.py"))
    missing = [str(source) for source, _ in files if not source.is_file()]
    if missing:
        raise SystemExit("package files are missing: " + ", ".join(missing))

    with tempfile.TemporaryDirectory(dir=output.parent) as staging:
        temporary = Path(staging) / output.name
        with zipfile.ZipFile(temporary, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as package:
            package.writestr("submission.json", json.dumps(manifest, indent=2))
            for source, destination in files:
                package.write(source, destination)
        temporary.replace(output)
    print(f"Package created: {output} ({output.stat().st_size:,} bytes)")


if __name__ == "__main__":
    main()
