"""Short, non-adaptive opening probes from BO11 YXRJSS and round four."""

import json
import unittest
from contextlib import closing

from local_native import NativePlayer, build_native
from replay_race import CACHE, field
from test_replay_handover import handover, restore_record


DAILY = "f8dadb8eaff4c1de8ce5f1a78dfd26bd"
FORMAL = "e4-a8ac37dd7a252ebab2de0d374c33b6bf"
VERSIONS = ("v360", "v361")


class CrossingBarrageTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in VERSIONS:
            build_native(version)

    def load(self, match, game):
        path = CACHE / f"{match}-{game}.json"
        if not path.is_file():
            self.skipTest(f"Missing official replay {path.name}")
        rows = json.loads(path.read_bytes())
        side = rows[0]["names"].index("我能做的到此为止")
        index = next(i for i in range(10) if field(i).terrain.name == rows[0]["map"]["name"])
        return rows, index, side

    def compare(self, game, start):
        rows, index, side = self.load(DAILY, game)
        # Track the scout so a heavy knockout cannot truncate the comparison.
        old, new = [handover(rows, index, side, 0, start, 165, version, team=True)
                    for version in VERSIONS]
        self.assertEqual(new["end"], old["end"])
        self.assertEqual(new["home"], old["home"])
        self.assertLess(new["max_seconds"], .2)
        return old, new

    def test_armored_column_on_lower_crossing(self):
        old, new = self.compare(9, 46)
        self.assertIsNone(old["first"])
        self.assertEqual(new["first"], 146)
        self.assertLess(new["tower"], old["tower"])
        self.assertLess(new["heavy"], old["heavy"])

    def test_extra_blast_does_not_delay_first_tower_damage(self):
        for game, start, target in ((6, 50, "scout"), (10, 43, "heavy"), (1, 43, "heavy")):
            with self.subTest(game=game):
                old, new = self.compare(game, start)
                self.assertEqual(new["first"], old["first"])
                self.assertLessEqual(new["tower"], old["tower"])
                self.assertLess(new[target], old[target])

    def test_preserves_other_openings(self):
        for match, game in ((DAILY, 2), (DAILY, 8), (FORMAL, 1), (FORMAL, 3)):
            with self.subTest(match=match, game=game):
                rows, index, side = self.load(match, game)
                arena, fired = field(index), {}
                with closing(NativePlayer("v360", side)) as p, closing(NativePlayer("v361", side)) as q:
                    for row in rows[:59]:
                        restore_record(arena, row, fired)
                        self.assertEqual(p.decide(arena), q.decide(arena), arena.tick)


if __name__ == "__main__":
    unittest.main()
