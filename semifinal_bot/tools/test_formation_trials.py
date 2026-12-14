import unittest

from formation_trials import choose, combinations, formation_keys, selected_plan, shortlist, split_openings
from recover_opening import checked_choice
from trace_recovery import live_opening
from test_trace_recovery import broadcast


def route(team, x, heavy=5):
    return dict(winner=team, source="demo-"+team, map="a", side=0, recent=False,
                paths={role: [[p, 3.]]*33 for role, p in
                       (("scout", x), ("assault", 3.), ("heavy", heavy))})


class FormationTests(unittest.TestCase):
    def test_training_win_must_hold_against_later_policies(self):
        training = {0:(5,87.5), 1:(6,125), 2:(6,100)}
        hold = {0:(10,50), 1:(2,-6.5)}
        self.assertEqual(checked_choice(training, hold), 0)
        hold[2] = (10,98)
        self.assertEqual(checked_choice(training, hold), 2)
        training[2] = (5,110)
        self.assertEqual(checked_choice(training, hold), 0)

    def test_formation_review_keeps_sides_and_prioritizes_losses(self):
        def game(terrain, side, hp, deaths=1):
            return dict(map=terrain, color=side, margin=hp,
                        us=dict(deaths=[0,deaths,0], tower_fires=[3,2,6]))
        wins = [game("a","blue",23), game("a","blue",17), game("b","red",33),
                game("c","red",11,0)]
        self.assertEqual(formation_keys(wins), [("a",1),("b",0)])
        self.assertEqual(formation_keys(wins+[game("a","red",-20)]), [("a",0),("a",1)])

    def test_package_checks_the_original_route_and_teams(self):
        old = route("b", 3)
        plan = route("d", 11)
        key = ("a", 0)
        scores = [dict(choice=i, score=i, margin=30*i) for i in (0, 1)]
        row = dict(key=key, selected=1, plans=[old,plan], training=scores,
                   held=scores, controls=scores, teams=[["a"],["c"]])
        self.assertEqual(selected_plan(row, {key:old}), plan)
        with self.assertRaises(ValueError):
            selected_plan(row, {key:route("b", 9)})
        with self.assertRaises(ValueError):
            selected_plan(dict(row, teams=[["a"],["a"]]), {key:old})
        with self.assertRaises(ValueError):
            selected_plan(dict(row, selected=0), {key:old})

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
