"""Publishing leaves V350 on defense and archival never pushes to GitHub."""

import hashlib
from pathlib import Path
import tempfile
import unittest
from unittest.mock import Mock, patch

import iterate_ranked
import top_five
from site_ops import DEFENSE_SUBMISSION


class PublishPolicyTests(unittest.TestCase):
    def test_both_publishers_preserve_defense_for_new_and_existing_archives(self):
        for module in (iterate_ranked, top_five):
            for existing in (False, True):
                with self.subTest(module=module.__name__, existing=existing), tempfile.TemporaryDirectory() as tmp:
                    root = Path(tmp)
                    archive = root / "semifinal-v351.zip"
                    archive.write_bytes(b"test archive")
                    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
                    defense = dict(id=DEFENSE_SUBMISSION, practice_activated_at=1,
                                   activated_at=1, sha256="old")
                    candidate = dict(id=1700, practice_activated_at=0, activated_at=0,
                                     sha256=digest, entrypoint="v351/main.cpp")
                    before = [defense, candidate] if existing else [defense]
                    after = [defense, candidate]
                    state = dict(candidate="v351", submission=DEFENSE_SUBMISSION,
                                 official=[DEFENSE_SUBMISSION])
                    session = Mock()
                    session.post.return_value.json.return_value = {"id": 1700}
                    with patch.object(module, "BUILD", root), patch.object(module, "get_json") as get, \
                            patch.object(module, "require_win") as check:
                        get.side_effect = [{"rows": before}, {"rows": after}] + ([{"rows": after}] if not existing else [])
                        if module is top_five:
                            with patch.object(module, "log"):
                                self.assertTrue(module.publish(session, state))
                        else:
                            with patch.object(module, "save"), patch.object(module, "event"):
                                module.publish(state, session)
                    check.assert_called_once_with(archive)
                    self.assertEqual(state["submission"], 1700)
                    session.put.assert_not_called()
                    self.assertEqual(session.post.call_count, int(not existing))
                    if not existing:
                        self.assertTrue(session.post.call_args.args[0].endswith("/submissions"))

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
