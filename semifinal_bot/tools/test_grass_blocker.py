"""Regression for a stationary hidden scout. Uses the official local example engine."""

import unittest
from contextlib import closing

from local_native import Arena, NativePlayer, build_native


class GrassBlockerTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build_native("v116")

    def test_assault_leaves_grass_edge(self):
        arena = Arena("zone", 4, 2, revised_skills=True, grass_cover=True,
                      resource_points=True, destructible_cover=True)
        self.assertEqual(arena.terrain.name, "青年园·月下回廊")
        # CPT5UB, round 2, tick 140. Only the assault receives move commands.
        positions = [
            (20.98, 18.96, 20.7, 150), (23.94, 8.38, 186.7, 36),
            (23.99, 9.13, 6.0, 100), (10.88, 4.2, 295.6, 150),
            (22.13, 19.4, 177.8, 100), (15.04, 8.48, 177.8, 76),
        ]
        arena.tick = 140
        for tank in arena.tanks:
            tank.x, tank.y, tank.h, tank.hp = positions[tank.id]
            tank.turret_heading = 205.01 if tank.id == 4 else tank.h
            tank.skill_ready_at = tank.boost_ready_at = 165
        self.assertNotIn(0, [t["id"] for t in arena.frame(1)["tanks"]])
        runner = next(t for t in arena.tanks if t.id == 4)
        with closing(NativePlayer("v116", 1)) as player:
            for _ in range(112):
                arena.step({runner.id: player.decide(arena)[runner.id]})
        self.assertLess(runner.x, 19)


if __name__ == "__main__":
    unittest.main()
