"""Select coordinated approach paths from complete ranked tower replays."""

from __future__ import annotations

import argparse
import json
import math
from pathlib import Path
from collections import defaultdict

from export_assault_routes import symmetric_map
from export_siege_openings import ROLES, towerside_shot
from review_ranked import CACHE


LIMIT = 96
STRIDE = 3
INDEX = CACHE.parent / "approach-index"


def sample(records):
    if not records or not records[0].get("ranked"):
        return []
    end = records[-1]["frame"]
    if not end.get("result") or end["tick"] < LIMIT:
        return []
    field = records[0]["map"]
    rotation = symmetric_map(field)
    frames = {r["frame"]["tick"]: r["frame"] for r in records}
    if any(i not in frames for i in range(0, LIMIT + 1, STRIDE)):
        return []
    result = []
    for side in (0, 1):
        paths = {role: [] for role in ROLES}
        fires = {role: [] for role in ROLES}
        first_lock, contact, first, health, hits = 300, 300, 300, {}, 0
        for tick in sorted(frames):
            frame = frames[tick]
            tower = frame["towers"][1-side]
            if tower["hp"] < 300:
                first = min(first, tick)
            if tower["hp"] <= 225:
                first_lock = min(first_lock, tick)
            units = {t["role"]: t for t in frame["tanks"] if t["side"] == side}
            if len(units) != 3:
                break
            scout = units["scout"]
            targets = [t for t in frame["tanks"]
                       if t["side"] != side and t["role"] != "scout" and t["hp"] > 0]
            close = [t for t in targets if math.hypot(scout["x"] - t["x"], scout["y"] - t["y"]) < 2.12]
            fired = {fx[4] for fx in frame["fx"] if fx[0] == "fire" and len(fx) > 4}
            if close and scout["hp"] > 0 and tick <= 180:
                contact = min(contact, tick)
                if scout["id"] in fired and any(fx[0] in ("hit", "kill") and fx[1] != side and
                        any(math.hypot(fx[2] - t["x"], fx[3] - t["y"]) < .1 for t in close)
                        for fx in frame["fx"]):
                    hits += 1
            for role, tank in units.items():
                if tick <= LIMIT and tick % STRIDE == 0:
                    paths[role].append([tank["x"], tank["y"]])
                if tick <= 155:
                    health[role] = min(tank["hp"], health.get(role, 150))
                if tank["id"] in fired and towerside_shot(tank, tower):
                    fires[role].append(tick)
        else:
            if min(health.values()) <= 0 or not fires["heavy"] or not fires["assault"] or first_lock >= 200:
                continue
            if max(fires["heavy"][0], fires["assault"][0]) > 155 or len(fires["heavy"]) < 3:
                continue
            # Survival and pressure before the second shield, independent of names.
            score = (first + first_lock + .55 * max(fires["heavy"][0], fires["assault"][0])
                     + .2 * min(140, contact) - 6 * hits - .24 * health["heavy"]
                     - .20 * health["assault"] - min(len(fires["heavy"]), 8) * 3
                     + (0 if end["result"]["winner"] == side else 32))
            info = dict(map=field["name"], side=side, origin_side=side, paths=paths, score=round(score, 3),
                        first=first, lock=first_lock, hits=hits, health=health,
                        heavy=fires["heavy"][0], assault=fires["assault"][0])
            result.append(info)
            if rotation is not None:
                mirror = {r: [[field["width"]-x, field["height"]-y if rotation else y]
                              for x, y in points] for r, points in paths.items()}
                result.append(dict(info, side=1-side, paths=mirror, score=score+1))
    return result


def examples(cache):
    INDEX.mkdir(parents=True, exist_ok=True)
    for path in sorted(cache.glob("*.json")):
        index = INDEX / path.name
        if not index.exists() or index.stat().st_mtime_ns < max(path.stat().st_mtime_ns, Path(__file__).stat().st_mtime_ns):
            raw = json.loads(path.read_bytes())
            rows = sample(raw) if isinstance(raw, list) else []
            temp = index.with_suffix(".tmp")
            temp.write_text(json.dumps(rows, ensure_ascii=False), encoding="utf-8")
            temp.replace(index)
        else:
            rows = json.loads(index.read_bytes())
        for row in rows:
            yield dict(row, source=path.stem)


def distinct(p, q, role):
    return max(math.dist(a, b) for a, b in zip(p["paths"][role][4:25], q["paths"][role][4:25])) >= 2.3


