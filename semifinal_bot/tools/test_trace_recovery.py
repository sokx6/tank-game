from pathlib import Path
import shutil
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from trace_recovery import ROLES, live_opening, select


def broadcast():
    field = dict(name="arena", width=36, height=24, walls=[], voids=[],
                 spawns=[dict(x=x, y=y, side=s) for s, x in [(0, 3), (1, 33)] for y in [12, 8, 16]])
    result = []
    for i in range(1, 98):
        tanks = [dict(role=role, side=0, hp=100, x=3+.15*i, y=y)
                 for role, y in zip(ROLES, (12, 8, 16))]
        frame = dict(tick=i, tanks=tanks, result=dict(winner=0) if i == 97 else None)
        result.append(dict(map=field, code="ABC", round=1, frame=frame))
    return result


class TraceTests(unittest.TestCase):
    def test_one_missing_live_frame_and_symmetric_spawn(self):
        game = broadcast()
        del game[11]
        a, b = live_opening(game)
        self.assertEqual(len(a["paths"]["assault"]), 33)
        self.assertEqual(a["paths"]["assault"][0], [3, 8])
        self.assertAlmostEqual(a["paths"]["assault"][4][0], 4.8)
        self.assertAlmostEqual(b["paths"]["assault"][4][0], 31.2)
        game[0]["map"]["walls"] = [[3, 4, 1, 1]]
        self.assertEqual(len(live_opening(game)), 1)

    def test_gap_or_displacement_invalidates_the_trace(self):
        game = broadcast()
        del game[12:14]
        self.assertEqual(live_opening(game), [])
        game = broadcast()
        game[22]["frame"]["tanks"][0]["x"] += .7
        self.assertEqual(live_opening(game), [])
        self.assertEqual(live_opening(broadcast()[:-1]), [])

    def test_repeated_failures_only(self):
        rows = [dict(choice=0, target=34, error=.02, actual=34, ticks=270),
                dict(choice=1, target=0, error=.05, ticks=252)]
        controls = [dict(choice=j, score=1, margin=10) for j in range(2)]
        self.assertEqual(select(rows, controls), 1)
        previous = [dict(choice=j, room="OTHER", game=1, target=j, error=.05) for j in (0, 1)]
        self.assertEqual(select(rows, controls, previous), 0)
        previous[0]["error"] = 2.
        self.assertEqual(select(rows, controls, previous), 1)
        controls[1]["score"] = 0
        self.assertEqual(select(rows, controls), 0)
        controls[1]["score"] = 1
        rows[1]["error"] = .9
        self.assertEqual(select(rows, controls), 0)
        rows[1]["error"] = .05
        rows[0]["actual"] = 75
        self.assertEqual(select(rows, controls), 0)

    def test_replay_keeps_previous_phase_table(self):
        from top_five import replay_candidate
        with TemporaryDirectory() as tmp:
            folder = Path(tmp)
            data = folder / "v127/data"
            data.mkdir(parents=True)
            (data / "phase_routes.hpp").write_text("phases")
            (data / "team_lanes.hpp").write_text("old")
            (folder / "v127-phases.json").write_text("[]")

            def update(*_):
                (folder / "v128/data/team_lanes.hpp").write_text("new")
                return [{"game": 1}]
            with (patch("top_five.BOT", folder), patch("top_five.OUTPUT", folder),
                  patch("top_five.copy_version", shutil.copytree),
                  patch("trace_recovery.recover", side_effect=update),
                  patch("top_five.log"), patch("top_five.build") as build):
                self.assertEqual(replay_candidate("v127", {}), "v128")
                build.assert_called_once_with("v128")
                self.assertEqual((folder/"v128-phases.json").read_text(), "[]")


if __name__ == "__main__":
    unittest.main()
