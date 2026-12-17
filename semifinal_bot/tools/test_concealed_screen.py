"""Short handovers with the runner's real visibility and recorded opponent inputs."""

import json
import unittest
from contextlib import closing

from local_native import NativePlayer, build_native
from replay_race import CACHE, field
from test_hidden_blocker import MATCH as BLOCKED
from test_paired_gate import opening_stats
from test_replay_handover import F5XAHM, handover, restore_record

VERSIONS = ("v364", "v365")
LAKE = "607f705e85089c59f20719e379fd7e3a"


class ConcealedScreenTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in VERSIONS:
            build_native(version)

    def load(self, match, game):
        path = CACHE / f"{match}-{game}.json"
        if not path.is_file():
            self.skipTest(f"Missing replay {path.name}")
        rows = json.loads(path.read_bytes())
        idx = next(i for i in range(10) if field(i).terrain.name == rows[0]["map"]["name"])
        return rows, idx, rows[0]["names"].index("我能做的到此为止")

    def test_wait_for_repeated_contact_before_leaving_the_lane(self):
        rows, idx, side = self.load(LAKE, 6)
        arena, history = field(idx), {}
        with closing(NativePlayer("v364", side)) as old, closing(NativePlayer("v365", side)) as new:
            for row in rows[:151]:
                restore_record(arena, row, history)
                a, b = old.decide(arena)[4], new.decide(arena)[4]
                if arena.tick < 150:
                    self.assertEqual(a, b, arena.tick)
            self.assertFalse(any(t["id"] == 0 for t in arena.frame(side)["tanks"]))
            self.assertGreater(arena.tanks[4].reload, 4)
            self.assertNotEqual((a.x, a.y), (b.x, b.y))

    def test_get_past_the_hidden_scout_while_reloading(self):
        rows, idx, side = self.load(LAKE, 6)
        for start in (146, 151):
            with self.subTest(start=start):
                old, new = [handover(rows, idx, side, 1, start, 225, v, team=True) for v in VERSIONS]
                self.assertEqual(old["hp"], 0)
                self.assertGreater(new["hp"], 0)
                self.assertLess(new["tower"], old["tower"])
                self.assertEqual(new["home"], old["home"])
                self.assertLess(new["max_seconds"], .2)

    def test_keep_existing_grass_exits(self):
        for match, game, cut, end in ((BLOCKED, 4, 122, 160), (F5XAHM, 5, 112, 201)):
            with self.subTest(match=match):
                rows, idx, side = self.load(match, game)
                old, new = [handover(rows, idx, side, 1, cut, end, v, team=True) for v in VERSIONS]
                for key in ("hp", "tower", "home", "shots"):
                    self.assertEqual(new[key], old[key], key)

    def test_distinguish_a_crossing_round_from_a_shot_on_another_lane(self):
        for match, game, crossing in (("ec474c51a4923cb3ca69de513b9636ce", 2, True),
                                      (LAKE, 2, True),
                                      ("e4-be4f56cda0498908b443cddefc3f3912", 6, False),
                                      ("e4-f5eda3690a5b076958f7313da39435c7", 5, False)):
            with self.subTest(match=match):
                rows, _, _ = self.load(match, game)
                old, new = [opening_stats(rows, v) for v in VERSIONS]
                if not crossing:
                    self.assertEqual(new, old)
                    continue
                self.assertLessEqual(new[0], old[0]+1)
                self.assertGreaterEqual(new[1], old[1])
                self.assertLessEqual(new[2], old[2])
                self.assertTrue(new[1] > old[1] or new[2] < old[2])
                self.assertEqual(new[3], old[3])


if __name__ == "__main__":
    unittest.main()
