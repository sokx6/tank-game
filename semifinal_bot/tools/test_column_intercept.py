"""Focused replay probes for early scout interception and tower opportunity.

Only our scout changes control. Other vehicles approximately follow the
recording, so these tests cannot establish an online win rate.
"""

import json
import unittest

from local_native import build_native
from replay_race import CACHE, field
from test_burst_followup import opening
from test_replay_handover import handover


DAILY = "4ccfd49a028513f878bd8ff436904354"
FORMAL = "e4-b5c5a33947557432ca8e542390e2e814"


class ColumnInterceptTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v358", "v359"):
            build_native(version)

    def compare(self, match, game, start):
        path = CACHE / f"{match}-{game}.json"
        if not path.is_file():
            self.skipTest(f"Missing official replay {path.name}")
        records = json.loads(path.read_bytes())
        side = records[0]["names"].index("我能做的到此为止")
        index = next(i for i in range(10)
                     if field(i).terrain.name == records[0]["map"]["name"])
        values = [handover(records, index, side, 0, start, 144, version)
                  for version in ("v358", "v359")]
        self.assertLess(values[1]["max_seconds"], .2)
        return values

    def test_column_is_met_before_it_reaches_home(self):
        old, new = self.compare(DAILY, 3, 55)
        self.assertEqual(new["tower"], old["tower"])
        self.assertGreater(new["home"], old["home"])
        self.assertLess(new["assault"], old["assault"])

    def test_tower_lane_around_bend_is_preserved(self):
        old, new = self.compare(FORMAL, 6, 55)
        for key in ("tower", "home", "hp", "shots", "first"):
            self.assertEqual(new[key], old[key], key)

    def test_second_crossing_retains_tower_output(self):
        old, new = self.compare(DAILY, 9, 43)
        self.assertEqual(new["tower"], old["tower"])
        self.assertGreater(new["home"], old["home"])
        self.assertGreater(new["hp"], old["hp"])
        self.assertLess(new["assault"], old["assault"])

    def test_tower_and_gate_openings_are_preserved(self):
        for index in (0, 8):
            with self.subTest(map=index):
                self.assertEqual(opening("v358", index), opening("v359", index))


if __name__ == "__main__":
    unittest.main()
