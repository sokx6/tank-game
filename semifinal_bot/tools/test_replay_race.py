"""Regression checks for the staged volley and replay driver."""
from contextlib import closing
import math
import unittest

from local_native import NativePlayer, build_native
from replay_race import CACHE, field, frames_of, recorded_driver, run


def volley(version):
    # C5VCNC, game 3, the two blue launch positions at first lock.
    # The other four cars are absent and cooldowns are approximations.
    arena = field(4)
    arena.tick = 134
    for unit in arena.tanks:
        if unit.id not in (4, 5):
            unit.hp, unit.respawn = 0, 800
        unit.skill_ready_at = unit.boost_ready_at = 500
    assault, heavy = arena.tanks[4:6]
    assault.x, assault.y, assault.h, assault.turret_heading, assault.reload = 12.5, 1.5, 220.69, 121.76, 7
    heavy.x, heavy.y, heavy.h, heavy.turret_heading = 11.567, 4.505, 183.8, 126.6
    tower = arena.towers[0]
    tower.hp, tower.shields_used, tower.shield_until = 225, 1, 164
    unlocks, radii = [], []
    with closing(NativePlayer(version, 1)) as bot:
        while not arena.result and arena.tick < 325:
            unlock = tower.shield_until
            arena.step(bot.decide(arena))
            if arena.tick == unlock:
                unlocks.append(tower.hp)
            if arena.tick <= 249:
                radii.append(math.hypot(heavy.x-tower.x, heavy.y-tower.y))
    return unlocks, radii, tower.hp, arena.tick


ROOF = CACHE / "a38a9e3077c31d7e38616e4267b8046b-3.json"


class ReplayRaceTests(unittest.TestCase):
    def test_skip_incomplete_recording(self):
        with self.assertRaises(ValueError):
            frames_of([dict(frame=dict(tick=0)), dict(frame=dict(tick=2, result={"winner": 0}))])

    def test_recorded_reverse_respects_heading_and_speed(self):
        arena = field(4)
        unit = arena.tanks[0]
        initial = arena.frame(None, visuals=True)
        after = arena.frame(None, visuals=True)
        after["tanks"][0]["x"] -= .25
        cmd = recorded_driver(arena, [initial, after], 0)[0]
        self.assertEqual(cmd.forward, -1.)
        self.assertEqual(cmd.turn, 0.)
        origin = unit.x
        arena.step({0: cmd})
        self.assertAlmostEqual(origin-unit.x, .25)

    def test_outside_push_and_on_time(self):
        build_native("v130")
        unlocks, radii, hp, tick = volley("v130")
        self.assertEqual(unlocks, [177, 102, 27])
        self.assertGreater(min(radii), 9.)
        self.assertLessEqual(max(radii), 9.5)
        self.assertEqual(hp, 0)
        self.assertLess(tick, 310)

    @unittest.skipUnless(ROOF.is_file(), "needs the optional private replay cache")
    def test_observed_rooftop_corner(self):
        import json
        name = json.loads(ROOF.read_bytes())[0]["names"][0]
        for version in ("v127", "v130"):
            build_native(version)
        old, new = (run((ROOF, name, 5, v)) for v in ("v127", "v130"))
        self.assertEqual(old["target"], old["actual"])
        self.assertLess(new["error"], .1)
        self.assertEqual(new["target"], 0)
        self.assertLess(new["ticks"], old["deadline"])


if __name__ == "__main__":
    unittest.main()
