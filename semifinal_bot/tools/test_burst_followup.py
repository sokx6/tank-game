"""Compare V325 automatic second rounds with V322 in the official example engine."""

import unittest
from contextlib import closing

from local_native import Action, NativePlayer, build_native
from replay_race import field


def contact(version, *, moving=False, transition=None):
    arena = field(0)
    arena.tick = 105
    runner, scout = arena.tanks[1], arena.tanks[3]
    for unit in arena.tanks:
        unit.skill_ready_at = unit.boost_ready_at = 999
        if unit not in (runner, scout):
            unit.hp, unit.respawn = 0, 999
    runner.x, runner.y = 12, 12
    runner.h, runner.turret_heading = 0, 90
    runner.skill_ready_at = runner.reload = 0
    scout.x, scout.y = 12, 13.2
    scout.h, scout.turret_heading = 0, 270
    history = []
    with closing(NativePlayer(version, 0)) as player:
        for step in range(4):
            if step == 1 and transition == "death":
                scout.hp, scout.respawn = 0, 99
            if step == 1 and transition == "shield":
                scout.shield_until, scout.shield_hp = 135, 80
            commands = {1: player.decide(arena)[1]}
            if moving:
                commands[3] = Action(x=1, y=0)
            arena.step(commands)
            history.append((runner.shots, scout.hp, runner.turret_heading))
    return history


def opening(version, index):
    arena = field(index)
    for unit in arena.tanks:
        if unit.side == 1:
            unit.hp, unit.respawn = 0, 999
    runner = arena.tanks[1]
    shots = []
    with closing(NativePlayer(version, 0)) as player:
        while arena.tick < 130:
            arena.step(player.decide(arena))
            if runner.fired:
                shots.append((arena.tick, runner.turret_heading))
            if shots and arena.tick >= shots[0][0] + 14:
                break
    return shots, arena.towers[1].hp, [c["hp"] for c in arena.public_map().get("cover", [])]


class BurstTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v322", "v325"):
            build_native(version)

    def test_retain_visible_target(self):
        for moving in (False, True):
            with self.subTest(moving=moving):
                old = contact("v322", moving=moving)
                new = contact("v325", moving=moving)
                self.assertEqual([r[0] for r in new], [1, 1, 1, 2])
                self.assertEqual(old[0], new[0])
                self.assertEqual(old[-1][1], 126)
                self.assertEqual(new[-1][1], 102)

    def test_release_target(self):
        for event in ("death", "shield"):
            with self.subTest(event=event):
                self.assertEqual(contact("v322", transition=event), contact("v325", transition=event))

    def test_keep_tower_and_gate_bursts(self):
        for index in (0, 8):
            with self.subTest(index=index):
                new = opening("v325", index)
                self.assertEqual(opening("v322", index), new)
                shots, tower, cover = new
                self.assertEqual(shots[1][0] - shots[0][0], 3)
                if index == 0:
                    self.assertLess(tower, 300)
                else:
                    self.assertEqual(cover[0], 0)


if __name__ == "__main__":
    unittest.main()
