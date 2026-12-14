import unittest

from formation_trials import choose, combinations, shortlist, split_openings
from trace_recovery import live_opening
from test_trace_recovery import broadcast


def route(team, x, heavy=5):
    return dict(winner=team, source="demo-"+team, map="a", side=0, recent=False,
                paths={role: [[p, 3.]]*33 for role, p in
                       (("scout", x), ("assault", 3.), ("heavy", heavy))})


class FormationTests(unittest.TestCase):
    def test_map_without_a_route_uses_only_complete_teams(self):
        old = dict(map="a", side=0, source="native")
        choices = list(combinations(old, [route("b", 10)]))
        self.assertEqual(choices[0], old)
        self.assertEqual(len(choices), 2)
        self.assertEqual(choices[1]["paths"], route("b", 10)["paths"])

    def test_single_or_joint_alternatives(self):
        old = route("a", 4)
        trials = list(combinations(old, [route("b", 10, 9), route("c", 10, 9)]))
        self.assertEqual(len(trials), 4)
        self.assertEqual(trials[0]["paths"], old["paths"])
        self.assertEqual(trials[-1]["paths"]["heavy"][0], [9, 3.])
        self.assertEqual(trials[-1]["paths"]["scout"][0], [10, 3.])
        self.assertTrue(all(t["paths"]["assault"] == old["paths"]["assault"] for t in trials))

    def test_separate_winners_and_use_original_team_for_a_reflection(self):
        game = broadcast()
        game[0]["names"] = ["bluebird", "canary"]
        self.assertEqual([r["winner"] for r in live_opening(game)], ["bluebird", "bluebird"])
        a,b = split_openings([route(name, i*4) for i,name in enumerate("abacdb")])
        self.assertTrue(a and b)
        self.assertFalse({r["winner"] for r in a} & {r["winner"] for r in b})

    def test_require_more_points_in_both_unseen_and_training_games(self):
        train = {0:(3,20), 1:(5,25), 2:(3,60), 3:(4,32)}
        self.assertEqual(shortlist(train,train),[0,1,3])
        held = {0:(2,20), 1:(2,65), 3:(3,25)}
        old = {0:(10,35), 1:(10,40), 3:(9,50)}
        self.assertEqual(choose(train,held,old),0)
        old[3] = (10,38)
        self.assertEqual(choose(train,held,old),3)
        self.assertEqual(choose(train,{},{}),0)


if __name__ == "__main__":
    unittest.main()
