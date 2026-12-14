import unittest
from unittest.mock import Mock, patch

from learn_openings import revise, route_history, track_record, traffic_cost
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

    def test_five_recent_losses_outweigh_earlier_win(self):
        board = snapshot()
        own, other = board["rows"]
        other["name"] = "opponent"
        history = [dict(opponent="opponent", kind="ranked", finished_at=i,
                        score=[6, 5] if i == 0 else [5, 6], result="win" if i == 0 else "loss")
                   for i in range(6)]
        self.assertEqual(options(board, history, own), [])
        history.append(dict(history[0], finished_at=7))
        self.assertEqual(options(board, history, own), [other])

    def test_failed_side_only(self):
        def row(x):
            return {"map": "board", "side": 0,
                    "paths": {role: [[x, y]] * 33 for y, role in enumerate(("scout", "assault", "heavy"))},
                    "source": str(x), "assault": 84, "heavy": 90, "hits": 4, "health": {"assault": 100},
                    "score": 40, "first": 88, "lock": 108}
        old = {("board", 0): row(0), ("board", 1): row(0)}
        stats = {"tower_fires": [2, 0, 5], "deaths": [0, 1, 0]}
        games = [dict(map="board", color="red", margin=-20, us=stats, them=stats),
                 dict(map="board", color="blue", margin=15, us=stats, them=stats)]
        changed, diff = revise({("board", 0): [row(0), row(1), row(4)]}, old, games, set())
        self.assertEqual(len(diff), 1)
        self.assertEqual(changed["board", 0]["source"], "4")
        self.assertEqual(changed["board", 1], old["board", 1])
        available = {k: [row(4)] for k in old}
        games[1]["margin"] = 0
        changed, diff = revise(available, old, games, set(), limit=2)
        self.assertEqual(changed["board", 1], old["board", 1])
        games[1]["margin"] = -85
        changed, diff = revise(available, old, games, set(), limit=1)
        self.assertEqual([change["key"] for change in diff], [("board", 1)])
        self.assertEqual(changed["board", 0], old["board", 0])

    def test_opposing_scout_crosses_one_lane(self):
        def lane(scout, assault):
            return {"paths": {"assault": [[1, assault]] * 33, "heavy": [[1, 10]] * 33,
                              "scout": [[1, scout]] * 33}, "lock": 110, "assault": 78, "heavy": 90}
        rivals = [lane(2, 5)]
        self.assertLess(traffic_cost(lane(5, 8), rivals), traffic_cost(lane(5, 2), rivals))
        self.assertEqual(traffic_cost(lane(5, 2), []), 0)

    def test_own_mirrored_wins_do_not_count_opposing_route(self):
        def row(game, original_side, x):
            return dict(source=game, origin_side=original_side, side=1,
                        paths={"heavy": [[x, 0]] * 33})
        first = row("one", 0, 7)
        other = row("one", 1, 1)
        rows = [first, other, row("two", 0, 7), row("three", 1, 7)]
        outcomes = {("one", 0): (23, 75), ("two", 0): (23, 75), ("three", 1): (24, -15)}
        history = route_history(rows, outcomes)
        self.assertEqual(len(history), 3)
        self.assertAlmostEqual(track_record(first, "heavy", history), .8)
        self.assertEqual(track_record(other, "heavy", history), 0)


if __name__ == "__main__":
    unittest.main()
