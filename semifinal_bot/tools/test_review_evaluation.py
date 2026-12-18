"""Exercise evaluation selection and side-specific statistics without the website."""

import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import MagicMock, patch

from review_evaluation import main, results, summarize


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

    def test_all_losses_downloads_defeated_games_in_won_series(self):
        losing = dict(opponent="top", opponent_rank=1, outcome="loss", wins=2,
                      losses=6, draws=0, can_watch=True, replay="e5-" + "a"*32,
                      games=list(range(1, 9)))
        narrow_win = dict(opponent="rival", opponent_rank=2, outcome="win", wins=6,
                          losses=4, draws=0, can_watch=True, replay="e5-" + "b"*32,
                          games=list(range(1, 11)))
        clean_win = dict(opponent="other", opponent_rank=3, outcome="win", wins=6,
                         losses=0, draws=0, can_watch=True, replay="e5-" + "c"*32,
                         games=list(range(1, 7)))
        data = {"day": {"rank": 8}, "rows": [losing, narrow_win, clean_win]}
        context = MagicMock()
        context.__enter__.return_value = object()
        with tempfile.TemporaryDirectory() as folder:
            folder = Path(folder)
            argv = ["review_evaluation.py", "--round", "5", "--all-losses"]
            with (patch.object(sys, "argv", argv), patch("review_evaluation.connect",
                    return_value=context), patch("review_evaluation.results",
                    return_value=({"name": "our team", "rank": 8}, {"round": 5, "locked_at": 0}, data)),
                  patch("review_evaluation.CACHE", folder / "review"),
                  patch("review_evaluation.load_game", return_value=[{"frame": {}}]) as load,
                  patch("review_evaluation.summarize", return_value={"map": "arena", "margin": -1,
                       "us": {"locks": []}, "them": {"locks": []}})):
                main()
            self.assertEqual(load.call_count, 18)
            saved = json.loads((folder / "evaluation-reviews/round-5-all-losses.json").read_bytes())
            self.assertEqual([row["opponent"] for row in saved["rows"]], ["top", "rival", "other"])
            self.assertEqual([len(row["review"]) for row in saved["rows"][:2]], [8, 10])
            self.assertNotIn("review", saved["rows"][2])

    def test_loss_modes_are_exclusive_and_reject_unknown_selection(self):
        with patch.object(sys, "argv", ["review_evaluation.py", "--round", "5",
                                       "--all-losses", "--losses"]):
            with self.assertRaises(SystemExit):
                main()


if __name__ == "__main__":
    unittest.main()
