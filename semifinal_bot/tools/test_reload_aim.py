"""Check late-reload turret preparation and preserve tower and gate bursts."""

import unittest
from contextlib import closing

from local_native import NativePlayer, build_native
from replay_race import field
from test_burst_followup import opening


def contact(version, *, shield=False):
    arena = field(0)
    arena.tick = 105
    runner, enemy = arena.tanks[1], arena.tanks[4]
    for unit in arena.tanks:
        unit.skill_ready_at = unit.boost_ready_at = 999
        if unit not in (runner, enemy):
            unit.hp, unit.respawn = 0, 999
    runner.x, runner.y = 12, 12
    runner.h, runner.turret_heading, runner.reload = 0, 270, 6
    enemy.x, enemy.y = 12, 13.2
    enemy.h, enemy.turret_heading, enemy.reload = 0, 90, 12
    if shield:
        enemy.shield_until, enemy.shield_hp = 200, 80
    history = []
    player = NativePlayer(version, 0)
    try:
        for _ in range(12):
            action = player.decide(arena)[1]
            loaded = runner.reload <= 1
            arena.step({1:action})
            history.append((arena.tick, runner.shots, enemy.hp, action.aim,
                            action.fire, action.skill, loaded))
    finally:
        player.close()
    return history


class ReloadAimTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v351","v352"):
            build_native(version)

    def test_prepares_before_loaded_and_hits_two_ticks_earlier(self):
        old, new = contact("v351"), contact("v352")
        self.assertEqual(next(r[0] for r in old if r[1]),113)
        self.assertEqual(next(r[0] for r in new if r[1]),111)
        self.assertEqual(next(r[0] for r in old if r[2]<100),114)
        self.assertEqual(next(r[0] for r in new if r[2]<100),112)
        self.assertTrue(all(not r[4] and not r[5] for r in new if not r[6]))

    def test_shield_does_not_create_a_shot(self):
        self.assertEqual(contact("v351",shield=True),contact("v352",shield=True))

    def test_preserves_tower_and_gate_bursts(self):
        for index in (0,8):
            with self.subTest(index=index):
                self.assertEqual(opening("v351",index),opening("v352",index))


if __name__ == "__main__":
    unittest.main()
