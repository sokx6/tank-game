"""Second round of H65AV4, isolate a crossing on the suspended platform."""

import math
import unittest
from contextlib import closing

from local_native import Action, NativePlayer, build_native
from replay_race import field


def crossing(version, final=False, absent=False, side=1):
    arena = field(2)
    arena.tick = 71
    scout = arena.tanks[3 * side]
    runner = arena.tanks[3 * (1 - side) + 1]
    for unit in arena.tanks:
        if unit.id not in (scout.id, runner.id) or (absent and unit.id == runner.id):
            unit.hp, unit.respawn = 0, 900
        unit.boost_ready_at = unit.skill_ready_at = 400
    scout.x, scout.y, scout.h, scout.turret_heading = 23.36, 7.635, 18.12, 184.81
    runner.x, runner.y, runner.h, runner.turret_heading = 15.726, 18.538, 0, 0
    if not side:
        for tank in [scout, runner]:
            tank.x, tank.y = 36 - tank.x, 24 - tank.y
            tank.h, tank.turret_heading = (tank.h + 180) % 360, (tank.turret_heading + 180) % 360
    if final:
        tower = arena.towers[1-side]
        tower.hp, tower.shields_used = 50, 3
    separation = 100
    with closing(NativePlayer(version, side)) as player:
        while arena.tick < 143 and not arena.result:
            moves = {scout.id: player.decide(arena)[scout.id]}
            if runner.alive:
                # Match the visible bend toward the tower after clearing the void.
                turn = {90: -1, 91: -1, 92: -1, 103: 1, 104: 1, 114: 1}.get(arena.tick, 0)
                moves[runner.id] = Action(forward=float(arena.tick < 125), turn=turn)
            arena.step(moves)
            separation = min(separation, math.hypot(scout.x-runner.x, scout.y-runner.y))
    return round(separation, 2), runner.hp, round(scout.x, 1), round(scout.y, 1)


class ScoutCrossingTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v233", "v235"):
            build_native(version)

    def test_cut_off_visible_runner_after_the_bend(self):
        for side in (0, 1):
            with self.subTest(side=side):
                self.assertGreater(crossing("v233", side=side)[0], 9)
                closest, hp, *_ = crossing("v235", side=side)
                self.assertLess(closest, 1.2)
                self.assertLessEqual(hp, 52)

    def test_preserve_final_phase_and_no_target(self):
        for side in (0, 1):
            for options in (dict(final=True), dict(absent=True)):
                with self.subTest(side=side, **options):
                    self.assertEqual(crossing("v233", side=side, **options),
                                     crossing("v235", side=side, **options))


if __name__ == "__main__":
    unittest.main()
