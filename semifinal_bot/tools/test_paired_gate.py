"""Targeted paired-gate checks using the example engine and recorded controls."""

import json
import unittest
from contextlib import closing

from local_native import NativePlayer, build_native
from replay_race import CACHE, field, frames_of, recorded_driver
from test_burst_followup import opening


def opening_stats(rows, version):
    side = rows[0]["names"].index("我能做的到此为止")
    arena, frames = field(8), frames_of(rows)
    assert arena.terrain.name == rows[0]["map"]["name"]
    tower = arena.towers[1-side]
    first = None
    with closing(NativePlayer(version, side)) as player:
        while arena.tick < 156 and not arena.result:
            commands = player.decide(arena)
            commands.update(recorded_driver(arena, frames, 1-side))
            arena.step(commands)
            if first is None and tower.hp < 300:
                first = arena.tick
    return first, arena.tanks[side * 3 + 1].hp, tower.hp, arena.towers[side].hp


class PairedGateTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v361", "v362"):
            build_native(version)

    def test_both_sides_open_near_then_far_without_second_mortar(self):
        for side in (0, 1):
            with self.subTest(side=side), closing(NativePlayer("v362", side)) as player:
                arena = field(8)
                changes, fire = [], []
                while arena.tick < 40:
                    panels = arena.combat.cover
                    before = [panel.hp for panel in panels]
                    arena.step(player.decide(arena))
                    for i, panel in enumerate(panels):
                        if before[i] != panel.hp:
                            changes.append((i, panel.hp))
                    fire.extend(t.role for t in arena.tanks if t.side == side and t.fired)
                self.assertEqual(changes, [(side, 24), (side, 0), (1-side, 0)])
                self.assertEqual(fire, ["assault", "assault", "heavy"])

    def test_short_replay_windows(self):
        for match, game in (("4884594a432cbc9a5a668fb6807c82e6", 3),
                            ("e4-be4f56cda0498908b443cddefc3f3912", 6),
                            ("e4-945463d7cab7481314d758a208241ec1", 3),
                            ("e4-f5eda3690a5b076958f7313da39435c7", 5),
                            ("e4-b5c5a33947557432ca8e542390e2e814", 2)):
            with self.subTest(match=match, game=game):
                path = CACHE / f"{match}-{game}.json"
                if not path.is_file():
                    self.skipTest(f"Missing replay {path.name}")
                rows = json.loads(path.read_bytes())
                old, new = [opening_stats(rows, v) for v in ("v361", "v362")]
                self.assertLess(new[0], old[0])
                self.assertGreater(new[1], old[1])
                self.assertLessEqual(new[2], old[2])
                self.assertGreaterEqual(new[3], old[3])

    def test_other_openings_unchanged(self):
        for index in (0, 2, 9):
            with self.subTest(index=index):
                self.assertEqual(opening("v361", index), opening("v362", index))


if __name__ == "__main__":
    unittest.main()
