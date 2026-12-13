"""Learn initial scouting routes from ranked rounds that neutralized the enemy assault."""

import argparse
import json
import math
from collections import defaultdict
from pathlib import Path

from export_assault_routes import symmetric_map


STRIDE = 3
LAST_TICK = 51


def candidates(records):
    if not records or not records[0].get('ranked'):
        return
    result = records[-1]['frame'].get('result') or {}
    side = result.get('winner')
    if side not in (0, 1):
        return
    field = records[0]['map']
    points = []
    sight = contact = kill = None
    last = -1
    for record in records:
        frame = record['frame']
        tick = frame['tick']
        if tick <= last:
            continue
        last = tick
        if tick > 195:
            break
        scout = next(unit for unit in frame['tanks'] if unit['side'] == side and unit['role'] == 'scout')
        target = next(unit for unit in frame['tanks'] if unit['side'] != side and unit['role'] == 'assault')
        if scout['hp'] <= 0:
            return
        if tick <= LAST_TICK and tick % STRIDE == 0:
            if tick // STRIDE != len(points):
                return
            points.append((scout['x'], scout['y']))
        gap = math.hypot(scout['x'] - target['x'], scout['y'] - target['y'])
        if gap <= 12 and not target.get('in_grass') and sight is None:
            sight = tick
        if gap <= 2.12 and contact is None:
            contact = tick
        if target['hp'] <= 0:
            kill = tick
            break
    if None in (sight, contact, kill) or sight > LAST_TICK or contact > 92 or len(points) < 14:
        return
    # A passive detour can meet a fast opponent but leaves the other lane unobserved.
    advance = abs(points[13][0] - points[0][0])
    spread = abs(points[13][1] - field['height'] / 2)
    detour = max(0.0, 8 - advance) + max(0.0, spread - 5)
    score = 2 * sight + contact + kill * 0.6 + 8 * detour
    yield (field['name'], side), score, points
    rotate = symmetric_map(field)
    if rotate is not None:
        mirrored = [(field['width'] - x, field['height'] - y if rotate else y) for x, y in points]
        yield (field['name'], 1 - side), score + 0.25, mirrored


def export(cache, output):
    routes = defaultdict(list)
    for path in sorted(cache.glob('*.json')):
        records = json.loads(path.read_bytes())
        if isinstance(records, list):
            for key, score, points in candidates(records):
                routes[key].append((score, path.stem, points))
    if not routes:
        raise ValueError('No completed ranked rounds with a successful scout interception')
    rows = ['// Generated from winning scout approaches by export_scout_routes.py.',
            f'constexpr int scout_stride = {STRIDE};',
            'struct ScoutRoute { const char* field; int side, count; Vec points[18]; };',
            'constexpr ScoutRoute scout_routes[] = {']
    for (field, side), options in sorted(routes.items()):
        _, source, points = min(options)
        coords = ', '.join('{%.3f, %.3f}' % point for point in points)
        rows.append(f'    // {source}')
        rows.append(f'    {{u8{json.dumps(field)}, {side}, {len(points)}, {{{coords}}}}},')
    output.write_text('\n'.join([*rows, '};', '']), encoding='utf-8')
    return len(routes)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('cache', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    print(f'Exported {export(args.cache, args.output)} scout routes')
