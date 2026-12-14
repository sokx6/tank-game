"""Estimate short scout shots at the recorded positions, without resimulating drives."""

import argparse
import json
import math

from replay_race import frames_of
from series_report import OUTPUT, CACHE


def position(unit):
    return complex(unit["x"], unit["y"])


def reaches(origin, axis, path):
    """Check each post-move centre against this tick's swept shot segment."""
    if not axis:
        return False
    axis /= abs(axis)
    for step, p in enumerate(path):
        offset = (p - origin) * axis.conjugate()
        start = .5 + 1.2 * step
        near = max(start, min(start+1.2, offset.real))
        if abs(offset - near) <= .42:
            return True
    return False


def samples(records, side):
    frames = frames_of(records)
    units = [{u["id"]: u for u in f["tanks"]} for f in frames]
    scout, runner = 3*side, 3*(1-side)+1
    velocity = 0j
    speeds = []
    previous = None
    for row in units:
        pos = position(row[runner])
        change = pos-previous if previous is not None else 0j
        velocity = .35*velocity + .65*change if abs(change) <= .5 else 0j
        speeds.append(velocity)
        previous = pos
    for n in range(3, len(frames)-2):
        f = frames[n]
        if not any(e[0] == "fire" and len(e) > 4 and e[4] == scout for e in f["fx"]):
            continue
        if any(units[k][runner]["hp"] <= 0 for k in range(n-2,n)):
            continue
        unit = units[n][scout]
        angle = math.radians(unit["turret_heading"])
        actual = complex(math.cos(angle), math.sin(angle))
        origin = position(unit)
        centre = position(units[n-1][runner])
        gap = abs(centre - origin)
        ray = (centre - origin)*actual.conjugate()
        if gap > 3.4 or ray.real <= 0 or abs(ray.imag) > 1.05:
            continue
        past = centre - position(units[n-2][runner])
        path = [position(units[k][runner]) for k in range(n,n+3)]
        if abs(past) > .37 or any(abs(a-b) > .37 for a,b in zip([centre]+path,path)):
            continue
        ticks = max(1,min(3,math.ceil((gap-.92)/1.2)))
        reversed_now = (past*speeds[n-2].conjugate()).real < -.012
        axes = {"recorded": actual, "centre": centre-origin, "last": centre + past*ticks - origin,
                "reversal": centre-origin if reversed_now else actual,
                "half": centre + past*.5*ticks - origin}
        yield dict(tick=n, gap=round(gap,2), **{name:reaches(origin,axis,path)
                   for name,axis in axes.items()})


def report(paths, verbose=False):
    seen, data = set(), []
    for path in paths:
        item = json.loads(path.read_bytes())
        if item["match"]["kind"] != "ranked":
            continue
        for g in item["summary"]:
            records = json.loads((CACHE/f'{path.stem}-{g["game"]}.json').read_bytes())
            shots = list(samples(records, int(g["color"] == "blue")))
            if not shots:
                continue
            key = (g["map"],g["color"],json.dumps(shots, sort_keys=True))
            if verbose:
                print(item["match"]["room"], g["game"], g["map"], "duplicate" if key in seen else "",
                      [(s["tick"], s["gap"], ''.join(str(int(s[k])) for k in
                         ("recorded","centre","last","half","reversal"))) for s in shots])
            if key not in seen:
                seen.add(key)
                data.extend(shots)
    for a,b in ((0,1.75),(1.75,2.12),(2.12,3.4)):
        group = [s for s in data if a < s["gap"] <= b]
        print(a,b,len(group),{k:sum(s[k] for s in group) for k in ("recorded","centre","last","half","reversal")})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rooms", nargs="+")
    parser.add_argument("--verbose", action="store_true")
    args = parser.parse_args()
    entries = {json.loads(p.read_bytes())["match"]["room"]:p for p in OUTPUT.glob("?"*32+".json")}
    if any(code not in entries for code in args.rooms):
        parser.error("Series report unavailable")
    report([entries[code] for code in args.rooms], args.verbose)


if __name__ == "__main__":
    main()