def traffic_cost(row, opponents):
    """Compare opening traces at equal ticks, giving each distinct lane one vote."""
    if not opponents:
        return 0.
    costs = []
    for enemy in opponents:
        # Only measurements made before the first push are meaningful here.
        end = min(32, row["lock"] // STRIDE, enemy["lock"] // STRIDE)
        ours, theirs = row["paths"], enemy["paths"]
        arrive = min(end, row["assault"] // STRIDE)
        close = [math.dist(ours["assault"][i], theirs["scout"][i]) for i in range(12, arrive+1)]
        delay = sum(max(0., 3.0 - d) for d in close)
        block = any(d < 1.2 for d in close)
        intercept = min((math.dist(ours["scout"][i], theirs["assault"][i])
                         for i in range(12, end+1)), default=10.)
        heavy = sum(max(0., 2.2 - math.dist(ours["heavy"][i], theirs["scout"][i]))
                    for i in range(12, min(end, row["heavy"]//STRIDE)+1))
        costs.append(18*block + 2.5*delay + 1.5*heavy + 4*min(6., intercept))
    return sum(costs) / len(costs)


def representative_lanes(rows):
    selected = []
    for row in rows:
        if all(distinct(row, previous, "scout") or distinct(row, previous, "assault") for previous in selected):
            selected.append(row)
            if len(selected) >= 12:
                break
    return selected


def observed_outcomes(directory, team):
    """Record our result on the original side, before any map reflection."""
    result = {}
    for path in directory.glob("?" * 32 + ".json"):
        report = json.loads(path.read_bytes())
        if report.get("team") != team or report.get("match", {}).get("kind") != "ranked":
            continue
        match = report["match"]
        rival = match["team_b"] if team == match["team_a"] else match["team_a"]
        for g in report["summary"]:
            result[(f"{match['id']}-{g['game']}", int(g["color"] == "blue"))] = (rival, g["margin"])
    return result


def route_history(rows, outcomes):
    """Use only the team's own traces. Reflections were checked in sample()."""
    history = []
    for row in rows:
        result = outcomes.get((row["source"], row.get("origin_side", row.get("side"))))
        if result is not None:
            history.append((row, *result))
    return history


def track_record(row, role, history):
    # Multiple encounters with one rival never give it more than one vote.
    rivals = defaultdict(list)
    for old, rival, margin in history:
        if not distinct(row, old, role):
            rivals[rival].append(max(-1., min(1., margin / 75.)))
    return sum(sum(values) / len(values) for values in rivals.values())


def revise(rows, current, games, attempted, outcomes=None, *, limit=None):
    """Keep winning openings, choose a visibly different lane for the failing role."""
    result = dict(current)
    changes = []
    ordered = sorted(games, key=lambda g: g["margin"])
    # Preserve unaffected lanes. Only use the narrowest finish if the entire
    # series was undefeated, and do not discard draws alongside real losses.
    failures = [game for game in ordered if game["margin"] < 0]
    for game in failures or ordered[:1]:
        if limit is not None and len(changes) >= limit:
            break
        us, them = game["us"], game["them"]
        key = (game["map"], int(game["color"] == "blue"))
        if key not in rows or any(c["key"] == key for c in changes):
            continue
        if us["tower_fires"][1] <= 4 or us["first_fire"][1] is None:
            role = "assault"
        elif us["deaths"][2] and us["tower_fires"][2] < them["tower_fires"][2]:
            role = "heavy"
        elif them["tower_fires"][1] > us["tower_fires"][1] or not them["deaths"][1]:
            role = "scout"
        else:
            role = "assault" if us["deaths"][1] else "heavy"
        profiles = representative_lanes(rows.get((key[0], 1 - key[1]), []))
        history = route_history(rows[key], outcomes or {})
        def loss(row):
            pressure = 16 * row["hits"] if role == "scout" else 0
            ready = row["assault"] if role == "assault" else row["heavy"]
            return (row["score"] + ready - pressure - .5 * row["health"][role]
                    + traffic_cost(row, profiles) - 28 * track_record(row, role, history))
        previous = result.get(key)
        options = [r for r in rows[key] if (key, r["source"]) not in attempted and
                   (previous is None or distinct(r, previous, role))]
        if not options:
            continue
        chosen = min(options, key=loss)
        changes.append(dict(key=key, role=role, margin=game["margin"], source=chosen["source"],
                            first=chosen["first"], lock=chosen["lock"], before=us["tower_fires"],
                            opposing=them["tower_fires"], deaths=us["deaths"], profiles=len(profiles),
                            traffic_cost=round(traffic_cost(chosen, profiles), 3),
                            history=round(track_record(chosen, role, history), 3),
                            mirrored=chosen.get("origin_side", key[1]) != key[1]))
        result[key] = chosen
    return result, changes


def book(cache):
    groups = defaultdict(list)
    for row in examples(cache):
        groups[(row["map"], row["side"])].append(row)
    return {key: sorted(rows, key=lambda r: (r["score"], r["source"])) for key, rows in groups.items()}


def export(choices, path):
    lines = ["// Learned from ranked openings. Coordinates use each side's actual spawn.",
             "struct TeamLane { const char* field; int side; Vec points[3][33]; };",
             "constexpr TeamLane team_lanes[] = {"]
    for (field, side), row in sorted(choices.items()):
        paths = []
        for role in ROLES:
            points = row["paths"][role]
            if len(points) != 33:
                raise ValueError("Expected a sample every three frames through frame 96")
            paths.append("{" + ",".join("{%.3f,%.3f}" % tuple(p) for p in points) + "}")
        lines.append("    {u8" + json.dumps(field) + ", " + str(side) + ", {" + ",\n     ".join(paths) + "}},")
    if not choices:
        raise ValueError("No complete opening samples")
    path.write_text("\n".join([*lines, "};", ""]), encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    pool = book(CACHE)
    for key, candidates in sorted(pool.items()):
        print(key, len(candidates), {k: candidates[0][k] for k in ("first", "lock", "heavy", "assault", "hits")})
    if args.output:
        export({k: rows[0] for k, rows in pool.items()}, args.output)
