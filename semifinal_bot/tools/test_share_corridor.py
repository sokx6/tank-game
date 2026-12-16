"""Head-on passage in F35TY2 game 5, with only the two approaching vehicles."""

import math
import unittest
from contextlib import closing

from local_native import Action, NativePlayer, build_native
from test_crossing import setup


def approach(version, mirror, shift, stop_after_crossing):
    arena = setup(1, 50, {
        0: (15.644, 12.407 + shift, 347.8, 0, 150, 2),
        5: (20.946, 12.435, 212.79, 180, 100, 0),
    }, mirror)
    side = 1 - int(mirror)
    scout = arena.tanks[(1-side)*3]
    heavy = arena.tanks[side*3 + 2]
    target = arena.towers[1-side]
    first = None
    with closing(NativePlayer(version, side)) as player:
        while arena.tick < 130 and heavy.alive:
            dx, dy = heavy.x - scout.x, heavy.y - scout.y
            direction = 2*side - 1
            if stop_after_crossing and direction*dx <= 0:
                direction = 0
            commands = player.decide(arena)
            commands[scout.id] = Action(direction, 0, aim=math.atan2(dy, dx), fire=True)
            arena.step(commands)
            if first is None and target.hp < 300:
                first = arena.tick
    return first, target.hp, heavy.hp


class CorridorTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v320", "v321"):
            build_native(version)

    def test_crossing_has_time_for_two_full_hits(self):
        for mirror in (False, True):
            for stop in (False, True):
                for shift in (0., -.05, .05):
                    with self.subTest(mirror=mirror, stop=stop, shift=shift):
                        before = approach("v320", mirror, shift, stop)
                        after = approach("v321", mirror, shift, stop)
                        self.assertGreaterEqual(after[2], before[2])
                        self.assertLessEqual(after[1], before[1])
                        if shift == 0:
                            self.assertEqual(after[:2], (84, 236))


if __name__ == "__main__":
    unittest.main()
