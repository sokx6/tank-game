"""Isolate the assault's firing decision on the rooftop approach."""
from contextlib import closing
import unittest

from local_native import NativePlayer, build_native
from replay_race import field


def firing_test(version, *, exposed=False, shield=False):
    # 9WWFHC game 6 at tick 110. Keep just the runner and its pursuer,
    # leave the latter stationary and approximate the cooldowns.
    arena = field(5)
    arena.tick = 110
    for tank in arena.tanks:
        if tank.id not in (0, 4):
            tank.hp, tank.respawn = 0, 980
        tank.boost_ready_at = 250
    scout, runner = arena.tanks[0], arena.tanks[4]
    scout.x, scout.y, scout.h, scout.turret_heading = 18.33, 11.494, 178.47, 181.76
    scout.reload = 9
    runner.x, runner.y, runner.h = 17.256, 11.474, 357.32
    runner.turret_heading, runner.hp = 177.32, 28
    if shield:
        scout.give_shield(arena.tick, 25, 80)
    if exposed:
        scout.x, scout.y = 8.2, 14.5
        runner.x, runner.y, runner.turret_heading = 8.2, 13.1, 206
    tower = arena.towers[0]
    tower.hp, arena.towers[1].hp = 277.22, 268
    used_burst = False
    with closing(NativePlayer(version, 1)) as player:
        for _ in range(11):
            action = player.decide(arena)[runner.id]
            used_burst |= action.skill
            arena.step({runner.id: action})
    return runner.shots, scout.hp, round(tower.hp, 2), used_burst


class BlockedResponseTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v136", "v139"):
            build_native(version)

    def test_shoot_back_when_wall_blocks_tower(self):
        self.assertEqual(firing_test("v136"), (0, 150, 277.22, False))
        self.assertEqual(firing_test("v139"), (1, 126, 277.22, False))

    def test_keep_round_against_shield(self):
        self.assertEqual(firing_test("v139", shield=True), (0, 150, 277.22, False))

    def test_first_burst_still_hits_open_tower(self):
        self.assertEqual(firing_test("v139", exposed=True), (2, 150, 245.22, True))


if __name__ == "__main__":
    unittest.main()
