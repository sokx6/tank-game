"""Schedule, resumption and engine equivalence of the historical baseline."""

import json
from contextlib import ExitStack
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from batch_matches import actions, create, run_block
from historical_league import VERSIONS, certified_winner, play, save_block, schedule
from local_native import NATIVE, run_native_game
from local_tournament import MAPS, connect_db, empty_table, publish_file, ranked_table, standings


class LeagueTest(unittest.TestCase):
    @patch("local_tournament.time.sleep")
    def test_busy_status_does_not_abort_games(self, sleep):
        with tempfile.TemporaryDirectory() as directory:
            old = Path(directory) / "status.json"
            new = Path(directory) / "status.tmp.json"
            old.write_text("old")
            new.write_text("next")
            with patch.object(Path, "replace", side_effect=PermissionError("locked")), \
                    patch("local_tournament.sys.stderr"):
                publish_file(new, old, required=False)
                self.assertEqual(old.read_text(), "old")
                with self.assertRaises(PermissionError):
                    publish_file(new, old)
            replace = Path.replace
            calls = 0
            def briefly_locked(src, dst):
                nonlocal calls
                calls += 1
                if calls == 1:
                    raise PermissionError("busy")
                return replace(src, dst)
            with patch.object(Path, "replace", briefly_locked):
                publish_file(new, old)
            self.assertEqual(calls, 2)
            self.assertEqual(old.read_text(), "next")
            self.assertFalse(new.exists())

    def test_all_ordered_pairs_once_on_every_map(self):
        self.assertEqual(VERSIONS, [f"v{v}" for v in range(100, 422)])
        for versions, size in [(VERSIONS, 23), (VERSIONS[:8], 3), (VERSIONS[:7], 1)]:
            with self.subTest(count=len(versions), size=size):
                seen = {v: {u: 0 for u in versions if v != u} for v in versions}
                for reds, blues, m in schedule(versions, size):
                    for red in reds:
                        for blue in blues:
                            if red == blue:
                                continue
                            if seen[red][blue] & (1 << m):
                                self.fail(f"Duplicate game {red}, {blue}, {m}")
                            seen[red][blue] |= 1 << m
                self.assertEqual({mask for row in seen.values() for mask in row.values()}, {1023})

    def test_resume_counts_only_atomic_complete_blocks(self):
        with tempfile.TemporaryDirectory() as tmp, ExitStack() as resources:
            folder = Path(tmp)
            versions = ["v100", "v101"]
            db = connect_db(folder / "games.sqlite3", {"versions": versions})
            resources.callback(db.close)
            table = empty_table(versions)
            games = [(r, b, dict(result=dict(winner=int(b == "v101"),
                                             tower_hp=[0, 5] if b == "v101" else [5, 0]), ticks=2))
                     for r, b in (versions, versions[::-1])]
            for n, (_, _, m) in enumerate(schedule(versions)):
                if n == MAPS - 1:
                    with self.assertRaises(ValueError):
                        certified_winner(db, versions)
                    (folder / "stop").touch()
                    self.assertFalse(play(db, folder, versions, 1))
                    self.assertEqual(json.loads((folder / "status.json").read_bytes())["completed_games"], 18)
                save_block(db, table, n, m, games, 1.)
            self.assertEqual(ranked_table(table), standings(db, versions))
            self.assertEqual(certified_winner(db, versions)["version"], "v101")

    def test_only_archived_v403_can_emit_diagnostic_text(self):
        arena = type("Fixture", (), {"tick": 80, "tanks": [type("Tank", (), {"side": 0, "id": 1})]})
        raw = b'{"frame":80,"type":"action","actions":[{"id":1,"debug":"80,100","fire":true}]}'
        self.assertTrue(actions(arena, 0, raw, {"v403": None})[1].fire)
        with self.assertRaises(TypeError):
            actions(arena, 0, raw, {"v404": None})
        with self.assertRaises(TypeError):
            actions(arena, 0, raw.replace(b"debug", b"extra"), {"v403": None})

    def test_split_and_mirrored_games_match_independent_engines(self):
        versions = ["v100", "v350", "v421"]
        if not all(any((NATIVE / (v + ext)).exists() for ext in (".dll", ".so")) for v in versions):
            self.skipTest("Build the V100, V350 and V421 native players first")
        with patch("batch_matches.create", wraps=create) as factory:
            rows = run_block((versions, versions, 1))
            self.assertGreater(factory.call_count, 2*len(versions))
        self.assertEqual(len(rows), 6)
        for red, blue, batch in rows:
            plain = run_native_game((red, blue, 1))["details"]
            for key in ("map", "ticks", "shots_fired", "result"):
                self.assertEqual(batch[key], plain[key], (red, blue, key))
