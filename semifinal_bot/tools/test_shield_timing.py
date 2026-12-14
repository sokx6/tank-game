"""UTVX7A games 7 and 11, just before the last shield ends.
Use the actual six positions and estimated cooldowns, keeping red stationary.
"""
from contextlib import closing
import unittest
from local_native import Arena, NativePlayer, build_native


def endgame(version):
    arena = Arena("zone", 6, 2, revised_skills=True, grass_cover=True,
                  resource_points=True, destructible_cover=True)
    arena.tick = 322
    positions = [
        (29.252, 15.051, 292.10, 283.77, 150, 15),
        (18.030, 6.831, 4.03, 5.90, 100, 6),
        (24.607, 4.500, 359.84, 57.02, 79.3, 7),
        (9.623, 17.948, 258.23, 238.65, 110, 0),
        (10.125, 4.388, 200.89, 118.45, 100, 0),
        (10.407, 12.669, 177.33, 188.63, 12, 6),
    ]
    for unit in arena.tanks:
        unit.x, unit.y, unit.h, unit.turret_heading, unit.hp, unit.reload = positions[unit.id]
        unit.boost_ready_at = 327 if unit.id == 3 else 500
        unit.skill_ready_at = 0 if unit.id == 4 else 500
    for tower in arena.towers:
        tower.shields_used = 3
        tower.hp = 23 if tower.side else 75
        tower.shield_until = 0 if tower.side else 328
    for resource in arena.resources:
        resource.hp = 0
        resource.ready_at = 500
    scout = arena.tanks[3]
    launched = []
    hp = {}
    with closing(NativePlayer(version, 1)) as player:
        while not arena.result and arena.tick < 350:
            arena.step(player.decide(arena))
            if scout.fired:
                launched.append(arena.tick)
            hp[arena.tick] = arena.towers[0].hp
    return launched, hp


class ShieldTimingTests(unittest.TestCase):
    def test_two_volley_finish(self):
        build_native('v132')
        launched, hp = endgame("v132")
        self.assertEqual(launched, [323, 338])
        self.assertEqual([hp[i] for i in (327, 328, 331, 333, 338)], [75, 49, 33, 1, 0])


if __name__ == "__main__":
    unittest.main()
