"""Test scout arrival at paired gates without extending the assessment to a match."""

import json
import unittest
from contextlib import closing

from local_native import NativePlayer, build_native
from replay_race import CACHE, field
from test_paired_gate import opening_stats


VERSIONS = ("v363", "v364")


class GateEscortTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in VERSIONS:
            build_native(version)

    def test_scout_within_one_column_of_pair_on_both_sides(self):
        for side in (0, 1):
            with self.subTest(side=side), closing(NativePlayer("v364", side)) as player:
                arena = field(8)
                while arena.tick < 54:
                    arena.step(player.decide(arena))
                scout, runner, heavy = arena.tanks[side*3:side*3+3]
                self.assertTrue(all(panel.hp == 0 for panel in arena.combat.cover))
                self.assertLess(abs(scout.x-runner.x), .5)
                self.assertLess(abs(scout.x-heavy.x), .5)
                self.assertGreater(scout.y-runner.y, .8)
                self.assertGreater(heavy.y-scout.y, .8)
                self.assertEqual((runner.shots, heavy.shots), (2, 1))

    def test_when_the_marker_enters_under_shield(self):
        for match, game in (("356430d65b6c40eb2d099c4e15f15a03", 10),
                            ("607f705e85089c59f20719e379fd7e3a", 2)):
            with self.subTest(match=match):
                path = CACHE / f"{match}-{game}.json"
                if not path.is_file():
                    self.skipTest(f"Missing replay {path.name}")
                rows = json.loads(path.read_bytes())
                old, new = [opening_stats(rows, v) for v in VERSIONS]
                self.assertEqual(new[0], old[0])
                self.assertGreater(new[1], old[1])
                self.assertLess(new[2], old[2])
                self.assertEqual(new[3], old[3])

    def test_damage_through_first_shield_on_other_recorded_openings(self):
        for match, game in (("4884594a432cbc9a5a668fb6807c82e6", 3),
                            ("e4-be4f56cda0498908b443cddefc3f3912", 6),
                            ("e4-945463d7cab7481314d758a208241ec1", 3),
                            ("e4-f5eda3690a5b076958f7313da39435c7", 5),
                            ("e4-b5c5a33947557432ca8e542390e2e814", 2),
                            ("e4-d0c8db5d03db5cb85df7040224751688", 5)):
            with self.subTest(match=match):
                path = CACHE / f"{match}-{game}.json"
                if not path.is_file():
                    self.skipTest(f"Missing replay {path.name}")
                rows = json.loads(path.read_bytes())
                old, new = [opening_stats(rows, v) for v in VERSIONS]
                self.assertGreaterEqual(new[1], old[1])
                self.assertLessEqual(new[2], old[2])
                self.assertGreaterEqual(new[3], old[3])


if __name__ == "__main__":
    unittest.main()
