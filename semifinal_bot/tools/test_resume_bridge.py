"""Opening oscillation on the suspended platform in 4VALB9, game 5."""

from contextlib import closing
import unittest

from local_native import NativePlayer, build_native
from replay_race import field


def cross(version, *, warm=True, close=False, late=False):
    arena = field(2)
    runner, marker = arena.tanks[1], arena.tanks[3]
    marker.x, marker.y = (19.5, 16.8) if close else (21.53, 18.71)
    for unit in arena.tanks:
        if unit is not runner and unit is not marker:
            unit.hp, unit.respawn = 0, 900
        unit.boost_ready_at = unit.skill_ready_at = 500
    runner.turret_heading = 338.5
    tower = arena.towers[1]
    if late:
        tower.hp, tower.shields_used = 122, 2
    with closing(NativePlayer(version, 0)) as player:
        # Moving a quarter cell every tick defeats a stationary-tick test.
        if warm:
            for step in range(16):
                arena.tick = 99 + step
                runner.x, runner.y, runner.h = 18.2, 16.65 + (step % 2)*.25, 75.
                player.decide(arena)
        arena.tick = 115
        runner.x, runner.y, runner.h = 18.217, 16.641, 73.44
        before = tower.hp
        first, progress = None, None
        while arena.tick < 200 and not arena.result:
            arena.step({runner.id: player.decide(arena)[runner.id]})
            if arena.tick == 125:
                progress = round(runner.x, 2)
            if tower.hp < before:
                first = arena.tick
                break
    return progress, first


class ResumeBridgeTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v255", "v256"):
            build_native(version)

    def test_side_to_side_movement_does_not_count_as_progress(self):
        x0, hit0 = cross("v255")
        x1, hit1 = cross("v256")
        self.assertGreater(x1, x0 + 1.)
        self.assertLess(hit1, hit0)

    def test_no_premature_or_unsafe_commitment(self):
        self.assertEqual(cross("v255", warm=False)[0], cross("v256", warm=False)[0])
        for opts in (dict(close=True), dict(late=True)):
            with self.subTest(**opts):
                self.assertEqual(cross("v255", **opts), cross("v256", **opts))


if __name__ == "__main__":
    unittest.main()
