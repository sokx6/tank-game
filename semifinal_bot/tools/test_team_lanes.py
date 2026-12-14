"""Offline opening selection and replay sampling checks."""

import unittest

from replay_lane_check import opening
from search_team_lanes import ROLES, select


class SelectionTests(unittest.TestCase):
    def test_alternative_must_improve_points_and_margin(self):
        options = {(0, 0): [dict(map="field", source=k) for k in ("old", "native")]}
        def winner(scores, margin):
            games = [dict(index=0, side=0, choice=i, margin=margin if i else 10, score=v)
                     for i, row in enumerate([[1, 0, 0], scores]) for v in row]
            return select(games, options)[0]
        self.assertEqual(winner([1, 1, 1], 30), {})
        self.assertEqual(winner([1, 1, 0], 30)["field", 0]["source"], "old")
        self.assertEqual(winner([1, 1, 1], 9)["field", 0]["source"], "old")

    def test_sample_only_selected_side_and_reject_deaths(self):
        frames = [dict(map={"name": "field"}, frame=dict(tick=i, tanks=[
            dict(side=s, role=role, x=i, y=s, hp=100) for role in ROLES for s in [0, 1]]))
                  for i in range(97)]
        self.assertEqual(opening(frames, 1)["paths"]["assault"], [[i, 1] for i in range(0, 97, 3)])
        frames[21]["frame"]["tanks"][1]["hp"] = 0
        self.assertIsNone(opening(frames, 1))
        self.assertIsNotNone(opening(frames, 0))
        frames[21]["frame"]["tick"] = 22
        self.assertIsNone(opening(frames, 0))


if __name__ == "__main__":
    unittest.main()
