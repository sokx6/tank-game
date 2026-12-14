"""Two Q2FERW positions in the example engine. Only the marked pair moves."""

import math
import unittest
from contextlib import closing

from local_native import Arena, NativePlayer, build_native
from local_match import Action


def pressure(field, tick, index, positions, hp, heading, steps=32, version="v124"):
    arena = Arena("zone", field, 2, revised_skills=True, grass_cover=True,
                  resource_points=True, destructible_cover=True)
    arena.tick = tick
    for tower, health in zip(arena.towers, hp):
        tower.hp = health
        tower.shields_used = sum(health <= limit for limit in tower.thresholds)
    for unit in arena.tanks:
        unit.x, unit.y, unit.h, unit.hp = positions[unit.id]
        unit.skill_ready_at = unit.boost_ready_at = 450
        unit.turret_heading = heading if unit.id == index else unit.h
    runner = arena.tanks[index]
    scout = next(t for t in arena.tanks if t.role == "scout" and t.side != runner.side)
    with closing(NativePlayer(version, runner.side)) as player:
        for _ in range(steps):
            cmd = player.decide(arena)[index]
            push = Action(10*(runner.x-scout.x), 10*(runner.y-scout.y))
            arena.step({index: cmd, scout.id: push})
    return runner, arena.towers[1-runner.side]


WORKSHOP = (3, 92, 5, [
    (21.761, 14.075, 125.7, 150), (17.782, 6.899, 142.82, 52),
    (23.143, 17.992, 60.9, 100), (18.988, 7.047, 4.04, 150),
    (25.005, 19.594, 103.55, 100), (21.646, 12.777, 78.14, 68),
], [300, 274.45], 182.84)

LAKE = (1, 240, 1, [
    (9.754, 4.924, 337.5, 0), (26.96, 20.372, 180, 68),
    (23.916, 14.552, 67.29, 0), (26.981, 19.591, 186.57, 126),
    (8.277, 7.088, 278, 52), (14.446, 15.149, 81.25, 75.1),
], [161, 161], 288.43)


class ContactTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build_native("v124")

    def test_heavy_crosses_workshop_before_pin(self):
        runner, tower = pressure(*WORKSHOP)
        self.assertLess(math.hypot(runner.x-tower.x, runner.y-tower.y), 11.5)

    def test_assault_moves_out_of_lake_contact(self):
        # Moving away is only the first step. This does not prove a clear
        # firing lane when the scout keeps following us.
        runner, _ = pressure(*LAKE)
        self.assertGreater(math.hypot(runner.x-26.96, runner.y-20.372), 1.4)


if __name__ == "__main__":
    unittest.main()
