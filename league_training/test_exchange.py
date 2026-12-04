import unittest

import numpy as np
import torch

from league_training.finalize_run import win_candidate_improves
from league_training.policy import observed_enemy_release
from league_training.train import PPOModel, SDK_ROOKIE, action_log_probability, play_episode, win_sampling_probabilities
from rl_policy import FORWARD_VALUES, OBS_SIZE, TURN_VALUES, forward_numpy, init_weights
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

    def test_rollout_temperature_matches_ppo_likelihood_and_preserves_deployed_action(self):
        weights = init_weights(45)
        weights["actor_b"] = np.linspace(-1, 1, len(weights["actor_b"]), dtype=np.float32)
        observation = np.random.default_rng(11).normal(size=OBS_SIZE).astype(np.float32)
        deployed, original_value = forward_numpy(observation, weights)
        sampled, value = forward_numpy(observation, weights, temperature=0.65)
        with torch.no_grad():
            logs, critic = PPOModel(weights)(torch.from_numpy(observation[None]), temperature=0.65)
        np.testing.assert_allclose(sampled, logs.exp()[0].numpy(), rtol=2e-6)
        self.assertEqual(deployed.argmax(), sampled.argmax())
        self.assertGreater(sampled.max(), deployed.max())
        self.assertAlmostEqual(value, original_value)
        self.assertAlmostEqual(value, critic.item(), places=5)

    def test_tempo_plus_win_objective_only_adds_reload_cost_to_uncapped_damage(self):
        weights = init_weights(3)
        weights["actor"].fill(0)
        weights["actor_b"][FORWARD_VALUES.index(0)] = 5
        weights["actor_b"][len(FORWARD_VALUES) + TURN_VALUES.index(0)] = 5
        weights["actor_b"][-2] = 5
        options = dict(seed=41, learner_side=0, action_seed=12, sample=False, collect=True,
                       official_score=True, win_rate_objective=True)
        plain, before = play_episode(weights, SDK_ROOKIE, **options)
        tempo, after = play_episode(weights, SDK_ROOKIE, score_tempo=True, **options)
        self.assertGreater(before["damage_received"], 0)
        self.assertEqual(before["damage_received"], after["damage_received"])
        # The stationary policy never fires, so reload costs and opening bonuses are zero.
        self.assertEqual(after["shots"], 0)
        self.assertAlmostEqual(float(tempo["rewards"].sum()), float(plain["rewards"].sum()), places=5)

    def test_win_curriculum_preserves_coverage_and_limits_any_single_opponent(self):
        names = list("abcdefghijkl")
        rates = dict.fromkeys(names, 1.0)
        np.testing.assert_allclose(win_sampling_probabilities(names, rates), 1 / len(names))
        rates.update(a=0.2, b=0.6)
        p = win_sampling_probabilities(names, rates)
        self.assertAlmostEqual(sum(p), 1.0)
        self.assertGreater(p[0], p[1])
        self.assertGreater(p[1], p[2])
        self.assertLessEqual(p.max(), 2.5 / len(names))
        self.assertGreaterEqual(p.min(), 0.25 / len(names))

    def test_win_release_requires_score_and_wins_on_each_panel(self):
        base = dict(average_win_rate=0.6, minimum_win_rate=0.35, passed_90=3, own_score=140)
        self.assertFalse(win_candidate_improves(base, base))
        self.assertFalse(win_candidate_improves(base | {"minimum_win_rate": 0.45, "own_score": 130}, base))
        self.assertFalse(win_candidate_improves(base | {"average_win_rate": 0.57, "own_score": 150}, base))
        self.assertTrue(win_candidate_improves(base | {"minimum_win_rate": 0.45, "own_score": 143}, base))


if __name__ == "__main__":
    unittest.main()
