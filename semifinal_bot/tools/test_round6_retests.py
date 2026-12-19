"""Offline checks for the single-series round-six workflow."""

from copy import deepcopy
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import Mock, patch

import requests

import round6_retests as r6


class RoundSixTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        self.receipts = root / "daily-submission"
        self.receipts.mkdir()
        self.progress = root / "progress.json"
        for mod, name, value in [(r6.site, "DAILY_CONTROL", self.receipts),
                                 (r6.history, "RECEIPTS", self.receipts),
                                 (r6.history, "PROGRESS", self.progress)]:
            mock = patch.object(mod, name, value)
            mock.start()
            self.addCleanup(mock.stop)
        self.board = {
            "rows": [{"team_id": team, "name": name, "rank": rank}
                     for team, name, rank in [(80, "本队", 11), (34, "卡了", 1), (64, "茶茶", 3)]],
            "challenge": {"locked": [], "ready": [34, 64, 80], "enabled": True, "current": None,
                          "quota": {"used": 0, "limit": 100, "pairs": {}, "pair_limit": 10,
                                    "cooldown": 0, "opponents": {}}}}
        self.session = Mock()
        self.session.post.return_value.status_code = 201
        self.session.post.return_value.json.return_value = {"code": "SAMPLE"}
        self.candidate = dict(id=1963, practice_activated_at=1, runtime_passed=1,
                              sha256="c" * 64, entrypoint="v441/main.cpp")
        self.rows = {"rows": [self.candidate, dict(id=1962, activated_at=1)]}
        self.match = dict(room="SAMPLE", id="a"*32, team_a=80, team_b=64, kind="ranked",
                          games=11, score_a=6, score_b=5, winner=0, finished_at=r6.START+300)
        self.boards = [self.board, self.board]

    def get(self, session, path):
        self.assertIs(session, self.session)
        if path == r6.site.STANDINGS:
            return self.boards.pop(0)
        if path == r6.site.SUBMISSIONS:
            return self.rows
        if path == "/api/me":
            return {"user": {"id": 80}}
        if path == r6.MATCHES + self.match["id"]:
            return {"match": self.match, "rounds": [{}] * self.match["games"]}
        self.fail(f"Unexpected URL {path}")

    def send(self, opponent=64, **options):
        with (patch.object(r6.site, "get_json", side_effect=self.get),
              patch.object(r6.site, "verify_ranked_candidate") as check,
              patch.object(r6, "changed_sources", return_value=[]),
              patch.object(r6.time, "time", return_value=r6.START+1)):
            reply = r6.challenge(self.session, 1963, opponent, **options)
            check.assert_called_once_with(self.candidate)
            return reply

    def test_named_opponent_keeps_live_checks_and_single_post(self):
        self.send(34, named_opponent="卡了")
        self.assertEqual(r6.receipt("SAMPLE")["named_opponent"], "卡了")
        self.assertEqual(self.session.post.call_count, 1)
        self.assertEqual(self.session.post.call_args.kwargs["json"], {"defender": 34})
        self.session.put.assert_not_called()

    def test_named_opponent_rejects_mismatch_and_change_before_queue(self):
        for change in ("wrong_name", "locked", "rank", "renamed", "quota"):
            with self.subTest(change=change):
                last = deepcopy(self.board)
                if change == "locked":
                    last["challenge"]["locked"] = [34]
                elif change == "rank":
                    last["rows"][1]["rank"] = 12
                elif change == "renamed":
                    last["rows"][1]["name"] = "改名"
                elif change == "quota":
                    last["challenge"]["quota"]["pairs"] = {"34": 10}
                self.boards = [self.board, last]
                with self.assertRaises(r6.site.ChallengeBlocked):
                    self.send(34, named_opponent="茶茶" if change == "wrong_name" else "卡了")
        self.session.post.assert_not_called()
        self.session.put.assert_not_called()

    def test_formal_priority_skips_busy_and_uses_no_old_wins(self):
        self.assertEqual(len(set(r6.OPPONENTS)), 25)
        self.assertEqual([row[1] for row in r6.order()][:5], [64, 34, 30, 128, 102])
        self.progress.write_text(json.dumps({"series": [
            dict(opponent=64, defense=True, wins=6, losses=0, passed=True),
            dict(opponent=64, defense=False, finished_at=r6.START-1, wins=6, losses=0, passed=True)
        ]}))
        self.assertEqual(next(r6.order(self.board)), (1, 64, "茶茶", None))
        for field, value in [("locked", [64]), ("ready", [34, 80])]:
            with patch.dict(self.board["challenge"], {field: value}):
                self.assertEqual([t for _, t, _, why in r6.order(self.board) if not why], [34])
        for field, value in [("pairs", {"64": 10}), ("opponents", {"64": 3})]:
            with patch.dict(self.board["challenge"]["quota"], {field: value}):
                self.assertEqual([t for _, t, _, why in r6.order(self.board) if not why], [34])

    def test_higher_priority_becomes_available_before_send(self):
        old = deepcopy(self.board)
        old["challenge"]["locked"] = [64]
        self.boards = [old, self.board]
        with self.assertRaises(r6.site.ChallengeBlocked):
            self.send(opponent=34)
        self.session.post.assert_not_called()
        self.session.put.assert_not_called()

    def test_rejects_wrong_version_and_wrong_defender(self):
        with self.assertRaises(r6.site.ChallengeBlocked):
            self.send(opponent=34)
        self.candidate["id"] = 1964
        with self.assertRaises(r6.site.ChallengeBlocked):
            self.send()
        self.session.post.assert_not_called()
        self.session.put.assert_not_called()

    def test_one_post_daily_preserved_and_close_win_counts(self):
        self.assertEqual(self.send()["code"], "SAMPLE")
        self.session.post.assert_called_once_with(
            r6.site.BASE + "/api/team/rehearsal/challenges", json={"defender": 64},
            timeout=30, allow_redirects=False)
        self.session.put.assert_not_called()
        self.assertTrue(r6.receipt("SAMPLE")["restored"])
        with self.assertRaises(r6.site.ChallengeBlocked):
            self.send()
        with patch.object(r6.site, "get_json", side_effect=self.get):
            result = r6.record(self.session, self.match["id"])
            self.assertTrue(result["won"])
            self.assertEqual(r6.progress(), ({64}, set()))
            self.assertEqual(result, r6.record(self.session, self.match["id"]))
        with self.assertRaises(r6.site.ChallengeBlocked):
            self.send()
        self.session.post.assert_called_once()

    def test_drawn_games_follow_official_tiebreak(self):
        self.send()
        self.match.update(score_a=5, score_b=5, winner=0)
        with patch.object(r6.site, "get_json", side_effect=self.get):
            r6.record(self.session, self.match["id"])
        self.assertEqual(r6.progress(), ({64}, set()))

    def test_strong_win_and_unrelated_match(self):
        self.send()
        self.match.update(score_b=3, games=9)
        with patch.object(r6.site, "get_json", side_effect=self.get):
            with patch.dict(self.match, {"team_a": 64, "team_b": 80}), self.assertRaises(ValueError):
                r6.record(self.session, self.match["id"])
            r6.record(self.session, self.match["id"])
        self.assertEqual(r6.progress(), ({64}, {64}))

    def test_lost_reply_cannot_retry(self):
        self.session.post.side_effect = requests.Timeout()
        with self.assertRaises(requests.Timeout):
            self.send()
        with self.assertRaises(r6.site.ChallengeBlocked):
            self.send()
        self.session.post.assert_called_once()
        self.session.put.assert_not_called()


if __name__ == "__main__":
    unittest.main()
