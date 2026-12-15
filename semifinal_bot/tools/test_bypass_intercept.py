"""Model the incoming scout in PLWTRQ round 4 before the corner closes."""
from contextlib import closing
import math
import unittest

from local_native import Action, NativePlayer, build_native
from replay_race import field


def pass_marker(version, heading=306.73, lag=0):
    arena = field(5)
    runner, guard = arena.tanks[4], arena.tanks[0]
    arena.tick = 75
    for unit in arena.tanks:
        if unit.id not in (0, 4):
            unit.hp, unit.respawn = 0, 700
        unit.boost_ready_at = unit.skill_ready_at = 700
    runner.x, runner.y = 23.593, 8.104
    runner.h, runner.turret_heading, runner.hp = heading, 148, 100
    guard.x, guard.y = 19.561, 6.455
    guard.h, guard.turret_heading, guard.hp = 182.75, 328, 150
    arena.towers[0].hp = 300
    trace = []
    with closing(NativePlayer(version, 1)) as p:
        for i in range(60):
            direction = math.degrees(math.atan2(runner.y-guard.y, runner.x-guard.x))
            angle = math.remainder(direction - guard.h, 360)
            reverse = abs(angle) > 90
            if reverse:
                angle = math.remainder(angle + 180, 360)
            turn = max(-1., min(1., angle / 18))
            command = Action(turn=turn, forward=0 if i < lag else (-1 if reverse else 1))
            arena.step({4: p.decide(arena)[4], 0: command})
            trace.append((round(runner.x, 2), round(runner.y, 2), round(guard.x, 2), round(guard.y, 2)))
    return trace


class BypassInterceptTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v282", "v283"):
            build_native(version)

    def test_cross_when_guard_is_closing_from_the_other_side(self):
        for heading in (225, 239.7, 245, 255, 265, 285, 306.73):
            with self.subTest(heading=heading):
                old = pass_marker("v282", heading)
                new = pass_marker("v283", heading)
                self.assertGreater(old[-1][0], 20)
                self.assertLess(new[-1][0], 15)
                self.assertLess(new[-1][0], new[-1][2])

    def test_leave_route_unchanged_for_stationary_guard(self):
        self.assertEqual(pass_marker("v282", lag=60), pass_marker("v283", lag=60))


if __name__ == "__main__":
    unittest.main()
