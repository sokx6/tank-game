"""Keep the returning assault on a connected path to a firing lane."""
from contextlib import closing
import unittest

from local_native import NativePlayer, build_native
from replay_race import field


def tower_hit(version, side, *, late=True):
    # U3E2LQ game 1, near tick 300. Isolate the last approach and use
    # an approximate boost cooldown. No other vehicles or projectiles.
    arena = field(5)
    arena.tick = 300
    runner = arena.tanks[side*3 + 1]
    for unit in arena.tanks:
        if unit is not runner:
            unit.hp, unit.respawn = 0, 900
    runner.x, runner.y = 20.849, 11.666
    runner.h, runner.turret_heading = 228.88, 178.71
    if not side:
        runner.x, runner.y = 36-runner.x, 24-runner.y
        runner.h, runner.turret_heading = (180+runner.h) % 360, (180+runner.turret_heading) % 360
    runner.boost_ready_at, runner.skill_ready_at = 322, 248
    tower = arena.towers[1-side]
    if late:
        tower.hp, tower.shields_used = 88, 2
    with closing(NativePlayer(version, side)) as player:
        while arena.tick < 380:
            if late and arena.tick == 308:
                tower.hp, tower.shields_used, tower.shield_until = 75, 3, 339
            before = tower.hp
            arena.step(player.decide(arena))
            if tower.hp < before:
                return arena.tick
    return None


class FinalApproachTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v141", "v142", "v145"):
            build_native(version)

    def test_first_hit_arrives_earlier_from_both_sides(self):
        for side in (0, 1):
            baseline = tower_hit("v141", side)
            for version in ("v142", "v145"):
                self.assertLess(tower_hit(version, side), baseline)

    def test_leave_first_phase_to_the_opening_planner(self):
        self.assertEqual(tower_hit("v141", 1, late=False), tower_hit("v142", 1, late=False))


if __name__ == "__main__":
    unittest.main()
