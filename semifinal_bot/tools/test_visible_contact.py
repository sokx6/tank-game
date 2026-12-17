"""Check cancelled close-contact moves against unknown sustained drive inputs.

The replay supplies only team observations to the candidate. The opponent
then holds a synthetic control. These probes do not measure PvP win rates.
"""

import json
import math
import unittest
from contextlib import closing

from local_native import Action, NativePlayer, build_native
from replay_race import CACHE, field
from test_burst_followup import opening
from test_hidden_burst_followup import hidden_contact, recorded_second_hit
from test_replay_handover import restore_record


MATCH = "4ccfd49a028513f878bd8ff436904354"


def probe(version, forward):
    path = CACHE / f"{MATCH}-3.json"
    records = json.loads(path.read_bytes())
    index = next(i for i in range(10) if field(i).terrain.name == records[0]["map"]["name"])
    arena, fired = field(index), {}
    with closing(NativePlayer(version, 1)) as player:
        for record in records[:109]:
            restore_record(arena, record, fired)
            commands = player.decide(arena)
        runner, marker = arena.tanks[4], arena.tanks[0]
        start = (runner.x,runner.y)
        positions, actions = [], []
        for _ in range(10):
            action = commands[4]
            actions.append((action.fire,action.skill,action.aim))
            arena.step({4:action,0:Action(forward=forward,turn=0)})
            positions.append((runner.x,runner.y))
            commands = player.decide(arena)
        return dict(travel=math.dist(start,positions[-1]), positions=positions,
                    actions=actions, times=player.times, hp=runner.hp)


class VisibleContactTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v357","v358"):
            build_native(version)

    def test_heading_drive_is_not_mistaken_for_a_stationary_marker(self):
        if not (CACHE / f"{MATCH}-3.json").exists():
            self.skipTest("Missing V357 game three replay")
        old,new=probe("v357",1),probe("v358",1)
        self.assertLess(old["travel"],.05)
        self.assertGreater(new["travel"],.6)
        self.assertGreaterEqual(new["hp"],old["hp"])
        self.assertLess(max(new["times"][1:]),.2)

    def test_other_marker_inputs_do_not_immobilize_the_escape(self):
        if not (CACHE / f"{MATCH}-3.json").exists():
            self.skipTest("Missing V357 game three replay")
        for forward in (0,-1):
            with self.subTest(forward=forward):
                self.assertGreater(probe("v358",forward)["travel"],.5)

    def test_preserves_tower_and_gate_openings(self):
        for index in (0,8):
            self.assertEqual(opening("v357",index),opening("v358",index))

    def test_preserves_short_concealed_burst_followup(self):
        self.assertEqual(hidden_contact("v357"),hidden_contact("v358"))
        if (CACHE / "8f1adde4ec8a1c5f5c2652cee7cc95bc-8.json").exists():
            self.assertEqual(recorded_second_hit("v357"),recorded_second_hit("v358"))


if __name__ == "__main__":
    unittest.main()
