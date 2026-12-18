"""Reuse completed native games when expanding a historical league.

The source stays read-only. Only whole blocks missing from the new schedule
are inserted. No result is inferred from a similar version, map or side.
"""

import argparse
from contextlib import closing
import json
import sqlite3

from historical_league import BLOCK, MAPS, RUN, VERSIONS, schedule
from local_tournament import BUILD, configuration
from report_local_tournament import check_results


def config(db):
    return json.loads(db.execute("SELECT value FROM meta WHERE key='configuration'").fetchone()[0])


def check_inputs(old, new):
    pool = old["versions"]
    if not set(pool) < set(new["versions"]) or old["backend"] != "native-batch":
        raise ValueError("Expected a smaller native-batch league")
    projected = dict(new, versions=pool)
    for key in ("native_sources", "native_libraries"):
        projected[key] = {v: new[key][v] for v in pool}
    if projected != old:
        raise ValueError("Incompatible league inputs")


def compare_overlap(db):
    count, conflicts = db.execute("""
        SELECT COUNT(*), COALESCE(SUM(a.winner IS NOT b.winner OR a.red_hp != b.red_hp
            OR a.blue_hp != b.blue_hp OR a.ticks != b.ticks OR a.details != b.details),0)
        FROM main.games a CROSS JOIN previous.games b USING(red,blue,map_index)
    """).fetchone()
    if conflicts or not count:
        raise ValueError(f"{conflicts} conflicts across {count} overlapping games")
    return count


def missing_blocks(db, versions, pool, size=BLOCK):
    done = dict(db.execute("SELECT round_number,COUNT(*) FROM games GROUP BY round_number"))
    for n, (reds, blues, m) in enumerate(schedule(versions, size)):
        expected = len(reds)*len(blues) - len(set(reds) & set(blues))
        if n in done:
            if done.pop(n) != expected:
                raise ValueError(f"Partial block {n}")
        elif pool.issuperset(reds) and pool.issuperset(blues):
            yield n, reds, blues, m
    if done:
        raise ValueError("Unknown blocks")


def import_block(db, block):
    n, reds, blues, m = block
    keys = {(r, b) for r in reds for b in blues if r != b}
    params = lambda items: ",".join("?" for _ in items)
    rows = db.execute(f"""
        SELECT red,blue,map_index,?,?,winner,red_hp,blue_hp,ticks,seconds,details
        FROM previous.games
        WHERE red IN ({params(reds)}) AND blue IN ({params(blues)}) AND map_index=?
    """, (m, n, *reds, *blues, m)).fetchall()
    if len(rows) != len(keys) or {row[:2] for row in rows} != keys:
        raise ValueError(f"Source does not cover block {n}")
    db.executemany("INSERT INTO games VALUES (?,?,?,?,?,?,?,?,?,?,?)", rows)
    return len(rows)


def reuse(directory, apply):
    versions = [f"v{i}" for i in range(441)]
    source = (RUN / "games.sqlite3").as_uri() + "?mode=ro"
    target = (directory / "games.sqlite3").as_uri() + ("?mode=rw" if apply else "?mode=ro")
    with closing(sqlite3.connect(directory / "lock.sqlite3", timeout=0)) as lock:
        if apply:
            lock.execute("BEGIN EXCLUSIVE")
            if json.loads((directory / "status.json").read_bytes())["state"] != "paused":
                raise RuntimeError("Pause the expanded league first")
        if json.loads((RUN / "status.json").read_bytes())["state"] != "complete":
            raise RuntimeError("Incomplete previous league")
        with closing(sqlite3.connect(target, uri=True)) as db, db:
            db.execute("ATTACH DATABASE ? AS previous", (source,))
            db.execute("BEGIN")
            new = config(db)
            old = json.loads(db.execute("SELECT value FROM previous.meta WHERE key='configuration'").fetchone()[0])
            if new != dict(configuration(versions, "native-batch"), block=BLOCK) or old["versions"] != VERSIONS:
                raise ValueError("Unexpected version or engine configuration")
            check_inputs(old, new)
            with closing(sqlite3.connect(source, uri=True)) as prev:
                if check_results(prev, VERSIONS, MAPS) != len(VERSIONS)*(len(VERSIONS)-1)*MAPS:
                    raise ValueError("Incomplete source games")
            overlap = compare_overlap(db)
            blocks = list(missing_blocks(db, versions, set(VERSIONS)))
            count = sum(len(r)*len(b)-len(set(r)&set(b)) for _,r,b,_ in blocks)
            print(f"{overlap:,} identical games, {len(blocks)} whole blocks, {count:,} reusable games", flush=True)
            if not apply or not count:
                return
            inserted = sum(import_block(db, block) for block in blocks)
            if inserted != count or compare_overlap(db) != overlap + inserted:
                raise RuntimeError("Failed to verify imported results")
            audit = dict(source=RUN.name, compared=overlap, added=inserted, blocks=[n for n,*_ in blocks])
            db.execute("INSERT INTO meta VALUES ('reused_blocks',?)", (json.dumps(audit),))
        print(f"Committed {inserted:,} games. Resume historical_league.py --through 440", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--apply", action="store_true", help="Requires an idle, paused league")
    reuse(BUILD.parent / "league-v0-v440", parser.parse_args().apply)
