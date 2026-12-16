"""Isolate two V326 contacts in 3VRNYY. No other units drive or fire."""

import math
import unittest
from contextlib import closing

from local_native import Action, NativePlayer, build_native
from test_crossing import setup


def chase(runner, scout, lead=0.):
    dx, dy = runner.x - scout.x, runner.y - scout.y
    return Action(x=10 * (dx + lead * (1 - 2 * runner.side)), y=10 * dy,
                  aim=math.atan2(dy, dx), fire=True, skill=math.hypot(dx, dy) < 3.8)


def crossing(version, mirror, shift, lead):
    # Game 3. The allied scout provides shared vision at the first turn.
    arena = setup(3, 61, {
        0: (12.887, 16.351, 343.9, 16.04, 150, 14),
        1: (14.417, 5.630, 117., 22.23, 73.9, 14),
        3: (20.532, 7.619 + shift, 207.54, 197.72, 150, 7),
    }, mirror)
    side = int(mirror)
    with closing(NativePlayer(version, side)) as player:
        player.decide(arena)
        arena.tick = 62
        runner, scout = arena.tanks[3 * side + 1], arena.tanks[3 * (1 - side)]
        runner.x, runner.y, runner.h = 14.591, 5.457, 135.
        scout.x, scout.y, scout.h = 20.296, 7.536 + shift, 199.44
        runner.reload, scout.reload = 13, 6
        if mirror:
            for unit in (runner, scout):
                unit.x, unit.y, unit.h = 36 - unit.x, 24 - unit.y, unit.h + 180
        while arena.tick < 147 and runner.alive:
            arena.step({runner.id: player.decide(arena)[runner.id],
                        scout.id: chase(runner, scout, lead)})
    return arena.towers[1 - side].hp, runner.hp


def shield_expiry(version, mirror):
    # Game 5. The hulls cannot move past each other. Only the scout is shielded.
    arena = setup(7, 79, {
        1: (17.302, 6.616, 292.5, 22.98, 57.8, 0),
        3: (17.148, 5.855, 127.24, 78.51, 150, 8),
    }, mirror)
    side = int(mirror)
    runner, scout = arena.tanks[3 * side + 1], arena.tanks[3 * (1 - side)]
    scout.shield_until, scout.shield_hp, scout.skill_ready_at = 84, 80, 219
    result = []
    with closing(NativePlayer(version, side)) as player:
        while arena.tick < 91:
            arena.step({runner.id: player.decide(arena)[runner.id],
                        scout.id: chase(runner, scout)})
            if runner.fired:
                result.append((arena.tick, scout.hp))
    return result


class AssaultPassTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v326", "v327"):
            build_native(version)

    def test_scout_follows_or_cuts_ahead(self):
        for mirror in (False, True):
            for shift in (-.05, 0., .05):
                for lead in (0., .65):
                    with self.subTest(mirror=mirror, shift=shift, lead=lead):
                        self.assertEqual(crossing("v326", mirror, shift, lead), (300, 0))
                        tower, hp = crossing("v327", mirror, shift, lead)
                        self.assertLessEqual(tower, 252)
                        self.assertGreater(hp, 0)

    def test_aim_before_shield_expires_but_do_not_fire_into_it(self):
        for mirror in (False, True):
            self.assertEqual(shield_expiry("v326", mirror), [(88, 126), (91, 102)])
            self.assertEqual(shield_expiry("v327", mirror), [(85, 126), (88, 102)])


if __name__ == "__main__":
    unittest.main()
