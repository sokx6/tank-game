"""Reject unsupported conclusions from partial replay matches."""
import unittest

from entry_pressure import choose, damaged_entry, preserved


def sample(i, hp):
    return dict(choice=i, actual=60, runner=hp, scout=150, heavy=84,
                tower=300, target=300, us=.001, enemy=.002)


class EntryPressureTests(unittest.TestCase):
    def test_only_first_unlocked_assault_loss(self):
        def frame(i, hp, target=300):
            return dict(tick=i, towers=[{"hp":target},{"hp":300}],
                        tanks=[dict(side=0, role="assault", hp=1),
                               dict(side=1,role="heavy", hp=25),
                               dict(side=1,role="assault",hp=hp)])
        self.assertEqual(damaged_entry([frame(0,100),frame(1,84),frame(2,68)],1), 2)
        self.assertIsNone(damaged_entry([frame(0,100),frame(1,68,225)],1))

    def test_reproduce_damage_before_comparing(self):
        base,alt = sample(0,60),sample(1,100)
        self.assertTrue(preserved(base,alt))
        self.assertFalse(preserved(dict(base,us=.4),alt))
        self.assertFalse(preserved(dict(base,actual=80),alt))
        self.assertFalse(preserved(base,dict(alt,enemy=.4)))
        self.assertFalse(preserved(base,dict(alt,heavy=60)))
        self.assertFalse(preserved(base,dict(alt,tower=284)))
        self.assertFalse(preserved(base,dict(alt,runner=68)))

    def test_losing_history_and_reactive_regressions(self):
        rows = [sample(0,60),sample(1,100)]
        games = [dict(choice=i,score=1,margin=30+10*i) for i in (0,1)]
        self.assertEqual(choose(rows,games)[0],1)
        checks = [dict(choice=i,room="older",game=4,error=.02,target=i) for i in (0,1)]
        self.assertEqual(choose(rows,games,checks)[0],0)
        games[1]["score"] = .5
        self.assertEqual(choose(rows,games)[0],0)
        games[1].update(score=1,margin=33)
        self.assertEqual(choose(rows,games)[0],0)


if __name__ == "__main__":
    unittest.main()
