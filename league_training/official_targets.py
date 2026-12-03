"""Compare a saved official evaluation-summary against the team's V112 tier targets."""

import argparse
import json
from pathlib import Path


FIELDS = ("total", "kill", "damage", "survive", "time")
TARGETS = {
    "rookie": (2691.3, 500, 500, 1000, 691.3),
    "mid": (2732.6, 500, 500, 1000, 732.6),
    "strong": (2284.3, 500, 500, 780, 504.3),
    "boss": (2560.2, 500, 500, 940, 620.2),
}


def compare(summary):
    rows = {row["tier"]: row for row in summary["tiers"]}
    if len(summary["tiers"]) != len(TARGETS) or rows.keys() != TARGETS.keys():
        raise ValueError("all four official tiers are required")
    gaps = {}
    for tier, goals in TARGETS.items():
        row = rows[tier]
        if sum(row[k] for k in ("wins", "draws", "losses")) != 10:
            raise ValueError(f"{tier}: expected 10 completed official games")
        actual = (row["total"], *(row["scores"][k] for k in FIELDS[1:]))
        gaps[tier] = {field: round(value - goal, 2) for field, value, goal in zip(FIELDS, actual, goals)}
    return gaps


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("summary", type=Path, help="evaluation_<submission>_tiers.json from Submit-LadderBot.ps1")
    gaps = compare(json.loads(parser.parse_args().summary.read_text(encoding="utf-8-sig")))
    print("Official score minus target")
    print("tier        " + " ".join(f"{field:>9}" for field in FIELDS))
    for tier, row in gaps.items():
        print(f"{tier:<12}" + " ".join(f"{gap:+9.2f}" for gap in row.values()))
    passed = sum(all(gap >= 0 for gap in row.values()) for row in gaps.values())
    print(f"Tiers meeting every target: {passed}/4")
    raise SystemExit(0 if passed == 4 else 1)
