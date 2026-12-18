"""Verify daily publication without creating a live submission."""

import hashlib
import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, patch
from zipfile import ZipFile

import site_ops as ops


class PublishDailyTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        self.archive = root / "semifinal-v432.zip"
        self.entry = "v432/main.cpp"
        with ZipFile(self.archive, "w") as package:
            package.writestr("submission.json", json.dumps({"entrypoint": self.entry}))
        self.rows = [dict(id=1836, sha256="official", activated_at=1),
                     dict(id=1910, sha256="prior", practice_activated_at=1)]
        self.new = dict(id=1930, entrypoint=self.entry,
                        sha256=hashlib.sha256(self.archive.read_bytes()).hexdigest())
        self.session = Mock()
        self.session.request.side_effect = self.upload
        self.session.put.side_effect = self.select
        for target, value in [("site_ops.DAILY_CONTROL", root), ("compare_previous.require_win", Mock()),
                              ("site_ops.get_json", Mock(return_value={"rows": self.rows}))]:
            fixture = patch(target, value)
            fixture.start()
            self.addCleanup(fixture.stop)

    def upload(self, method, url, **kwargs):
        self.assertEqual((method, url), ("POST", ops.BASE + ops.SUBMISSIONS))
        self.rows.append(self.new)
        return Mock(ok=True, json=lambda: {"id": self.new["id"]})

    def select(self, url, *, json, timeout):
        self.assertEqual(url, ops.BASE + ops.SUBMISSIONS + "/practice-active")
        for row in self.rows:
            row["practice_activated_at"] = int(row["id"] == json["submission_id"])
        return Mock()

    def publish(self):
        return ops.publish_daily(self.session, "test", self.archive, "test")

    def test_reuse_upload_after_interrupted_selection(self):
        self.rows.append(self.new)
        self.assertEqual(self.publish()["id"], 1930)
        self.session.request.assert_not_called()
        self.assertEqual(ops.daily_submission(self.rows), 1930)

    def test_activate_verified_upload_once_and_keep_official(self):
        self.assertEqual(self.publish()["id"], 1930)
        self.assertEqual(self.publish()["id"], 1930)
        self.session.request.assert_called_once()
        self.session.put.assert_called_once()
        self.assertEqual(ops.daily_submission(self.rows), 1930)
        self.assertEqual([r["id"] for r in self.rows if r.get("activated_at")], [1836])

    def test_changed_archive_is_not_selected(self):
        self.new["sha256"] = "other"
        with self.assertRaises(RuntimeError):
            self.publish()
        self.session.put.assert_not_called()

    def test_keep_external_daily_selection(self):
        with self.assertRaises(RuntimeError):
            ops.publish_daily(self.session, "test", self.archive, "test", expected_daily=1606)
        self.session.request.assert_not_called()
        self.session.put.assert_not_called()
