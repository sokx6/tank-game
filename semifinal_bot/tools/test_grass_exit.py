"""Short pursuit at the corner in UYE676 game 10, independent of replay files."""
from contextlib import closing
import unittest

from local_native import Action, NativePlayer, build_native
from replay_race import field


def corner(version, hp=26.9, *, final=False):
    arena = field(5)
    arena.tick = 135
    for tank in arena.tanks:
        if tank.id not in (1, 3):
            tank.hp, tank.respawn = 0, 900
        tank.boost_ready_at = tank.skill_ready_at = 400
    scout, runner = arena.tanks[3], arena.tanks[1]
    scout.x, scout.y, scout.h = 24.379, 13.929, .13
    scout.turret_heading, scout.reload = 97.57, 3
    runner.x, runner.y, runner.h, runner.hp = 24.325, 16.599, 289.92, hp
    target, home = arena.towers
    target.hp, home.hp = 272.28, 236
    if final:
        target.hp, target.shields_used = 50, 3
    entry = None
    with closing(NativePlayer(version, 1)) as player:
        while runner.hp > 0 and arena.tick < 185:
            tick = arena.tick
            # Approximate the runner's turn, then hold in the grass.
            action = Action(forward=-1 if tick < 138 else int(tick < 149),
                            turn=-int(136 <= tick < 145))
            arena.step({3: player.decide(arena)[3], 1: action})
            if arena.tick == 138:
                # Replace the absent teammates' shield trigger with the
                # recorded post-pulse position. The scout only sees its side.
                runner.x, runner.y = 23.78, 17.81
                home.hp, home.shields_used, home.shield_until = 225, 1, 168
            group = arena.grass_group((runner.x, runner.y))
            if group is not None and group == arena.grass_group((scout.x, scout.y)) and entry is None:
                entry = arena.tick
    return entry, runner.hp, scout.x, scout.y


class GrassExitTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v140", "v141"):
            build_native(version)

    def test_follow_wounded_runner_past_wall(self):
        old = corner("v140")
        self.assertIsNone(old[0])
        self.assertGreater(old[1], 0)
        entry, remaining, *_ = corner("v141")
        self.assertLessEqual(entry, 157)
        self.assertEqual(remaining, 0)

    def test_preserve_final_race_and_ignore_full_health_runner(self):
        for options in (dict(final=True), dict(hp=100)):
            self.assertEqual(corner("v141", **options), corner("v140", **options))


if __name__ == "__main__":
    unittest.main()
