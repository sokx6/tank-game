"""AE4VH9 game 3, fixed recorded opponents and the heavy alone after handover."""

import unittest
from contextlib import closing

from local_native import NativePlayer, build_native
from replay_race import field, recorded_driver
from test_daily_replays import replay
from test_guard_strip_exit import restore


def escape(frames, version, start):
    arena = field(0)
    heavy = arena.tanks[2]
    fired = {}
    with closing(NativePlayer(version, 0)) as player:
        for frame in frames[:start]:
            restore(arena, frame, fired)
            player.decide(arena)
        restore(arena, frames[start], fired)
        for unit in arena.tanks:
            unit.skill_ready_at = unit.boost_ready_at = 999
        while arena.tick < 151 and heavy.alive:
            commands = recorded_driver(arena, frames, 1)
            commands[2] = player.decide(arena)[2]
            arena.step(commands)
    return heavy.hp, arena.towers[1].hp


class GrassTests(unittest.TestCase):
    def test_pass_the_hidden_marker(self):
        frames = replay("3e3250b230c46f0da5e79cfcdc246316", 3, 0)
        for version in ("v325", "v326"):
            build_native(version)
        for start in (56, 66, 76, 80):
            with self.subTest(start=start):
                old = escape(frames, "v325", start)
                new = escape(frames, "v326", start)
                if start < 76:
                    self.assertEqual(old, new)
                else:
                    self.assertEqual(old[0], 0)
                    self.assertGreater(new[0], 0)
                    self.assertLess(new[1], old[1])


if __name__ == "__main__":
    unittest.main()
