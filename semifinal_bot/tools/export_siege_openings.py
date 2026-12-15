"""Select simultaneous opening movements from completed online tower races."""

import argparse
import json
import math
from pathlib import Path


ROLES = ("scout", "assault", "heavy")
STRIDE = 1
MAX_TICK = 128


def towerside_shot(unit, tower):
    dx, dy = tower["x"] - unit["x"], tower["y"] - unit["y"]
    gap = math.hypot(dx, dy)
    heavy = unit["role"] == "heavy"
    if not 0 < gap <= (11.5 if heavy else 13.85):
        return False
    error = math.remainder(math.atan2(dy, dx) - math.radians(unit["turret_heading"]), math.tau)
    return abs(error) <= math.asin(min(1.0, (2.5 if heavy else 1.35) / gap)) + 0.012


def near_tower_damage(unit, tower, tick, damage_ticks):
    # A shot aimed through a defender or a supply station can still look like a tower shot.
    # Require tower HP loss near the arrival time. Other simultaneous hits remain ambiguous.
    angle = math.radians(unit["turret_heading"])
    dx, dy = tower["x"] - unit["x"], tower["y"] - unit["y"]
    cross = dx * math.sin(angle) - dy * math.cos(angle)
    if abs(cross) > 1.35:
        return False
    entry = dx * math.cos(angle) + dy * math.sin(angle) - math.sqrt(1.35**2 - cross**2)
    arrival = tick + max(0, math.ceil((entry - 0.5) / 1.2) - 1)
    return any(t in damage_ticks for t in range(max(tick, arrival - 1), arrival + 2))


def symmetric_map(field):
    starts = [s for s in field["spawns"] if s["side"] == 0]
    ends = [s for s in field["spawns"] if s["side"] == 1]
    rotated = starts[1]["y"] != ends[1]["y"]
    width, height = field["width"], field["height"]
    for group in ("walls", "voids"):
        for x, y, w, h in field[group]:
            if [width - x - w, height - y - h if rotated else y, w, h] not in field[group]:
                return None
    return rotated


def opening(records):
    if not records or not records[0].get("ranked"):
        return None
    last = records[-1]["frame"]
    winner = (last.get("result") or {}).get("winner")
    if winner not in (0, 1) or last["towers"][1 - winner]["hp"] != 0:
        return None
    field = records[0]["map"]
    rotated = symmetric_map(field)
    if rotated is None:
        return None
    paths = {role: [] for role in ROLES}
    hits = {role: [] for role in ROLES}
    boosts = {}
    damage_ticks = set()
    locks = []
    hp = 300
    lost_assault = False
    for record in records:
        frame = record["frame"]
        tower = frame["towers"][1 - winner]
        if tower["hp"] < hp:
            hp = tower["hp"]
            damage_ticks.add(frame["tick"])
            if hp <= (3 - len(locks)) * 75:
                locks.append(frame["tick"])
        if len(locks) < 3 and any(unit["side"] == winner and unit["role"] == "assault" and unit["hp"] <= 0
                                  for unit in frame["tanks"]):
            lost_assault = True
    if len(locks) != 4:
        return None
    previous_tick = -1
    for record in records:
        frame = record["frame"]
        tick = frame["tick"]
        if tick <= previous_tick:
            continue
        previous_tick = tick
        tower = frame["towers"][1 - winner]
        if tick > MAX_TICK + 45:
            break
        fired = {fx[4] for fx in frame.get("fx", []) if len(fx) > 4 and fx[0] == "fire"}
        for unit in frame["tanks"]:
            if unit["side"] != winner:
                continue
            role = unit["role"]
            if unit.get("boost"):
                boosts.setdefault(role, tick)
            if tick <= MAX_TICK and tick % STRIDE == 0:
                if len(paths[role]) != tick // STRIDE:
                    return None
                x, y = unit["x"], unit["y"]
                if winner:
                    x = field["width"] - x
                    if rotated:
                        y = field["height"] - y
                paths[role].append((x, y))
            if unit["hp"] <= 0 or unit["id"] not in fired:
                continue
            if role == "heavy":
                for flight in frame["artillery_effects"]["flights"]:
                    if (flight[2] == tick and not flight[5] and flight[3] in damage_ticks and flight[6]
                            and math.dist(flight[6], (unit["x"], unit["y"])) < 1
                            and math.dist(flight[:2], (tower["x"], tower["y"])) <= 2.5):
                        hits[role].append(tick)
                        break
            elif towerside_shot(unit, tower) and near_tower_damage(unit, tower, tick, damage_ticks):
                hits[role].append(tick)
    # A scout can protect the assault throughout the opening without ever firing at the tower.
    if any(len(hits[role]) < 2 or hits[role][0] > MAX_TICK for role in ("heavy", "assault")):
        return None
    a, h = hits["assault"][0], hits["heavy"][0]
    score = sum(locks) / 4 + 0.5 * max(a, h) + 0.2 * abs(a - h) + 45 * lost_assault
    for role, points in paths.items():
        stop = min(MAX_TICK, (hits[role][0] if hits[role] else max(a, h)) + 4)
        paths[role] = (boosts.get(role, 0), points[:stop // STRIDE + 1])
    return score, field["name"], paths


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cache", type=Path, help="Directory of per-game ranked replay JSON arrays")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    best = {}
    for path in sorted(args.cache.glob("*.json")):
        records = json.loads(path.read_text(encoding="utf-8"))
        if not isinstance(records, list):
            continue
        plan = opening(records)
        if plan is None:
            continue
        score, field, paths = plan
        if field not in best or score < best[field][0]:
            best[field] = (score, path.stem, paths)
    if not best:
        raise SystemExit("No completed races with all three firing roles")
    lines = ["// Generated by export_siege_openings.py. Coordinates use the red spawn.",
             f"constexpr int siege_stride = {STRIDE};",
             f"struct SiegeOpening {{ const char* field; const char* role; int boost; int count; Vec points[{MAX_TICK // STRIDE + 1}]; }};",
             "constexpr SiegeOpening siege_openings[] = {"]
    for field, (_, source, paths) in sorted(best.items()):
        lines.append("    // " + source)
        for role in ROLES:
            boost, points = paths[role]
            vertices = ", ".join("{%.3f, %.3f}" % p for p in points)
            lines.append(f'    {{u8{json.dumps(field)}, "{role}", {boost}, {len(points)}, {{{vertices}}}}},')
    args.output.write_text("\n".join([*lines, "};", ""]), encoding="utf-8")
    print(f"Selected {len(best)} ranked team openings for {args.output}")


if __name__ == "__main__":
    main()
