"""Recreate the wait for the second cargo gate in 2T9UT7, round 3."""

from contextlib import closing
from dataclasses import replace
import unittest

from local_native import NativePlayer, build_native
from replay_race import field


def approach(version, side, *, hp=100, nearby=False):
    arena = field(8)
    arena.tick = 58
    outer = arena.combat.cover[side]
    inner = arena.combat.cover[1 - side]
    outer.hp = 0
    walls = tuple(w for w in arena.terrain.walls if w != outer.rect)
    arena.terrain = replace(arena.terrain, walls=walls)
    arena.combat.map = arena.terrain
    heavy = arena.tanks[3 * side + 2]
    heavy.x, heavy.y = (18.458, 13.021) if side else (17.542, 10.979)
    heavy.h, heavy.turret_heading = 22.5 + 180 * side, 180 * side
    heavy.hp, heavy.reload, heavy.boost_ready_at = hp, 18, 400
    if nearby:
        scout = arena.tanks[3 * (1 - side)]
        scout.x, scout.y = heavy.x + (3 if side else -3), heavy.y
    fire = opening = crossing = None
    with closing(NativePlayer(version, side)) as player:
        while arena.tick < 115:
            shots = heavy.shots
            arena.step({heavy.id: player.decide(arena)[heavy.id]})
            if heavy.shots > shots and fire is None:
                fire = arena.tick
            if not inner.hp and opening is None:
                opening = arena.tick
            if ((heavy.x - 18) * (2 * side - 1) < -1 and 10 < heavy.y < 14
                    and crossing is None):
                crossing = arena.tick
    return fire, opening, crossing, round(heavy.x, 2), round(heavy.y, 2)


class GateTransitTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v215", "v216"):
            build_native(version)

    def test_wait_for_panel_and_take_opening(self):
        for side in (0, 1):
            with self.subTest(side=side):
                self.assertIsNone(approach("v215", side)[2])
                self.assertEqual(approach("v216", side)[:3], (76, 81, 91))

    def test_leave_threat_response_intact(self):
        for side in (0, 1):
            for condition in (dict(nearby=True), dict(hp=32)):
                with self.subTest(side=side, condition=condition):
                    self.assertEqual(approach("v215", side, **condition),
                                     approach("v216", side, **condition))


if __name__ == "__main__":
    unittest.main()
