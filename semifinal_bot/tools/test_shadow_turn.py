"""Compare scout contact on the two open bends from BUQZ4U."""
from contextlib import closing
import math
import unittest

from local_native import Action, NativePlayer, build_native
from replay_race import field


def bend(version, side, turn=0, phase=3, hp=150):
    arena = field(6 if side else 1)
    arena.tick = 75 if side else 79
    scout, runner = arena.tanks[3*side], arena.tanks[3*(1-side)+1]
    for unit in arena.tanks:
        if unit.id not in (scout.id, runner.id):
            unit.hp, unit.respawn = 0, 900
        unit.boost_ready_at = unit.skill_ready_at = 400
    if side:
        scout.x, scout.y, scout.h, scout.turret_heading = 18.246, 13.767, 90.43, 135.56
        runner.x, runner.y, runner.h = 14.947, 17.001, 16.13
    else:
        scout.x, scout.y, scout.h, scout.turret_heading = 11.726, 4.584, 177.54, 343.98
        runner.x, runner.y, runner.h = 16.179, 4.626, 208.5
        runner.hp = 76
    scout.hp = hp
    tower = arena.towers[1-side]
    tower.hp, tower.shields_used = 75*(phase+1), 3-phase
    contact, hits = 0, []
    with closing(NativePlayer(version, side)) as player:
        for i in range(42):
            if not runner.alive or arena.result:
                break
            hp_before = runner.hp
            steering = (.225 if side else -.77) if i < 2 else turn if i == 14 else 0.
            arena.step({scout.id: player.decide(arena)[scout.id],
                        runner.id: Action(forward=1, turn=steering)})
            if hp_before > runner.hp:
                hits.append(arena.tick)
            if math.hypot(scout.x-runner.x, scout.y-runner.y) <= 2.12:
                contact += 1
    return contact, hits, round(scout.x, 2), round(scout.y, 2)


class ShadowTurnTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v288", "v289"):
            build_native(version)

    def test_two_visible_bends_during_reload(self):
        for side in (0, 1):
            for steering in (-1, -.5, 0, .5, 1):
                with self.subTest(side=side, steering=steering):
                    before = bend("v288", side, steering)
                    after = bend("v289", side, steering)
                    self.assertGreater(after[0], before[0])
                    self.assertGreaterEqual(len(after[1]), len(before[1]))
                    self.assertEqual(len(after[1]), 3)

    def test_disengage_on_final_phase_or_low_health(self):
        for side in (0, 1):
            for options in (dict(phase=0), dict(hp=32)):
                with self.subTest(side=side, options=options):
                    self.assertEqual(bend("v288", side, **options), bend("v289", side, **options))


if __name__ == "__main__":
    unittest.main()
