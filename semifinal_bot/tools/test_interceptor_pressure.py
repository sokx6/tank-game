"""Focused checks for contact bursts and replacement tower pressure in V353.

Replay handovers preserve recorded enemy controls approximately. They check
specific decisions and cannot establish an online win rate.
"""

import json
import unittest
from contextlib import closing

from local_native import Action, NativePlayer, build_native
from replay_race import CACHE, field
from test_burst_followup import opening
from test_replay_handover import handover


CHARLES = "2405bcf88dc74658443faf44c171e4ef"
OWN_NAME = "我能做的到此为止"


def contact(version, *, shield=False):
    arena = field(0)
    arena.tick = 81
    runner, scout = arena.tanks[1], arena.tanks[3]
    for tank in arena.tanks:
        tank.skill_ready_at = tank.boost_ready_at = 999
        if tank not in (runner, scout):
            tank.hp, tank.respawn = 0, 999
    runner.x, runner.y = 12, 12
    runner.h, runner.turret_heading, runner.reload = 0, 90, 0
    runner.skill_ready_at = 0
    scout.x, scout.y = 12, 13.2
    scout.h, scout.turret_heading, scout.reload = 0, 270, 8
    if shield:
        scout.shield_hp, scout.shield_until = 80, 200
    rows = []
    with closing(NativePlayer(version, 0)) as player:
        for tick in range(8):
            action = player.decide(arena)[1]
            arena.step({1: action, 3: Action(x=(-1 if tick % 2 else 1), y=0)})
            rows.append(dict(tick=arena.tick, shots=runner.shots, hp=scout.hp,
                             skill=action.skill, fire=action.fire))
    return rows


class InterceptorPressureTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v352", "v353"):
            build_native(version)

    def compare_game(self, game, start, end, role):
        path = CACHE / f"{CHARLES}-{game}.json"
        if not path.is_file():
            self.skipTest(f"Missing official replay {path.name}")
        records = json.loads(path.read_bytes())
        side = records[0]["names"].index(OWN_NAME)
        index = next(i for i in range(10)
                     if field(i).terrain.name == records[0]["map"]["name"])
        return [handover(records, index, side, role, start, end, version, team=True)
                for version in ("v352", "v353")]

    def test_contact_burst_at_full_health(self):
        old, new = contact("v352"), contact("v353")
        self.assertFalse(old[0]["skill"])
        self.assertTrue(new[0]["skill"])
        self.assertEqual((old[3]["hp"], new[3]["hp"]), (126, 102))
        self.assertEqual((new[0]["tick"], new[3]["tick"]), (82, 85))

    def test_no_contact_shot_into_shield(self):
        for version in ("v352", "v353"):
            self.assertTrue(all(not row["fire"] and not row["skill"]
                                for row in contact(version, shield=True)))

    def test_preserve_opening_tower_and_gate_bursts(self):
        for index in (0, 8):
            with self.subTest(index=index):
                self.assertEqual(opening("v352", index), opening("v353", index))

    def test_spent_skill_preserves_single_round_timing(self):
        old, new = self.compare_game(7, 95, 155, 1)
        for key in ("hp", "tower", "home", "scout", "shots", "end"):
            self.assertEqual(old[key], new[key], key)

    def test_replace_pressure_in_two_unfinished_phases(self):
        for game, start, end in ((9, 225, 373), (10, 290, 420)):
            with self.subTest(game=game):
                old, new = self.compare_game(game, start, end, 0)
                self.assertLess(new["tower"], old["tower"])
                self.assertEqual(new["home"], old["home"])
                self.assertEqual(new["end"], old["end"])
                self.assertLess(new["max_seconds"], .2)


if __name__ == "__main__":
    unittest.main()
