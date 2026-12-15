"""Stationary heavy and a visible knockout near U8ZNTH game two."""

import unittest
from contextlib import closing

from local_native import Action, NativePlayer, build_native
from replay_race import field


def contest(version, *, knockout=True, covered=True, final=False):
    x = field(0)
    scout, runner, enemy, heavy = x.tanks[3], x.tanks[1], x.tanks[2], x.tanks[5]
    for t in x.tanks:
        if t.id not in (3, 1, 2, 5) or (t.id == 5 and not covered):
            t.hp, t.respawn = 0, 800
        t.boost_ready_at = t.skill_ready_at = 500
    x.tick = 116
    if final:
        x.towers[0].hp, x.towers[0].shields_used = 75, 3
    else:
        x.towers[0].hp, x.towers[0].shields_used = 225, 1
    x.towers[1].hp, x.towers[1].shields_used = 225, 1
    x.towers[0].shield_until = 133
    x.towers[1].shield_until = 144
    scout.x, scout.y, scout.h = 20.4, 5.1, 95
    scout.turret_heading = 180
    runner.x, runner.y, runner.hp = 19.4, 5.1, 8
    enemy.x, enemy.y = 21.3, 11.3
    heavy.x, heavy.y = 11.5, 8.4
    with closing(NativePlayer(version, 1)) as player:
        player.decide(x)
        x.step({scout.id: Action(fire=True, aim=3.141592653589793)})
        assert runner.hp == 0
        if not knockout:
            x.fx.clear()
        while x.tick < 166:
            x.step({scout.id: player.decide(x)[scout.id]})
    return enemy.hp, round(scout.x, 1), round(scout.y, 1)


class ScoutTransitionTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v224", "v227"):
            build_native(version)

    def test_move_during_shield_and_hit_heavy(self):
        self.assertEqual(contest("v224")[0], 100)
        self.assertEqual(contest("v227")[0], 52)

    def test_preserve_siege_without_confirmed_knockout_or_support(self):
        for condition in (dict(covered=False), dict(final=True), dict(knockout=False)):
            with self.subTest(condition=condition):
                self.assertEqual(contest("v227", **condition), contest("v224", **condition))


if __name__ == "__main__":
    unittest.main()
