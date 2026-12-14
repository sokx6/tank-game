"""Check an opening at the onset of a collapse, before a full replay diverges.

Use only the prefix that the old submission can reproduce. Controls continue
through the end of a game against independent, responsive policies.
"""
import argparse
from concurrent.futures import ProcessPoolExecutor
from contextlib import closing
import json
import math
from pathlib import Path
from statistics import mean
from tempfile import TemporaryDirectory

from learn_openings import book, export
from replay_race import field, frames_of, recorded_driver
from search_team_lanes import (BOT, CACHE, RESULTS, RIVALS, MAPS, build_native,
                               build_trial, install, trial)
from local_native import NativePlayer
from trace_recovery import broadcasts, candidates, live_opening, previous_wins, replay_trial


def damaged_entry(frames, side):
    """Locate the first 32 HP lost by the assault before the first push."""
    for frame in frames[:126]:
        i = frame["tick"]
        if frame["towers"][1-side]["hp"] <= 225:
            break
        runner = next(u for u in frame["tanks"] if u["side"] == side and u["role"] == "assault")
        if runner["hp"] <= 68:
            return i
    return None


def early_trial(job):
    name, index, side, choice, lane, path, until = job
    install(name, lane)
    frames = frames_of(json.loads(path.read_bytes()))
    arena = field(index)
    errors = [[], []]
    with closing(NativePlayer(name, side)) as player:
        while arena.tick < until and not arena.result:
            moves = player.decide(arena)
            moves.update(recorded_driver(arena, frames, 1-side))
            arena.step(moves)
            for u in frames[arena.tick]["tanks"]:
                t = arena.tanks[u["id"]]
                if (u["hp"] > 0) != t.alive:
                    errors[u["side"]].append(100.)
                elif u["hp"] > 0:
                    errors[u["side"]].append(math.hypot(t.x-u["x"], t.y-u["y"]))
    hp = {u.role: u.hp for u in arena.tanks if u.side == side}
    return dict(choice=choice, actual=next(t["hp"] for t in frames[until]["tanks"]
                if t["side"] == side and t["role"] == "assault"),
                runner=hp["assault"], heavy=hp["heavy"], scout=hp["scout"],
                tower=arena.towers[side].hp, target=arena.towers[1-side].hp,
                us=round(max(errors[side], default=100), 3),
                enemy=round(max(errors[1-side], default=100), 3))


def preserved(base, candidate):
    # A route that only switches which of our two attackers dies is no remedy.
    return (base["us"] <= .35 and base["enemy"] <= .35 and
            abs(base["runner"] - base["actual"]) <= 1. and
            candidate["enemy"] <= .35 and candidate["runner"] >= base["runner"] + 16 and
            candidate["heavy"] >= base["heavy"] - 8 and
            candidate["tower"] >= base["tower"] and candidate["target"] <= base["target"] and
            candidate["scout"] >= base["scout"] - 32)


def choose(rows, controls, retained=()):
    """An early improvement must survive complete games with opponents that react."""
    def measure(i):
        games = [g for g in controls if g["choice"] == i]
        return (sum(g["score"] for g in games), round(mean(g["margin"] for g in games), 2))
    before = measure(0)
    protected = {(r["room"],r["game"]) for r in retained
                 if not r["choice"] and r["target"] == 0 and r["error"] <= .35}
    regressed = {r["choice"] for r in retained if (r["room"],r["game"]) in protected
                 and r["error"] <= .35 and r["target"] > 0}
    value = {}
    for row in rows[1:]:
        if not preserved(rows[0], row) or row["choice"] in regressed:
            continue
        i = row["choice"]
        after = measure(i)
        if after[0] < before[0] or (after[0] == before[0] and after[1] < before[1]+5):
            continue
        value[i] = (after[0], row["runner"], after[1])
    pick = max(value, key=value.get, default=0)
    return pick, before, measure(pick)


