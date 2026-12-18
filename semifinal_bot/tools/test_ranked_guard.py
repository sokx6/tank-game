"""Exercise challenge eligibility without logging in or submitting a request."""

import unittest
from unittest.mock import Mock, patch

import requests

from site_ops import (BASE, STANDINGS, SUBMISSIONS, ChallengeBlocked, check_challenge,
                      connect, ranked_retests, start_ranked)


def snapshot(rank=5):
    return {"rows": [{"team_id": 80, "rank": 22}, {"team_id": 34, "rank": rank}],
            "challenge": {"current": None, "locked": [], "ready": [80, 34], "enabled": True,
                          "quota": {"used": 0, "limit": 100, "pairs": {}, "pair_limit": 10,
                                    "cooldown": 0, "opponents": {}}}}


class RankedGuardTests(unittest.TestCase):
    @patch("site_ops.Path.read_text", return_value="账号：sample\n夜间备用密码：night\n密码：regular")
    @patch("site_ops.requests.Session")
    def test_night_login_requires_the_website_flag_and_separate_local_setting(self, factory, _read):
        for enabled in (False, True):
            with self.subTest(enabled=enabled):
                session = factory.return_value = Mock(headers={})
                session.get.return_value.json.return_value = {"night_login_open": enabled}
                session.post.return_value.json.return_value = {"token": "test"}
                self.assertIs(connect(), session)
                payload = session.post.call_args.kwargs["json"]
                self.assertEqual(payload["password"], "night" if enabled else "regular")
                self.assertEqual(payload.get("night_backup", False), enabled)
                session.post.assert_called_once()

    def test_elo_priority_only_excludes_qualified_active_candidates(self):
        board = snapshot(8)
        board["rows"].extend({"team_id": team, "rank": rank} for team, rank in
                             [(104, 3), (999, 1), (102, 2), (128, 4)])
        board["challenge"]["ready"].extend([102, 104, 128, 999])
        series = [{"opponent": 102, "submission": 1606, "passed": True},
                  {"opponent": 104, "submission": 1700, "passed": True},
                  {"opponent": 128, "submission": 1793, "passed": False}]
        self.assertEqual([(row["team_id"], reason) for row, reason in
                          ranked_retests(board, 80, series)], [(102, None), (128, None), (34, None)])

    def test_round_five_priority_uses_daily_order_inside_each_group(self):
        board = snapshot(12)
        board["rows"].extend({"team_id": team, "rank": rank}
                             for team, rank in [(104, 1), (128, 2), (64, 5), (102, 4), (48, 15)])
        board["challenge"]["ready"].extend([104, 128, 64, 102, 48])
        board["challenge"]["locked"] = [102]
        history = [dict(opponent=34, submission=1678, passed=True),
                   dict(opponent=64, submission=1606, passed=True)]
        order = list(ranked_retests(board, 80, history, round_five_first=True))
        self.assertEqual([row["team_id"] for row, _ in order], [102, 64, 48, 128, 104])
        self.assertTrue(order[0][1])
        self.assertIsNone(order[1][1])

    def test_highest_available_is_recomputed_after_lock_pair_quota_and_cooldown(self):
        board = snapshot(5)
        board["rows"].append({"team_id": 102, "rank": 1})
        board["challenge"]["ready"].append(102)
        for section, field, value in [("challenge", "locked", [102]),
                                      ("quota", "pairs", {"102": 10}),
                                      ("quota", "opponents", {"102": 40})]:
            state = board["challenge"]
            container = state if section == "challenge" else state["quota"]
            with self.subTest(field=field), patch.dict(container, {field: value}):
                blocked, available = ranked_retests(board, 80, [])
                self.assertTrue(blocked[1])
                self.assertEqual(available[0]["team_id"], 34)
                self.assertIsNone(available[1])
            first, reason = next(ranked_retests(board, 80, []))
            self.assertEqual(first["team_id"], 102)
            self.assertIsNone(reason)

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

    def test_rank_is_checked_again_within_top_five(self):
        board = snapshot(3)
        board["rows"][0]["rank"] = 3
        with self.assertRaises(ChallengeBlocked):
            check_challenge(board, 80, 34, goal_rank=1)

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

    def test_authorized_loss_retest_allows_lower_rank_without_relaxing_default(self):
        board = snapshot(12)
        board["rows"][0]["rank"] = 4
        self.assertEqual(check_challenge(board, 80, 34, retest_loss=True)[1]["rank"], 12)
        with self.assertRaises(ChallengeBlocked):
            check_challenge(board, 80, 34)
        for team, rival in ((80,80),(80,999),(99,34)):
            with self.subTest(team=team,rival=rival), self.assertRaises(ChallengeBlocked):
                check_challenge(board,team,rival,retest_loss=True)
        board["rows"][1]["team_id"] = 104
        board["challenge"]["ready"].append(104)
        self.assertEqual(check_challenge(board,80,104,retest_loss=True)[1]["team_id"],104)
        board["rows"][1]["team_id"] = 999
        board["challenge"]["ready"].append(999)
        with self.assertRaises(ChallengeBlocked):
            check_challenge(board,80,999,retest_loss=True)

    def test_retest_still_obeys_lock_quota_and_cooldown(self):
        for field, value in (("locked",[34]),("current",{"code":"busy"}),
                             ("enabled",False),("ready",[])):
            board = snapshot(12)
            board["challenge"][field] = value
            with self.subTest(field=field), self.assertRaises(ChallengeBlocked):
                check_challenge(board,80,34,retest_loss=True)
        for field, value in (("used",100),("pairs",{"34":10}),("cooldown",1),
                             ("opponents",{"34":180})):
            board = snapshot(12)
            board["challenge"]["quota"][field] = value
            with self.subTest(field=field), self.assertRaises(ChallengeBlocked):
                check_challenge(board,80,34,retest_loss=True)
        for override in [{"pairs": {"34": 10}}, {"cooldown": 2}, {"used": 100},
                         {"opponents": {"34": 35}}]:
            board = snapshot()
            board["challenge"]["quota"].update(override)
            with self.assertRaises(ChallengeBlocked):
                check_challenge(board, 80, 34)

if __name__ == "__main__":
    unittest.main(verbosity=2)
