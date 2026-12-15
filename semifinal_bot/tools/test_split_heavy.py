"""Exercise a split attack on the roof without replay files or network access."""

import math
import unittest
from contextlib import closing

from local_native import NativePlayer, build_native
from replay_race import field


def roof(version, *, final=False, visible=True):
    # Based on KC4VWN round 5 at tick 53. Only our scout moves. The heavy waits
    # around the corner and the assault stays on the opposite flank.
    arena = field(5)
    arena.tick = 53
    placements = [(15.739, 10.889), (16.305, 6.42), (15.5, 16.0),
                  (19.94, 17.465), (24.547, 8.513), (21.932, 11.405)]
    for tank, (x, y) in zip(arena.tanks, placements):
        tank.x, tank.y = x, y
        tank.boost_ready_at = tank.skill_ready_at = 500
    runner, heavy, scout = arena.tanks[1:4]
    scout.h, scout.turret_heading = 175.04, 186.85
    if not visible:
        runner.hp, runner.respawn = 0, 900
    if final:
        arena.towers[0].hp, arena.towers[0].shields_used = 55, 3
    closest = math.inf
    with closing(NativePlayer(version, 1)) as player:
        while arena.tick < 120 and heavy.alive:
            action = player.decide(arena)[scout.id]
            arena.step({scout.id: action})
            closest = min(closest, math.hypot(heavy.x - scout.x, heavy.y - scout.y))
    return round(closest, 2), heavy.hp, round(scout.x, 2), round(scout.y, 2)


class SplitHeavyTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v252", "v254"):
            build_native(version)

    def test_get_around_the_void_before_the_next_shot(self):
        previous_gap, previous_hp, *_ = roof("v252")
        new_gap, new_hp, *_ = roof("v254")
        self.assertLess(new_gap, previous_gap)
        self.assertLess(new_hp, previous_hp)

    def test_keep_the_original_route_if_split_is_unconfirmed_or_tower_is_open(self):
        for options in (dict(visible=False), dict(final=True)):
            with self.subTest(**options):
                self.assertEqual(roof("v252", **options), roof("v254", **options))


if __name__ == "__main__":
    unittest.main()
