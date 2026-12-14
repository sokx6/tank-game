import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch

from mirrored_openings import apply_mirrors, confirmed, diverse, pick


def games(values):
    return [dict(choice=i, score=s, margin=m) for i, (s, m) in enumerate(values)]


class OpeningTests(unittest.TestCase):
    @patch("mirrored_openings.compare", return_value=({}, [], []))
    @patch("mirrored_openings.copy_version")
    def test_no_draft_when_no_winner(self, copy, compare):
        self.assertEqual(apply_mirrors({}, "v1", "v2", create=True), [])
        copy.assert_not_called()

    @patch("mirrored_openings.compare", return_value=({}, [dict(game=2)], []))
    def test_preserve_manual_edits(self, compare):
        with TemporaryDirectory() as tmp, patch("mirrored_openings.BOT", Path(tmp)):
            for v in ("v1", "v2"):
                header = Path(tmp) / v / "data" / "team_lanes.hpp"
                header.parent.mkdir(parents=True)
                header.write_text(v, encoding="utf8")
            with self.assertRaisesRegex(ValueError, "already changed"):
                apply_mirrors({}, "v1", "v2")
            self.assertEqual(header.read_text(encoding="utf8"), "v2")

    def test_win_on_one_route_cannot_replace_control_win(self):
        wins = games([(0, -12), (1, 45), (1, 17)])
        controls = games([(1, 25), (0, -1), (1, 26)])
        self.assertEqual(pick(wins, controls), 2)

    def test_no_change_if_a_tie_has_a_better_margin_only(self):
        results = games([(.5, 0), (.5, 12)])
        self.assertFalse(confirmed(results, 1))
        self.assertEqual(pick(results, results), 0)

    def test_held_out_loss_overrides_candidate_selection(self):
        wins = games([(0, -25), (1, 32)])
        index = pick(wins, wins)
        self.assertEqual(index, 1)
        self.assertFalse(confirmed(games([(1, 35), (0, -32)]), index))
        self.assertTrue(confirmed(wins, index))

    def test_rotation_uses_different_winners_and_routes(self):
        def demo(winner, x):
            paths = {role: [(x, 2)]*33 for role in ("assault", "scout")}
            return dict(winner=winner, source="ranked", recent=False, paths=paths)

        rows = [demo("a", 1), demo("a", 10), demo("b", 1.5), demo("c", 20)]
        self.assertEqual(diverse(rows, 2), [rows[0], rows[3]])


if __name__ == "__main__":
    unittest.main()
