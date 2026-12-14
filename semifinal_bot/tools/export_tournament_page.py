"""Export a portable, self-contained comparison of local tournament results."""

import argparse
import json
import sqlite3
from pathlib import Path

from local_tournament import NATIVE_RUN, standings
from report_local_tournament import check_results


def export_page(directory: Path, output: Path) -> None:
    path = (directory / "games.sqlite3").resolve()
    db = sqlite3.connect(path.as_uri() + "?mode=ro", uri=True)
    try:
        db.execute("BEGIN")
        config = json.loads(db.execute("SELECT value FROM meta WHERE key='configuration'").fetchone()[0])
        versions = config["versions"]
        maps = config["maps"]
        count = check_results(db, versions, maps)
        if not count:
            raise ValueError("No games found")
        primary = [v for v in versions if v != "v0"]
        if len(primary) < 2:
            primary = versions
        board = standings(db, primary)
        data = {
            "versions": [int(v[1:]) for v in versions],
            "primary": [int(v[1:]) for v in primary],
            "strong": [int(row["version"][1:]) for row in board[:10]],
            "maps": dict(db.execute("SELECT map_index,json_extract(details,'$.map') FROM games GROUP BY map_index")),
            "expected": len(versions) * (len(versions) - 1) * maps,
            "games": list(db.execute(
                "SELECT CAST(substr(red,2) AS INTEGER),CAST(substr(blue,2) AS INTEGER),"
                "map_index,winner,red_hp-blue_hp,ticks FROM games ORDER BY red,blue,map_index")),
        }
    finally:
        db.close()
    template = Path(__file__).with_name("tournament_report.html").read_text(encoding="utf-8")
    encoded = json.dumps(data, ensure_ascii=False, separators=(",", ":")).replace("<", r"\u003c")
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(template.replace("__TOURNAMENT_DATA__", encoded), encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run-dir", type=Path, default=NATIVE_RUN)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    destination = args.output or args.run_dir / "results.html"
    export_page(args.run_dir, destination)
    print(destination)
