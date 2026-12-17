import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import Mock, patch

from learn_openings import revise, route_history, track_record, traffic_cost
from test_ranked_guard import snapshot
from site_ops import DEFENSE_SUBMISSION
from top_five import options, pending_review, series_history, step


class TopFiveTests(unittest.TestCase):
    @patch("top_five.publish", return_value=True)
    @patch("top_five.save")
    @patch("top_five.review")
    @patch("top_five.get_json")
    def test_track_offline_matches_before_publishing_review(self, get, review, save, publish):
        board = snapshot()
        board["rows"][0].update(rating=1590)
        st = dict(room=None, team=80, reviewed=3, version="v216", submission=1186,
                  candidate="v217", locked_versions={"first": dict(version="v215", submission=1135)})
        games = [dict(kind="ranked", room=r, finished_at=t)
                 for r, t in (("first", 4), ("second", 5), ("done", 3))]
        get.side_effect = [{"rows": games}, board]
        session = Mock()
        self.assertEqual(step(session, st), 0)
        self.assertEqual(st["reviewed"], 3)
        self.assertEqual(st["locked_versions"], {
            "first": dict(version="v215", submission=1135),
            "second": dict(version="v350", submission=DEFENSE_SUBMISSION)})
        save.assert_called_once()
        publish.assert_called_once_with(session, st)
        review.assert_not_called()
        session.post.assert_not_called()

    @patch("top_five.publish", return_value=True)
    @patch("top_five.save")
    @patch("top_five.get_json")
    def test_playing_and_older_offline_series_keep_their_builds(self, get, save, publish):
        board = snapshot()
        board["rows"][0].update(rating=1592)
        current = board["challenge"]["current"] = dict(code="live", status="queued")
        st = dict(room=None, team=80, reviewed=3, version="v217", submission=1187,
                  candidate="v218", locked_versions={"old": dict(version="v215", submission=1135)})
        results = [dict(kind="ranked", room="old", finished_at=4)]
        get.side_effect = [{"rows": results}, board] * 2
        session = Mock()
        self.assertEqual(step(session, st), 15)
        publish.assert_not_called()
        current["status"] = "playing"
        self.assertEqual(step(session, st), 0)
        self.assertEqual(st["incoming"], "live")
        self.assertEqual(st["locked_versions"]["live"]["submission"], DEFENSE_SUBMISSION)
        self.assertEqual(st["locked_versions"]["old"]["submission"], 1135)
        self.assertEqual(st["reviewed"], 3)
        save.assert_called_once()
        publish.assert_called_once_with(session, st, playing="live")
        session.post.assert_not_called()

    @patch("top_five.publish")
    @patch("top_five.save")
    @patch("top_five.log")
    @patch("top_five.get_json")
    def test_next_daily_version_waits_for_started_incoming_series(self, get, log, save, publish):
        board = snapshot()
        board["rows"][0].update(rating=1590)
        room = board["challenge"]["current"] = {"code": "other", "status": "queued"}
        st = dict(room=None, team=80, reviewed=3, version="v211", submission=1116,
                  candidate="v213")
        get.side_effect = [{"rows": []}, board]*2
        session = Mock()
        self.assertEqual(step(session, st), 30)
        publish.assert_not_called()
        room["status"] = "playing"
        self.assertEqual(step(session, st), 30)
        self.assertEqual(st["locked_versions"]["other"], dict(version="v350", submission=DEFENSE_SUBMISSION))
        save.assert_called_once()
        publish.assert_called_once_with(session, st, playing="other")
        session.post.assert_not_called()

    @patch("top_five.replay_candidate", return_value="v216")
    @patch("top_five.show", return_value=[])
    @patch("top_five.review", return_value={"rounds": [{"red": {}, "blue": {}}]})
    @patch("top_five.save")
    @patch("top_five.log")
    @patch("top_five.get_json")
    def test_review_uses_locked_version_and_updates_current_source(self, get, log, save, review, show, pick):
        board = snapshot()
        board["rows"][0].update(rating=1600)
        st = dict(room=None, team=80, reviewed=3, version="v215", submission=1120,
                  phase_review=True, incoming="other",
                  locked_versions={"other": dict(version="v211", submission=1116)})
        game = dict(room="other", id="a"*32, kind="ranked", opponent="rival",
                    finished_at=4, result="win", score=[6, 4])
        get.side_effect = [{"rows":[game]}, board]
        self.assertEqual(step(Mock(), st), 0)
        self.assertEqual(log.call_args.kwargs["version"], "v211")
        self.assertEqual(log.call_args.kwargs["submission"], 1116)
        self.assertEqual(pick.call_args.args[0], "v215")
        self.assertEqual(st["candidate"], "v216")
        self.assertEqual(st["locked_versions"], {})

    def test_tied_rounds_use_the_organizers_damage_tiebreak(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            game = dict(id="b"*32, team_a=34, team_b=80, name_a="one", name_b="two",
                        score_a=5, score_b=5, games=11, finished_at=1, kind="ranked")
            path = root/(game["id"]+".json")
            for winner, expected in ((0, "loss"), (1, "win"), (-1, "draw")):
                game.update(winner=winner, reason="damage" if winner >= 0 else "draw")
                path.write_text(json.dumps({"match": game}))
                self.assertEqual(series_history([], 80, [root])[0]["result"], expected)
                opposite = {"loss": "win", "win": "loss", "draw": "draw"}
                self.assertEqual(series_history([], 34, [root])[0]["result"], opposite[expected])

    def test_match_history_deduplicates_and_uses_our_side(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            game = dict(id="a"*32, team_a=34, team_b=80, name_a="red", name_b="blue",
                        score_a=6, score_b=5, games=11, finished_at=1, kind="ranked")
            path = root/(game["id"]+".json")
            path.write_text(json.dumps({"match": game}))
            rows = series_history([], 80, [root, root])
            self.assertEqual(len(rows), 1)
            self.assertEqual((rows[0]["score"], rows[0]["opponent_id"]), ([5, 6], 34))
            self.assertEqual(series_history(rows, 80, [root]), rows)
            self.assertEqual(series_history([], 1, [root]), [])
            game["kind"] = "practice"
            path.write_text(json.dumps({"match": game}))
            self.assertEqual(series_history([], 80, [root]), [])

    @patch("top_five.activated")
    @patch("top_five.log")
    @patch("top_five.get_json")
    def test_new_quota_rechecks_version_and_preserves_cap(self, get, log, active):
        board = snapshot()
        board["rows"][0].update(rating=1600)
        board["challenge"]["quota"].update(resets_at=20)
        st = dict(reviewed=1, room=None, team=80, submission=900, official=[878], reset=10,
                  across_reset=True, max_new=5, count=2)
        get.side_effect = [{"rows": []}, board]
        active.return_value = ({"id": DEFENSE_SUBMISSION}, [])
        session = Mock()
        self.assertEqual(step(session, st), 0)
        self.assertEqual((st["reset"],st["count"],st["max_new"]), (20, 2, 5))
        active.assert_called_once_with(session, [878])
        session.post.assert_not_called()

    def test_review_backlog_in_settlement_order(self):
        results = [dict(room=r, finished_at=i) for i, r in [(3, "new"), (1, "old"), (2, "first")]]
        st = dict(reviewed=1, room=None, incoming="new")
        self.assertEqual(pending_review(results, st)["room"], "first")
        st.update(reviewed=2)
        self.assertEqual(pending_review(results, st)["room"], "new")
        st.update(reviewed=3)
        self.assertIsNone(pending_review(results, st))

    @patch("top_five.review", return_value={"rounds": []})
    @patch("top_five.log")
    @patch("top_five.get_json")
    def test_new_challenge_does_not_skip_a_finished_room(self, get, log, review):
        board = snapshot()
        board["rows"][0].update(rating=1600)
        board["challenge"]["current"] = {"code": "new"}
        result = dict(kind="ranked", room="done", finished_at=2, result="win", id="abc")
        get.side_effect = [{"rows": [result]}, board]
        st = dict(reviewed=1, room=None, team=80)
        session = Mock()
        self.assertEqual(step(session, st), 30)
        review.assert_called_once_with(session, "abc")
        session.post.assert_not_called()
        self.assertEqual(st["reviewed"], 1)

    @patch("top_five.log")
    @patch("top_five.get_json")
    def test_wait_for_incoming_match_to_appear_in_history(self, get, log):
        board = snapshot()
        board["rows"][0].update(rating=1600)
        st = dict(reviewed=1, room=None, team=80)
        session = Mock()
        board["challenge"]["current"] = {"code": "new"}
        get.side_effect = [{"rows": []}, board]
        self.assertEqual(step(session, st), 30)
        board["challenge"]["current"] = None
        get.side_effect = [{"rows": []}, board]
        self.assertEqual(step(session, st), 20)
        session.post.assert_not_called()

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

    @patch("top_five.get_json")
    def test_first_place_stops_before_publish(self, get):
        board = snapshot(2)
        board["rows"][0].update(rank=1, rating=2000)
        get.side_effect = [{"rows": []}, board]
        session = Mock()
        st = dict(room=None, team=80, goal_rank=1, candidate="v275")
        self.assertIsNone(step(session, st))
        session.put.assert_not_called()
        session.post.assert_not_called()

    @patch("top_five.log")
    @patch("top_five.start_ranked")
    @patch("top_five.activated", return_value=({"id": DEFENSE_SUBMISSION}, []))
    @patch("top_five.series_history")
    @patch("top_five.get_json")
    def test_explicit_first_place_goal_reaches_final_rank_check(self, get, history, active, start, log):
        board = snapshot(1)
        own, rival = board["rows"]
        own.update(rank=2, rating=1950)
        rival.update(name="rival")
        board["challenge"]["quota"].update(resets_at=20)
        get.side_effect = [{"rows": []}, board]
        history.return_value = [dict(kind="ranked", result="win", score=[6, 4], opponent="rival")]
        reply = Mock(status_code=200)
        reply.json.return_value = {"code": "room"}
        start.return_value = reply, own, rival
        st = dict(room=None, team=80, version="v274", submission=1228, official=[1116],
                  goal_rank=1, count=0, max_new=1, reset=20)
        session = Mock()
        with tempfile.TemporaryDirectory() as tmp, patch("top_five.CONTROL", Path(tmp)):
            self.assertEqual(step(session, st), 25)
        start.assert_called_once_with(session, 1228, 34, goal_rank=1)
        self.assertEqual((st["count"], st["room"]), (1, "room"))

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

    def test_reconsider_a_close_loss_only_after_new_wins_across_teams(self):
        board = snapshot(1)
        own, rival = board["rows"]
        own["rank"], rival["name"] = 4, "rival"
        old = [dict(opponent="rival", kind="ranked", finished_at=i, result="loss",
                    score=[4 if i == 5 else 1, 6]) for i in range(1, 6)]
        run = [dict(opponent=name, kind="ranked", finished_at=6+i,
                    result="win", score=[6, 2]) for i, name in enumerate("abca")]
        self.assertFalse(options(board, old + run[:-1], own, goal_rank=1))
        self.assertFalse(options(board, old + [dict(m, opponent="a") for m in run], own, goal_rank=1))
        self.assertEqual(options(board, old + run, own, goal_rank=1), [rival])
        self.assertFalse(options(board, old + run + [dict(old[-1], finished_at=11)], own, goal_rank=1))
        old[-1]["score"] = [1, 6]
        self.assertFalse(options(board, old + run, own, goal_rank=1))

    def test_one_round_loss_requires_a_prior_win_and_new_positive_form(self):
        board = snapshot(3)
        own, rival = board["rows"]
        own["rank"], rival["name"] = 5, "close"
        history = [dict(opponent="close", kind="ranked", finished_at=i,
                        result="win" if i == 0 else "loss", score=s)
                   for i, s in enumerate(([6, 5], [3, 6], [3, 6], [4, 6], [3, 6], [5, 6]))]
        later = [dict(opponent=name, kind="ranked", result="win", score=[6, 2],
                      finished_at=i+6) for i, name in enumerate(("a", "b"))]
        self.assertFalse(options(board, history + later[:1], own, goal_rank=1))
        self.assertFalse(options(board, history[1:] + later, own, goal_rank=1))
        self.assertFalse(options(board, history + later + [dict(later[1], finished_at=9)],
                                 own, goal_rank=1))
        self.assertEqual(options(board, history + later, own, goal_rank=1), [rival])
        self.assertFalse(options(board, history + later, own))
        self.assertFalse(options(board, history + later + [dict(history[-1], finished_at=9)],
                                 own, goal_rank=1))
        for m in later:
            m["score"] = [6, 5]
        recent_loss = dict(opponent="c", kind="ranked", result="loss",
                           score=[0, 6], finished_at=5.5)
        self.assertFalse(options(board, history + later + [recent_loss], own, goal_rank=1))

    def test_long_record_retest_expires_at_next_loss(self):
        board = snapshot(4)
        own, rival = board["rows"]
        rival["name"] = "rival"
        past = [dict(opponent="rival", kind="ranked", finished_at=i+1,
                     result="win" if i < 6 else "loss", score=[6, 2] if i < 6 else [0, 6])
                for i in range(10)]
        run = [dict(opponent=n, kind="ranked", finished_at=i+11, result="win", score=[6, 3])
               for i, n in enumerate("aabaa")]
        self.assertFalse(options(board, past + run[:-1], own, goal_rank=1))
        self.assertFalse(options(board, past[1:] + run, own, goal_rank=1))
        self.assertFalse(options(board, past + [dict(m, opponent="a") for m in run], own, goal_rank=1))
        self.assertFalse(options(board, past + run, own))
        self.assertEqual(options(board, past + run, own, goal_rank=1), [rival])
        self.assertFalse(options(board, past + run + [dict(past[-1], finished_at=17)], own, goal_rank=1))
        board["challenge"]["locked"] = [34]
        self.assertFalse(options(board, past + run, own, goal_rank=1))

    def test_retest_keeps_locks_and_prioritizes_recent_winners(self):
        board = snapshot(4)
        own, rival = board["rows"]
        rival["name"] = "rival"
        past = [dict(opponent="rival", kind="ranked", finished_at=i+1,
                     result="win" if i < 4 else "loss", score=[6, 2] if i < 4 else [1, 6])
                for i in range(6)]
        past.extend(dict(opponent=n, kind="ranked", finished_at=i+7,
                         result="win", score=[6, 2]) for i, n in enumerate("abca"))
        self.assertFalse(options(board, past, own))
        self.assertEqual(options(board, past, own, goal_rank=1), [rival])
        board["challenge"]["locked"] = [34]
        self.assertFalse(options(board, past, own, goal_rank=1))
        board["challenge"]["locked"] = []
        board["challenge"]["ready"].append(50)
        board["rows"].append(dict(team_id=50, rank=3, name="a"))
        self.assertEqual(options(board, past, own, goal_rank=1), [board["rows"][-1]])

    def test_prefer_recent_win_over_unproven_rematch_during_cooldown(self):
        board = snapshot()
        own, other = board["rows"]
        other["name"] = "close"
        proven = dict(team_id=47, rank=4, name="proven")
        board["rows"].append(proven)
        state = board["challenge"]
        state["ready"].append(47)
        history = [dict(opponent="close", kind="ranked", score=[5, 6], result="loss"),
                   dict(opponent="proven", kind="ranked", score=[6, 2], result="win")]
        self.assertEqual(options(board, history, own), [proven])
        state["locked"] = [47]
        self.assertEqual(options(board, history, own), [])
        state["locked"] = []
        state["quota"]["opponents"]["47"] = 55
        self.assertEqual(options(board, history, own), [])
        state["quota"]["pairs"]["47"] = 10
        self.assertEqual(options(board, history, own), [other])
        state["quota"]["pairs"].clear()
        proven["rank"] = 6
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
