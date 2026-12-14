"""9NYZ36, round 1. Freeze other vehicles to isolate the last point of a lock."""
from contextlib import closing
import unittest

from local_native import NativePlayer, build_native
from replay_race import field


def corner(version, health=151):
    arena = field(0)
    arena.tick = 244
    # Positions and HP from the replay. Reloads estimated from the last fire.
    positions = [
        (21.459, 15.932, 171.67, 149.64, 78, 5),
        (4.655, 5.388, 313.59, 14.62, 100, 0),
        (26.598, 14.687, 112.5, 321.7, 76, 29),
        (16.464, 8.007, 348.99, 165.47, 54, 1),
        (18.725, 17.285, 137.78, 202.55, 68, 11),
        (10.5, 5.003, 270.0, 122.75, 76, 29),
    ]
    for unit in arena.tanks:
        unit.x, unit.y, unit.h, unit.turret_heading, unit.hp, unit.reload = positions[unit.id]
        unit.skill_ready_at = unit.boost_ready_at = 500
    for tower in arena.towers:
        tower.shields_used = 1
        tower.hp = health if tower.side else 163
    scout, target = arena.tanks[0], arena.towers[1]
    fired = []
    with closing(NativePlayer(version, 0)) as bot:
        while arena.tick < 270 and target.hp == health:
            arena.step({scout.id: bot.decide(arena)[scout.id]})
            if scout.fired:
                fired.append(arena.tick)
    return fired, arena.tick, target.hp


class ScoutFinishTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v166", "v167"):
            build_native(version)

    def test_preserve_ammo_for_corner(self):
        self.assertEqual(corner("v166"), ([249, 264], 270, 151))
        self.assertEqual(corner("v167"), ([253], 258, 150))

    def test_keep_interception_if_one_hit_is_insufficient(self):
        self.assertEqual(corner("v166", 161), corner("v167", 161))


if __name__ == "__main__":
    unittest.main()
