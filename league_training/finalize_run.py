"""Retest the three highest-scoring training checkpoints and package the winner."""

from __future__ import annotations

import argparse
import json
import shutil
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory
from zipfile import ZipFile

import torch

from league_training.gunnery import ClassicLeagueGunnery
from league_training.train import (
    HERE,
    OWN_SCORE_FIELDS,
    _worker_pool,
    compile_opponents,
    default_archives,
    load_weights,
    run_final_evaluation,
)


def summarize(report: dict, weak_names: set[str]) -> dict:
    rows = report["results"]
    weak = [row for row in rows if row["opponent"] in weak_names]
    return {
        **{field: report[field] for field in OWN_SCORE_FIELDS},
        "passed_90": report["passed"],
        "min_win_rate": report["minimum_win_rate"],
        "games": sum(row["games"] for row in rows),
        "wins": sum(row["wins"] for row in rows),
        "own_first": sum(row["own_first"] for row in rows),
        "weak": {
            field: sum(row[field] for row in weak)
            for field in ("games", "wins", "own_first", "enemy_first", "win_after_enemy_first")
        },
    }


def finalize(args: argparse.Namespace) -> None:
    run = args.run_dir.resolve()
    snapshots = run / "self_play"
    state = torch.load(run / "latest.pt", map_location="cpu", weights_only=False)
    with (run / "progress.jsonl").open(encoding="utf-8") as stream:
        screens = {
            row["episodes"]: row
            for row in map(json.loads, stream)
            if row.get("phase") == "screen"
            and 0 < row["episodes"] <= state["episodes_done"]
            and row["maps_per_side"] == state["screen_games"]
        }
    leaders = sorted(screens.values(), key=lambda row: (row["own_score"], row["passed_90"]), reverse=True)[:3]
    if not leaders:
        raise SystemExit("no trained checkpoints have a screen evaluation")
    archives = sorted({path.resolve() for path in (args.opponents or default_archives())})
    opponents = compile_opponents(archives, args.compiler, HERE / ".cache" / "opponents", args.workers)
    if [bot["name"] for bot in opponents] != state["opponent_names"]:
        raise SystemExit("final evaluation requires the original training opponent pool")

    start = snapshots / "000000000.npz"
    candidates = [(f"game_{row['episodes']:06d}", row["episodes"], None) for row in leaders]
    candidates.append(("start", 0, None))
    if args.previous_package:
        with ZipFile(args.previous_package) as archive:
            if archive.read("league_training/weights.npz") != start.read_bytes():
                raise SystemExit("the previous package must contain the training starting weights")
        candidates.append(("previous", 0, args.previous_package))

    results = run / "finalists"
    results.mkdir(exist_ok=True)
    reports = {}
    weak_names = set(state.get("weak_opponent_names") or [])
    with _worker_pool(args.workers) as executor:
        for label, episode, previous_package in candidates:
            weight_path = snapshots / f"{episode:09d}.npz"
            weights = load_weights(weight_path)
            if weights is None:
                raise SystemExit(f"could not load checkpoint {weight_path}")
            out = results / label
            out.mkdir(exist_ok=True)
            print(f"Held-out evaluation for {label} at game {episode:,}.", flush=True)
            report = run_final_evaluation(
                weights, opponents, args.maps, args.seed, episode, out, executor, hybrid=True,
                gunnery_type=ClassicLeagueGunnery if previous_package else None,
            )
            summary = summarize(report, weak_names)
            summary["episode"] = episode
            summary["screen_score"] = screens[episode]["own_score"] if episode else None
            package = out / f"{run.name}_{label}.zip"
            if previous_package:
                shutil.copyfile(previous_package, package)
            else:
                subprocess.run(
                    [sys.executable, "-m", "league_training.package", "--hybrid",
                     "--checkpoint", str(weight_path), "--output", str(package)],
                    check=True,
                )
            summary["package"] = str(package.relative_to(run))
            reports[label] = summary
            weak = summary["weak"]
            print(f"Held out {label}: score={summary['own_score']:.2f}/game, "
                  f"wins={summary['wins']}/{summary['games']}, 90%={summary['passed_90']}/{len(opponents)}, "
                  f"weak_wins={weak['wins']}/{weak['games']}, weak_first={weak['own_first']}/{weak['games']}.",
                  flush=True)

    selected = max(reports, key=lambda label: (
        reports[label]["own_score"], reports[label]["passed_90"], reports[label]["wins"],
    ))
    selection = {
        "selected": selected,
        "published_package": f"{run.name}.zip",
        "evaluation_seed": args.seed,
        "maps_per_side": args.maps,
        "trained_games": state["episodes_done"],
        "candidates": reports,
    }
    with TemporaryDirectory(dir=run) as staging:
        temp = Path(staging)
        for source, name in (
            (run / reports[selected]["package"], selection["published_package"]),
            (snapshots / f"{reports[selected]['episode']:09d}.npz", "selected.npz"),
            (results / selected / "final_evaluation.json", "final_evaluation.json"),
        ):
            shutil.copyfile(source, temp / name)
            (temp / name).replace(run / name)
        report_path = temp / "release_selection.json"
        report_path.write_text(json.dumps(selection, indent=2), encoding="utf-8")
        report_path.replace(run / report_path.name)
    print(f"Selected {selected} with {reports[selected]['own_score']:.2f} points/game. "
          f"Published {selection['published_package']}.", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run-dir", type=Path, required=True)
    parser.add_argument("--previous-package", type=Path)
    parser.add_argument("--maps", type=int, default=10)
    parser.add_argument("--seed", type=int, required=True)
    parser.add_argument("--workers", type=int, default=32)
    parser.add_argument("--opponents", nargs="+", type=Path)
    parser.add_argument("--compiler", default="g++")
    args = parser.parse_args()
    if args.maps < 1 or args.workers < 1:
        parser.error("maps and workers must be positive")
    finalize(args)
