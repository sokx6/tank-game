import unittest
from unittest.mock import Mock, patch

from phase_routes import sample
from probe_phase_routes import select
from test_ranked_guard import snapshot
from top_five import step


def finish_replay():
    records = []
    for i in range(72):
        unit = dict(id=4, side=1, role="assault", hp=70, x=22-.1*i, y=12, turret_heading=180.)
        hp = 300 if i < 70 else 284 if i == 70 else 225
        frame = dict(tick=i, tanks=[unit], fx=[["fire", 1, unit["x"], 12, 4]] if i == 64 else [],
                     towers=[dict(side=0, hp=hp, x=6, y=12, shield_ticks=30 if i == 71 else 0),
                             dict(side=1, hp=300, x=30, y=12, shield_ticks=0)],
                     result=dict(winner=1) if i == 71 else None)
        records.append(dict(names=["red", "blue"], ranked=True, code="TEST", round=1, map=dict(name="A"),
                            frame=frame))
    return records


class PhaseRouteTests(unittest.TestCase):
    def test_only_contiguous_approach_to_damage(self):
        records = finish_replay()
        routes = sample(records)
        self.assertEqual(len(routes), 1)
        self.assertEqual(routes[0]["side"], 1)
        self.assertEqual(routes[0]["locks"], 3)
        self.assertEqual(routes[0]["launch"], 64)
        records[56]["frame"]["tanks"][0]["x"] += 5
        self.assertEqual(sample(records), [])

    def test_no_unrelated_hp_drop(self):
        records = finish_replay()
        for r in records[-2:]:
            r["frame"]["towers"][0].update(hp=300, shield_ticks=0)
        self.assertEqual(sample(records), [])
        records.pop(12)
        self.assertEqual(sample(records), [])

    def test_pressure_cannot_overrule_lost_wins(self):
        games = [dict(choice=0, score=1, margin=10, ticks=300),
                 dict(choice=1, score=0, margin=-1, ticks=260),
                 dict(choice=2, score=1, margin=10, ticks=300)]
        checks = [dict(choice=0, pressure=[1]), dict(choice=1, pressure=[50]),
                  dict(choice=2, pressure=[10])]
        self.assertEqual(select(games, checks)[0], 2)
        self.assertEqual(select(games)[0], 0)

    @patch("top_five.replay_candidate", return_value=None)
    @patch("top_five.log")
    @patch("top_five.save")
    @patch("top_five.show", return_value=[{}])
    @patch("top_five.review", return_value={"match": {}, "rounds": [{"red": {}, "blue": {}}]})
    @patch("top_five.get_json")
    def test_inconclusive_trial_cannot_trigger_rematch(self, get, *_):
        session = Mock()
        match = dict(id="1", room="TEST", opponent="rival", score=[5, 6], result="loss",
                     kind="ranked", finished_at=100)
        board = snapshot()
        board["rows"][0]["rating"] = 1436.
        get.side_effect = [{"rows": [match]}, board]
        state = dict(team=80, room="TEST", version="v127", submission=953,
                     phase_review=True, reviewed=50)
        self.assertIsNone(step(session, state))
        self.assertEqual(state["reviewed"], 50)
        self.assertEqual(state["room"], "TEST")
        self.assertNotIn("candidate", state)
        session.post.assert_not_called()
        session.put.assert_not_called()


if __name__ == "__main__":
    unittest.main()
