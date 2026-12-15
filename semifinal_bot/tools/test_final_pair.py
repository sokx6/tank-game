"""Final shield on the tree-lined avenue, 4GBLKG round 6."""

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
