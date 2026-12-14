import unittest

from siege_phases import race, summary


def replay():
    records = []
    for tick, (hp, shield) in enumerate([(300, 0), (268, 0), (225, 3), (225, 2),
                                         (225, 1), (209, 0), (209, 0)]):
        towers = [dict(side=i, hp=hp if i else 300, shield_ticks=shield if i else 0,
                       x=30 if i else 6, y=12) for i in (1, 0)]
        fx = [["explosion", None, 31.125, 12]] if tick == 2 else []
        frame = dict(tick=tick, tanks=[], towers=towers, fx=fx,
                     result=dict(winner=0) if tick == 6 else None)
        records.append(dict(code="TEST", round=1, map=dict(name="A"), frame=frame,
                            names=["red", "blue"], series=dict(names=["blue", "red"])))
    return records


class PhaseTests(unittest.TestCase):
    def test_actual_side_and_lock_tick(self):
        game = replay()
        game.insert(3, game[2])
        red = race(game, 0)
        self.assertEqual(red["team"], "red")
        self.assertEqual(red["first_blast"], 27)
        self.assertEqual(red["phases"][0]["end"], 2)
        self.assertEqual(red["phases"][1]["delay"], 0)
        self.assertEqual(summary([red])["immediate"], 1)
        self.assertIsNone(race(game, 1)["first_blast"])

    def test_never_resumed_and_unfinished_phases(self):
        game = replay()
        for f in game[5:]:
            f["frame"]["towers"][0]["hp"] = 225
        data = summary([race(game, 0)])
        self.assertEqual(data["resumed"], 0)
        self.assertEqual(data["phase_ends"], [2, None, None, None])
        self.assertIsNone(data["unsupported"])

    def test_missing_frame(self):
        game = replay()
        game.pop(3)
        with self.assertRaises(ValueError):
            race(game, 0)


if __name__ == "__main__":
    unittest.main()
