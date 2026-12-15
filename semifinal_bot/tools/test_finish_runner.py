"""Test turns near the gap from LFQ8LH game 9, using the official sample engine."""
import math
from contextlib import closing
import unittest

from local_native import Action, NativePlayer, build_native
from replay_race import field


def crossing(version, hp=20.5, final=False, turn_at=74, x=17.58):
    arena = field(4)
    scout, runner = arena.tanks[0], arena.tanks[4]
    for unit in arena.tanks:
        if unit.id not in (0, 4):
            unit.hp, unit.respawn = 0, 500
        unit.boost_ready_at = unit.skill_ready_at = 500
    if final:
        arena.towers[1].hp, arena.towers[1].shields_used = 10, 3
    with closing(NativePlayer(version, 0)) as player:
        # Only feed past positions. From frame 66 the scout controls its own movement.
        for tick in (64, 65):
            arena.tick = tick
            scout.x, scout.y, scout.h, scout.turret_heading = 16.26, 16.503, 26.62, 325.73
            runner.x, runner.y, runner.h = 17.553, 15.922, 228.76
            scout.reload, runner.hp = 66 - tick, hp + 16
            player.decide(arena)
        arena.tick = 66
        scout.x, scout.y, scout.h, scout.turret_heading = 16.414, 16.655, 44.62, 327.24
        runner.x, runner.y, runner.h = x, 15.734, 228.76
        scout.reload, runner.hp = 15, hp
        trace = []
        while arena.tick < 105 and not arena.result and runner.alive:
            target = 270 if arena.tick < turn_at else (193 if arena.tick < 83 else 181)
            turn = max(-1., min(1., math.remainder(target - runner.h, 360) / 18))
            commands = player.decide(arena)
            arena.step({0: commands[0], 4: Action(turn=turn, forward=1)})
            trace.append((arena.tick, round(scout.x, 2), round(scout.y, 2), round(runner.hp, 2)))
        return trace


class FinishRunnerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v279", "v280"):
            build_native(version)

    def test_visible_runner_can_be_followed_across_a_gap(self):
        # Vary the line of approach and the frame of the turn. A late
        # start can leave the target visible across impassable terrain.
        for tick, x in [(73, 17.52), (74, 17.58), (75, 17.58), (76, 17.58), (77, 17.58)]:
            with self.subTest(turn_at=tick, x=x):
                self.assertGreater(crossing("v279", turn_at=tick, x=x)[-1][-1], 0)
                self.assertEqual(crossing("v280", turn_at=tick, x=x)[-1][-1], 0)

    def test_no_new_pursuit_when_healthy_or_on_final_phase(self):
        for hp, final in [(68, False), (20.5, True)]:
            self.assertEqual(crossing("v279", hp, final), crossing("v280", hp, final))


if __name__ == "__main__":
    unittest.main()
