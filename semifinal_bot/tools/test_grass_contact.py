"""Replay the grass exit in BVLHVX game 7 with two vehicles and normal vision."""

import math
import unittest
from contextlib import closing

from local_native import Action, NativePlayer, build_native
from replay_race import field
from test_grass_edge import encounter


# Scout and assault x, y, hull heading and turret heading, ticks 115 to 132.
EXIT = (
    *((16.430,18.972,54.7,54.7, 16.874,19.599,139.13,216.),) * 4,
    (16.430,18.972,36.7,54.7, 16.684,19.762,139.13,216.),
    (16.224,18.830,34.49,90.7, 16.472,19.894,148.13,217.01),
    (16.224,18.830,16.49,126.7, 16.242,19.991,157.13,217.96),
    (16.224,18.830,358.49,136.18, 16.242,19.991,157.13,217.96),
    (15.993,18.912,340.49,108.91, 16.242,19.991,157.13,217.96),
    (15.792,19.060,323.64,78.37, 16.431,19.828,139.13,253.96),
    (16.017,18.985,341.64,42.37, 16.560,19.614,121.13,289.96),
    (15.796,18.987,359.64,6.37, 16.371,19.777,139.13,318.12),
    (15.566,19.063,341.64,42.37, 16.500,19.563,121.13,317.58),
    (15.816,19.062,359.64,6.37, 16.557,19.320,103.13,281.58),
    (15.816,19.062,0.,330.37, 16.557,19.320,103.13,245.58),
    (15.816,19.062,0.,325.09, 16.557,19.320,112.13,209.58),
    (15.816,19.062,0.,323.84, 16.557,19.320,112.13,181.81),
    (15.816,19.062,0.,322.55, 16.557,19.320,112.13,181.81),
)


def contest(version, start, push, warmup=115):
    arena = field(0)
    scout, foe = arena.tanks[0], arena.tanks[4]
    for tank in arena.tanks:
        tank.skill_ready_at = tank.boost_ready_at = 500
        if tank.id not in (0, 4):
            tank.hp, tank.respawn = 0, 500
    scout.hp, foe.hp = 102, 20
    home, target = arena.towers
    home.hp = 252.51
    with closing(NativePlayer(version, 0)) as player:
        for tick, row in enumerate(EXIT, 115):
            if tick < warmup:
                continue
            arena.tick = tick
            if tick >= 123:
                home.hp, home.shields_used, home.shield_until = 225, 1, 153
            if tick >= 127:
                target.hp, target.shields_used, target.shield_until = 225, 1, 157
            else:
                target.hp = 230.08
            scout.x, scout.y, scout.h, scout.turret_heading = row[:4]
            foe.x, foe.y, foe.h, foe.turret_heading = row[4:]
            foe.hp = 36 if tick < 117 else 20
            scout.reload = (117 if tick < 117 else 132) - tick
            foe.reload = (122 if tick < 122 else 137) - tick
            move = player.decide(arena)[0]
            if tick == start:
                break
        if any(u["id"] == foe.id for u in arena.frame(0)["tanks"]):
            raise AssertionError("The starting position must hide the runner")
        while arena.tick < 188 and scout.alive and foe.alive:
            dx, dy = scout.x-foe.x, scout.y-foe.y
            reply = Action(x=dx if push else 0, y=dy if push else 0,
                           aim=math.atan2(dy, dx), fire=True)
            arena.step({0: move, 4: reply})
            if scout.alive and foe.alive:
                move = player.decide(arena)[0]
        return scout.hp, foe.hp, arena.tick


class GrassContactTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v205", "v208"):
            build_native(version)

    def test_hidden_runner_at_adjacent_grass_corner(self):
        for start in range(128, 133):
            for push in (True, False):
                with self.subTest(tick=start, push=push):
                    self.assertEqual(contest("v205", start, push)[1], 20)
                    hp, rival, tick = contest("v208", start, push)
                    self.assertEqual(rival, 0)
                    self.assertGreaterEqual(hp, 78)
                    self.assertLessEqual(tick, 150)

    def test_keep_first_volley_and_final_tower_priority(self):
        for lake in (True, False):
            self.assertEqual(encounter("v208", lake)[1], 0)
            self.assertEqual(encounter("v208", lake, final=True),
                             encounter("v205", lake, final=True))

    def test_shorter_history_can_delay_the_second_hit(self):
        hp, rival, tick = contest("v208", 128, False, warmup=123)
        self.assertGreaterEqual(hp, 54)
        self.assertEqual(rival, 0)
        self.assertLessEqual(tick, 163)


if __name__ == "__main__":
    unittest.main()
