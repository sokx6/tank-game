"""Check the heavy's exit near the blind alley in 6FQFP4 game one."""

import math
import unittest
from contextlib import closing

from local_native import Action, NativePlayer, build_native
from replay_race import field


def pocket(version, enemy=True, shot=True):
    arena = field(2)
    arena.tick = 80
    heavy, scout = arena.tanks[5], arena.tanks[0]
    for tank in arena.tanks:
        if tank.id not in (5, 0) or (not enemy and tank.id == 0):
            tank.hp, tank.respawn = 0, 600
        tank.boost_ready_at = tank.skill_ready_at = 600
    heavy.x, heavy.y, heavy.h, heavy.hp = 20.65, 15.64, 147, 83
    scout.x, scout.y = 21.87, 17.44
    scout.h, scout.turret_heading = 180, -31.35
    closest = 100
    with closing(NativePlayer(version, 1)) as player:
        while arena.tick < 108:
            moves = {heavy.id: player.decide(arena)[heavy.id]}
            if enemy:
                moves[scout.id] = Action(forward=float(arena.tick < 84), fire=shot and arena.tick == 80, aim=math.radians(-31.35))
            arena.step(moves)
            closest = min(closest, heavy.y)
    return round(closest, 2), round(heavy.x, 2)


class HeavyPocketTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v238", "v243"):
            build_native(version)

    def test_round_corner_while_scout_closes(self):
        for shot in (True, False):
            with self.subTest(tower_bound_shot=shot):
                self.assertLess(pocket("v238", shot=shot)[0], 14)
                nearest_y, final_x = pocket("v243", shot=shot)
                self.assertGreater(nearest_y, 15)
                self.assertLess(final_x, 17)

    def test_leave_uncontested_route_alone(self):
        self.assertEqual(pocket("v243", enemy=False), pocket("v238", enemy=False))


if __name__ == "__main__":
    unittest.main()
