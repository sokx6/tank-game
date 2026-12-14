"""Local tournament regression and executable/native equivalence checks."""

from __future__ import annotations

import json
import sqlite3
import tempfile
import unittest
from pathlib import Path

from local_match import Arena, ProcessPlayer
from local_native import NativePlayer, run_native_game
from local_tournament import BUILD, available_versions, connect_db, rounds, run_versions, standings
from report_local_tournament import check_results, report
from export_tournament_page import export_page
from benchmark_candidate import schedule, summarize


class TournamentTests(unittest.TestCase):
    def test_candidate_is_separate_and_compares_identical_fixtures(self):
        participants = [f"v{i}" for i in range(1, 101)]
        plan = set(schedule("v101", participants))
        self.assertEqual(len(plan), 2000)
        self.assertTrue(all("v101" in (a, b) and a != b for a, b, _ in plan))
        with tempfile.TemporaryDirectory() as directory:
            ref = connect_db(Path(directory) / "ref.sqlite3", {})
            challenger = connect_db(Path(directory) / "candidate.sqlite3", {})
            try:
                template = "INSERT INTO games VALUES (?,?,?,?,0,?,?,?,200,1,'{}')"
                ref.execute(template, ("v80", "v81", 0, 6, 1, 0, 40))
                ref.execute(template, ("v81", "v80", 0, 6, 1, 0, 10))
                for a, b in [("v101", "v81"), ("v81", "v101"), ("v101", "v80")]:
                    challenger.execute(template, (a, b, 0, 0, 0, 50, 0))
                result = summarize(challenger, "v101", ["v80", "v81"], ref)
                self.assertEqual(result["overall"]["games"], 3)
                matched = result["same_fixtures"]["v80"]["sweeps_7_10"]
                self.assertEqual(matched["candidate"]["games"], 2)
                self.assertEqual(matched["candidate"]["point_rate"], .5)
                self.assertEqual(matched["reference"]["mean_tower_margin"], -15)
            finally:
                ref.close()
                challenger.close()

    def test_selected_pool_and_map_holdouts(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            versions = ["v0", "v1", "v2"]
            db = connect_db(path / "games.sqlite3", {"versions": versions, "maps": 2})
            for a in versions:
                for b in versions:
                    if a == b:
                        continue
                    for m in range(2):
                        winner = int((a > b) == bool(m))
                        db.execute("INSERT INTO games VALUES (?,?,?,?,?,?,?,?,?,?,?)",
                                   (a, b, m, 0, 0, winner, 1 - winner, winner, 220, .5,
                                    json.dumps({"map": f"board {m}"})))
            db.commit()
            self.assertEqual(check_results(db, versions, 2), 12)
            self.assertEqual(standings(db, versions[1:])[0]["games"], 4)
            self.assertEqual(standings(db, versions[1:], exclude_map=1)[0]["version"], "v2")
            self.assertEqual(standings(db, versions[1:], exclude_map=0)[0]["version"], "v1")
            self.assertEqual(run_versions(path), versions)
            self.assertIn("复算中保持第一", report(path))
            export_page(path, path / "results.html")
            self.assertIn('"primary":[1,2]', (path / "results.html").read_text(encoding="utf8"))
            db.execute("UPDATE games SET winner=NULL")
            with self.assertRaisesRegex(ValueError, "Invalid outcome"):
                check_results(db, versions, 2)
            db.close()

    def test_complete_schedule(self):
        versions = [f"v{i}" for i in range(101)]
        seen = set()
        counts = {v: [0, 0] for v in versions}
        for _, _, games in rounds(versions):
            for game in games:
                self.assertNotIn(game, seen)
                seen.add(game)
                red, blue, map_index = game
                self.assertNotEqual(red, blue)
                self.assertIn(map_index, range(10))
                counts[red][0] += 1
                counts[blue][1] += 1
        self.assertEqual(len(seen), 101000)
        self.assertTrue(all(count == [1000, 1000] for count in counts.values()))
        for red in versions:
            for blue in versions:
                if red != blue:
                    self.assertTrue(all((red, blue, m) in seen for m in range(10)))

    def test_resume_rejects_changed_config(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "games.sqlite3"
            connection = connect_db(path, {"engine": "a"})
            connection.close()
            connection = connect_db(path, {"engine": "a"})
            connection.close()
            with self.assertRaises(RuntimeError):
                connect_db(path, {"engine": "b"})

    def test_win_draw_and_both_sides(self):
        with tempfile.TemporaryDirectory() as directory:
            connection = connect_db(Path(directory) / "games.sqlite3", {})
            for red, blue, m, winner, hp0, hp1 in [
                ("v0", "v1", 0, 0, 23, 0), ("v1", "v0", 0, 1, 0, 8),
                ("v0", "v1", 1, None, 1, 1),
            ]:
                connection.execute("INSERT INTO games VALUES (?,?,?,?,?,?,?,?,?,?,?)",
                                   (red, blue, m, 0, 0, winner, hp0, hp1, 200, 1, "{}"))
            table = standings(connection, ["v0", "v1"])
            self.assertEqual(table[0]["version"], "v0")
            self.assertEqual(table[0]["wins"], 2)
            self.assertEqual(table[0]["draws"], 1)
            self.assertAlmostEqual(table[0]["point_rate"], 2.5 / 3)
            self.assertEqual(table[0]["red_games"], 2)
            self.assertEqual(table[0]["blue_games"], 1)
            self.assertAlmostEqual(table[1]["point_rate"], 0.5 / 3)
            connection.close()


class NativeEquivalenceTests(unittest.TestCase):
    def test_actions_on_all_maps(self):
        versions = available_versions()
        # Every map and both sides, including the early and split-source bots.
        pairs = [("v0", "v1"), ("v25", "v55"), ("v98", "v100"), ("v99", "v77")]
        for map_index in range(10):
            red, blue = pairs[map_index % len(pairs)]
            arena = Arena("zone", map_index, 2, revised_skills=True, grass_cover=True,
                          resource_points=True, destructible_cover=True)
            players = []
            try:
                for side, version in enumerate((red, blue)):
                    self.assertIn(version, versions)
                    players.append((ProcessPlayer(BUILD / (version + ".exe"), side), NativePlayer(version, side)))
                while arena.result is None:
                    actions = {}
                    for executable, native in players:
                        expected = executable.decide(arena)
                        actual = native.decide(arena)
                        self.assertEqual(expected, actual, f"map={map_index} side={native.side} tick={arena.tick}")
                        actions.update(expected)
                    arena.step(actions)
                print(f"equivalent map={map_index} {red}/{blue} ticks={arena.tick}", flush=True)
            finally:
                for pair in players:
                    for player in pair:
                        player.close()

    def test_all_versions_against_saved_process_results(self):
        path = BUILD.parent / "tournament-v0-v100" / "games.sqlite3"
        if not path.exists():
            self.skipTest("No saved executable-backend pilot results")
        connection = sqlite3.connect(path)
        rows = list(connection.execute("SELECT red,blue,map_index,details FROM games"))
        connection.close()
        observed = set()
        for red, blue, map_index, details in rows:
            observed.update((red, blue))
            expected = json.loads(details)
            actual = run_native_game((red, blue, map_index))["details"]
            for key in ("map", "result", "ticks", "shots_fired"):
                self.assertEqual(actual[key], expected[key], (red, blue, map_index, key))
        self.assertEqual(observed, set(run_versions(path.parent)))
        print(f"equivalent saved games={len(rows)} versions={len(observed)}", flush=True)


if __name__ == "__main__":
    unittest.main(verbosity=2)
