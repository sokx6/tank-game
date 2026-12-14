"""Recreate contact in the middle of Lake Light, UYE676 game 3."""
from contextlib import closing
import math
import unittest

from local_native import Action, NativePlayer, build_native
from replay_race import field


def contest(version, side, throttle, yaw=0, *, within_range=False):
    # Observed headings and positions at tick 90. Isolate the two heavies,
    # approximate reloads, and allow the blocker to keep attacking our tower.
    arena = field(1)
    arena.tick = 90
    for tank in arena.tanks:
        if tank.role != "heavy":
            tank.hp, tank.respawn = 0, 900
        tank.boost_ready_at, tank.reload = 230, 8
    runner, blocker = arena.tanks[side*3+2], arena.tanks[(1-side)*3+2]
    runner.x, runner.y, runner.h = 14.742, 12.603, 292.5
    runner.hp, runner.turret_heading = 84, 358.59
    blocker.x, blocker.y, blocker.h = 15.646, 12.526, 190.27 + yaw
    blocker.turret_heading = 183.03
    for tank in (runner, blocker):
        if within_range:
            tank.x += 5
        if side:
            tank.x = 36 - tank.x
            tank.h = (180 - tank.h) % 360
            tank.turret_heading = (180 - tank.turret_heading) % 360
    home, target = arena.towers[side], arena.towers[1-side]
    first_hit = None
    with closing(NativePlayer(version, side)) as player:
        for _ in range(85):
            action = player.decide(arena)[runner.id]
            angle = math.atan2(home.y-blocker.y, home.x-blocker.x)
            arena.step({runner.id: action, blocker.id: Action(
                forward=throttle, fire=True, aim=angle, range=9.)})
            if target.hp < 300 and first_hit is None:
                first_hit = arena.tick
    return first_hit, target.hp, home.hp


class HeavyContactTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v139", "v140"):
            build_native(version)

    def test_escape_when_only_the_blocker_can_fire(self):
        for side in (0, 1):
            before = contest("v139", side, 1)
            after = contest("v140", side, 1)
            self.assertIsNone(before[0])
            self.assertLessEqual(after[0], 155)
            self.assertLessEqual(after[1], 268)
            self.assertGreaterEqual(after[2], before[2])

    def test_partial_push_and_oblique_contact(self):
        for side in (0, 1):
            for throttle in (.3, .5, .85, 1.):
                for angle in (-10, 0, 10):
                    with self.subTest(side=side, throttle=throttle, angle=angle):
                        first, hp, _ = contest("v140", side, throttle, angle)
                        self.assertIsNotNone(first)
                        self.assertLessEqual(hp, 268)

    def test_keep_free_pass_and_existing_firing_position(self):
        for side in (0, 1):
            for push, near in ((0, False), (1, True)):
                self.assertEqual(contest("v140", side, push, within_range=near),
                                 contest("v139", side, push, within_range=near))


if __name__ == "__main__":
    unittest.main()
