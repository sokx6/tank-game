"""Publish the higher-scoring of the starting and trained SeedCup packages on matched maps."""

import argparse
import json
import shutil
import tempfile
from pathlib import Path


def select_package(run: Path) -> dict:
    initial = json.loads((run / "initial_heldout.json").read_text(encoding="utf-8"))
    trained = json.loads((run / "final_evaluation.json").read_text(encoding="utf-8"))
    for field in ("evaluation_seed", "maps_per_side"):
        if initial[field] != trained[field]:
            raise ValueError(f"validation reports differ in {field}")
    initial_pool = {row["opponent"]: row["games"] for row in initial["results"]}
    trained_pool = {row["opponent"]: row["games"] for row in trained["results"]}
    if not initial_pool or initial_pool != trained_pool:
        raise ValueError("validation reports must cover the same opponents and games")

    output = run / f"{run.name}.zip"
    start_zip = run / f"{run.name}_start.zip"
    trained_zip = run / f"{run.name}_{trained['episodes']:06d}.zip"
    use_trained = trained["own_score"] > initial["own_score"]
    chosen = trained if use_trained else initial
    chosen_zip = trained_zip if use_trained else start_zip
    result = {
        "selected_package": chosen_zip.name,
        "published_package": output.name,
        "selected_episode": chosen["episodes"],
        "score": chosen["own_score"],
        "initial_score": initial["own_score"],
        "trained_episode": trained["episodes"],
        "trained_score": trained["own_score"],
        "games_per_candidate": sum(initial_pool.values()),
        "evaluation_seed": initial["evaluation_seed"],
    }
    with tempfile.TemporaryDirectory(dir=run) as folder:
        temp = Path(folder)
        if not trained_zip.exists():
            # The training service puts its screen winner at the canonical path before validation.
            shutil.copyfile(output, temp / trained_zip.name)
            (temp / trained_zip.name).replace(trained_zip)
        shutil.copyfile(chosen_zip, temp / output.name)
        (temp / output.name).replace(output)
        report = temp / "release_selection.json"
        report.write_text(json.dumps(result, indent=2), encoding="utf-8")
        report.replace(run / report.name)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run-dir", type=Path, required=True)
    result = select_package(parser.parse_args().run_dir)
    print(f"Published {result['selected_package']}: {result['score']:.2f} points/game, "
          f"start={result['initial_score']:.2f}, trained={result['trained_score']:.2f}, "
          f"{result['games_per_candidate']:,} games per candidate.", flush=True)
