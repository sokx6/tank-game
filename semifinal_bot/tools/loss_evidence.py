"""Extract auditable events and key frames from complete official replay caches.

This produces evidence for manual review. It does not infer a winning tactic
or mark a game as personally reviewed. Each game's side is read independently.
"""

import argparse
import bisect
import json
import math
from pathlib import Path

from export_siege_openings import towerside_shot
from review_ranked import CACHE, attack_stats


ROLES = ("scout", "assault", "heavy")


def snapshot(frame, side):
    def vehicle(t):
        return [t["role"], round(t["x"], 2), round(t["y"], 2), round(t["hp"], 1),
                round(t.get("turret_heading", 0), 1), bool(t.get("shield"))]
    return dict(tick=frame["tick"],
                towers=[frame["towers"][s]["hp"] for s in (side, 1-side)],
                shields=[frame["towers"][s]["shield_ticks"] for s in (side, 1-side)],
                us=[vehicle(t) for t in frame["tanks"] if t["side"] == side],
                them=[vehicle(t) for t in frame["tanks"] if t["side"] != side],
                events=frame.get("fx", []), shots=frame.get("shots", []))


def evidence(records, name):
    side = records[0]["names"].index(name)
    frames = {r["frame"]["tick"]: r["frame"] for r in records}
    ticks = sorted(frames)
    final = frames[ticks[-1]]
    if not final.get("result"):
        raise ValueError("Incomplete replay")
    deaths, fire, phases = [], [], []
    previous = {}
    prev_towers = None
    for tick in ticks:
        frame = frames[tick]
        units = {t["id"]: t for t in frame["tanks"]}
        for t in units.values():
            old = previous.get(t["id"], t)
            if old["hp"] > 0 >= t["hp"]:
                foes = [u for u in previous.values() if u["side"] != t["side"] and u["hp"] > 0]
                deaths.append(dict(tick=tick, side=t["side"], role=t["role"],
                                   pos=[t["x"], t["y"]], before=old["hp"],
                                   nearest=min((math.hypot(t["x"]-u["x"], t["y"]-u["y"]) for u in foes), default=None)))
        for fx in frame.get("fx", []):
            if fx[0] != "fire" or len(fx) <= 4 or fx[4] not in units:
                continue
            t = units[fx[4]]
            tower = frame["towers"][1-t["side"]]
            fire.append(dict(tick=tick, side=t["side"], role=t["role"],
                             tower=towerside_shot(t, tower)))
        hp = [t["hp"] for t in frame["towers"]]
        if prev_towers is not None:
            for s in (side, 1-side):
                if hp[s] < prev_towers[s]:
                    phases.append(dict(tick=tick, side=s, hp=hp[s], shield=frame["towers"][s]["shield_ticks"]))
        prev_towers, previous = hp, units
    # Longest period with an unshielded target tower and no incoming damage.
    gaps = []
    start = None
    last_hp = None
    for tick in ticks:
        tower = frames[tick]["towers"][1-side]
        vulnerable = tower["hp"] > 0 and tower["shield_ticks"] == 0
        if vulnerable and tower["hp"] == last_hp:
            if start is None:
                start = max(0, tick-1)
        elif start is not None:
            if tick-start >= 30:
                gaps.append([start, tick-1])
            start = None
        last_hp = tower["hp"]
    if start is not None and ticks[-1]-start >= 30:
        gaps.append([start, ticks[-1]])
    gaps.sort(key=lambda g: g[1]-g[0], reverse=True)
    summary = {label: attack_stats(records, owner) for label, owner in (("us", side), ("them", 1-side))}
    key_ticks = {max(0, ticks[-1]-20), ticks[-1]}
    for death in deaths:
        if death["side"] == side:
            key_ticks.update([max(0, death["tick"]-12), death["tick"]])
    for gap in gaps[:2]:
        key_ticks.update([gap[0], (gap[0]+gap[1])//2])
    for label in summary:
        if len(summary[label]["locks"]) == 3:
            key_ticks.add(summary[label]["locks"][-1])
    selected = sorted({ticks[max(0, bisect.bisect_right(ticks, t)-1)] for t in key_ticks})
    winner = final["result"]["winner"]
    return dict(side=side, map=records[0]["map"]["name"], end=ticks[-1],
                outcome="win" if winner == side else "loss" if winner == 1-side else "draw",
                margin=round(final["towers"][side]["hp"]-final["towers"][1-side]["hp"], 2),
                summary=summary, deaths=deaths, tower_damage=phases,
                longest_unshielded_gaps=gaps[:3], fire=fire,
                keyframes=[snapshot(frames[t], side) for t in selected])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Evaluation report or match detail JSON")
    parser.add_argument("--name", default="我能做的到此为止")
    parser.add_argument("--opponents", nargs="*")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    source = json.loads(args.source.read_bytes())
    if "rows" in source:
        series = [(r["replay"], r["opponent"], r["games"]) for r in source["rows"]
                  if r.get("losses", 1) > 0]
    else:
        match = source["match"]
        opponent = match["name_b"] if match["name_a"] == args.name else match["name_a"]
        series = [(match["id"], opponent, [r["game"] for r in source["rounds"]])]
    report = dict(source=str(args.source), games=[], missing=[])
    if "rows" in source:
        report["expected_losses"] = sum(r["losses"] for r in source["rows"])
        report["clean_series"] = [r["opponent"] for r in source["rows"] if r.get("losses") == 0]
    for replay, opponent, games in series:
        if args.opponents and opponent not in args.opponents:
            continue
        for game in games:
            path = CACHE / f"{replay}-{game}.json"
            if not path.exists():
                report["missing"].append(dict(replay=replay, opponent=opponent, game=game))
                continue
            records = json.loads(path.read_bytes())
            side = records[0]["names"].index(args.name)
            if records[-1]["frame"]["result"]["winner"] != 1-side:
                continue
            row = dict(replay=replay, opponent=opponent, game=game, **evidence(records, args.name))
            report["games"].append(row)
            us, them = row["summary"]["us"], row["summary"]["them"]
            print(opponent, game, row["map"], row["margin"], "end", row["end"],
                  "locks", us["locks"], them["locks"],
                  "tower_fires", [us["roles"][r]["tower_fires"] for r in ROLES],
                  [them["roles"][r]["tower_fires"] for r in ROLES],
                  "deaths", [(d["tick"], d["role"]) for d in row["deaths"] if d["side"] == side],
                  "gaps", row["longest_unshielded_gaps"], flush=True)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print("losses", len(report["games"]), "missing caches", len(report["missing"]))


if __name__ == "__main__":
    main()
