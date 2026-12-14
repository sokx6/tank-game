"""ELRFU5, game 11. Isolate the two allied vehicles at the grass entrance."""
from contextlib import closing
import unittest

from local_native import NativePlayer, build_native
from replay_race import field


def contact(version, *, support=True, in_range=False):
    arena = field(9)
    arena.tick = 66
    # Position, heading, turret and HP are observed. Estimate reload from
    # the last shot. Keep all other vehicles still after the snapshot.
    rows = [
        (19.449, 15.179, 59.39, 32.24, 150, 15),
        (17.212, 8.577, 344.97, 10.65, 70.3, 5),
        (18.724, 16.028, 23.93, 340.34, 100, 4),
        (19.483, 9.717, 126.99, 170.39, 150, 0),
        (20.272, 15.698, 80.73, 194.53, 64.1, 2),
        (17.892, 8.224, 14.21, 162.39, 100, 5),
    ]
    for unit in arena.tanks:
        unit.x, unit.y, unit.h, unit.turret_heading, unit.hp, unit.reload = rows[unit.id]
        unit.boost_ready_at = unit.skill_ready_at = 500
    if not support:
        arena.tanks[3].hp, arena.tanks[3].respawn = 0, 500
    heavy = arena.tanks[5]
    if in_range:
        heavy.x -= 3
    target = arena.towers[0]
    first = None
    with closing(NativePlayer(version, 1)) as bot:
        while arena.tick < 140:
            moves = bot.decide(arena)
            arena.step({i: act for i, act in moves.items() if i in (3, 5)})
            if target.hp < 300 and first is None:
                first = arena.tick
    return first, target.hp, arena.tanks[1].hp


class SplitScreenTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v177", "v179"):
            build_native(version)

    def test_heavy_passes_while_scout_maintains_contact(self):
        before = contact("v177")
        after = contact("v179")
        self.assertEqual((before[0], after[0]), (89, 86))
        self.assertLessEqual(after[1], before[1])
        self.assertLessEqual(after[2], before[2])

    def test_preserve_other_assignments(self):
        for case in (dict(support=False), dict(in_range=True)):
            with self.subTest(**case):
                self.assertEqual(contact("v177", **case), contact("v179", **case))


if __name__ == "__main__":
    unittest.main()
