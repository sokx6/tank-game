"""Exercise evaluation selection and side-specific statistics without the website."""

import unittest
from unittest.mock import patch

from review_evaluation import results, summarize


def observation(tick, hp=100, winner=None):
    units = [
        {"side": 0, "role": "scout", "id": 0, "hp": 150, "x": 0, "y": 0},
        {"side": 1, "role": "assault", "id": 4, "hp": hp, "x": 1, "y": 0},
    ]
    return {"names": ["red", "blue"], "map": {"name": "arena"},
            "frame": {"tick": tick, "tanks": units, "fx": [],
                      "towers": [{"hp": 0}, {"hp": 43}],
                      "result": {"winner": winner, "tower_hp": [0, 43]}}}


class EvaluationTests(unittest.TestCase):
    def test_team_and_opponent_are_swapped_with_sides(self):
        records = [observation(0), observation(1), observation(1),
                   observation(2, 0), observation(190), observation(191, winner=1)]
        blue, red = (summarize(records, name) for name in ("blue", "red"))
        self.assertEqual((blue["outcome"], blue["margin"]), ("win", 43))
        self.assertEqual((red["outcome"], red["margin"]), ("loss", -43))
        self.assertEqual(blue["us"], red["them"])
        self.assertEqual(blue["us"]["contact_ticks"], 2)
        self.assertEqual(blue["them"]["contact_ticks"], 0)
        self.assertEqual(blue["us"]["roles"]["assault"]["deaths"], 1)

    def test_draw_and_outside_contact_range(self):
        record = observation(50, winner=-1)
        record["frame"]["tanks"][1]["x"] = 1.36
        record["frame"]["result"]["tower_hp"] = [42, 42]
        data = summarize([record], "blue")
        self.assertEqual((data["outcome"], data["margin"]), ("draw", 0))
        self.assertEqual(data["us"]["contact_ticks"], 0)

    @patch("review_evaluation.get_json")
    def test_latest_published_round_with_our_result(self, get):
        row = {"name": "blue", "account": "sample", "days": {"1": {}, "3": {}}}
        board = {"rows": [row], "rounds": [
            {"round": 4, "state": "pending"}, {"round": 2, "state": "completed"},
            {"round": 3, "state": "completed"}, {"round": 1, "state": "completed"}]}
        get.side_effect = [board, {"name": "blue"}, {"rows": []}]
        team, info, _ = results(None)
        self.assertEqual(team, row)
        self.assertEqual(info["round"], 3)
        get.assert_called_with(None, "/api/team/semifinal/evaluation/3/results?account=sample")
        for unavailable in (2, 4):
            get.side_effect = [board, {"name": "blue"}]
            with self.assertRaises(ValueError):
                results(None, unavailable)


if __name__ == "__main__":
    unittest.main()
