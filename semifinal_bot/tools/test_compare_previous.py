import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

from compare_previous import MAPS, champion, digest, record, require_win, required_opponents


class PreviousVersionTest(unittest.TestCase):
    def setUp(self):
        self.games = [
            dict(red=r, blue=b, winner=0, red_hp=1, blue_hp=0, map_index=i)
            for i in range(MAPS) for r, b in [("new", "old"), ("old", "new")]
        ]

    def test_strict_positive_record_and_official_winner_for_equal_hp(self):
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
        self.games[1].update(winner=1)
        self.assertTrue(record(self.games, "new", "old")["passed"])

    def test_missing_partial_or_changed_champion_rejected(self):
        with tempfile.TemporaryDirectory() as d, patch("compare_previous.ROOT", Path(d)), \
                patch("local_native.source_fingerprint", return_value="v400"):
            path = Path(d) / "baseline.json"
            with self.assertRaisesRegex(ValueError, "尚未"):
                champion()
            data = dict(first=100, last=421, games=1033620, maps=10, source_sha256="v400",
                        winner=dict(version="v400", games=6420, maps=[642]*10,
                                    red_games=3210, blue_games=3210))
            path.write_text(json.dumps(data))
            self.assertEqual(required_opponents("v422"), ["v421", "v400"])
            self.assertEqual(required_opponents("v401"), ["v400"])
            for change in (dict(games=1033619), dict(source_sha256="different")):
                path.write_text(json.dumps(data | change))
                with self.assertRaisesRegex(ValueError, "基线"):
                    champion()

    def test_missing_or_repeated_side_is_not_a_complete_comparison(self):
        with self.assertRaises(ValueError):
            record(self.games[1:], "new", "old")
        with self.assertRaises(ValueError):
            record(self.games[1:] + [self.games[-1]], "new", "old")

    @patch("compare_previous.champion", return_value="v350")
    def test_upload_rechecks_both_opponents_and_fingerprint(self, champion_mock):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            archive = root / "candidate.zip"
            with ZipFile(archive, "w") as package:
                package.writestr("submission.json", '{"entrypoint":"v388/main.cpp"}')
            config = dict(versions=["v388", "v387", "v350"])
            games = [dict(g, red="v388" if g["red"] == "new" else "v387",
                          blue="v387" if g["blue"] == "old" else "v388") for g in self.games]
            baseline = [dict(g, red=g["red"].replace("v387", "v350"),
                             blue=g["blue"].replace("v387", "v350")) for g in games]
            report = dict(candidate="v388", sha256=digest(archive), configuration=config,
                          results=[dict(passed=True, games=games), dict(passed=True, games=baseline)])
            path = root / "comparisons" / f"v388-{digest(archive)}.json"
            path.parent.mkdir()
            with patch("compare_previous.BUILD", root / "build"), \
                    patch("compare_previous.configuration", return_value=config) as current, \
                    patch("compare_previous.matches_source", return_value=True) as sources:
                with self.assertRaisesRegex(ValueError, "未对练"):
                    require_win(archive)
                path.write_text(json.dumps(report))
                with self.assertRaisesRegex(ValueError, "未胜过 v387"):
                    require_win(archive)
                games[1]["winner"] = 1
                with self.assertRaisesRegex(ValueError, "未胜过 v350"):
                    path.write_text(json.dumps(report))
                    require_win(archive)
                baseline[1]["winner"] = 1
                path.write_text(json.dumps(report | {"results": report["results"][:1]}))
                with self.assertRaisesRegex(ValueError, "分别"):
                    require_win(archive)
                path.write_text(json.dumps(report))
                self.assertEqual([r["wins"] for r in require_win(archive).values()], [11, 11])
                champion_mock.return_value = "v351"
                with self.assertRaisesRegex(ValueError, "分别"):
                    require_win(archive)
                champion_mock.return_value = "v350"
                sources.return_value = False
                with self.assertRaisesRegex(ValueError, "改变"):
                    require_win(archive)
                sources.return_value = True
                current.return_value = dict(config, changed=True)
                with self.assertRaisesRegex(ValueError, "改变"):
                    require_win(archive)
