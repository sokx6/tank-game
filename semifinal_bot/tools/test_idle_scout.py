"""Stationary scout after both assaults drop out in EAFT7D, game six."""

import unittest
from contextlib import closing

from local_native import NativePlayer, build_native
from replay_race import field


def scout_crossing(version, *, contact=False):
    arena = field(7)
    arena.tick = 175
    for unit, (x, y, hp) in zip(arena.tanks, [
            (13.399, 19.852, 126), (20.23, 9.65, 0), (25.375, 11.856, 100),
            (10.596, 7.847, 78), (12.534, 19.521, 100 if contact else 0),
            (15.126, 10.606, 100)]):
        unit.x, unit.y, unit.hp = x, y, hp
        unit.skill_ready_at, unit.boost_ready_at = 500, 500
        if hp == 0:
            unit.respawn = 500
    scout = arena.tanks[0]
    scout.h, scout.turret_heading = 286.02, 280.58
    home, goal = arena.towers
    home.hp, home.shields_used = 183, 1
    goal.hp, goal.shields_used, goal.shield_until = 225, 1, 181
    with closing(NativePlayer(version, 0)) as player:
        while arena.tick < 255 and not arena.result:
            arena.step({0: player.decide(arena)[0]})
            if goal.hp < 225:
                break
    return goal.hp, arena.tanks[4].hp, arena.tick, round(scout.x, 1), round(scout.y, 1)


class IdleScoutTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v262", "v264"):
            build_native(version)

    def test_find_a_lane_when_both_assaults_are_gone(self):
        self.assertEqual(scout_crossing("v262")[0], 225)
        self.assertLess(scout_crossing("v264")[0], 225)

    def test_keep_intercepting_a_live_assault(self):
        self.assertEqual(scout_crossing("v262", contact=True),
                         scout_crossing("v264", contact=True))


if __name__ == "__main__":
    unittest.main()
