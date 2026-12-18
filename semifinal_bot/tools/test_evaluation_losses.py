"""Exercise the offline loss report with a miniature blue-side tower race."""

import json
from pathlib import Path
import tempfile
import unittest

from evaluation_losses import collect, details, render


def replay(winner=0, code="a" * 32, number=1):
    rows = []
    for tick, hp in enumerate((300, 280, 225, 150, 75, 75, 75, 60)):
        towers = [dict(side=1, hp=(300, 300, 285, 225, 150, 75, 43, 0)[tick], x=30, y=12, shield_ticks=0),
                  dict(side=0, hp=hp, x=6, y=12, shield_ticks={4: 2, 5: 1}.get(tick, 0))]
        tanks = [dict(id=5, side=1, role="heavy", hp=100, x=14, y=12, turret_heading=180),
                 dict(id=4, side=1, role="assault", hp=100 if tick < 3 else 0,
                      x=9, y=12, turret_heading=0),
                 dict(id=0, side=0, role="scout", hp=150, x=10, y=12)]
        fx = [["fire", 1, 14, 12, 5], ["fire", 1, 9, 12, 4]] if tick == 1 else []
        rows.append(dict(code=code, round=number, map=dict(name="甲·测试"), names=["\u200b敌方", "本队"],
                         frame=dict(tick=tick, towers=towers, tanks=tanks, fx=fx)))
    rows[-1]["frame"]["result"] = dict(winner=winner)
    return rows


def series(rank, code, outcome):
    return dict(own=False, opponent="敌方", opponent_rank=rank, wins=0, losses=1, draws=0,
                replay="e5-" + code * 32, games=[1], outcome=outcome)


class EvaluationLosses(unittest.TestCase):
    def test_same_frame_contact_once_with_reversed_towers(self):
        rows = replay()
        rows.insert(2, rows[1])
        result, values = details(rows, "敌方")
        self.assertEqual(result, "负")
        self.assertEqual(values, ("测试蓝", "1/2/3/4", "2/3/4/5", "突3", "2/0",
                                  "—/6", "九格内 +1", "7/60"))

    def test_first_damage_on_unlock_and_unbroken_shield_are_distinct(self):
        rows = replay()
        rows[-2]["frame"]["towers"][1]["hp"] = 60
        self.assertEqual(details(rows, "敌方")[1][-2], "九格内 +0")
        rows[5]["frame"]["result"] = dict(winner=0)
        self.assertEqual(details(rows[:6], "敌方")[1][-2], "未解盾")
        rows[3]["frame"]["result"] = dict(winner=0)
        self.assertEqual(details(rows[:4], "敌方")[1][-2], "未破")

    def test_fail_closed_on_wrong_team_missing_ticks_and_missing_end(self):
        rows = replay()
        for records, name in [(rows, "无此队"), (rows[:-1], "敌方"), (rows[1:], "敌方")]:
            with self.subTest(name=name, size=len(records)), self.assertRaises(ValueError):
                details(records, name)

    def test_includes_losses_from_won_series_and_reports_pending_files(self):
        won = series(2, "b", "win")
        won.update(wins=2, games=[1, 2, 3])
        index = {"round": {"round": 5}, "rows": [won, series(1, "a", "loss")]}
        with tempfile.TemporaryDirectory() as directory:
            cache = Path(directory)
            for code, number, winner in (("a", 1, 0), ("b", 1, 1), ("b", 2, 0)):
                path = cache / f"e5-{code*32}-{number}.json"
                path.write_text(json.dumps(replay(winner, code * 32, number)), encoding="utf-8")
            expected, losses, warnings = collect(index, cache)
            self.assertEqual(expected, 2)
            self.assertEqual([(r[0], r[3]) for r in losses], [("loss", "1"), ("win", "2")])
            self.assertIn("缺第 3 局", warnings[0])
            self.assertEqual(collect(index, cache, [1]), (1, losses[:1], []))
            text = "\n".join(render(5, expected, losses, warnings, markdown=True))
            self.assertIn("## 系列获胜中的败局", text)
            self.assertIn("| 第1名 敌方 |", text)

    def test_flags_index_and_replay_mismatch(self):
        index = {"round": {"round": 5}, "rows": [series(1, "a", "loss")]}
        with tempfile.TemporaryDirectory() as directory:
            cache = Path(directory)
            path = cache / f"e5-{'a'*32}-1.json"
            path.write_text(json.dumps(replay(number=2)), encoding="utf-8")
            self.assertIn("回放与场次不符", collect(index, cache)[2][0])
            path.write_text(json.dumps(replay(winner=1)), encoding="utf-8")
            self.assertIn("赛果与官网比分不符", collect(index, cache)[2][0])


if __name__ == "__main__":
    unittest.main()
