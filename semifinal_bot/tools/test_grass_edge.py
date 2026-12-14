"""Two grass entrances from CXMYS6. Only the scout receives observations."""
from contextlib import closing
import math
import unittest

from local_native import Action, NativePlayer, build_native
from replay_race import field


# Tick, scout position and headings, runner position. The gap between
# sightings stands in for the approach; the runner never appears through grass.
LAKE = (
    (172, 9.055, 5.415, 358.86, 111.91, 8., 7.459),
    (173, 8.823, 5.496, 340.86, 112.7, 7.869, 7.73),
    (174, 8.463, 5.503, 358.86, 109.23, 7.742, 7.996),
    (181, 8.005, 7.062, 280.2, 52.53, 7.617, 8.257),
    (182, 7.949, 7.374, 280.21, 51.24, 7.617, 8.257),
    (183, 7.949, 7.374, 280.23, 46.39, 7.689, 8.09),
)
DEPOT = (
    (81, 17.976, 11.533, 74.21, 229.64, 16.403, 9.881),
    (82, 17.976, 11.533, 92.21, 227.32, 16.403, 9.881),
    (83, 17.976, 11.533, 110.21, 228.21, 16.173, 9.784),
    (93, 16.29, 10.549, 26.09, 244.85, 15.942, 9.687),
    (94, 16.066, 10.439, 26.09, 255.83, 15.942, 9.687),
    (95, 16.066, 10.439, 26.08, 271.85, 15.942, 9.687),
)


def encounter(version, lake, final=False):
    arena = field(1 if lake else 8)
    scout, runner = arena.tanks[0], arena.tanks[4]
    for tank in arena.tanks:
        if tank.id not in (0, 4):
            tank.hp, tank.respawn = 0, 500
        tank.boost_ready_at = tank.skill_ready_at = 500
    scout.hp, runner.hp = (126, 4) if lake else (150, 84)
    home, away = arena.towers
    if lake:
        home.hp, home.shields_used, home.shield_until = 150, 2, 213
        away.hp, away.shields_used, away.shield_until = 225, 1, 193
    if final:
        away.hp, away.shields_used, away.shield_until = 50, 3, 0
    with closing(NativePlayer(version, 0)) as player:
        for row in LAKE if lake else DEPOT:
            arena.tick, scout.x, scout.y, scout.h, scout.turret_heading, runner.x, runner.y = row
            scout.reload = (195 if lake else 97) - arena.tick
            runner.reload = (197 if lake else 100) - arena.tick
            action = player.decide(arena)[0]
        visible = None
        until = arena.tick + 95
        while arena.tick < until and runner.alive and not arena.result:
            if visible is None and any(t["id"] == 4 for t in arena.frame(0)["tanks"]):
                visible = arena.tick
            opponent = Action(fire=True, aim=math.atan2(home.y-runner.y, home.x-runner.x))
            arena.step({0: action, 4: opponent})
            action = player.decide(arena)[0]
        return visible, runner.hp, home.hp, arena.tick


class GrassEdgeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v186", "v193"):
            build_native(version)

    def test_contact_against_wall(self):
        old = encounter("v186", True)
        self.assertEqual(old[1], 4)
        visible, hp, home, end = encounter("v193", True)
        self.assertIsNone(visible)
        self.assertEqual((hp, home, end), (0, 150, 195))

    def test_side_entrance(self):
        self.assertEqual(encounter("v186", False)[1], 84)
        seen, hp, _, end = encounter("v193", False)
        self.assertLessEqual(seen, 106)
        self.assertEqual(hp, 0)
        self.assertLessEqual(end, 176)

    def test_final_phase_takes_priority(self):
        self.assertEqual(encounter("v186", True, final=True), encounter("v193", True, final=True))


if __name__ == "__main__":
    unittest.main()
