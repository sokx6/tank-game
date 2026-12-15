"""Recreate the assault exchange at tick 150 of FFGMBQ, round 5."""
import unittest
from contextlib import closing

from local_native import NativePlayer, build_native
from replay_race import field


def tower_after_exchange(version, side):
    arena = field(8)
    arena.tick = 150
    start = [
        (12.832, 6.678, 147.03, 327.03, 150, 1),
        None,
        (24.13, 14.268, 338.88, 338.88, 100, 33),
        None,
        (13.606, 6.176, 25.32, 141.21, 4, 0),
        (10.97, 12.515, 187.91, 185.91, 100, 6),
    ]
    for i, pose in enumerate(start):
        tank = arena.tanks[(i + side * 3) % 6]
        if pose is None:
            tank.hp, tank.respawn = 0, 999
            continue
        tank.x, tank.y, tank.h, tank.turret_heading, tank.hp, tank.reload = pose
        if side:
            tank.x, tank.y = 36 - tank.x, 24 - tank.y
            tank.h += 180
            tank.turret_heading += 180
        tank.boost_ready_at = 220
    for tower in arena.towers:
        tower.hp, tower.shields_used = 225, 1
        tower.shield_until = 161 if tower.side == side else 151
    with closing(NativePlayer(version, side)) as player:
        while arena.tick < 231:
            arena.step(player.decide(arena))
            if arena.tick == 151 and arena.tanks[3 * (1 - side) + 1].alive:
                raise AssertionError("assault survived the reconstructed exchange")
    return arena.towers[1 - side].hp


class AfterExchangeTests(unittest.TestCase):
    def test_both_sides_reach_the_next_lock(self):
        for version in ("v303", "v304"):
            build_native(version)
        for side in (0, 1):
            with self.subTest(side=side):
                self.assertEqual(tower_after_exchange("v303", side), 161)
                self.assertEqual(tower_after_exchange("v304", side), 150)


if __name__ == "__main__":
    unittest.main()
