"""Approach to the print shop in RKTBW8 game four. Only two vehicles move."""

import unittest
from contextlib import closing

from local_native import Action, NativePlayer, build_native
from replay_race import field


def intercept(version, shield=False, retreat=False):
    arena = field(3)
    runner, scout = arena.tanks[1], arena.tanks[3]
    for u in arena.tanks:
        if u.id not in (runner.id, scout.id):
            u.hp, u.respawn = 0, 900
        u.boost_ready_at = 500
    positions = [
        (13.647, 4.891, 353.36, 23.5, 20.045, 7.278, 211.27, 204.16),
        (13.896, 4.861, 353.3, 23.9, 19.833, 7.147, 211.84, 204.63),
        (14.144, 4.833, 353.38, 24.33, 19.623, 7.011, 212.79, 205.28),
        (14.375, 4.737, 337.5, 24.93, 19.414, 6.873, 213.59, 205.86),
    ]
    with closing(NativePlayer(version, 0)) as bot:
        for i, row in enumerate(positions):
            arena.tick = 53 + i
            runner.x, runner.y, runner.h, runner.turret_heading = row[:4]
            scout.x, scout.y, scout.h, scout.turret_heading = (
                positions[-i-1] if retreat else row)[4:]
            if shield:
                scout.shield_until, scout.shield_hp = 80, 80
            command = bot.decide(arena)[runner.id]
        arena.step({runner.id: command, scout.id: Action(forward=1)})
        for _ in range(4):
            arena.step({scout.id: Action(forward=1)})
        return runner.shots, scout.hp, runner.skill_ready_at


class ApproachTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v219", "v222"):
            build_native(version)

    def test_hit_before_contact_without_burst(self):
        self.assertEqual(intercept("v219"), (0, 150, 0))
        self.assertEqual(intercept("v222"), (1, 126, 0))

    def test_avoid_spending_reload_on_shield_or_retreat(self):
        self.assertEqual(intercept("v222", shield=True), (0, 150, 0))
        self.assertEqual(intercept("v222", retreat=True), (0, 150, 0))


if __name__ == "__main__":
    unittest.main()
