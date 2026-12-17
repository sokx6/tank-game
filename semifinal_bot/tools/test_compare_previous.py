import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

from compare_previous import MAPS, digest, record, require_win


class PreviousVersionTest(unittest.TestCase):
    def setUp(self):
        self.games = [
            dict(red=r, blue=b, winner=0, red_hp=1, blue_hp=0, map_index=i)
            for i in range(MAPS) for r, b in [("new", "old"), ("old", "new")]
        ]

    def test_rejects_tie_and_uses_official_winner_for_equal_hp(self):
        self.assertFalse(record(self.games, "new", "old")["passed"])
        self.games[1].update(winner=1, red_hp=0)
        result = record(self.games, "new", "old")
        self.assertTrue(result["passed"])
        self.assertEqual(result["wins"], MAPS + 1)
        self.assertEqual(result["margins"][0], [1, 0])

    def test_draw_is_neither_win_nor_loss(self):
        self.games[0].update(winner=None, red_hp=0)
        result = record(self.games, "new", "old")
        self.assertFalse(result["passed"])
        self.assertEqual(result["draws"], 1)
        self.assertEqual(result["losses"], MAPS)

    def test_missing_or_repeated_side_is_not_a_complete_comparison(self):
        with self.assertRaises(ValueError):
            record(self.games[1:], "new", "old")
        with self.assertRaises(ValueError):
            record(self.games[1:] + [self.games[-1]], "new", "old")

    def test_upload_rechecks_games_and_fingerprint(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            archive = root / "candidate.zip"
            with ZipFile(archive, "w") as package:
                package.writestr("submission.json", '{"entrypoint":"v388/main.cpp"}')
            config = dict(versions=["v388", "v387"])
            games = [dict(g, red="v388" if g["red"] == "new" else "v387",
                          blue="v387" if g["blue"] == "old" else "v388") for g in self.games]
            report = dict(candidate="v388", sha256=digest(archive), configuration=config,
                          results=[dict(passed=True, games=games)])
            path = root / "comparisons" / f"v388-{digest(archive)}.json"
            path.parent.mkdir()
            with patch("compare_previous.BUILD", root / "build"), \
                    patch("compare_previous.configuration", return_value=config) as current, \
                    patch("compare_previous.matches_source", return_value=True) as sources:
                with self.assertRaisesRegex(ValueError, "未对练"):
                    require_win(archive)
                path.write_text(json.dumps(report))
                with self.assertRaisesRegex(ValueError, "没有胜过"):
                    require_win(archive)
                games[1]["winner"] = 1
                path.write_text(json.dumps(report))
                self.assertEqual(require_win(archive)["wins"], 11)
                sources.return_value = False
                with self.assertRaisesRegex(ValueError, "改变"):
                    require_win(archive)
                sources.return_value = True
                current.return_value = dict(config, changed=True)
                with self.assertRaisesRegex(ValueError, "改变"):
                    require_win(archive)
