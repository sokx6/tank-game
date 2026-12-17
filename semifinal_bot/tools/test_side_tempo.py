import unittest

from side_tempo import game, lead


def fixture():
    rows = []
    for tick, (red_hp, blue_hp) in enumerate([(300, 300), (284, 300), (225, 225),
                                             (225, 150), (225, 75)]):
        towers = [{"side": 1, "hp": blue_hp}, {"side": 0, "hp": red_hp}]
        rows.append(dict(frame=dict(tick=tick, towers=towers), map=dict(name="test"),
                         names=["\u200bthem", "us"]))
    rows[-1]["frame"]["result"] = {"winner": 0}
    return rows


class SideTempo(unittest.TestCase):
    def test_blue_hits_red_tower_even_when_arrays_are_reversed(self):
        data = fixture()
        data.insert(3, data[2])
        self.assertEqual(game(data, "them"),
                         ("test", "蓝", "负", (1, 2, None, None), (2, 2, 3, 4)))
        self.assertEqual(game(data, "us")[1:3], ("红", "胜"))

    def test_no_hit_and_ties(self):
        self.assertEqual(lead(None, None), "均未到")
        self.assertEqual(lead(14, 14), "同")
        self.assertEqual(lead(14, None), "先")
        self.assertEqual(lead(None, 14), "后")
        self.assertEqual(lead(14, 15), "先")
        self.assertEqual(lead(15, 14), "后")
        rows = fixture()
        rows[-1]["frame"]["result"]["winner"] = None
        self.assertEqual(game(rows, "them")[2], "平")

    def test_no_guessing_sides_or_unfinished_results(self):
        with self.assertRaises(ValueError):
            game(fixture(), "unknown")
        with self.assertRaises(ValueError):
            game(fixture()[:-1], "them")


if __name__ == "__main__":
    unittest.main()
