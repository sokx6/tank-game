"""Check the choice between two attackers in G799DG, round 4, tick 96."""
from contextlib import closing
import unittest

from local_native import Action, NativePlayer, build_native
from replay_race import field


def sample(version, hp=13.6, final=False, shift=0, moving=False):
    arena = field(5)
    scout, runner, heavy = arena.tanks[0], arena.tanks[4], arena.tanks[5]
    for tank in arena.tanks:
        tank.skill_ready_at = tank.boost_ready_at = 500
        if tank.id not in (0, 4, 5):
            tank.hp, tank.respawn = 0, 500
    scout.x, scout.y, scout.h, scout.turret_heading = 14.469, 6.527, 161.82, 161.82
    heavy.x, heavy.y, heavy.h, heavy.turret_heading = 13.419+shift, 6.736, 108.87, 144.64
    runner.x, runner.y, runner.h, runner.hp = 14.66, 17.96, 144.6, 52
    arena.tick = 96
    scout.reload = heavy.reload = 15
    heavy.hp = hp
    base, target = arena.towers
    base.hp, target.hp = 252.32, 281.57
    if final:
        target.hp, target.shields_used = 30, 3
    visible = 0
    with closing(NativePlayer(version, 0)) as player:
        while arena.tick < 116 and heavy.alive:
            visible += any(u["id"] == 5 for u in arena.frame(0)["tanks"])
            cmd = player.decide(arena)[0]
            arena.step({0: cmd, 5: Action(y=1 if moving else 0)})
    return arena.tick, heavy.hp, visible, round(scout.y, 2)


class ScoutFinishTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v211", "v212"):
            build_native(version)

    def test_keeps_grass_vision_until_first_reload(self):
        self.assertEqual(sample("v211")[:3], (116, 13.6, 4))
        for dx in (-.22, 0., .18):
            with self.subTest(shift=dx):
                self.assertEqual(sample("v212", shift=dx)[:3], (111, 0, 15))

    def test_releases_if_target_moves_away(self):
        _, _, visible, y = sample("v212", moving=True)
        self.assertLess(visible, 10)
        self.assertGreater(y, 10)

    def test_no_change_during_final_phase_or_multi_hit_chase(self):
        for settings in ({"final": True}, {"hp": 30}):
            self.assertEqual(sample("v211", **settings), sample("v212", **settings))


if __name__ == "__main__":
    unittest.main()
