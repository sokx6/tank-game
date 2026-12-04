"""Compare equal-length training runs on a shared set of held-out maps."""

import argparse
import json
from pathlib import Path
from statistics import mean

from league_training.train import EXCHANGE_TIMINGS, OWN_SCORE_FIELDS, score_regression


def summarize(report, opponents):
    rows = [row for row in report["results"] if row["opponent"] in opponents]
    timings = {}
    for field in EXCHANGE_TIMINGS:
        available = [(row[field], row["games"]) for row in rows if row[field] is not None]
        timings[field] = (sum(seconds * games for seconds, games in available)
                          / sum(games for _, games in available) if available else None)
    return {
        **{field: mean(row[field] for row in rows) for field in OWN_SCORE_FIELDS},
        "wins": sum(row["wins"] for row in rows),
        "games": sum(row["games"] for row in rows),
        **timings,
        "first_hit_seconds": mean(row["first_hit_seconds"] for row in rows),
        "close_hits": sum(row["close_hits"] for row in rows),
        "reload_close_hits_per_1000_frames": (
            1000 * sum(row["reload_close_hits_taken"] for row in rows)
            / max(1, sum(row["reload_close_frames"] for row in rows))
        ),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--opening-opponents", nargs="+", required=True)
    args = parser.parse_args()
    reports = {
        name: json.loads((args.directory / name / "final_evaluation.json").read_text(encoding="utf-8"))
        for name in ("start", "control", "opening", "duel")
    }
    opening = set(args.opening_opponents)
    opponents = {row["opponent"] for row in reports["start"]["results"]}
    groups = {"opening": opening, "duel": opponents - opening}
    summary = {
        name: {group: summarize(report, names) for group, names in groups.items()}
        for name, report in reports.items()
    }
    progress = {}
    for group, field in (("opening", "own_time"), ("duel", "own_survive")):
        names = groups[group]
        baseline = [row for row in reports["start"]["results"] if row["opponent"] in names]
        candidate = [row for row in reports[group]["results"] if row["opponent"] in names]
        metrics = summary[group][group]
        progress[group] = {
            "target_metric": field,
            "gain_vs_start": metrics[field] - summary["start"][group][field],
            "gain_vs_control": metrics[field] - summary["control"][group][field],
            "score_gain_vs_start": metrics["own_score"] - summary["start"][group]["own_score"],
            "regression": score_regression(candidate, baseline),
        }
    improved = [
        name for name, row in progress.items() if row["gain_vs_start"] > 0 and row["gain_vs_control"] > 0
        and row["score_gain_vs_start"] > 0 and row["regression"] == 0
    ]
    focus = "both" if len(improved) == 2 else improved[0] if improved else "none"
    result = {"long_training_focus": focus, "changes": progress, "metrics": summary}
    (args.directory / "comparison.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    print(focus)


if __name__ == "__main__":
    main()
