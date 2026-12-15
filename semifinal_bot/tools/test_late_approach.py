"""A returning assault and an enemy scout crossing near the upper bridge."""

from contextlib import closing
import unittest

from local_native import NativePlayer, build_native
from replay_race import field


def first_hit(version, *, late=True, congested=True):
    # Approximate HTCCQ4 round one after the blue assault respawned.
    arena = field(2)
    arena.tick = 228
    runner, scout = arena.tanks[4], arena.tanks[0]
    for unit in arena.tanks:
        if unit is not runner and (unit is not scout or not congested):
            unit.hp, unit.respawn = 0, 900
    runner.x, runner.y = 28.122, 7.795
    runner.h, runner.turret_heading = 180., 169.24
    runner.boost_until, runner.boost_ready_at = 232, 372
    scout.turret_heading = 36
    tower = arena.towers[0]
    if late:
        tower.hp, tower.shields_used = 98, 2
    with closing(NativePlayer(version, 1)) as player:
        while arena.tick < 350:
            elapsed = min(28, max(0, arena.tick-240))
            if congested:
                scout.x, scout.y = 22.6 + .21*elapsed, 6.4 + .09*elapsed
            if late and arena.tick == 259:
                tower.hp, tower.shields_used, tower.shield_until = 75, 3, 289
            before = tower.hp
            arena.step({runner.id: player.decide(arena)[runner.id]})
            if tower.hp < before:
                return arena.tick
    return None


class LateApproachTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v245", "v249"):
            build_native(version)

    def test_first_hit_while_the_scout_crosses(self):
        self.assertLess(first_hit("v249"), first_hit("v245"))

    def test_opening_and_uncontested_finish(self):
        for options in (dict(late=False), dict(congested=False)):
            with self.subTest(**options):
                self.assertEqual(first_hit("v249", **options), first_hit("v245", **options))


if __name__ == "__main__":
    unittest.main()
