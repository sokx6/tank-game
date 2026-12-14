"""Recover sight at the grass seam in 7KUJ8D without a replay file."""
from contextlib import closing
import math
import unittest

from local_native import Action, NativePlayer, build_native
from replay_race import field


def crossing(version, hp=31.5, final=False):
    arena = field(9)
    scout, runner = arena.tanks[3], arena.tanks[1]
    for unit in arena.tanks:
        if unit.id not in (1, 3):
            unit.hp, unit.respawn = 0, 600
        unit.skill_ready_at = unit.boost_ready_at = 600
    if final:
        arena.towers[0].hp, arena.towers[0].shields_used = 50, 3
    with closing(NativePlayer(version, 1)) as player:
        runner.hp, scout.hp = hp, 126
        arena.tick = 109
        scout.x, scout.y, scout.h, scout.turret_heading, scout.reload = 17.63, 8.072, 97.28, 194.19, 2
        runner.x, runner.y, runner.h, runner.turret_heading, runner.reload = 16.749, 7.416, 106.48, 49.22, 5
        player.decide(arena)

        # Leave the connected patch and place the runner in the opening.
        # From here the runner holds still but can follow us with its turret.
        arena.tick = 110
        scout.x, scout.y, scout.h, scout.turret_heading, scout.reload = 17.73, 7.86, 115.28, 219.81, 1
        runner.x, runner.y, runner.reload = 16.79, 7.70, 4
        first = None
        while arena.tick < 166 and runner.alive and scout.alive:
            if first is None and any(t["id"] == runner.id for t in arena.frame(1)["tanks"]):
                first = arena.tick
            enemy = Action(fire=True, aim=math.atan2(scout.y-runner.y, scout.x-runner.x))
            arena.step({3: player.decide(arena)[3], 1: enemy})
        return first, runner.hp, scout.hp, arena.tick


class ConnectedGrassTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v186", "v187"):
            build_native(version)

    def test_step_sideways_into_connected_grass(self):
        old = crossing("v186")
        self.assertIsNone(old[0])
        entry, runner, scout, end = crossing("v187")
        self.assertEqual(entry, 111)
        self.assertEqual(runner, 0)
        self.assertGreater(scout, old[2])
        self.assertLessEqual(end, 130)

    def test_preserve_final_race_and_full_health_behavior(self):
        for options in (dict(final=True), dict(hp=100)):
            self.assertEqual(crossing("v187", **options), crossing("v186", **options))


if __name__ == "__main__":
    unittest.main()
