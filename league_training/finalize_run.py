"""Retest the three leading training checkpoints and package the selected policy."""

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
    SDK_ROOKIE,
    _worker_pool,
    compile_opponents,
    default_archives,
    load_weights,
    run_final_evaluation,
    score_regression,
    win_rate_key,
    win_rate_summary,
)


def summarize(report: dict, weak_names: set[str]) -> dict:
    rows = report["results"]
    weak = [row for row in rows if row["opponent"] in weak_names]
    return {
        **{field: report[field] for field in OWN_SCORE_FIELDS},
        **win_rate_summary(rows),
        "min_win_rate": report["minimum_win_rate"],
        "own_first": sum(row["own_first"] for row in rows),
        "weak": {
            field: sum(row[field] for row in weak)
            for field in ("games", "wins", "own_first", "enemy_first", "win_after_enemy_first")
        },
    }


def win_candidate_improves(candidate: dict, baseline: dict) -> bool:
    return (
        candidate["average_win_rate"] >= baseline["average_win_rate"]
        and candidate["own_score"] >= baseline["own_score"]
        and win_rate_key(candidate, candidate["own_score"]) > win_rate_key(baseline, baseline["own_score"])
    )


def finalize(args: argparse.Namespace) -> None:
    run = args.run_dir.resolve()
    snapshots = run / "self_play"
    state = torch.load(run / "latest.pt", map_location="cpu", weights_only=False)
    win_rate_objective = state.get("win_rate_objective", False)
    score_guarded = (run / "release_baseline.npz").is_file() and not win_rate_objective
    with (run / "progress.jsonl").open(encoding="utf-8") as stream:
        progress = list(map(json.loads, stream))
    decisions = {
        row["episodes"]: row for row in progress if row.get("type") == "checkpoint_decision"
    }
    screens = {
        row["episodes"]: row
        for row in progress
        if row.get("phase") == "screen"
        and 0 < row["episodes"] <= state["episodes_done"]
        and row["maps_per_side"] == state["screen_games"]
        and (not state.get("paired_fresh_screens") or
             (row["episodes"] in decisions and (win_rate_objective or decisions[row["episodes"]]["accepted"])))
    }
    def screen_key(row):
        if win_rate_objective:
            if state.get("paired_fresh_screens"):
                decision = decisions[row["episodes"]]
                # Absolute win rates on different map panels are not comparable.
                return (decision["candidate_key"][0] - decision["incumbent_key"][0],
                        decision["candidate_key"][2] - decision["incumbent_key"][2])
            return win_rate_key(row, row["own_score"])
        if state.get("paired_fresh_screens"):
            return row["episodes"]
        if score_guarded:
            return -row["component_regression"], row["own_score"]
        return row["own_score"], row["passed_90"]

    leaders = sorted(screens.values(), key=screen_key, reverse=True)[:3]
    if win_rate_objective and state.get("paired_fresh_screens") and state["best_episode"] in screens:
        incumbent = screens[state["best_episode"]]
        if incumbent not in leaders:
            leaders[-1] = incumbent
    if not leaders and not state.get("paired_fresh_screens"):
        raise SystemExit("no trained checkpoints have a screen evaluation")
    if score_guarded and leaders:
        highest_total = max(screens.values(), key=lambda row: row["own_score"])
        if highest_total not in leaders:
            leaders[-1] = highest_total
    archives = sorted({path.resolve() for path in (args.opponents or default_archives())})
    opponents = compile_opponents(archives, args.compiler, HERE / ".cache" / "opponents", args.workers)
    if "sdk-rookie" in state["opponent_names"]:
        opponents.append({"name": "sdk-rookie", "executable": SDK_ROOKIE})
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
    held_out_rows = {}
    weak_names = set(state.get("weak_opponent_names") or [])
    def evaluate(candidate, out: Path, executor, seed: int, maps: int) -> dict:
        label, episode, previous_package = candidate
        weight_path = snapshots / f"{episode:09d}.npz"
        weights = load_weights(weight_path)
        if weights is None:
            raise SystemExit(f"could not load checkpoint {weight_path}")
        out.mkdir(parents=True, exist_ok=True)
        print(f"Evaluating {label} at game {episode:,} on maps with seed {seed}.", flush=True)
        return run_final_evaluation(
            weights, opponents, maps, seed, episode, out, executor, hybrid=state["hybrid"],
            gunnery_type=ClassicLeagueGunnery if previous_package else None,
        )

    with _worker_pool(args.workers) as executor:
        for candidate in candidates:
            label, episode, previous_package = candidate
            weight_path = snapshots / f"{episode:09d}.npz"
            out = results / label
            report = evaluate(candidate, out, executor, args.seed, args.maps)
            held_out_rows[label] = report["results"]
            summary = summarize(report, weak_names)
            summary["episode"] = episode
            summary["screen_score"] = screens[episode]["own_score"] if episode else None
            package = out / f"{run.name}_{label}.zip"
            if previous_package:
                shutil.copyfile(previous_package, package)
            else:
                subprocess.run(
                    [sys.executable, "-m", "league_training.package", "--checkpoint", str(weight_path),
                     "--output", str(package), *(["--hybrid"] if state["hybrid"] else [])], check=True,
                )
            summary["package"] = str(package.relative_to(run))
            reports[label] = summary
            weak = summary["weak"]
            print(f"Held out {label}: score={summary['own_score']:.2f}/game, "
                  f"wins={summary['wins']}/{summary['games']}, 90%={summary['passed_90']}/{len(opponents)}, "
                  f"weak_wins={weak['wins']}/{weak['games']}, weak_first={weak['own_first']}/{weak['games']}.",
                  flush=True)

        if score_guarded:
            for label, summary in reports.items():
                summary["component_regression"] = score_regression(held_out_rows[label], held_out_rows["start"])
            selected = max(["start", *reports], key=lambda label: (
                -reports[label]["component_regression"], reports[label]["own_score"],
            ))
        elif win_rate_objective:
            eligible = ["start", *(label for label, result in reports.items()
                                   if win_candidate_improves(result, reports["start"]))]
            selected = max(eligible, key=lambda label: win_rate_key(reports[label], reports[label]["own_score"]))
        else:
            selected = max(reports, key=lambda label: (
                reports[label]["own_score"], reports[label]["passed_90"], reports[label]["wins"],
            ))
        final_report = results / selected / "final_evaluation.json"
        verification = None
        if args.verification_maps:
            verification_seed = args.seed + 10_000
            verification_reports = {}
            fresh_rows = {}
            to_verify = {"start", selected}
            if win_rate_objective:
                to_verify.update(eligible)
            elif score_guarded:
                to_verify.update(label for label, result in reports.items()
                                 if result["own_score"] > reports["start"]["own_score"]
                                 and result["component_regression"] == 0)
            for candidate in candidates:
                label = candidate[0]
                if label not in to_verify:
                    continue
                out = run / "verification" / label
                report = evaluate(candidate, out, executor, verification_seed, args.verification_maps)
                fresh_rows[label] = report["results"]
                verification_reports[label] = summarize(report, weak_names)
            proposed = selected
            if win_rate_objective:
                verified = [label for label in eligible if label == "start" or win_candidate_improves(
                    verification_reports[label], verification_reports["start"]
                )]
                selected = max(verified, key=lambda label: win_rate_key(reports[label], reports[label]["own_score"]))
            elif score_guarded:
                # Replicate improvements on fresh maps. If the first finalist
                # fails, consider the other trained finalists on the same evidence.
                eligible = ["start"]
                for label, check in verification_reports.items():
                    check["component_regression"] = score_regression(fresh_rows[label], fresh_rows["start"])
                    if (reports[label]["own_score"] > reports["start"]["own_score"]
                            and reports[label]["component_regression"] == 0
                            and check["component_regression"] == 0
                            and check["own_score"] > verification_reports["start"]["own_score"]):
                        eligible.append(label)
                # Use the first held-out ranking once candidates have independently
                # passed, so fresh verification is not a second score maximization.
                selected = max(eligible, key=lambda label: reports[label]["own_score"])
            final_report = run / "verification" / selected / "final_evaluation.json"
            verification = {
                "evaluation_seed": verification_seed,
                "maps_per_side": args.verification_maps,
                "start": verification_reports["start"],
                "selected": verification_reports[selected],
                "proposed_label": proposed,
                "proposed": verification_reports[proposed],
                "candidates": verification_reports,
            }
    selection = {
        "selected": selected,
        "published_package": f"{run.name}.zip",
        "evaluation_seed": args.seed,
        "maps_per_side": args.maps,
        "trained_games": state["episodes_done"],
        "candidates": reports,
    }
    if verification is not None:
        selection["verification"] = verification
    with TemporaryDirectory(dir=run) as staging:
        temp = Path(staging)
        for source, name in (
            (run / reports[selected]["package"], selection["published_package"]),
            (snapshots / f"{reports[selected]['episode']:09d}.npz", "selected.npz"),
            (final_report, "final_evaluation.json"),
        ):
            shutil.copyfile(source, temp / name)
            (temp / name).replace(run / name)
        report_path = temp / "release_selection.json"
        report_path.write_text(json.dumps(selection, indent=2), encoding="utf-8")
        report_path.replace(run / report_path.name)
    result = verification["selected"] if verification is not None else reports[selected]
    print(f"Selected {selected}: wins={result['average_win_rate']:.2%}, "
          f"minimum={result['minimum_win_rate']:.1%}, at_90={result['passed_90']}/{len(opponents)}, "
          f"own_score={result['own_score']:.2f}/game. Package: {selection['published_package']}.", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run-dir", type=Path, required=True)
    parser.add_argument("--previous-package", type=Path)
    parser.add_argument("--maps", type=int, default=10)
    parser.add_argument("--verification-maps", type=int, default=0,
                        help="test the selected policy and start on a fresh set of paired maps")
    parser.add_argument("--seed", type=int, required=True)
    parser.add_argument("--workers", type=int, default=32)
    parser.add_argument("--opponents", nargs="+", type=Path)
    parser.add_argument("--compiler", default="g++")
    args = parser.parse_args()
    if args.maps < 1 or args.workers < 1 or args.verification_maps < 0:
        parser.error("maps and workers must be positive and verification-maps must be non-negative")
    finalize(args)
