"""A shielded target need not draw the assault away from nearby cover."""

import unittest
from contextlib import closing

from local_native import NativePlayer, build_native
from replay_race import field
from test_resume_bridge import cross


def shield_turn(version):
    # 2PV7MQ, round 9. The tower is close but still protected for 19 ticks.
    arena = field(1)
    arena.tick = 257
    tower = arena.towers[0]
    tower.hp, tower.shields_used, tower.shield_until = 150, 2, 276
    positions = [
        (7.83, 9.611, 211.9, 351.49, 150), (14.21, 11.218, 12.32, 198.86, 100),
        (21.657, 14.477, 98.7, 345.28, 90.8), (10.092, 2.537, 129.68, 113.38, 30),
        (8.994, 9.437, 261.76, 139.43, 36), (25.135, 14.841, 247.5, 162.53, 100),
    ]
    for unit, row in zip(arena.tanks, positions):
        unit.x, unit.y, unit.h, unit.turret_heading, unit.hp = row
        unit.skill_ready_at, unit.boost_ready_at = 500, 500
    with closing(NativePlayer(version, 1)) as player:
        path = [(6.646, 9.362), (6.893, 9.327), (7.143, 9.332),
                (7.389, 9.38), (7.618, 9.479), (7.83, 9.611)]
        for tick, pos in enumerate(path, start=252):
            arena.tick = tick
            arena.tanks[0].reload = 267 - tick
            arena.tanks[0].x, arena.tanks[0].y = pos
            action = player.decide(arena)[4]
    return round(action.x, 3), round(action.y, 3)


class SiegeTransitionTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v254", "v258", "v261"):
            build_native(version)

    def test_preserve_evasion_until_a_shot_can_reach_the_open_tower(self):
        expected = shield_turn("v254")
        self.assertNotEqual(shield_turn("v258"), expected)
        self.assertEqual(shield_turn("v261"), expected)

    def test_stalled_crossing_still_recovers(self):
        self.assertLess(cross("v261")[1], cross("v254")[1])


if __name__ == "__main__":
    unittest.main()
