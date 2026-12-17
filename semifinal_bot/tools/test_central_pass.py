"""Check early passing and unattended outer shots against recorded openings."""

from contextlib import closing
import json
import unittest

from local_native import NativePlayer, build_native
from replay_race import CACHE, field
from test_replay_handover import handover, restore_record


VERSIONS = ("v362", "v363")
U2YUXJ = "356430d65b6c40eb2d099c4e15f15a03"


class CentralPassTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in VERSIONS:
            build_native(version)

    def load(self, match, game):
        path = CACHE / f"{match}-{game}.json"
        if not path.exists():
            self.skipTest(f"Missing official replay {path.name}")
        rows = json.loads(path.read_bytes())
        side = rows[0]["names"].index("我能做的到此为止")
        index = next(i for i in range(10) if field(i).terrain.name == rows[0]["map"]["name"])
        return rows, index, side

    def test_heavies_pass_before_the_entry_is_blocked(self):
        for match, game, start in ((U2YUXJ, 2, 57),
                                   ("bfb2846e56efa12180ff390398bb0d9f", 8, 57),
                                   ("e4-1cc6bf2c6d9805d4be90a2b5875d64aa", 7, 52),
                                   ("e4-a696864fab593e7af5085e7f38d63c0a", 5, 49)):
            with self.subTest(match=match):
                rows, index, side = self.load(match, game)
                old, new = [handover(rows,index,side,0,start,170,v,team=True) for v in VERSIONS]
                self.assertEqual(new["end"], old["end"])
                self.assertLess(new["first"], old["first"])
                self.assertLessEqual(new["tower"], old["tower"])
                self.assertGreaterEqual(new["home"], old["home"])
                self.assertLess(new["max_seconds"], .2)

    def test_three_central_foes_leave_an_outer_tower_lane(self):
        rows, index, side = self.load(U2YUXJ, 3)
        old, new = [handover(rows,index,side,0,49,170,v,team=True) for v in VERSIONS]
        self.assertLess(new["first"], old["first"])
        self.assertLess(new["first"], 125)
        self.assertLess(new["tower"], old["tower"])
        self.assertGreaterEqual(new["home"], old["home"])

    def test_pursued_runner_saves_boost_for_reentry(self):
        rows, index, side = self.load(U2YUXJ, 1)
        arena, fired = field(index), {}
        with closing(NativePlayer("v362", side)) as old, closing(NativePlayer("v363", side)) as new:
            for row in rows[:173]:
                restore_record(arena, row, fired)
                a, b = old.decide(arena), new.decide(arena)
            self.assertTrue(a[1].boost)
            self.assertFalse(b[1].boost)
            self.assertEqual(arena.tanks[1].hp, 4)

    def test_last_double_arrives_before_the_game_is_over(self):
        rows, index, side = self.load(U2YUXJ, 11)
        old, new = [handover(rows,index,side,1,326,343,v,team=True) for v in VERSIONS]
        self.assertEqual(old["shots"], [332, 335])
        self.assertEqual(new["shots"], [331, 334])
        self.assertEqual(old["tower"], 7)
        self.assertEqual(new["tower"], 0)
        self.assertEqual(new["home"], old["home"])

    def test_support_an_assault_already_fighting_in_the_pass(self):
        rows, index, side = self.load("4884594a432cbc9a5a668fb6807c82e6", 8)
        arena, fired = field(index), {}
        with closing(NativePlayer("v362", side)) as old, closing(NativePlayer("v363", side)) as new:
            for row in rows[:81]:
                restore_record(arena, row, fired)
                self.assertEqual(old.decide(arena), new.decide(arena), arena.tick)


if __name__ == "__main__":
    unittest.main()
