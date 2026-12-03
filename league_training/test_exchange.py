import unittest

import torch

from league_training.policy import observed_enemy_release
from league_training.train import action_log_probability
from tactical_bot import TacticalBot


class ExchangeTests(unittest.TestCase):
    def test_long_shot_tracks_each_frame_until_impact_or_wall(self):
        grid = [[0] * 32 for _ in range(24)]
        physics = TacticalBot()
        physics.on_match_start({"side": "red", "map": {"width": 32, "height": 24, "grid": grid}})
        paths = [[(16.5, 10.5)] * 15 for _ in range(4)]
        _, confidence = physics.aim(4.5, 10.5, 0, paths, 12.0, fixed_heading=True)
        self.assertAlmostEqual(confidence, 1.0)
        grid[10][12] = 1
        _, confidence = physics.aim(4.5, 10.5, 0, paths, 12.0, fixed_heading=True)
        self.assertEqual(confidence, 0.0)

    def test_close_hit_without_visible_shell_resets_only_a_new_release(self):
        obs = {"frame": 20, "self": {"x": 8.0, "y": 10.0, "hp": 90.0},
               "enemy": {"x": 9.9, "y": 10.0}, "shells": []}
        self.assertEqual(observed_enemy_release(obs, 100.0, [], 5), 20)
        old_shell = {"x": 9.05, "y": 10.0, "dx": -1.0, "dy": 0.0, "mine": False}
        self.assertEqual(observed_enemy_release(obs, 100.0, [old_shell], 5), 5)
        self.assertEqual(observed_enemy_release(obs, 90.6, [], 5), 5)

    def test_reload_credit_sums_both_fire_choices_for_the_sampled_move(self):
        probabilities = torch.tensor([[0.12, 0.28, 0.18, 0.42]] * 3)
        result = action_log_probability(probabilities.log(), torch.tensor([0, 1, 3]),
                                        torch.tensor([True, True, False]))
        torch.testing.assert_close(result.exp(), torch.tensor([0.4, 0.4, 0.42]))


if __name__ == "__main__":
    unittest.main()
