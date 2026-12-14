"""A runner crossing a scout's predicted line in the example engine."""
import math
import unittest
from contextlib import closing

from local_native import Action, NativePlayer, build_native
from replay_race import field


def crossing(version, reload=7, scout_reload=1):
    arena = field(1)
    runner, scout = arena.tanks[1], arena.tanks[3]
    for unit in arena.tanks:
        if unit.id not in (runner.id, scout.id):
            unit.hp, unit.respawn = 0, 900
        unit.boost_ready_at = unit.skill_ready_at = 450
    runner.h = runner.turret_heading = 0
    scout.h = scout.turret_heading = 90
    scout.x, scout.y = 14., 11.65
    trace = []
    with closing(NativePlayer(version, 0)) as player:
        # Supply three frames of movement. No future positions are sent.
        for lag in (3, 2, 1, 0):
            arena.tick = 75 - lag
            runner.reload, scout.reload = reload + lag, scout_reload + lag
            runner.x, runner.y = 14. - .25*lag, 14.75
            command = player.decide(arena)[runner.id]
        # A two-step lead for an observed lateral speed of .25 per tick.
        lead = math.atan2(3.1, .5)
        for i in range(4):
            if i:
                command = player.decide(arena)[runner.id]
            arena.step({runner.id: command, scout.id: Action(aim=lead, fire=True)})
            trace.append((runner.x, runner.y, runner.hp, scout.shots))
    return trace


class SlipAimTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v165", "v166"):
            build_native(version)

    def test_lead_shot(self):
        old, new = crossing("v165"), crossing("v166")
        self.assertEqual(old[0][-1], 1)
        self.assertEqual(new[0][-1], 1)
        self.assertEqual(old[-1][2], 84)
        self.assertEqual(new[-1][2], 100)
        self.assertLess(new[0][0], 14.)
        self.assertGreater(new[-1][0], new[0][0])

    def test_preserve_ready_runner_and_wait_for_launch(self):
        for reload, scout in ((1, 1), (7, 4)):
            self.assertEqual(crossing("v165", reload, scout), crossing("v166", reload, scout))


if __name__ == "__main__":
    unittest.main()
