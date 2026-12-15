"""Closing scout at the mouth of the bridge in A3M3EX, game one."""

import unittest
from contextlib import closing

from local_native import NativePlayer, build_native
from replay_race import field


def bridge(version, marker=True):
    arena = field(2)
    arena.tick = 69
    scout, heavy = arena.tanks[0], arena.tanks[5]
    for tank in arena.tanks:
        if tank is not heavy and not (marker and tank is scout):
            tank.hp, tank.respawn = 0, 700
        tank.boost_ready_at = tank.skill_ready_at = 600
    heavy.x, heavy.y, heavy.h, heavy.turret_heading = 22.84, 15.57, 162.88, 191.99
    heavy.hp, heavy.reload = 83, 16
    # Sampled at two-tick intervals. The marker does not react to a detour.
    positions = [(20.38, 17.3), (20.87, 17.39), (21.37, 17.42), (21.86, 17.46),
                 (22.25, 17.44), (22.12, 17.43), (21.62, 17.45), (21.12, 17.47),
                 (20.63, 17.42), (20.27, 17.08), (20.17, 16.6), (20.37, 16.15),
                 (20.44, 15.91), (20.44, 15.91)]
    with closing(NativePlayer(version, 1)) as player:
        while arena.tick < 150 and arena.towers[0].hp == 300:
            i, j = divmod(min(24, arena.tick - 69), 2)
            scout.x, scout.y = (a + (b - a) * j / 2
                                for a, b in zip(positions[i], positions[i+1]))
            arena.step({heavy.id: player.decide(arena)[heavy.id]})
    return arena.tick, arena.towers[0].hp, round(heavy.x, 2)


class OutsidePocketTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v272", "v273"):
            build_native(version)

    def test_cross_before_the_scout_closes_the_exit(self):
        self.assertEqual(bridge("v272")[1], 300)
        tick, hp, x = bridge("v273")
        self.assertLess(tick, 150)
        self.assertLess(hp, 300)
        self.assertLess(x, 16)

    def test_keep_the_uncontested_approach(self):
        self.assertEqual(bridge("v272", False), bridge("v273", False))


if __name__ == "__main__":
    unittest.main()
