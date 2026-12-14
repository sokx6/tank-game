"""Short crossing in the gate lane from CJ8MWQ round 8."""
from contextlib import closing
import unittest

from local_native import Action, NativePlayer, build_native
from replay_race import field


def gate_contact(version):
    arena = field(8)
    scout, runner = arena.tanks[0], arena.tanks[4]
    for unit in arena.tanks:
        if unit.id not in (scout.id, runner.id):
            unit.hp, unit.respawn = 0, 900
        unit.skill_ready_at = unit.boost_ready_at = 500
    arena.towers[0].hp = 268
    runner.hp = 84
    positions = [
        (14.770, 9.874, 46.30, 358.38, 15.973, 9.840, 215.71, 170.70),
        (14.770, 9.874, 46.30, 358.38, 15.825, 9.639, 233.71, 169.43),
        (14.712, 9.769, 60.96, 322.38, 15.670, 9.443, 231.54, 168.17),
        (14.546, 9.581, 48.50, 317.59, 15.582, 9.209, 249.54, 151.57),
        (14.448, 9.355, 66.50, 328.34, 15.491, 8.976, 248.58, 155.40),
    ]
    with closing(NativePlayer(version, 0)) as bot:
        for tick, row in enumerate(positions, 94):
            arena.tick = tick
            scout.reload, runner.reload = 99-tick, 101-tick
            scout.x, scout.y, scout.h, scout.turret_heading = row[:4]
            runner.x, runner.y, runner.h, runner.turret_heading = row[4:]
            command = bot.decide(arena)[scout.id]
        arena.step({scout.id: command, runner.id: Action(turn=-1, forward=-1)})
    return scout.fired, runner.hp


class FirstSweepTests(unittest.TestCase):
    def test_reverse_in_the_gate(self):
        build_native("v167")
        build_native("v170")
        self.assertEqual(gate_contact("v167"), (True, 84))
        self.assertEqual(gate_contact("v170"), (True, 68))


if __name__ == "__main__":
    unittest.main()
