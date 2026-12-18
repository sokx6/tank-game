"""Publishing selects the verified daily entry and archival never pushes to GitHub."""

import hashlib
import json
from zipfile import ZipFile
from pathlib import Path
import tempfile
import unittest
from unittest.mock import Mock, patch

import iterate_ranked
import top_five
from site_ops import DEFENSE_SUBMISSION


class PublishPolicyTests(unittest.TestCase):
    def test_both_publishers_select_candidate_for_new_and_existing_archives(self):
        for module in (iterate_ranked, top_five):
            for existing in (False, True):
                with self.subTest(module=module.__name__, existing=existing), tempfile.TemporaryDirectory() as tmp:
                    root = Path(tmp)
                    archive = root / "semifinal-v351.zip"
                    with ZipFile(archive, "w") as package:
                        package.writestr("submission.json", json.dumps({"entrypoint":"v351/main.cpp"}))
                    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
                    defense = dict(id=DEFENSE_SUBMISSION, practice_activated_at=1,
                                   activated_at=1, sha256="old")
                    candidate = dict(id=1700, practice_activated_at=0, activated_at=0,
                                     sha256=digest, entrypoint="v351/main.cpp")
                    rows = [defense, candidate] if existing else [defense]
                    state = dict(candidate="v351", submission=DEFENSE_SUBMISSION,
                                 official=[DEFENSE_SUBMISSION])
                    session = Mock()

                    def upload(method, url, **kwargs):
                        self.assertEqual(method, "POST")
                        self.assertTrue(url.endswith("/submissions"))
                        rows.append(candidate)
                        return Mock(ok=True, json=lambda: {"id": 1700})

                    def activate(url, *, json, timeout):
                        self.assertTrue(url.endswith("/practice-active"))
                        self.assertEqual(json["submission_id"], 1700)
                        defense["practice_activated_at"] = 0
                        candidate["practice_activated_at"] = 1
                        return Mock()

                    session.request.side_effect = upload
                    session.put.side_effect = activate
                    with (patch.object(module, "BUILD", root),
                          patch("site_ops.DAILY_CONTROL", root),
                          patch("site_ops.get_json", return_value={"rows": rows}),
                          patch("compare_previous.require_win") as check):
                        if module is top_five:
                            with patch.object(module, "log"):
                                self.assertTrue(module.publish(session, state))
                        else:
                            with patch.object(module, "save"), patch.object(module, "event"):
                                module.publish(state, session)
                    check.assert_called_once_with(archive)
                    self.assertEqual(state["submission"], 1700)
                    session.put.assert_called_once()
                    self.assertEqual(session.request.call_count, int(not existing))
                    self.assertTrue(candidate["practice_activated_at"])
                    self.assertTrue(defense["activated_at"])

    def test_winner_archive_commits_locally_without_pushing(self):
        subject = "Record v351 after ranked win in SAMPLE"
        outputs = ["main", "", "", "", subject, "abcdef123456"]
        with patch.object(iterate_ranked.subprocess, "run") as run, patch.object(iterate_ranked, "event") as event:
            run.side_effect = [Mock(stdout=value) for value in outputs]
            iterate_ranked.archive_winner(dict(version="v351", room="SAMPLE"),
                                         dict(result="win", room="SAMPLE", score=[6, 1],
                                              opponent="rival", finished_at=10), [])
            commands = [c.args[0] for c in run.call_args_list]
            self.assertTrue(any(c[1] == "commit" for c in commands))
            self.assertFalse(any(c[1] == "push" for c in commands))
            self.assertEqual(event.call_args.args[0], "committed_locally")


if __name__ == "__main__":
    unittest.main(verbosity=2)
