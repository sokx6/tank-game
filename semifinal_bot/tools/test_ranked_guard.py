"""Exercise challenge eligibility without logging in or submitting a request."""

import unittest
from unittest.mock import Mock, patch

from site_ops import BASE, STANDINGS, SUBMISSIONS, ChallengeBlocked, check_challenge, start_ranked


def snapshot(rank=5):
    return {"rows": [{"team_id": 80, "rank": 22}, {"team_id": 34, "rank": rank}],
            "challenge": {"current": None, "locked": [], "ready": [80, 34], "enabled": True,
                          "quota": {"used": 0, "limit": 100, "pairs": {}, "pair_limit": 10,
                                    "cooldown": 0, "opponents": {}}}}


class RankedGuardTests(unittest.TestCase):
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
