"""Exercise challenge eligibility without logging in or submitting a request."""

import unittest
from unittest.mock import Mock, patch

import requests

from site_ops import BASE, STANDINGS, SUBMISSIONS, ChallengeBlocked, check_challenge, connect, start_ranked


def snapshot(rank=5):
    return {"rows": [{"team_id": 80, "rank": 22}, {"team_id": 34, "rank": rank}],
            "challenge": {"current": None, "locked": [], "ready": [80, 34], "enabled": True,
                          "quota": {"used": 0, "limit": 100, "pairs": {}, "pair_limit": 10,
                                    "cooldown": 0, "opponents": {}}}}


class RankedGuardTests(unittest.TestCase):
    @patch("site_ops.Path.read_text", return_value="账号：sample\n密码：sample")
    @patch("site_ops.time.sleep")
    @patch("site_ops.requests.Session")
    def test_gateway_retry_is_limited_to_login(self, factory, sleep, _read):
        failed, recovered = Mock(), Mock()
        factory.side_effect = [failed, recovered]
        failed.post.return_value.raise_for_status.side_effect = requests.HTTPError(
            response=Mock(status_code=503))
        recovered.post.return_value.json.return_value = {"token": "test"}
        recovered.headers = {}
        self.assertIs(connect(), recovered)
        self.assertEqual(recovered.headers["Authorization"], "Bearer test")
        failed.close.assert_called_once()
        sleep.assert_called_once_with(10)
        for session in (failed, recovered):
            self.assertEqual(session.post.call_count, 1)
            self.assertEqual(session.post.call_args.args, (BASE + "/api/login",))

    @patch("site_ops.Path.read_text", return_value="账号：sample\n密码：sample")
    @patch("site_ops.time.sleep")
    @patch("site_ops.requests.Session")
    def test_rejected_login_stops_and_outage_retries_are_bounded(self, factory, sleep, _read):
        for status, count in ((401, 1), (403, 1), (429, 1), (503, 4)):
            with self.subTest(status=status):
                factory.reset_mock()
                sleep.reset_mock()
                factory.return_value.post.return_value.raise_for_status.side_effect = requests.HTTPError(
                    response=Mock(status_code=status))
                with self.assertRaises(requests.HTTPError):
                    connect()
                self.assertEqual(factory.call_count, count)
                self.assertEqual(sleep.call_count, count - 1)

    def test_first_place_mode_never_extends_the_opponent_pool_past_fifth(self):
        for own in range(1, 8):
            for rival in range(1, 8):
                board = snapshot(rival)
                board["rows"][0]["rank"] = own
                with self.subTest(own=own, rival=rival):
                    if rival < own and rival <= 5:
                        self.assertEqual(check_challenge(board, 80, 34, goal_rank=1)[1]["rank"], rival)
                    else:
                        with self.assertRaises(ChallengeBlocked):
                            check_challenge(board, 80, 34, goal_rank=1)
        for invalid in (0, True, None, 6):
            with self.assertRaises(ChallengeBlocked):
                check_challenge(snapshot(), 80, 34, goal_rank=invalid)

    @patch("site_ops.get_json")
    def test_rank_is_checked_again_within_top_five(self, get):
        board = snapshot(3)
        board["rows"][0]["rank"] = 3
        get.side_effect = [{"user": {"id": 80}}, {"rows": [{"id": 123, "practice_activated_at": 1}]},
                           board]
        session = Mock()
        with self.assertRaises(ChallengeBlocked):
            start_ranked(session, 123, 34, goal_rank=1)
        session.post.assert_not_called()

    def test_ranks(self):
        for rank in range(1, 6):
            self.assertEqual(check_challenge(snapshot(rank), 80, 34)[1]["rank"], rank)
        for rank in [0, -1, 6, 21, 22, None, "1", True]:
            with self.subTest(rank=rank), self.assertRaises(ChallengeBlocked):
                check_challenge(snapshot(rank), 80, 34)
        for team, rival in [(80, 80), (80, 90), (90, 34)]:
            with self.assertRaises(ChallengeBlocked):
                check_challenge(snapshot(), team, rival)
        board = snapshot(1)
        board["rows"][0]["rank"] = 5
        with self.assertRaises(ChallengeBlocked):
            check_challenge(board, 80, 34)

    def test_busy_and_limits(self):
        for override in [{"locked": [80]}, {"locked": [34]}, {"enabled": False},
                         {"current": {"code": "busy"}}, {"ready": []}]:
            board = snapshot()
            board["challenge"].update(override)
            with self.assertRaises(ChallengeBlocked):
                check_challenge(board, 80, 34)
        for override in [{"pairs": {"34": 10}}, {"cooldown": 2}, {"used": 100},
                         {"opponents": {"34": 35}}]:
            board = snapshot()
            board["challenge"]["quota"].update(override)
            with self.assertRaises(ChallengeBlocked):
                check_challenge(board, 80, 34)

    @patch("site_ops.get_json")
    def test_rank_and_activation_are_fetched_at_send_time(self, get):
        session = Mock()
        me = {"user": {"id": 80}}
        active = {"rows": [{"id": 878, "practice_activated_at": 123}]}
        get.side_effect = [me, active, snapshot(6)]
        with self.assertRaises(ChallengeBlocked):
            start_ranked(session, 878, 34)
        self.assertEqual([c.args[1] for c in get.call_args_list], ["/api/me", SUBMISSIONS, STANDINGS])
        get.side_effect = [me, active]
        with self.assertRaises(ChallengeBlocked):
            start_ranked(session, 879, 34)
        session.post.assert_not_called()
        get.side_effect = [me, active, snapshot(5)]
        start_ranked(session, 878, 34)
        session.post.assert_called_once_with(BASE + "/api/team/rehearsal/challenges",
                                             json={"defender": 34}, timeout=30)


if __name__ == "__main__":
    unittest.main(verbosity=2)
