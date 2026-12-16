"""Small, reproducible positions from evaluation round 3 and GGQTM6."""

import math
import unittest
from contextlib import closing

from local_native import Action, NativePlayer, build_native
from replay_race import field


def setup(index, tick, positions, mirror=False):
    arena = field(index)
    arena.tick = tick
    for tank in arena.tanks:
        tank.boost_ready_at = 999
        ident = (tank.id + 3) % 6 if mirror else tank.id
        if ident not in positions:
            tank.hp, tank.respawn = 0, 999
            continue
        tank.x, tank.y, tank.h, tank.turret_heading, tank.hp, tank.reload = positions[ident]
        if mirror:
            tank.x, tank.y = 36 - tank.x, 24 - tank.y
            tank.h += 180
            tank.turret_heading += 180
    return arena


def avenue(version, shift, lead):
    # Round 3 vs the 6th team, game 4. Only the two vehicles at the bend.
    arena = setup(0, 64, {
        4: (18.497, 19.426, 168.36, 210.72, 84, 3),
        0: (15.632, 17.804 + shift, 27.39, 32.42, 150, 14),
    })
    runner, scout, tower = arena.tanks[4], arena.tanks[0], arena.towers[0]
    scout.shield_until, scout.shield_hp = 84, 64
    with closing(NativePlayer(version, 1)) as player:
        while arena.tick < 107:
            direction = math.atan2(tower.y-runner.y, tower.x-runner.x)
            chase = Action(10*(runner.x + lead*math.cos(direction) - scout.x),
                           10*(runner.y + lead*math.sin(direction) - scout.y),
                           aim=math.atan2(runner.y-scout.y, runner.x-scout.x), fire=True)
            arena.step({4: player.decide(arena)[4], 0: chase})
    return tower.hp, runner.hp


def gallery(version, mirror, dy, paired=True):
    # GGQTM6 game 9. Keep both opponents stationary and check their vision.
    positions = {
        5: (20.415, 7.459 + dy, 189., 176.96, 76.8, 35),
        1: (16.945, 6.803, 60.04, 12.39, 100, 11),
        2: (17.013, 8.114, 321.16, 348.24, 100, 9),
    }
    if not paired:
        del positions[2]
    arena = setup(4, 71, positions, mirror)
    side = 0 if mirror else 1
    heavy = arena.tanks[3*side + 2]
    tower = arena.towers[1-side]
    visible = []
    with closing(NativePlayer(version, side)) as player:
        while arena.tick < 105:
            arena.step(player.decide(arena))
            if arena.tick in (80, 82):
                visible.append(any(u["id"] == heavy.id for u in arena.frame(1-side)["tanks"]))
    return visible, math.hypot(heavy.x-tower.x, heavy.y-tower.y)


class CrossingTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v309", "v310", "v311"):
            build_native(version)

    def test_scout_cannot_close_both_firing_angles(self):
        for shift in (-.05, 0.):
            for lead in (0., .7):
                with self.subTest(shift=shift, lead=lead):
                    hp, runner = avenue("v309", shift, lead)
                    next_hp, next_runner = avenue("v310", shift, lead)
                    self.assertEqual(hp, 300)
                    self.assertLessEqual(next_hp, 268)
                    self.assertGreaterEqual(next_runner, runner)

    def test_cross_before_both_opponents_reload(self):
        for mirror in (True, False):
            for dy in (-.05, 0., .05):
                with self.subTest(mirror=mirror, dy=dy):
                    old, distance = gallery("v310", mirror, dy)
                    new, next_distance = gallery("v311", mirror, dy)
                    self.assertEqual(old, [True, True])
                    self.assertEqual(new, [False, False])
                    self.assertLess(next_distance, distance)

    def test_single_opponent_keeps_the_original_route(self):
        self.assertEqual(gallery("v310", False, 0, False), gallery("v311", False, 0, False))


if __name__ == "__main__":
    unittest.main()
