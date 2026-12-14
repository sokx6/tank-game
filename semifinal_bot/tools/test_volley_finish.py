"""Last shield near DXBFE7 game 7. Enemies stationary, reloads approximated."""

from contextlib import closing
from dataclasses import replace
import unittest

from local_native import Arena, NativePlayer, build_native


def finish(version):
    arena = Arena("zone", 0, 2, revised_skills=True, grass_cover=True,
                  resource_points=True, destructible_cover=True)
    arena.tick = 316
    gate = next(c for c in arena.combat.cover if tuple(c.rect) == (20, 9, 1, 2))
    gate.hp = 0
    arena.terrain = replace(arena.terrain, walls=tuple(w for w in arena.terrain.walls if w != gate.rect))
    arena.combat.map = arena.terrain
    positions = [
        (23.039, 17.620, 319.50, 61, 285.08, 11),
        (20.219, 5.078, 209.95, 100, 35.29, 6),
        (23.530, 17.039, 7.51, 100, 322.09, 7),
        (16.082, 4.819, 156.88, 150, 144.54, 0),
        (15.500, 18.500, 246.66, 0, 214.38, 0),
        (10.723, 6.260, 126.32, 100, 129.45, 0),
    ]
    for t in arena.tanks:
        t.x, t.y, t.h, t.hp, t.turret_heading, t.reload = positions[t.id]
        t.boost_ready_at, t.respawn = 400, 500
    for tower in arena.towers:
        tower.hp, tower.shields_used = 75, 3
        tower.shield_until = 345 if tower.side else 324
    with closing(NativePlayer(version, 0)) as player:
        while arena.result is None and arena.tick < 390:
            arena.step(player.decide(arena))
            if arena.tick == 345:
                unlock_hp = arena.towers[1].hp
    return unlock_hp, arena.tick, arena.towers[1].hp


class LastVolleyTest(unittest.TestCase):
    def test_staged_second_volley(self):
        build_native("v126")
        first, tick, hp = finish("v126")
        self.assertEqual(first, 17)
        self.assertEqual(hp, 0)
        self.assertLess(tick, 359)


if __name__ == "__main__":
    unittest.main()
