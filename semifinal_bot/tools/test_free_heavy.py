"""VG35D2 round 1, suspended platform, first pass through the blockade."""
import unittest
from contextlib import closing
from local_native import NativePlayer, build_native
from replay_race import field


def unblock(version, hp=70, protected=False):
    arena = field(2)
    arena.tick = 120
    for t in arena.tanks:
        if t.id not in (1, 2, 3):
            t.hp, t.respawn = 0, 900
        t.boost_ready_at = t.skill_ready_at = 500
    runner, heavy, scout = arena.tanks[1:4]
    runner.x, runner.y, runner.h, runner.turret_heading = 19.761, 16.384, 335.56, 336.82
    runner.reload = 4
    heavy.x, heavy.y, heavy.h, heavy.hp = 17.918, 17.913, 45., 52
    heavy.reload = 21
    scout.x, scout.y, scout.h, scout.hp = 18.49, 17.377, 80.71, hp
    if protected:
        scout.shield_hp, scout.shield_until = 80, 145
    releases = []
    with closing(NativePlayer(version, 0)) as p:
        while arena.tick < 143:
            action = p.decide(arena)[runner.id]
            arena.step({runner.id: action})
            if runner.fired:
                releases.append(arena.tick)
    return scout.hp, releases, runner.skill_ready_at


class FreeHeavyTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v289", "v290"):
            build_native(version)

    def test_one_assist_before_the_tower_lane(self):
        self.assertEqual(unblock("v289")[:2], (70, []))
        self.assertEqual(unblock("v290")[:2], (46, [126]))

    def test_preserve_shield_and_existing_finisher(self):
        for opts in (dict(protected=True), dict(hp=24), dict(hp=120)):
            with self.subTest(options=opts):
                self.assertEqual(unblock("v289", **opts), unblock("v290", **opts))


if __name__ == "__main__":
    unittest.main()
