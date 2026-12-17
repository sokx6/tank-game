"""Bound pending double-shot tracking using only the team's supplied observations."""

import json
import math
import unittest
from contextlib import closing

from local_native import Action, NativePlayer, build_native
from replay_race import CACHE, field, frames_of, recorded_driver
from test_burst_followup import opening
from test_interceptor_pressure import contact
from test_replay_handover import restore_record


CHARLES = "8f1adde4ec8a1c5f5c2652cee7cc95bc"


def hidden_contact(version, *, transition=None, grass=True):
    arena = field(0)
    arena.tick = 105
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
    rows = []
    with closing(NativePlayer(version, 0)) as player:
        for step in range(4):
            state = arena.frame(0)
            if step >= 2:
                state["tanks"] = [t for t in state["tanks"] if t["id"] != 3]
                if transition == "kill" and step == 2:
                    state["fx"].append(["kill", 1, scout.x, scout.y])
            if transition == "shield" and step == 1:
                for tank in state["tanks"]:
                    if tank["id"] == 3:
                        tank["shield"], tank["shield_hp"] = True, 80
            message = dict(type="state", frame=arena.tick, side=0, state=state)
            if step == 0:
                message["map"] = arena.public_map()
                message["map"]["grass"] = [[11, 12.8, 2, 2]] if grass else []
            reply = player.reply(message)
            command = next(a for a in reply["actions"] if a["id"] == 1)
            action = Action(**{k: v for k, v in command.items() if k != "id"})
            arena.step({1: action})
            rows.append(dict(tick=arena.tick, aim=action.aim, hp=scout.hp,
                             shots=runner.shots, skill=action.skill))
    return rows


def recorded_contact(version):
    path = CACHE / f"{CHARLES}-8.json"
    if not path.is_file():
        return None
    records = json.loads(path.read_bytes())
    index = next(i for i in range(10) if field(i).terrain.name == records[0]["map"]["name"])
    arena, fired, rows = field(index), {}, []
    with closing(NativePlayer(version, 0)) as player:
        for record in records[:118]:
            restore_record(arena, record, fired)
            # The first shot's own skill commitment is known at runtime.
            # The generic spectator reconstruction misses it before shot two.
            arena.tanks[1].burst_fire_at = 117 if 114 <= arena.tick < 117 else 0
            if arena.tick >= 114:
                arena.tanks[1].skill_ready_at = 234
            visible = any(t["id"] == 3 for t in arena.frame(0)["tanks"])
            action = player.decide(arena)[1]
            if 113 <= arena.tick <= 116:
                rows.append(dict(tick=arena.tick, visible=visible,
                                 aim=math.degrees(action.aim)))
    return rows


def recorded_second_hit(version):
    records = json.loads((CACHE / f"{CHARLES}-8.json").read_bytes())
    index = next(i for i in range(10) if field(i).terrain.name == records[0]["map"]["name"])
    arena, fired = field(index), {}
    with closing(NativePlayer(version, 0)) as player:
        for record in records[:117]:
            restore_record(arena, record, fired)
            arena.tanks[1].burst_fire_at = 117 if 114 <= arena.tick < 117 else 0
            if arena.tick >= 114:
                arena.tanks[1].skill_ready_at = 234
            actions = player.decide(arena)
        commands = recorded_driver(arena, frames_of(records), 1)
        commands.update(actions)
        arena.step(commands)
        return dict(tick=arena.tick, hp=arena.tanks[3].hp,
                    turret=arena.tanks[1].turret_heading)


class HiddenBurstTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v355", "v356"):
            build_native(version)

    def test_short_concealment_keeps_the_queued_round(self):
        old, new = hidden_contact("v355"), hidden_contact("v356")
        self.assertEqual([r["shots"] for r in new], [1, 1, 1, 2])
        self.assertEqual(old[:2], new[:2])
        self.assertLess(new[-1]["hp"], old[-1]["hp"])
        self.assertEqual(new[-1]["hp"], 102)

    def test_release_on_visible_kill_or_shield(self):
        for transition in ("kill", "shield"):
            with self.subTest(transition=transition):
                self.assertEqual(hidden_contact("v355", transition=transition),
                                 hidden_contact("v356", transition=transition))

    def test_no_hidden_followup_without_concealment(self):
        self.assertEqual(hidden_contact("v355", grass=False),
                         hidden_contact("v356", grass=False))

    def test_visible_contact_and_shield_behavior_unchanged(self):
        for shield in (False, True):
            self.assertEqual(contact("v355", shield=shield), contact("v356", shield=shield))

    def test_tower_and_gate_bursts_unchanged(self):
        for index in (0, 8):
            self.assertEqual(opening("v355", index), opening("v356", index))

    def test_charles_hidden_second_shot(self):
        old, new = recorded_contact("v355"), recorded_contact("v356")
        if old is None:
            self.skipTest("Missing Charles game eight replay")
        self.assertEqual(old[:-1], new[:-1])
        self.assertFalse(new[-1]["visible"])
        self.assertAlmostEqual(old[-1]["aim"], 37.84, delta=.2)
        self.assertGreater(new[-1]["aim"], 130)
        self.assertLess(new[-1]["aim"], 170)
        old_hit, new_hit = recorded_second_hit("v355"), recorded_second_hit("v356")
        self.assertEqual(old_hit["tick"], 117)
        self.assertLess(new_hit["hp"], old_hit["hp"])


if __name__ == "__main__":
    unittest.main()
