"""Check that optional lane pickups keep the next tower hit on schedule."""

from contextlib import closing
import math
import unittest

from local_native import NativePlayer, build_native
from replay_race import field


def lane(version, role, side, *, health=60, locks=2, behind=False):
    arena = field(8 if behind else 1)
    for _ in range(121):
        arena.step({})
    tank = arena.tanks[side * 3 + role]
    tower = arena.towers[1 - side]
    x, y = arena.public_map()["supply_points"][1 - side]
    advance = 1.5 if not side else -1.5
    tank.x, tank.y = (x + advance, y) if behind else (x - advance, y + 2)
    tank.hp, tank.reload = health, 12
    tank.h = tank.turret_heading = 180 * side
    tank.boost_ready_at = tank.skill_ready_at = 400
    tower.hp, tower.shields_used = 75 * (locks + 1), 3 - locks
    start = tower.hp
    nearest, first = 99, None
    with closing(NativePlayer(version, side)) as player:
        while arena.tick < 146:
            arena.step({tank.id: player.decide(arena)[tank.id]})
            nearest = min(nearest, math.hypot(tank.x - x, tank.y - y))
            if first is None and tower.hp < start:
                first = arena.tick
    return tank.hp, round(nearest, 2), first, start - tower.hp


class LaneStepTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v290", "v291"):
            build_native(version)

    def test_pickup_during_reload_preserves_tower_damage(self):
        for side in (0, 1):
            with self.subTest(side=side):
                before = lane("v290", 2, side)
                after = lane("v291", 2, side)
                self.assertGreater(after[0], before[0])
                self.assertLessEqual(after[1], 1.2)
                self.assertEqual(after[3], 32)
                self.assertEqual(after[2], before[2])

    def test_no_detour_when_full_or_finishing(self):
        for opts in (dict(health=100), dict(locks=0), dict(behind=True)):
            for role in (1, 2):
                with self.subTest(role=role, opts=opts):
                    self.assertEqual(lane("v290", role, 0, **opts),
                                     lane("v291", role, 0, **opts))


if __name__ == "__main__":
    unittest.main()
