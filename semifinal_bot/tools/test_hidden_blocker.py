"""Focused checks for the V354 hidden grass blocker inference.

Only reconstructed team observations reach the bot. Spectator coordinates
are used by assertions and the approximate recorded-opponent handover.
"""

import json
import math
import unittest
from contextlib import closing

from local_native import NativePlayer, build_native
from replay_race import CACHE, field
from test_burst_followup import opening
from test_interceptor_pressure import contact
from test_replay_handover import handover, restore_record


MATCH = "36746994e3e1ae5657ccf2ea8ba89eea"


class HiddenBlockerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v353", "v354"):
            build_native(version)

    def records(self):
        path = CACHE / f"{MATCH}-4.json"
        if not path.is_file():
            self.skipTest("Missing official 2V85JK game 4 replay")
        records = json.loads(path.read_bytes())
        index = next(i for i in range(10)
                     if field(i).terrain.name == records[0]["map"]["name"])
        return records, index

    def test_hidden_bearing_does_not_follow_failed_drive_direction(self):
        records, index = self.records()
        for version in ("v353", "v354"):
            arena, fired = field(index), {}
            with closing(NativePlayer(version, 0)) as player:
                for record in records[:134]:
                    restore_record(arena, record, fired)
                    action = player.decide(arena)[1]
                    if arena.tick not in (118, 133):
                        continue
                    runner, foe = arena.tanks[1], arena.tanks[3]
                    self.assertFalse(any(t["id"] == foe.id for t in arena.frame(0)["tanks"]))
                    bearing = math.atan2(foe.y-runner.y, foe.x-runner.x)
                    error = abs(math.degrees(math.remainder(action.aim-bearing, math.tau)))
                    if version == "v354":
                        self.assertLess(error, 15)
                    elif arena.tick == 133:
                        self.assertGreater(error, 35)

    def test_contact_escape_and_next_round_in_recorded_fragment(self):
        records, index = self.records()
        old, new = [handover(records, index, 0, 1, 122, 160, version, team=True)
                    for version in ("v353", "v354")]
        self.assertEqual(old["hp"], 0)
        self.assertGreater(new["hp"], 0)
        self.assertLess(new["scout"], old["scout"])
        self.assertLess(new["tower"], old["tower"])
        self.assertLess(new["max_seconds"], .2)

    def test_preserve_visible_contact_and_shield_handling(self):
        for shield in (False, True):
            self.assertEqual(contact("v353", shield=shield), contact("v354", shield=shield))

    def test_preserve_opening_tower_and_gate_bursts(self):
        for index in (0, 8):
            self.assertEqual(opening("v353", index), opening("v354", index))


if __name__ == "__main__":
    unittest.main()
