"""A released scout should join the assault before the tower race ends."""

from contextlib import closing
import unittest

from local_native import NativePlayer, build_native
from replay_race import field


def join_assault(version, *, last=True, blocked=True):
    # 6QBA6M, round 10, blue side. Reproduce only the corner and tower
    # window. The opposing scout follows its observed return path.
    arena = field(6)
    arena.tick = 330
    scout, runner = arena.tanks[3:5]
    for unit in arena.tanks:
        if unit.id not in (0, 2, scout.id, runner.id):
            unit.hp, unit.respawn = 0, 900
    scout.x, scout.y = (18.591, 7.689) if blocked else (10.6, 8.2)
    scout.h, scout.turret_heading = 305.93, 161.1
    scout.boost_ready_at = 389
    runner.x, runner.y = 7.875, 8.241
    runner.h, runner.turret_heading = 157.5, 116.51
    arena.tanks[2].x, arena.tanks[2].y = 22.746, 17.354
    goal, home = arena.towers
    if last:
        goal.hp, goal.shields_used = 86, 2
        home.hp, home.shields_used, home.shield_until = 75, 3, 339
    path = [(8.6, 8.6), (7.9, 7.1), (9.1, 7.8), (11.3, 9.1), (13.7, 9.7),
            (16.2, 9.7), (17.7, 11.6), (19.0, 13.6), (20.0, 13.6), (20.0, 13.6)]
    hits = []
    with closing(NativePlayer(version, 1)) as player:
        while arena.tick < 414 and not arena.result:
            i, j = divmod(arena.tick - 330, 10)
            marker = arena.tanks[0]
            marker.x, marker.y = (a + (b - a) * j / 10 for a, b in zip(path[i], path[i+1]))
            if last and arena.tick == 334:
                goal.hp, goal.shields_used, goal.shield_until = 75, 3, 364
            if last and arena.tick in (364, 379, 394, 409):
                goal.hp -= 16  # stationary ally's four attacks after the shield
                if goal.hp <= 0:
                    break
            before = goal.hp
            arena.step({scout.id: player.decide(arena)[scout.id]})
            if goal.hp < before:
                hits.append(arena.tick)
    return hits


class ScoutSupportTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v251", "v252"):
            build_native(version)

    def test_scout_can_supply_the_missing_damage(self):
        baseline = join_assault("v251")
        support = join_assault("v252")
        # Four assault hits total 64. One scout hit leaves 1 HP.
        self.assertEqual(len(baseline), 1)
        self.assertGreaterEqual(len(support), 2)
        self.assertLess(support[1], baseline[0])

    def test_no_diversion_before_finish_or_on_open_lane(self):
        for options in (dict(last=False), dict(blocked=False)):
            with self.subTest(**options):
                self.assertEqual(join_assault("v251", **options),
                                 join_assault("v252", **options))


if __name__ == "__main__":
    unittest.main()
