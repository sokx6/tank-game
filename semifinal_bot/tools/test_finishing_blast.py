"""Check the V441 finishing volley against the example engine on both sides."""

from contextlib import closing
import unittest

from local_native import NativePlayer, build_native
from replay_race import field


def finish(version, side, hp, shield, pair):
    arena = field(0)
    arena.tick = 300
    tower = arena.towers[1-side]
    tower.hp, tower.shields_used, tower.shield_until = hp, 3, arena.tick+shield
    for tank in arena.tanks:
        if tank.side != side or tank.role == "scout" or (tank.role == "assault" and not pair):
            tank.hp, tank.respawn = 0, 999
            continue
        tank.skill_ready_at = tank.boost_ready_at = 999
        tank.h = tank.turret_heading = 180. * side
        tank.x = tower.x + (1 if side else -1)*(8.5 if tank.role == "heavy" else 2.2)
        tank.y = tower.y
    with closing(NativePlayer(version, side)) as player:
        while arena.result is None and arena.tick < 317:
            arena.step(player.decide(arena))
    return arena.tick, tower.hp


class FinishingBlastTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v300", "v441"):
            build_native(version)

    def test_timing_accounts_for_assault_and_shield(self):
        for side in (0, 1):
            for hp, shield, pair, due in [(13, 0, False, 308), (32, 0, False, 310),
                                           (29, 0, True, 308), (42, 0, True, 310),
                                           (13, 10, False, 310), (13, 11, False, 311)]:
                with self.subTest(side=side, hp=hp, shield=shield, pair=pair):
                    self.assertEqual(finish("v300", side, hp, shield, pair), (311, 0))
                    self.assertEqual(finish("v441", side, hp, shield, pair), (due, 0))

    def test_no_credit_for_absent_partner(self):
        for side in (0, 1):
            self.assertEqual(finish("v441", side, 42, 0, False), (317, 10))


if __name__ == "__main__":
    unittest.main()
