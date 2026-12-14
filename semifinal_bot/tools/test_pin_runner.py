"""A scout facing a runner in the lower passage of the suspended platform."""
from contextlib import closing
import unittest

from local_native import Action, NativePlayer, build_native
from replay_race import field


def passage(version, side, final=False):
    arena = field(2)
    arena.tick = 73
    scout = arena.tanks[3 * side]
    runner = arena.tanks[3 * (1 - side) + 1]
    for unit in arena.tanks:
        if unit.id not in (scout.id, runner.id):
            unit.hp, unit.respawn = 0, 900
        unit.boost_ready_at = unit.skill_ready_at = 400
    scout.x = 16.2 if side else 19.8
    runner.x = start = scout.x - 1.02 * (2 * side - 1)
    scout.y = runner.y = 17.75
    scout.h = scout.turret_heading = 180 * side
    runner.h = runner.turret_heading = 180 * (1 - side)
    if final:
        target = arena.towers[1 - side]
        target.hp, target.shields_used = 50, 3
    hits, advance = [], 0
    with closing(NativePlayer(version, side)) as bot:
        while runner.hp > 0 and arena.tick < 171:
            hp = runner.hp
            arena.step({runner.id: Action(forward=1), scout.id: bot.decide(arena)[scout.id]})
            advance = max(advance, abs(runner.x - start))
            if runner.hp < hp:
                hits.append(arena.tick)
    return hits, advance, runner.hp


class PinTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v147", "v152"):
            build_native(version)

    def test_block_until_seven_hits_on_both_sides(self):
        for side in (0, 1):
            with self.subTest(side=side):
                self.assertGreater(passage("v147", side)[1], 5)
                hits, advance, hp = passage("v152", side)
                self.assertEqual(hits, list(range(74, 165, 15)))
                self.assertLess(advance, .1)
                self.assertEqual(hp, 0)

    def test_preserve_last_tower_phase(self):
        for side in (0, 1):
            self.assertEqual(passage("v147", side, True), passage("v152", side, True))


if __name__ == "__main__":
    unittest.main()
