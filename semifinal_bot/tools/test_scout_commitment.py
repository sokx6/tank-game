"""A waiting assault can change lanes while our scout is taking the long way round."""

from contextlib import closing
import math
import unittest

from local_native import Action, NativePlayer, build_native
from replay_race import field


def crossing(version, side, *, phase=3, absent=False, turn=0):
    # TU4Y4G round 2, printing workshop. Isolate the two visible units.
    arena = field(3)
    arena.tick = 48
    scout, runner = arena.tanks[side * 3], arena.tanks[(1 - side) * 3 + 1]
    for unit in arena.tanks:
        if unit.id not in (scout.id, runner.id) or (absent and unit.id == runner.id):
            unit.hp, unit.respawn = 0, 900
        unit.boost_ready_at = unit.skill_ready_at = 400
    scout.x, scout.y, scout.h, scout.turret_heading = 24.078, 7.198, 141.03 + turn, 165.13
    runner.x, runner.y, runner.h, runner.turret_heading = 13.488, 12.48, 56.66, 71.38
    if not side:
        for t in (scout, runner):
            t.x, t.y = 36 - t.x, 24 - t.y
            t.h, t.turret_heading = (t.h + 180) % 360, (t.turret_heading + 180) % 360
    tower = arena.towers[1 - side]
    tower.hp, tower.shields_used = 75 * (phase + 1), 3 - phase
    closest = 99
    with closing(NativePlayer(version, side)) as player:
        while arena.tick < 104 and not arena.result:
            actions = {scout.id: player.decide(arena)[scout.id]}
            if runner.alive:
                actions[runner.id] = Action(forward=float(68 <= arena.tick < 90),
                                            turn=-1 if 62 <= arena.tick < 68 else 0)
            arena.step(actions)
            closest = min(closest, math.hypot(scout.x - runner.x, scout.y - runner.y))
    return round(closest, 2), runner.hp, round(scout.x, 1), round(scout.y, 1)


def relief(version, *, heavy=True, phase=3):
    # BKRN2K round 1. The assault has just dropped. Our heavy can hit the tower.
    arena = field(3)
    arena.tick = 86
    for t, (x, y, heading, hp) in zip(arena.tanks, (
        (13.675, 10.365, 151.63, 150), (14.108, 5.661, 243, 0),
        (22.464, 11.671, 2.5, 100 if heavy else 0), (15.22, 5.43, 26.99, 150),
        (16.798, 4.53, 180.35, 100), (13.147, 5.458, 112.74, 52),
    )):
        t.x, t.y, t.h, t.hp = x, y, heading, hp
        if not hp:
            t.respawn = 900
        t.boost_ready_at = t.skill_ready_at = 400
    tower = arena.towers[1]
    tower.hp, tower.shields_used = 75 * (phase + 1), 3 - phase
    scout = arena.tanks[0]
    with closing(NativePlayer(version, 0)) as player:
        while arena.tick < 152 and not arena.result:
            arena.step({0: player.decide(arena)[0], 4: Action(forward=1)})
    return tower.hp, round(scout.x, 2), round(scout.y, 2)


class ScoutCommitmentTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v287", "v288"):
            build_native(version)

    def test_waiting_runner_is_met_on_both_sides(self):
        for side in (0, 1):
            for turn in (-20, 0, 20):
                with self.subTest(side=side, turn=turn):
                    before = crossing("v287", side, turn=turn)
                    after = crossing("v288", side, turn=turn)
                    self.assertGreater(before[0], 4)
                    self.assertEqual(before[1], 100)
                    self.assertLess(after[0], 1.2)
                    self.assertLessEqual(after[1], 68)

    def test_no_blind_chase_or_late_detour(self):
        for side in (0, 1):
            for opts in (dict(phase=0), dict(phase=2), dict(absent=True)):
                with self.subTest(side=side, opts=opts):
                    self.assertEqual(crossing("v287", side, **opts),
                                     crossing("v288", side, **opts))

    def test_reinforce_a_heavy_when_the_runner_drops_early(self):
        self.assertEqual(relief("v287")[0], 300)
        self.assertLessEqual(relief("v288")[0], 280)
        for opts in (dict(heavy=False), dict(phase=2)):
            self.assertEqual(relief("v287", **opts), relief("v288", **opts))


if __name__ == "__main__":
    unittest.main()
