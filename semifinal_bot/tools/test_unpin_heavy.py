"""UTKKS8 game 6. Reproduce a stalled heavy at the edge of a grass patch."""

import math
import unittest
from contextlib import closing

from local_native import Action, NativePlayer, build_native
from test_crossing import setup


def crossing(version, mirror=False, offset=0., guarded=True):
    poses = {2: (17.319, 17.557, 30.34, 335.49, 68, 0)}
    if guarded:
        poses[3] = (17.935, 18.08 + offset, 117.41, 202.38, 150, 12)
    arena = setup(0, 74, poses, mirror)
    side = int(mirror)
    heavy = arena.tanks[3 * side + 2]
    scout = arena.tanks[3 * (1 - side)]
    tower = arena.towers[1 - side]
    visible = {u["id"] for u in arena.frame(side)["tanks"]}
    path = []
    reached = None
    with closing(NativePlayer(version, side)) as bot:
        while arena.tick < 143 and heavy.alive:
            # Only the engine can see the marker until it is revealed.
            commands = bot.decide(arena)
            if guarded:
                aim = math.atan2(heavy.y - scout.y, heavy.x - scout.x)
                commands[scout.id] = Action(aim=aim, fire=True)
            arena.step(commands)
            path.append((heavy.x, heavy.y))
            if reached is None and math.hypot(heavy.x - tower.x, heavy.y - tower.y) <= 11.5:
                reached = arena.tick
    return scout.id in visible, reached, tower.hp, path


class UnpinHeavyTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v316", "v319"):
            build_native(version)

    def test_no_scout_preserves_open_lane(self):
        for mirror in (False, True):
            with self.subTest(mirror=mirror):
                self.assertEqual(crossing("v316", mirror, guarded=False),
                                 crossing("v319", mirror, guarded=False))

    def test_leave_blockade_and_damage_tower(self):
        for mirror in (False, True):
            for offset in (0., .04):
                with self.subTest(mirror=mirror, offset=offset):
                    old = crossing("v316", mirror, offset)
                    new = crossing("v319", mirror, offset)
                    self.assertFalse(new[0])
                    self.assertIsNone(old[1])
                    self.assertEqual(old[2], 300)
                    self.assertEqual(new[3][:4], old[3][:4])
                    self.assertIsNotNone(new[1])
                    self.assertLessEqual(new[1], 120)
                    if not offset:
                        self.assertLess(new[2], 300)


if __name__ == "__main__":
    unittest.main()
