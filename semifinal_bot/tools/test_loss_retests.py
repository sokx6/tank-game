"""Check that a narrow BO11 win is not reported as the requested goal."""

import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from loss_retests import check_receipt, qualified_opponents, settled_result


class RetestResults(unittest.TestCase):
    def test_six_three_threshold_both_sides(self):
        for side in (0,1):
            for losses in range(7):
                row = dict(id="test",room="test",team_a=80 if side==0 else 34,
                           team_b=34 if side==0 else 80,finished_at=1,winner=side,
                           score_a=6 if side==0 else losses,score_b=losses if side==0 else 6)
                result = settled_result({"match":row},80,1700)
                self.assertEqual(result["passed"],losses<=3)
                row["winner"] = 1-side
                self.assertFalse(settled_result({"match":row},80,1700)["passed"])

    def test_unfinished_unknown_and_unrelated_rejected(self):
        base=dict(id="test",room="test",team_a=80,team_b=34,finished_at=1,
                  winner=0,score_a=6,score_b=0)
        for update in ({"finished_at":None},{"winner":None},{"team_b":999},{"team_a":999},
                       {"games":5},{"games":12},{"games":7,"score_a":5}):
            with self.subTest(update=update), self.assertRaises(ValueError):
                settled_result({"match":dict(base,**update)},80,1700)

    def test_settled_draw_is_recorded_without_passing(self):
        row = dict(id="draw",room="draw",team_a=80,team_b=34,
                   finished_at=1,winner=None,score_a=5,score_b=5)
        result = settled_result({"match":row,"rounds":[{"game":i} for i in range(1,12)]},80,1700)
        self.assertEqual((result["wins"],result["losses"]),(5,5))
        self.assertFalse(result["passed"])

    def test_losses_inside_winning_series_are_authorized(self):
        row = dict(id="partial",room="partial",team_a=80,team_b=65,
                   finished_at=1,winner=0,score_a=6,score_b=2)
        self.assertTrue(settled_result({"match":row},80,1700)["passed"])

    def test_defense_does_not_qualify_candidates(self):
        series = [dict(opponent=65, passed=True, submission=1606),
                  dict(opponent=65, passed=False, submission=1664),
                  dict(opponent=104, passed=True, submission=1664),
                  dict(opponent=104, passed=True, submission=1665)]
        self.assertEqual(qualified_opponents(series), {104})
        self.assertEqual(qualified_opponents(series, defense=True), {65})

    def test_latest_daily_submission_is_classified_by_recorded_role(self):
        series = [dict(opponent=65, passed=True, submission=1836, defense=True),
                  dict(opponent=104, passed=True, submission=1836, defense=False)]
        self.assertEqual(qualified_opponents(series), {104})
        self.assertEqual(qualified_opponents(series, defense=True), {65})

    def test_receipt_blocks_wrong_submission_or_opponent(self):
        with tempfile.TemporaryDirectory() as folder, patch("loss_retests.RECEIPTS", Path(folder)):
            proof = dict(phase="queued", reply={"code": "SAMPLE"}, candidate=1664, defender=107)
            (Path(folder)/"SAMPLE.json").write_text(json.dumps(proof), encoding="utf-8")
            result = dict(room="SAMPLE", opponent=107, submission=1664)
            check_receipt(result)
            for change in (dict(submission=1606), dict(opponent=65), dict(room="../bad")):
                with self.subTest(change=change), self.assertRaises(ValueError):
                    check_receipt(dict(result, **change))


if __name__ == "__main__":
    unittest.main()
