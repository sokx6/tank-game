"""AEH6DJ game 6. Rebuild the shared observation history before the turn."""

import unittest
from contextlib import closing

from local_native import NativePlayer, build_native
from probe_crossing import snapshot
from replay_race import field, recorded_driver
from test_daily_replays import replay


def restore(arena, frame, fired):
    snapshot(arena, frame, fired)
    for tower in arena.towers:
        row = frame["towers"][tower.side]
        tower.shield_until = arena.tick + row["shield_ticks"]
        tower.shields_used = 3 - row["locks"]


def intercept(frames, version, start):
    initial = field(8)
    arena = field(8)
    with closing(NativePlayer(version, 1)) as player:
        fired = {}
        for frame in frames[:start]:
            restore(initial, frame, fired)
            player.decide(initial)
        restore(arena, frames[start], fired)
        for unit in arena.tanks:
            unit.skill_ready_at = unit.boost_ready_at = 999
        while arena.tick < 150:
            commands = player.decide(arena)
            commands.update(recorded_driver(arena, frames, 0))
            arena.step(commands)
    return arena.tanks[1].hp, arena.tanks[3].hp, [tower.hp for tower in arena.towers]


class ExitTests(unittest.TestCase):
    def test_keep_guarding_the_grass_exit(self):
        frames = replay("87eb68dc1e66c0f7d68d3e034c6cd6c3", 6, 8)
        for version in ("v321", "v322"):
            build_native(version)
        for start in (62, 65, 67, 74):
            with self.subTest(start=start):
                old = intercept(frames, "v321", start)
                new = intercept(frames, "v322", start)
                self.assertEqual(old[0], 4)
                self.assertEqual(new[0], 0)
                self.assertGreater(new[1], old[1])
                self.assertEqual(old[2], new[2])


if __name__ == "__main__":
    unittest.main()
