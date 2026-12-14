"""Screen recovery paths only on the failed maps, retaining proven paths elsewhere."""

import ctypes
import hashlib
import json
import math
import os
import shutil
import statistics
import subprocess
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

from replay_pressure import snapshots, pressure_trial
from review_ranked import CACHE

from local_native import Arena, BOT, NATIVE, WRAPPER, build_native, library_for, run_native_game
from local_tournament import MAPS
from phase_routes import OUTPUT, ROLES, choose, export, key, library


CONTROLS = ("v80", "v83", "v101", "v111", "v114", "v118", "v122", "v123", "v124", "v126")
TEST_HEADER = """struct PhaseRoute { const char* field; int side, role, locks, count; Vec path[13]; };
inline char field_buffer[256]{};
inline std::vector<PhaseRoute> phase_routes;
"""
SETTER = """
ZCY_EXPORT int zcy_routes(const char* field, int side, int n, const double* data) {
    if (n < 0 || n > 12 || !field || !data) return 0;
    auto len = std::char_traits<char>::length(field);
    if (len >= sizeof(zcy::field_buffer)) return 0;
    std::copy(field, field+len+1, zcy::field_buffer);
    zcy::phase_routes.clear();
    for (int i=0; i<n; ++i) {
        zcy::PhaseRoute p{};
        p.field = zcy::field_buffer;
        p.side = side;
        p.role = int(*data++);
        p.locks = int(*data++);
        p.count = int(*data++);
        if (p.count < 4 || p.count > 13) return 0;
        for (int j=0; j<p.count; ++j) {
            p.path[j].x = *data++;
            p.path[j].y = *data++;
        }
        zcy::phase_routes.push_back(p);
    }
    return 1;
}
"""


def adapter(version):
    source = BOT / version
    wrapper = WRAPPER.read_text(encoding="utf8") + SETTER
    h = hashlib.sha256((wrapper + TEST_HEADER).encode())
    for p in sorted([*source.rglob("*.cpp"), *source.rglob("*.hpp"), BOT / "common/picojson.h"]):
        if p.name == "phase_routes.hpp":
            continue
        h.update(p.read_bytes().replace(version.upper().encode()+b"_", b"TRIAL_"))
    name = "routes_" + h.hexdigest()[:16]
    lib = NATIVE / (name + (".dll" if os.name == "nt" else ".so"))
    if lib.exists():
        return name
    root = NATIVE / name
    root.mkdir(exist_ok=True, parents=True)
    shutil.copytree(source, root / "player", dirs_exist_ok=True)
    shutil.copytree(BOT / "common", root / "common", dirs_exist_ok=True)
    (root / "player/data/phase_routes.hpp").write_text(TEST_HEADER, encoding="utf8")
    (root / "trial.cpp").write_text(wrapper, encoding="utf8")
    cmd = ["g++", "-std=c++17", "-O2", "-shared", '-DZCY_STRATEGY_ENTRY="player/main.cpp"',
           str(root / "trial.cpp"), "-o", str(lib),
           "-Wl,--exclude-all-symbols" if os.name == "nt" else "-fPIC"]
    subprocess.run(cmd, check=True)
    return name


def install(name, field, side, routes):
    fn = library_for(name).zcy_routes
    fn.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.c_int, ctypes.POINTER(ctypes.c_double)]
    fn.restype = ctypes.c_int
    data = []
    for row in routes:
        data.extend([ROLES.index(row["role"]), row["locks"], len(row["trail"])])
        data.extend(float(f"{x:.3f}") for p in row["trail"] for x in p)
    if not fn(field.encode(), side, len(routes), (ctypes.c_double*len(data))(*data)):
        raise ValueError("Invalid phase table")


def evaluate(task):
    name, field, index, side, plan, routes, rival = task
    install(name, field, side, routes)
    a, b = (name, rival) if side == 0 else (rival, name)
    game = run_native_game((a, b, index))
    return dict(field=field, side=side, choice=plan, rival=rival,
                score=.5 if game["winner"] is None else int(game["winner"] == side),
                margin=(1 - 2*side)*(game["red_hp"]-game["blue_hp"]), ticks=game["ticks"])


