"""Probe the outside approach against short, non-adaptive opening recordings."""

import json
import unittest
from contextlib import closing

from local_native import NativePlayer, build_native
from replay_race import CACHE, field, frames_of, recorded_driver
from test_burst_followup import opening


def opening_probe(records, version, end=165):
    side = records[0]["names"].index("我能做的到此为止")
    index = next(i for i in range(10) if field(i).terrain.name == records[0]["map"]["name"])
    arena = field(index)
    frames = frames_of(records)
    runner = arena.tanks[side*3+1]
    outside = False
    with closing(NativePlayer(version, side)) as player:
        while arena.tick < end and not arena.result:
            commands = player.decide(arena)
            commands.update(recorded_driver(arena, frames, 1-side))
            arena.step(commands)
            if 20 < runner.x < 24 and runner.y > 18.38:
                outside = True
        return (arena.towers[side].hp, arena.towers[1-side].hp, runner.hp,
                outside, max(player.times[1:]))


class OuterGrassTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v359", "v360"):
            build_native(version)

    def test_four_different_openings(self):
        for match, game, attack_faster in (
            ("e4-a696864fab593e7af5085e7f38d63c0a", 9, True),
            ("e4-ddef78c857f6e4c5ec6581f44483266d", 9, False),
            ("e4-b5c5a33947557432ca8e542390e2e814", 7, False),
            ("e4-f5eda3690a5b076958f7313da39435c7", 8, True),
        ):
            with self.subTest(match=match, game=game):
                path = CACHE / f"{match}-{game}.json"
                if not path.is_file():
                    self.skipTest(f"Missing official replay {path.name}")
                records = json.loads(path.read_bytes())
                old, new = (opening_probe(records, v) for v in ("v359", "v360"))
                self.assertTrue(new[3])
                self.assertLess(new[4], .2)
                self.assertGreater(new[2], old[2])
                self.assertGreaterEqual(new[0], old[0])
                self.assertLessEqual(new[1], old[1])
                if attack_faster:
                    self.assertLess(new[1], old[1])
                else:
                    self.assertGreater(new[0], old[0])

    def test_red_and_gate_openings_unchanged(self):
        for index in (4, 8):
            with self.subTest(map=index):
                self.assertEqual(opening("v359", index), opening("v360", index))

    def test_upper_bridge_keeps_assault_alive_and_tower_output(self):
        for match, game in (
            ("bfb2846e56efa12180ff390398bb0d9f", 5),
            ("324118ccf4506691887dbe3f2dcb73de", 10),
        ):
            with self.subTest(match=match, game=game):
                path = CACHE / f"{match}-{game}.json"
                if not path.is_file():
                    self.skipTest(f"Missing official replay {path.name}")
                records = json.loads(path.read_bytes())
                old, new = (opening_probe(records, v) for v in ("v359", "v360"))
                self.assertLess(new[4], .2)
                self.assertGreater(new[2], old[2])
                self.assertGreaterEqual(new[0], old[0])
                self.assertLess(new[1], old[1])


if __name__ == "__main__":
    unittest.main()
