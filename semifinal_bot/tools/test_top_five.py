import unittest
from unittest.mock import Mock, patch

from learn_openings import revise, traffic_cost
from test_ranked_guard import snapshot
from top_five import options, step


class TopFiveTests(unittest.TestCase):
    def test_rank_and_history(self):
        board = snapshot()
        own, other = board["rows"]
        other["name"] = "opponent"
        past = [{"opponent": "opponent", "kind": "ranked", "score": [4, 6], "result": "loss"}]
        self.assertEqual(options(board, past, own), [other])
        other["rank"] = 6
        self.assertEqual(options(board, past, own), [])
        other["rank"] = 1
        past[0]["score"] = [0, 6]
        self.assertEqual(options(board, past, own), [])

    @patch("top_five.get_json")
    def test_stops_after_entering_top_five(self, get):
        board = snapshot()
        board["rows"][0].update(rank=5, rating=1800)
        session = Mock()
        get.side_effect = [{"rows": []}, board]
        self.assertIsNone(step(session, {"room": None, "team": 80}))
        session.post.assert_not_called()

    def test_failed_side_only(self):
        def row(x):
            return {"map": "board", "side": 0, "paths": {"assault": [[x, 0]] * 33},
                    "source": str(x), "assault": 1, "hits": 4, "health": {"assault": 100},
                    "score": 40, "first": 88, "lock": 108}
        old = {("board", 0): row(0), ("board", 1): row(0)}
        stats = {"tower_fires": [2, 0, 5], "deaths": [0, 1, 0]}
        games = [dict(map="board", color="red", margin=-20, us=stats, them=stats),
                 dict(map="board", color="blue", margin=15, us=stats, them=stats)]
        changed, diff = revise({("board", 0): [row(0), row(1), row(4)]}, old, games, set())
        self.assertEqual(len(diff), 1)
        self.assertEqual(changed["board", 0]["source"], "4")
        self.assertEqual(changed["board", 1], old["board", 1])

    def test_opposing_scout_crosses_one_lane(self):
        def lane(scout, assault):
            return {"paths": {"assault": [[1, assault]] * 33, "heavy": [[1, 10]] * 33,
                              "scout": [[1, scout]] * 33}, "lock": 110, "assault": 78, "heavy": 90}
        rivals = [lane(2, 5)]
        self.assertLess(traffic_cost(lane(5, 8), rivals), traffic_cost(lane(5, 2), rivals))
        self.assertEqual(traffic_cost(lane(5, 2), []), 0)


if __name__ == "__main__":
    unittest.main()
