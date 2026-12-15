"""Final shield on the avenue (4GBLKG) and behind the garden wall (VZLWSY)."""

import unittest
from contextlib import closing

from local_native import NativePlayer, build_native
from replay_race import field


def volley(version, dx, side, locks=0):
    arena = field(0)
    arena.tick = 291
    scout = arena.tanks[side * 3]
    for tank in arena.tanks:
        if tank.id != scout.id:
            tank.hp, tank.respawn = 0, 999
        tank.boost_ready_at = 500
    scout.x, scout.y = 13.561 + dx, 6.458
    scout.h, scout.turret_heading = 139.5, 143.77
    if not side:
        scout.x, scout.y = 36 - scout.x, 24 - scout.y
        scout.h, scout.turret_heading = scout.h + 180, scout.turret_heading + 180
    scout.reload = 3
    tower = arena.towers[1 - side]
    tower.hp, tower.shields_used, tower.shield_until = 75 * (locks + 1), 3 - locks, 321
    impacts = []
    with closing(NativePlayer(version, side)) as player:
        while arena.tick < 341:
            hp = tower.hp
            arena.step(player.decide(arena))
            if tower.hp < hp:
                impacts.append(arena.tick)
    return impacts


def garden_volley(version, side, dy, solo):
    """Reconstruct our vehicles after the final pulse in VZLWSY game 6."""
    arena = field(5)
    arena.tick = 289
    start = (
        (8.62, 12.727 + dy, 86, 72., 195.5, 5),
        (14.307, 17.084, 100, 191.75, 211.47, 0),
        (12.626, 12.929, 69.7, 7.98, 187.98, 30),
    )
    for tank in arena.tanks:
        if tank.side != side or (solo and tank.role != "scout"):
            tank.hp, tank.respawn = 0, 999
            continue
        tank.x, tank.y, tank.hp, tank.h, tank.turret_heading, tank.reload = start[tank.id % 3]
        if not side:
            tank.x, tank.y = 36 - tank.x, 24 - tank.y
            tank.h += 180
            tank.turret_heading += 180
        tank.boost_ready_at = 331
    for tower in arena.towers:
        tower.hp, tower.shields_used, tower.shield_until = 75, 3, 319
    target = arena.towers[1 - side]
    hits = []
    with closing(NativePlayer(version, side)) as player:
        while arena.tick < 338 and arena.result is None:
            hp = target.hp
            arena.step(player.decide(arena))
            if target.hp < hp:
                hits.append((arena.tick, hp - target.hp))
    return hits


class GardenPairTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v298", "v299"):
            build_native(version)

    def test_shorten_reload_run_at_wall_without_delaying_teammates(self):
        opening = [(319, 26), (320, 16), (324, 32)]
        for side in (0, 1):
            for dy in (0, .15, -.15):
                with self.subTest(side=side, dy=dy):
                    self.assertEqual(garden_volley("v298", side, dy, True), [(319, 10), (334, 10)])
                    self.assertEqual(garden_volley("v299", side, dy, True), [(319, 10), (329, 10)])
                    self.assertEqual(garden_volley("v298", side, dy, False), opening + [(333, 1)])
                    self.assertEqual(garden_volley("v299", side, dy, False), opening + [(329, 1)])


class FinalPairTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v289", "v290"):
            build_native(version)

    def test_second_impact_while_preserving_opening_tick(self):
        for side in (0, 1):
            for dx in (0, .15, -.15):
                with self.subTest(side=side, dx=dx):
                    old = volley("v289", dx, side)
                    self.assertEqual(old[0], 321)
                    self.assertGreater(old[1], 332)
                    self.assertEqual(volley("v290", dx, side), [321, 332])

    def test_preserve_previous_shield_cycle(self):
        for side in (0, 1):
            self.assertEqual(volley("v289", 0, side, 1), volley("v290", 0, side, 1))


if __name__ == "__main__":
    unittest.main()
