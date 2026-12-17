"""Prepare a close return shot while preserving tower openings and queued bursts."""

import json
import math
import unittest
from contextlib import closing

from local_native import NativePlayer, build_native
from replay_race import CACHE, field
from test_burst_followup import opening
from test_hidden_burst_followup import hidden_contact, recorded_second_hit
from test_replay_handover import restore_record


MATCH = "e7d8a5e6ee6fe8953cce88198f050609"


def recorded_aim(version, *, tower_shield=None, enemy_shield=False):
    records = json.loads((CACHE / f"{MATCH}-6.json").read_bytes())
    index = next(i for i in range(10) if field(i).terrain.name == records[0]["map"]["name"])
    arena, fired = field(index), {}
    with closing(NativePlayer(version, 0)) as player:
        for record in records:
            restore_record(arena, record, fired)
            if arena.tick == 124:
                if tower_shield is not None:
                    arena.towers[1].shield_until = arena.tick + tower_shield
                if enemy_shield:
                    arena.tanks[3].shield_until = arena.tick + 20
                    arena.tanks[3].shield_hp = 80
            action = player.decide(arena)[1]
            if arena.tick == 124:
                return action, arena.tanks[1].reload
    raise AssertionError("Replay does not include tick 124")


class ShieldReloadAimTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v356", "v357"):
            build_native(version)

    def test_replay_prepares_return_fire_during_long_tower_shield(self):
        if not (CACHE / f"{MATCH}-6.json").exists():
            self.skipTest("Missing V356 game six replay")
        old, reload = recorded_aim("v356")
        new, _ = recorded_aim("v357")
        self.assertGreater(reload, 1)
        self.assertGreater(math.degrees(new.aim - old.aim), 70)
        self.assertFalse(new.fire)
        self.assertFalse(new.skill)
        self.assertEqual((old.x, old.y, old.boost),
                         (new.x, new.y, new.boost))

    def test_short_shield_reserves_tower_and_shielded_enemy_is_ignored(self):
        if not (CACHE / f"{MATCH}-6.json").exists():
            self.skipTest("Missing V356 game six replay")
        for options in ({"tower_shield": 8}, {"enemy_shield": True}):
            with self.subTest(options=options):
                self.assertEqual(recorded_aim("v356", **options),
                                 recorded_aim("v357", **options))

    def test_preserves_tower_and_gate_openings(self):
        for index in (0, 8):
            self.assertEqual(opening("v356", index), opening("v357", index))

    def test_preserves_hidden_automatic_followup(self):
        self.assertEqual(hidden_contact("v356"), hidden_contact("v357"))
        charles = CACHE / "8f1adde4ec8a1c5f5c2652cee7cc95bc-8.json"
        if charles.exists():
            self.assertEqual(recorded_second_hit("v356"), recorded_second_hit("v357"))


if __name__ == "__main__":
    unittest.main()
