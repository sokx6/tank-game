"""Exercise temporary daily selection without any website mutations."""

import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

import requests

from site_ops import (BASE, DEFENSE_SUBMISSION, STANDINGS, SUBMISSIONS, ChallengeBlocked,
                      restore_defense, set_daily_submission, start_ranked, verify_ranked_candidate)
from test_ranked_guard import snapshot


class DailySubmissionTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.control = Path(self.temp.name)
        for name, value in (("DAILY_CONTROL", self.control), ("time.sleep", Mock()),
                            ("recorded_series", Mock(return_value=[]))):
            patcher = patch("site_ops." + name, value)
            patcher.start()
            self.addCleanup(patcher.stop)
        self.selected = DEFENSE_SUBMISSION
        self.official = 1585
        self.events = []
        self.boards = [snapshot(5), snapshot(5)]
        self.session = Mock()
        self.session.put.side_effect = self.put
        self.session.post.side_effect = self.post
        self.patch_get = patch("site_ops.get_json", side_effect=self.get)
        self.patch_get.start()
        self.addCleanup(self.patch_get.stop)

    def get(self, session, path):
        self.events.append(("GET", path))
        if path == "/api/me":
            return {"user": {"id": 80}}
        if path == SUBMISSIONS:
            return {"rows": [dict(id=ident, practice_activated_at=int(ident == self.selected),
                                  activated_at=int(ident == self.official))
                             for ident in (DEFENSE_SUBMISSION, 1700, 1836, 1853, self.official)]}
        if path == STANDINGS:
            return self.boards.pop(0)
        raise AssertionError(path)

    def put(self, url, *, json, timeout):
        self.assertEqual(url, BASE + SUBMISSIONS + "/practice-active")
        self.selected = json["submission_id"]
        self.events.append(("PUT", self.selected))
        return Mock(status_code=200)

    def post(self, url, *, json, timeout):
        self.assertEqual(url, BASE + "/api/team/rehearsal/challenges")
        self.assertEqual(json, {"defender": 34})
        self.assertEqual(self.selected, 1700)
        self.events.append(("POST", self.selected))
        reply = Mock(ok=True, status_code=200)
        reply.json.return_value = {"code": "SAMPLE", "submission_id": self.selected}
        return reply

    def journal(self):
        return json.loads((self.control / "last.json").read_bytes())

    def test_success_locks_candidate_then_immediately_restores_defense(self):
        reply, own, rival = start_ranked(self.session, 1700, 34)
        self.assertEqual(reply.json()["submission_id"], 1700)
        self.assertEqual(self.selected, DEFENSE_SUBMISSION)
        self.assertEqual(self.official, 1585)
        changes = [e for e in self.events if e[0] != "GET"]
        self.assertEqual(changes, [("PUT", 1700), ("POST", 1700), ("PUT", DEFENSE_SUBMISSION)])
        post = self.events.index(("POST", 1700))
        self.assertEqual(self.events[post-1], ("GET", STANDINGS))
        self.assertTrue(self.journal()["restored"])
        self.assertEqual(self.journal()["reply"]["code"], "SAMPLE")
        self.session.post.assert_called_once()

    def test_success_preserves_the_latest_selected_daily_version(self):
        self.selected = 1853
        start_ranked(self.session, 1700, 34)
        self.assertEqual(self.selected, 1853)
        self.assertEqual(self.journal()["defense"], 1853)
        changes = [e for e in self.events if e[0] != "GET"]
        self.assertEqual(changes, [("PUT", 1700), ("POST", 1700), ("PUT", 1853)])

    def test_restore_without_pending_switch_keeps_latest_daily_version(self):
        self.selected = 1853
        restore_defense(self.session)
        self.assertEqual(self.selected, 1853)
        self.session.put.assert_not_called()

    def test_authorized_retest_restores_selected_daily_version(self):
        self.boards = [snapshot(12),snapshot(12)]
        for board in self.boards:
            board["rows"][0]["rank"] = 4
        start_ranked(self.session,1700,34,retest_loss=True)
        self.assertEqual(self.selected,DEFENSE_SUBMISSION)
        self.assertTrue(self.journal()["restored"])
        self.assertTrue(self.journal()["retest_loss"])
        self.assertEqual(json.loads((self.control / "SAMPLE.json").read_bytes()), self.journal())
        self.assertEqual(self.official,1585)
        self.session.post.assert_called_once()

    def test_busy_or_quota_rejection_restores_without_post(self):
        for state in ({"current": {"code": "incoming"}}, {"locked": [34]}):
            with self.subTest(state=state):
                board = snapshot()
                board["challenge"].update(state)
                self.boards = [board]
                with self.assertRaises(ChallengeBlocked):
                    start_ranked(self.session, 1700, 34)
                self.assertEqual(self.selected, DEFENSE_SUBMISSION)
                self.assertTrue(self.journal()["restored"])
                self.session.post.assert_not_called()

    def test_verified_candidate_archive_is_required_before_switch(self):
        import hashlib
        package = self.control / "semifinal-v422.zip"
        package.write_bytes(b"test")
        row = dict(entrypoint="v422/main.cpp", sha256="not-the-uploaded-file")
        with patch("compare_previous.BUILD", self.control), patch("compare_previous.require_win") as verify:
            with self.assertRaises(ChallengeBlocked):
                verify_ranked_candidate(row)
            verify.assert_not_called()
            row.update(sha256=hashlib.sha256(b"test").hexdigest())
            verify_ranked_candidate(row)
            verify.assert_called_once_with(package)
            verify.side_effect = ValueError("未胜过")
            with self.assertRaisesRegex(ChallengeBlocked, "未胜过"):
                verify_ranked_candidate(row)

    def test_round_five_selection_checked_twice_even_when_other_teams_rank_higher(self):
        for board in self.boards:
            board["rows"].append(dict(team_id=104, rank=1))
            board["challenge"]["ready"].append(104)
        self.boards[1]["rows"].append(dict(team_id=102, rank=3))
        self.boards[1]["challenge"]["ready"].append(102)
        with self.assertRaisesRegex(ChallengeBlocked, "102"):
            start_ranked(self.session, 1700, 34, retest_loss=True, round_five_first=True)
        self.assertIn(("PUT", 1700), self.events)
        self.assertEqual(self.selected, DEFENSE_SUBMISSION)
        self.session.post.assert_not_called()

    def test_rival_drops_to_sixth_during_activation(self):
        self.boards[1] = snapshot(6)
        with self.assertRaises(ChallengeBlocked):
            start_ranked(self.session, 1700, 34)
        self.session.post.assert_not_called()
        self.assertEqual(self.selected, DEFENSE_SUBMISSION)

    def test_retest_priority_rechecked_before_activation_and_before_post(self):
        for change in (0, 1):
            with self.subTest(change=change):
                self.events.clear()
                self.boards = [snapshot(), snapshot()]
                board = self.boards[change]
                board["rows"].append({"team_id": 102, "rank": 1})
                board["challenge"]["ready"].append(102)
                with self.assertRaisesRegex(ChallengeBlocked, "102"):
                    start_ranked(self.session, 1700, 34, retest_loss=True)
                self.assertEqual(("PUT", 1700) in self.events, bool(change))
                self.assertEqual(self.selected, DEFENSE_SUBMISSION)
                self.session.post.assert_not_called()

    def test_http_rejection_restores_and_never_retries_post(self):
        self.session.post.side_effect = None
        self.session.post.return_value = Mock(ok=False, status_code=409)
        response, _, _ = start_ranked(self.session, 1700, 34)
        self.assertEqual(response.status_code, 409)
        self.assertEqual(self.selected, DEFENSE_SUBMISSION)
        self.assertEqual(self.journal()["phase"], "rejected")
        self.session.post.assert_called_once()

    def test_timeout_keyboard_interrupt_and_bad_reply_restore(self):
        for error in (requests.Timeout("reply lost"), KeyboardInterrupt(), ValueError("bad JSON")):
            with self.subTest(error=type(error).__name__):
                self.boards = [snapshot(), snapshot()]
                self.session.post.reset_mock()
                self.session.post.side_effect = error
                with self.assertRaises(type(error)):
                    start_ranked(self.session, 1700, 34)
                self.assertEqual(self.selected, DEFENSE_SUBMISSION)
                self.assertTrue(self.journal()["restored"])
                self.assertEqual(self.journal()["phase"], "unconfirmed")
                self.session.post.assert_called_once()

    def test_activation_reply_lost_can_be_confirmed(self):
        def lost_reply(*args, **kwargs):
            self.put(*args, **kwargs)
            raise requests.Timeout("selection already applied")
        self.session.put.side_effect = lost_reply
        set_daily_submission(self.session, 1700)
        self.session.put.assert_called_once()
        self.assertEqual(self.selected, 1700)

    def test_failed_restore_retains_receipt_for_recovery(self):
        def put(*args, **kwargs):
            if kwargs["json"]["submission_id"] == DEFENSE_SUBMISSION:
                raise requests.ConnectionError("unavailable")
            return self.put(*args, **kwargs)
        self.session.put.side_effect = put
        with self.assertRaises(RuntimeError):
            start_ranked(self.session, 1700, 34)
        state = self.journal()
        self.assertFalse(state["restored"])
        self.assertEqual(state["reply"]["code"], "SAMPLE")
        self.session.put.side_effect = self.put
        restore_defense(self.session)
        self.assertEqual(self.selected, DEFENSE_SUBMISSION)
        self.assertTrue(self.journal()["restored"])
        self.session.post.assert_called_once()

    def test_missing_candidate_never_switches_or_challenges(self):
        with self.assertRaises(ChallengeBlocked):
            start_ranked(self.session, 9999, 34)
        self.session.put.assert_not_called()
        self.session.post.assert_not_called()

    def test_invalid_json_reply_still_restores_without_retry(self):
        self.session.post.side_effect = None
        self.session.post.return_value = Mock(ok=True, status_code=200)
        self.session.post.return_value.json.side_effect = ValueError("invalid JSON")
        with self.assertRaises(ValueError):
            start_ranked(self.session, 1700, 34)
        self.assertEqual(self.selected, DEFENSE_SUBMISSION)
        self.assertTrue(self.journal()["restored"])
        self.session.post.assert_called_once()

    def test_next_attempt_recovers_interrupted_selection_before_checks(self):
        previous = dict(candidate=1700, phase="unconfirmed", restored=False,
                        defense=DEFENSE_SUBMISSION)
        (self.control / "last.json").write_text(json.dumps(previous), encoding="utf-8")
        self.selected = 1700
        self.boards[0]["challenge"]["current"] = {"code": "previous"}
        with self.assertRaises(ChallengeBlocked):
            start_ranked(self.session, 1700, 34)
        self.assertEqual(self.events[:2], [("GET", SUBMISSIONS), ("PUT", DEFENSE_SUBMISSION)])
        self.assertEqual(self.selected, DEFENSE_SUBMISSION)
        self.session.post.assert_not_called()

    def test_failed_recovery_preserves_previous_receipt_and_blocks_new_post(self):
        previous = dict(candidate=1700, phase="queued", restored=False,
                        defense=DEFENSE_SUBMISSION, reply={"code": "old"})
        (self.control / "last.json").write_text(json.dumps(previous), encoding="utf-8")
        self.selected = 1700
        self.session.put.side_effect = requests.ConnectionError("offline")
        with self.assertRaises(RuntimeError):
            start_ranked(self.session, 1700, 34)
        self.assertEqual(self.journal(), previous)
        self.session.post.assert_not_called()


if __name__ == "__main__":
    unittest.main(verbosity=2)
