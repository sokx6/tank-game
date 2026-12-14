import unittest

from probe_scout_pressure import field, mark


class PressureTests(unittest.TestCase):
    def test_heavy_tracking_uses_its_own_position_and_velocity(self):
        arena = field(9)
        scout, runner, heavy = arena.tanks[0], arena.tanks[4], arena.tanks[5]
        scout.x, scout.y = 5., 7.
        runner.x, runner.y = 6., 7.
        heavy.x, heavy.y = 8., 7.
        position, chase = mark(arena, 0, (8., 6.8), "cut", "heavy")
        self.assertEqual(position, (8., 7.))
        self.assertGreater(chase.y, 0.)
        self.assertTrue(chase.fire)

    def test_marker_loses_the_runner_in_grass(self):
        arena = field(9)
        scout, runner = arena.tanks[3], arena.tanks[1]
        scout.x, scout.y = 17.73, 7.86
        runner.x, runner.y = 16.79, 7.70
        self.assertEqual(mark(arena, 1, (16.8, 7.8), "cut"), (None, None))
        scout.y = 8.1
        position, action = mark(arena, 1, None, "cut")
        self.assertEqual(position, (16.79, 7.70))
        self.assertTrue(action.fire)

    def test_cut_uses_recent_velocity_and_ignores_teleport(self):
        arena = field(9)
        scout, runner = arena.tanks[0], arena.tanks[4]
        scout.x, scout.y = 5., 7.
        runner.x, runner.y = 8., 7.
        _, push = mark(arena, 0, (8., 6.8), "push")
        _, cut = mark(arena, 0, (8., 6.8), "cut")
        _, reset = mark(arena, 0, (8., 2.), "cut")
        self.assertEqual(push.y, 0.)
        self.assertGreater(cut.y, 0.)
        self.assertEqual(reset.y, 0.)
        self.assertEqual(reset.aim, 0.)


if __name__ == "__main__":
    unittest.main()