def alternatives(report, previous, seen, pool, limit=8):
    # Each plan changes one role in one phase. Keep the current policy as choice zero.
    observed = set(seen)
    offers = defaultdict(list)
    for _ in range(limit):
        rows, changes = choose(report, previous, observed, pool, limit=4)
        if not changes:
            break
        for change in changes:
            k = change["key"]
            row = next(r for r in rows if key(r) == k)
            group = offers[k[:2]]
            if any(key(other) == k and math.dist(other["trail"][-1], row["trail"][-1]) < .65
                   and math.dist(other["trail"][0], row["trail"][0]) < 1.5 for other, _ in group):
                continue
            group.append((row, change))
    return offers


def scenario(task):
    name, field, index, side, plan, routes, situations = task
    install(name, field, side, routes)
    pressure = [pressure_trial(name, index, snap, follow) for snap in situations for follow in (False, True)]
    return dict(field=field, side=side, choice=plan, pressure=pressure)


def select(games, checks=()):
    groups = defaultdict(list)
    for g in games:
        groups[g["choice"]].append(g)
    def performance(i):
        rows = groups[i]
        return (sum(r["score"] for r in rows),
                round(statistics.mean(r["margin"] for r in rows), 2),
                -round(statistics.mean(r["ticks"] for r in rows if r["score"] == 1), 2)
                if any(r["score"] == 1 for r in rows) else 0)
    baseline = performance(0)
    evidence = {c["choice"]: statistics.mean(c["pressure"]) for c in checks if c["pressure"]}
    def ordering(i):
        points, margin, pace = performance(i)
        bonus = evidence.get(i, 0)-evidence.get(0, 0)
        return (points, margin + 3*bonus, pace, -i)
    best = max(groups, key=ordering)
    candidate = performance(best)
    if candidate[0] == baseline[0] and ordering(best)[1] < baseline[1]+4:
        best = 0
    return best, baseline, performance(best)


def screen(report, base, version, workers=20):
    data = OUTPUT / f"{base}-phases.json"
    previous = json.loads(data.read_bytes()) if data.exists() else []
    seen = {(key(r), r["source"]) for p in OUTPUT.glob("v*-phases.json") for r in json.loads(p.read_bytes())}
    name = adapter(version)
    fields = [Arena("zone", i, 2, revised_skills=True, grass_cover=True,
                    resource_points=True, destructible_cover=True).terrain.name for i in range(MAPS)]
    options = alternatives(report, previous, seen, library())
    for r in CONTROLS:
        build_native(r)
    tasks, tests = [], []
    for (field, side), group in options.items():
        active = {key(r): r for r in previous if key(r)[:2] == (field, side)}
        locations = {(r["role"], r["locks"], change["game"]) for r, change in group}
        situations = []
        for role, locks, game in sorted(locations):
            records = json.loads((CACHE / f'{report["match"]["id"]}-{game}.json').read_bytes())
            situations.extend(snapshots(records, side, role, locks))
        for i in range(1+len(group)):
            trial = dict(active)
            if i:
                row = group[i-1][0]
                trial[key(row)] = row
            tests.append((name, field, fields.index(field), side, i, list(trial.values()), situations))
            for rival in CONTROLS:
                tasks.append((name, field, fields.index(field), side, i, list(trial.values()), rival))
    with ProcessPoolExecutor(max_workers=workers) as pool:
        games = list(pool.map(evaluate, tasks))
        checks = list(pool.map(scenario, tests))
    (OUTPUT / f"{version}-situations.json").write_text(json.dumps(checks, ensure_ascii=False), encoding="utf8")
    chosen = {key(r): r for r in previous}
    changes = []
    for field, side in options:
        index, before, after = select([g for g in games if (g["field"], g["side"]) == (field, side)],
                                      [g for g in checks if (g["field"], g["side"]) == (field, side)])
        if index:
            row, change = options[field, side][index-1]
            chosen[key(row)] = row
            changes.append(dict(change, before=before, after=after))
    (OUTPUT / f"{version}-screen.json").write_text(json.dumps(games, ensure_ascii=False), encoding="utf8")
    if not changes:
        return []
    routes = list(chosen.values())
    export(routes, BOT / version / "data/phase_routes.hpp")
    for what, value in [("phases", routes), ("changes", changes)]:
        (OUTPUT / f"{version}-{what}.json").write_text(
            json.dumps(value, ensure_ascii=False, indent=2), encoding="utf8")
    (OUTPUT / f"{version}-lanes.json").write_bytes((OUTPUT / f"{base}-lanes.json").read_bytes())
    return changes


if __name__ == "__main__":
    import argparse

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=Path)
    parser.add_argument("base")
    parser.add_argument("version")
    args = parser.parse_args()
    print(screen(json.loads(args.report.read_bytes()), args.base, args.version))
