"""A scout can obstruct the final approach to a tower in either stance."""

import math
import unittest
from contextlib import closing

from local_native import NativePlayer, Action, build_native
from replay_race import field


def follow(scout, tank, chase):
    dx, dy = tank.x - scout.x, tank.y - scout.y
    aim = math.atan2(dy, dx)
    turn = math.remainder(math.degrees(aim) - scout.h, 360)
    if abs(turn) > 90:
        turn = math.remainder(turn + 180, 360)
    yaw = max(-1., min(1., turn / 18))
    speed = math.cos(aim - math.radians(scout.h + yaw * 18)) if abs(turn) <= 45 else 0.
    return Action(turn=yaw, forward=speed if chase else 0., aim=aim, fire=True)


def finish(version, index, chase=True, present=True, opening=False):
    # 6QBA6M, red assault and blue scout at tick 260 on two maps.
    arena = field(index)
    arena.tick = 260
    runner, marker = arena.tanks[1], arena.tanks[3]
    for tank in arena.tanks:
        if tank is not runner and (tank is not marker or not present):
            tank.hp, tank.respawn = 0, 900
        tank.boost_ready_at = tank.skill_ready_at = 500
    tower = arena.towers[1]
    if index == 7:
        runner.x, runner.y, runner.h, runner.turret_heading = 24.638, 5.056, 198., 16.33
        marker.x, marker.y, marker.h, marker.turret_heading = 25.157, 5.685, 172.74, 230.52
        runner.hp, runner.reload, marker.reload = 52, 6, 11
        tower.hp, tower.shields_used = 55, 3
    else:
        runner.x, runner.y, runner.h, runner.turret_heading = 22.169, 19.032, 318.08, 318.08
        marker.x, marker.y, marker.h, marker.turret_heading = 22.634, 17.985, 75.74, 123.2
        runner.hp, runner.reload, marker.reload = 44, 11, 14
        runner.boost_until = 273
        tower.hp, tower.shields_used = 134, 2
    if opening:
        tower.hp, tower.shields_used = 300, 0
    with closing(NativePlayer(version, 0)) as player:
        while arena.tick < 305 and not arena.result:
            moves = {}
            if runner.alive:
                moves[runner.id] = player.decide(arena)[runner.id]
                if marker.alive:
                    moves[marker.id] = follow(marker, runner, chase)
            arena.step(moves)
    return tower.hp, runner.hp


class FinalLaneTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v254", "v255"):
            build_native(version)

    def test_cross_the_stationary_scout_on_the_station_map(self):
        original = finish("v254", 7, chase=False)
        updated = finish("v255", 7, chase=False)
        self.assertLess(updated[0], original[0])
        self.assertGreaterEqual(updated[1], original[1])

    def test_pursuing_scout_does_not_cost_tower_damage(self):
        for index in (5, 7):
            with self.subTest(map=index):
                self.assertLessEqual(finish("v255", index)[0], finish("v254", index)[0])

    def test_preserve_openings_and_free_lanes(self):
        for index in (5, 7):
            for options in (dict(present=False), dict(opening=True)):
                with self.subTest(map=index, **options):
                    self.assertEqual(finish("v254", index, **options),
                                     finish("v255", index, **options))


if __name__ == "__main__":
    unittest.main()
