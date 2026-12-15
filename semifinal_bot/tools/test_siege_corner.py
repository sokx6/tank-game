"""A marker can pin the heavy against a wall in the first tower phase."""
from contextlib import closing
import unittest
import math

from local_native import Action, NativePlayer, build_native
from replay_race import field


def marker_run(version, gap=2.2, y=5.51, reload=17, heading=247.5):
    arena = field(4)
    heavy, guard = arena.tanks[5], arena.tanks[0]
    arena.tick = 93
    for unit in arena.tanks:
        if unit.id not in (5, 0):
            unit.hp, unit.respawn = 0, 700
        unit.boost_ready_at = unit.skill_ready_at = 700
    heavy.x, heavy.y = 13.51, y
    heavy.h, heavy.turret_heading, heavy.reload = heading, 139, reload
    guard.x, guard.y = heavy.x + gap, 5.13
    guard.h, guard.turret_heading, guard.reload = 180, 180, 15
    target = arena.towers[0]
    target.hp = 281.27
    trace = []
    with closing(NativePlayer(version, 1)) as p:
        for _ in range(reload+11):
            direction = math.degrees(math.atan2(heavy.y-guard.y, heavy.x-guard.x))
            turn = max(-1., min(1., math.remainder(direction - guard.h, 360) / 18))
            arena.step({5: p.decide(arena)[5], 0: Action(turn=turn, forward=1)})
            trace.append((round(heavy.x, 2), round(heavy.y, 2), round(target.hp, 2)))
    return trace


class SiegeCornerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v281", "v282"):
            build_native(version)

    def test_heavy_can_leave_a_corner_before_the_next_volley(self):
        for gap in (2.2, 2.8):
            for y in (5.1, 5.51):
                with self.subTest(gap=gap, y=y):
                    old = marker_run("v281", gap, y, reload=22)
                    new = marker_run("v282", gap, y, reload=22)
                    self.assertLess(new[-1][0], 11)
                    self.assertLess(new[-1][2], old[-1][2])
                    self.assertAlmostEqual(new[-1][2], 281.27 - 32)

    def test_short_reload_preserves_first_shot(self):
        old = marker_run("v281", reload=4)
        new = marker_run("v282", reload=4)
        self.assertEqual(new[:4], old[:4])
        self.assertEqual(new[-1][2], old[-1][2])


if __name__ == "__main__":
    unittest.main()
