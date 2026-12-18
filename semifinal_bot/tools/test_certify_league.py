"""Offline verification of a mock league. No actual league files are opened."""

from contextlib import closing
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import certify_league as cert
import compare_previous as compare
from historical_league import BLOCK, save_block, schedule
from local_tournament import MAPS, connect_db, empty_table, standings


class LeagueCertificationTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.status_path = self.root / "status.json"
        self.db_path = self.root / "games.sqlite3"
        self.versions = ["v0", "v1", "v2"]
        config = dict(versions=self.versions, maps=MAPS, backend="native-batch",
                      native_sources={v: "a" * 64 for v in self.versions})
        self.config = config
        with closing(connect_db(self.db_path, dict(config, block=BLOCK))) as db:
            table = empty_table(self.versions)
            for n, (reds, blues, m) in enumerate(schedule(self.versions)):
                games = [(r, b, dict(result=dict(winner=int(r < b), tower_hp=[0, 10] if r < b else [10, 0]),
                                     ticks=21)) for r in reds for b in blues if r != b]
                save_block(db, table, n, m, games, 1.)
            self.status = dict(state="complete", total_games=60, completed_games=60,
                               minimum_games_per_version=40, maximum_games_per_version=40,
                               standings=standings(db, self.versions), winner="v2")
        self.status_path.write_text(json.dumps(self.status))
        for change in (patch.object(cert, "LAST", 2), patch.object(compare, "LAST", 2),
                       patch.object(compare, "ROOT", self.root),
                       patch.object(cert, "configuration", return_value=config),
                       patch("local_native.source_fingerprint", return_value="a" * 64)):
            change.start()
            self.addCleanup(change.stop)

    def test_complete_only_and_no_writes_to_league(self):
        files = {p.name: p.read_bytes() for p in self.root.iterdir()}
        record = cert.certify(self.root)
        self.assertEqual(record["winner"]["version"], "v2")
        self.assertEqual(files, {p.name: p.read_bytes() for p in self.root.iterdir()})
        for bad in [dict(state="verifying"), dict(total_games=61), dict(completed_games=59),
                    dict(minimum_games_per_version=39), dict(winner="v1"),
                    dict(standings=list(reversed(self.status["standings"])))]:
            with self.subTest(bad=list(bad)):
                self.status_path.write_text(json.dumps(self.status | bad))
                with self.assertRaises(ValueError):
                    cert.certify(self.root)

    def test_incomplete_or_different_source_rejected(self):
        with patch.object(cert, "configuration", return_value=self.config | {"native_sources":{}}):
            with self.assertRaisesRegex(ValueError, "源码"):
                cert.certify(self.root)
        with closing(connect_db(self.db_path, dict(self.config, block=BLOCK))) as db:
            db.execute("DELETE FROM games WHERE red='v2' AND blue='v1' AND map_index=9")
            db.commit()
        with self.assertRaisesRegex(ValueError, "赛程"):
            cert.certify(self.root)

    def test_unexpected_map_or_winner_rejected(self):
        for sql in ("UPDATE games SET map_index=0.5 WHERE map_index=0",
                    "UPDATE games SET winner=0 WHERE winner=1"):
            with closing(connect_db(self.db_path, dict(self.config, block=BLOCK))) as db:
                db.execute(sql)
                db.commit()
            with self.assertRaises(ValueError):
                cert.certify(self.root)
            with closing(connect_db(self.db_path, dict(self.config, block=BLOCK))) as db:
                db.execute("UPDATE games SET map_index=0 WHERE map_index=0.5")
                db.commit()

    def test_frozen_record_cannot_replace_legacy_or_be_overwritten(self):
        legacy = dict(first=100, last=421, games=1033620, maps=10, source_sha256="a" * 64,
                      winner=dict(version="v406", games=6420, maps=[642] * 10,
                                  red_games=3210, blue_games=3210))
        old = self.root / "baseline.json"
        old.write_text(json.dumps(legacy))
        self.assertEqual(compare.champion(), "v406")
        with self.assertRaisesRegex(ValueError, "certify_league"):
            compare.required_opponents("v3")
        data = cert.certify(self.root)
        path = self.root / cert.NAME
        cert.freeze(path, data)
        cert.freeze(path, data)
        self.assertEqual(compare.champion(), "v2")
        self.assertEqual(compare.required_opponents("v3"), ["v2"])
        self.assertEqual(compare.required_opponents("v4"), ["v3", "v2"])
        self.assertEqual(compare.required_opponents("v2"), ["v1", "v406"])
        self.assertEqual(json.loads(old.read_bytes()), legacy)
        with self.assertRaisesRegex(ValueError, "未覆盖"):
            cert.freeze(path, data | {"games": 1})
        with patch("local_native.source_fingerprint", return_value="b" * 64):
            with self.assertRaisesRegex(ValueError, "源码"):
                compare.champion()
        path.write_text(json.dumps(data | {"games": 1}))
        with self.assertRaisesRegex(ValueError, "认证"):
            compare.champion()


if __name__ == "__main__":
    unittest.main()