def screen(report, base, version=None, workers=16):
    current = {(r["map"], r["side"]): r for r in json.loads((RESULTS/f"{base}-lanes.json").read_bytes())}
    fields = [field(i).terrain.name for i in range(MAPS)]
    problems = {}
    for game in sorted(report["summary"], key=lambda r: r["margin"]):
        if game["margin"] >= 0 or not game["us"]["deaths"][1]:
            continue
        side = int(game["color"] == "blue")
        key = game["map"], side
        path = CACHE/f'{report["match"]["id"]}-{game["game"]}.json'
        rr = json.loads(path.read_bytes())
        tick = damaged_entry(frames_of(rr), side)
        if tick is not None and key not in problems:
            problems[key] = game, rr, path, tick
    if not problems:
        return []
    archive = book(CACHE)
    live = broadcasts(CACHE.parent / "live-observations")
    prior_wins = previous_wins(report,problems)
    changes = []
    samples = []
    with TemporaryDirectory(dir=RESULTS) as tmp:
        strategy = build_trial(base, Path(tmp))
        rivals = (*RIVALS, "v118", "v122", "v126", "v130")
        for other in rivals:
            build_native(other)
        with ProcessPoolExecutor(max_workers=workers) as pool:
            for key, (game, rr, path, tick) in problems.items():
                terrain, side = key
                index = fields.index(terrain)
                old = current.get(key, dict(map=terrain, side=side, source="native"))
                plans = candidates(old, live[key], rr, archive)
                # Also consider an approach already successful on our other side.
                # Inspect its original map before rotating or reflecting positions.
                for past in sorted(RESULTS.glob("?"*32+".json"), key=lambda p:p.stat().st_mtime, reverse=True):
                    other = json.loads(past.read_bytes())
                    if (other["match"]["kind"] != "ranked" or
                            other["match"]["finished_at"] > report["match"]["finished_at"]):
                        continue
                    opposite = next((g for g in other["summary"] if g["map"] == terrain and
                                     int(g["color"] == "blue") != side and g["margin"] > 0), None)
                    if opposite is None:
                        continue
                    replay = CACHE / f'{past.stem}-{opposite["game"]}.json'
                    if replay.is_file():
                        mirror = [v for v in live_opening(json.loads(replay.read_bytes())) if v["side"] == side]
                        if mirror:
                            plans.extend(mirror)
                            break
                cases = [(strategy,index,side,i,plan,path,tick) for i,plan in enumerate(plans)]
                rows = list(pool.map(early_trial, cases))
                eligible = [0]+[i for i,r in enumerate(rows[1:],1) if preserved(rows[0],r)]
                if len(eligible) == 1:
                    continue
                default = dict(map=terrain, side=1-side, source="native")
                controls = list(pool.map(trial, [(strategy,index,side,i,plans[i],r,default)
                                                  for i in eligible for r in rivals]))
                held = list(pool.map(replay_trial, [(strategy,index,plans[i],source,team,i)
                                    for i in eligible for source,team in prior_wins[key].values()]))
                pick, before, after = choose(rows, controls, held)
                samples.append(dict(key=key, tick=tick, rows=rows, controls=controls, held=held,
                                    sources=[r["source"] for r in plans]))
                if pick:
                    current[key] = plans[pick]
                    changes.append(dict(key=key, game=game["game"], source=plans[pick]["source"],
                                        tick=tick, hp=[rows[0]["runner"], rows[pick]["runner"]],
                                        before=before, after=after))
    if version is not None and changes:
        export(current, BOT / version / "data/team_lanes.hpp")
        for suffix, value in [("lanes",list(current.values())),("changes",changes),("pressure",samples)]:
            (RESULTS / f"{version}-{suffix}.json").write_text(
                json.dumps(value, ensure_ascii=False, indent=2), encoding="utf8")
    return changes


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=Path)
    parser.add_argument("version")
    args = parser.parse_args()
    print(screen(json.loads(args.report.read_bytes()),args.version))
