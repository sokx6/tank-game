"""Compare single-vehicle or team decisions using cached official replays.

Uncontrolled tanks follow recorded inputs approximately. Visibility comes
from the engine. Shield HP, item use, smoke and queued burst shots cannot
always be recovered. These short probes do not predict series outcomes.
"""

import json
import unittest
from contextlib import closing
from dataclasses import replace

from local_native import NativePlayer, build_native
from replay_race import CACHE, field, frames_of, recorded_driver
from test_guard_strip_exit import restore
from arena import rehearsal as rules
from arena import rehearsal_combat as combat


CEQ6CX = "5134b6d79e1c64c536c7a3f01a51a4d8"
LT2GM5 = "d2286a7aef4d2c7f41bee7d79716638f"
JPFJAY = "b3738be611411d5d0e54d1da922ac880"
KTBGBF = "d035472c25621de3c29ede981645355f"
JWEWSR = "cba00a8f56e1a6ae01d4323fcf693fd6"
A2MG4N = "ebb32dfe7f63aee6f9eeb16f15b156a0"
LT4XBP = "0f0d18e29c36479a83b99bbc8895b479"
FOUR_X27AJ = "79784d42cf85ac2f2a310ec46b99d0f2"
D4BGCM = "fa3efb7708c8d24341a876f81a3a2925"
EIGHT_C9WH2 = "c7ca8630aba0228c2ae5c7672fda7a26"
ZXE9PS = "9d3ce106be033e0fb099ee421107c372"
WBX7LP = "417c72d75d8897d8d7931cfba4778bfb"
LAFEA3 = "45e2abe0a3c84d72c8b0897dae512ba6"
YMKWFU = "d9ba42fb7f41fd236fda8ccb4d668966"
US6U5Y = "486c2133d61e6492c099dcec38d3b02f"
F5XAHM = "3fd2d33a0ae4e540691dfaff58449061"
FIVE_ZP3TU = "43254decaad157eed690741d5f05a0f3"
SEVEN_9Z453 = "0860e901c09c2ce90f97c6a1252328dc"
R3U8HT = "54457ad21f10b8b5d20bbf6dd73e2fc7"
EIGHT_W7K9S = "ae1a532f36f75e01ba7b701e8304fc84"
RB96CV = "a089ecdbee0729f062d1b3df75b815fb"
YKGZW5 = "9afb80b29c38ee1a8961deea3b6108e2"
NINE_B67TR = "83ad1f83fd965eb0f3f20e05891da121"
NINE_N47T5 = "3215967ead1c67182f385ba2de73df9a"
CZ37SX = "3a18e8dd6c597718ac192b5c9cf82f47"
EIGHT_F8DRP = "580a2a6018ca438c9fc06b9bc6de0bba"
TBTKBD = "f41bf6eeab9dcd7f5444fd0a01651a3a"
FORMAL4_CHARLES = "e4-ddef78c857f6e4c5ec6581f44483266d"
FORMAL4_HYBRID = "e4-a8ac37dd7a252ebab2de0d374c33b6bf"
FORMAL4_XIAOMAO = "e4-a696864fab593e7af5085e7f38d63c0a"


def restore_record(arena, record, fired):
    """Spectator positions are filtered by the engine's own-team visibility."""
    frame = record["frame"]
    tick = frame["tick"]
    for event in frame["fx"]:
        if event[0] == "fire" and len(event) > 4:
            tank = arena.tanks[event[4]]
            tank.shots += 1
            if tank.role == "assault" and tick - fired.get(tank.id, -100) == combat.BURST_INTERVAL:
                tank.skill_ready_at = tick - combat.BURST_INTERVAL + combat.BURST_COOLDOWN
    restore(arena, frame, fired)
    # Replay effects carry team indices. Arena.frame expects the victim's
    # vehicle ID, then filters the knockout by line of sight and grass.
    arena.fx = []
    for kind, team, x, y, *_ in frame["fx"]:
        if kind != "kill":
            continue
        victims = [u for u in frame["tanks"] if u["side"] == team and not u["hp"]
                   and abs(u["x"]-x) < .001 and abs(u["y"]-y) < .001]
        if len(victims) == 1:
            arena.fx.append(dict(type=kind, side=victims[0]["id"], x=x, y=y))
    if record.get("map"):
        mapping = record["map"]
        arena.terrain = replace(arena.terrain, walls=tuple(tuple(r) for r in mapping["walls"]))
        arena.combat.map = arena.terrain
        arena.cover_revision = mapping.get("cover_revision", 0)
        for cover in mapping.get("cover", []):
            arena.combat.cover[cover["id"]].hp = cover["hp"]
    for row in frame["tanks"]:
        unit = arena.tanks[row["id"]]
        if unit.alive:
            unit.knocked_out, unit.respawn = None, 0
        elif unit.knocked_out is None:
            unit.knocked_out = tick
            unit.respawn = tick + row["respawn"] * rules.HZ
        if not row["shield"]:
            unit.shield_until = unit.shield_hp = 0
        elif unit.shield_until <= tick:
            unit.give_shield(tick, rules.SCOUT_SHIELD_DURATION, rules.SCOUT_SHIELD_HP)
            unit.skill_ready_at = tick + rules.SKILLS["scout"]
        if not row["boost"]:
            unit.boost_until = 0
        elif unit.boost_until <= tick:
            unit.boost_until = tick + rules.SCOUT_BOOST_TICKS
            unit.boost_ready_at = tick + rules.BOOST_COOLDOWN
    for row in frame.get("resources", []):
        resource = arena.resources[row["id"]]
        resource.hp = row["hp"]
        if not row["respawn"]:
            resource.ready_at = None
        elif resource.ready_at is None or resource.ready_at <= tick:
            resource.ready_at = tick + row["respawn"] * rules.HZ

    # Track by projectile ID. An assault can have two shots in flight at once.
    active = {s.id: s for s in arena.shots}
    arena.combat.shells = []
    render = frame["render_attack"]
    for (ident, owner), (x, y, _, dx, dy) in zip(render["shots"], frame["shots"], strict=True):
        unit = arena.tanks[owner]
        prev = active.get(ident)
        born, origin = (prev.born, prev.origin) if prev else (tick, (unit.x, unit.y))
        remaining = combat.DIRECT_RANGE - (tick - born + 1) * rules.R.SHELL_SPEED * rules.R.DT
        arena.shots.append(combat.Shell(
            ident, owner, x, y, dx, dy, combat.DIRECT_DAMAGE[unit.role], remaining=remaining,
            tower_damage=combat.DIRECT_TOWER_DAMAGE[unit.role], born=born, origin=origin,
            cover_damage=combat.ASSAULT_COVER_DAMAGE if unit.role == "assault" else 0))
        arena.combat._shell_id = max(arena.combat._shell_id, ident + 1)
    arena.combat.artillery = []
    for owner, flight in zip(render["flights"], frame["artillery_effects"]["flights"], strict=True):
        x, y, launch, impact, _, smoke, origin = flight
        arena.combat.artillery.append(combat.Artillery(owner, x, y, launch, impact, tuple(origin), smoke))


def handover(records, index, side, role, start, end, version, *, team=False):
    frames = frames_of(records)
    arena = field(index)
    if arena.terrain.name != records[0]["map"]["name"] or not 0 < start < end < len(frames):
        raise ValueError("Invalid replay map or tick range")
    unit = arena.tanks[side * 3 + role]
    tower = arena.towers[1 - side]
    fired, shots = {}, []
    with closing(NativePlayer(version, side)) as player:
        for record in records[:start + 1]:
            restore_record(arena, record, fired)
            actions = player.decide(arena)
        start_hp, first_damage = tower.hp, None
        while arena.tick < end and unit.alive and not arena.result:
            commands = recorded_driver(arena, frames, 1-side)
            if team:
                commands.update(actions)
            else:
                commands.update(recorded_driver(arena, frames, side))
                commands[unit.id] = actions[unit.id]
            arena.step(commands)
            if unit.fired:
                shots.append(arena.tick)
            if tower.hp < start_hp and first_damage is None:
                first_damage = arena.tick
            if unit.alive and arena.tick < end and not arena.result:
                actions = player.decide(arena)
        return dict(hp=unit.hp, scout=arena.tanks[(1-side)*3].hp,
                    assault=arena.tanks[(1-side)*3+1].hp, heavy=arena.tanks[(1-side)*3+2].hp,
                    tower=tower.hp, home=arena.towers[side].hp,
                    first=first_damage, shots=shots, end=arena.tick,
                    initial_seconds=player.times[0], max_seconds=max(player.times[1:]))


class HandoverTests(unittest.TestCase):
    def compare(self, match, game, index, side, role, starts, end, versions=("v327", "v328"), *, team=False):
        path = CACHE / f"{match}-{game}.json"
        if not path.is_file():
            self.skipTest(f"Missing official replay {path.name}")
        records = json.loads(path.read_bytes())
        for version in versions:
            build_native(version)
        for start in starts:
            old, new = [handover(records, index, side, role, start, end, v, team=team) for v in versions]
            with self.subTest(game=game, start=start):
                for result in (old, new):
                    self.assertLess(result["initial_seconds"], 3.0)
                    self.assertLess(result["max_seconds"], .2)
                self.assertGreaterEqual(new["hp"], old["hp"])
                self.assertLessEqual(new["tower"], old["tower"])
            yield start, old, new

    def test_solo_scout_restores_the_final_tower_lane(self):
        for _, old, new in self.compare(FORMAL4_CHARLES, 4, 7, 0, 0, (468, 470),
                                        570, ("v350", "v351"), team=True):
            self.assertEqual((old["home"], old["tower"]), (0, 33))
            self.assertEqual((new["home"], new["tower"]), (1, 0))
            self.assertEqual(new["first"], 508)
            self.assertEqual(new["end"], 562)
            # Recovering tower pressure deliberately leaves the opposing
            # assault alive. The objective takes priority over a knockout.
            self.assertGreater(new["assault"], old["assault"])

    def test_late_scout_return_is_still_a_loss(self):
        for _, old, new in self.compare(FORMAL4_CHARLES, 4, 7, 0, 0, (480,),
                                        570, ("v350", "v351"), team=True):
            self.assertEqual(new["home"], 0)
            self.assertEqual((old["tower"], new["tower"]), (33, 3))
            self.assertLess(new["first"], old["first"])

    def test_working_attack_pair_keeps_its_final_volley(self):
        for replay, game, index, start, end in ((FORMAL4_HYBRID, 7, 4, 245, 258),
                                               (FORMAL4_XIAOMAO, 2, 5, 242, 270)):
            for _, old, new in self.compare(replay, game, index, 0, 0, (start,), end,
                                            ("v350", "v351"), team=True):
                for key in ("hp", "scout", "assault", "heavy", "tower", "home", "first", "shots", "end"):
                    self.assertEqual(new[key], old[key])

    def test_assault_takes_free_edge_before_blind_entrance(self):
        for _, old, new in self.compare(US6U5Y, 5, 0, 0, 1, (46, 49, 51, 53), 168,
                                        ("v337", "v338"), team=True):
            self.assertGreater(new["hp"], old["hp"])
            self.assertEqual(new["shots"][-6:-4], [82, 85])
            self.assertLessEqual(new["tower"], 155)
            self.assertEqual(new["home"], old["home"])

    def test_inner_edge_of_divider_stays_open(self):
        # Track the scout through the finish. Tracking the assault ends
        # V337's replay early because it is knocked out at tick 117.
        for _, old, new in self.compare(US6U5Y, 9, 8, 0, 0, (51, 55, 63), 259,
                                        ("v337", "v338"), team=True):
            self.assertEqual(old["tower"], 88)
            self.assertEqual(old["home"], 0)
            self.assertEqual(new["tower"], 0)
            self.assertGreater(new["home"], 0)
            self.assertLess(new["end"], 259)

    def test_hidden_guard_blocks_an_apparently_clear_tower_lane(self):
        for start, old, new in self.compare(F5XAHM, 5, 5, 0, 1, (108, 112, 118, 127),
                                            220, ("v338", "v339"), team=True):
            self.assertEqual(old["hp"], 0)
            self.assertEqual(old["end"], 217)
            self.assertGreater(new["hp"], 0)
            self.assertEqual(new["tower"], 150)
            if start <= 112:
                self.assertEqual(new["shots"][:3], [116, 131, 146])

    def test_hidden_guard_pass_keeps_the_other_grass_lanes(self):
        for match, game, index, start in ((F5XAHM, 2, 0, 65), (US6U5Y, 4, 5, 134)):
            for _, old, new in self.compare(match, game, index, 1, 0, (start,), 235,
                                            ("v338", "v339"), team=True):
                self.assertEqual(new["home"], old["home"])
                self.assertEqual(new["tower"], old["tower"])
                self.assertEqual(new["shots"], old["shots"])

    def test_skip_historical_reversal_before_the_narrow_crossing(self):
        for match, game, starts in ((F5XAHM, 8, (29, 32, 35)), (US6U5Y, 2, (31,)),
                                    (KTBGBF, 6, (31,)), (LAFEA3, 9, (31,))):
            for _, old, new in self.compare(match, game, 4, 1, 1, starts, 154,
                                            ("v339", "v340"), team=True):
                self.assertGreater(new["hp"], old["hp"])
                self.assertLessEqual(new["first"], old["first"])

    def test_respawn_blocks_the_final_direct_volley(self):
        # The assault deliberately takes damage here. Compare tower
        # survival and enemy HP at the last recorded tick, not its own HP.
        for game, starts in ((1, (279, 282, 286)), (11, (284,))):
            for _, old, new in self.compare(FIVE_ZP3TU, game, 1, 0, 0, starts, 321,
                                            ("v339", "v340"), team=True):
                self.assertEqual(old["home"], 0)
                self.assertEqual(new["home"], 27)
                self.assertEqual(new["tower"], 13)
                self.assertLess(new["assault"], old["assault"])
                self.assertEqual(new["shots"], old["shots"])

    def test_last_volley_does_not_delay_existing_wins(self):
        for match, game, index, start, finish in ((FIVE_ZP3TU, 9, 4, 299, 333),
                                                 (US6U5Y, 4, 5, 341, 363),
                                                 (US6U5Y, 10, 6, 321, 362)):
            side = 0 if match == FIVE_ZP3TU else 1
            for _, old, new in self.compare(match, game, index, side, 1, (start,), finish,
                                            ("v339", "v340"), team=True):
                self.assertEqual(new["tower"], 0)
                self.assertGreaterEqual(new["home"], old["home"])
                self.assertLessEqual(new["end"], old["end"])

    def test_preserve_double_for_open_lane_instead_of_side_cover(self):
        for _, old, new in self.compare(SEVEN_9Z453, 11, 3, 0, 1, (260, 261),
                                        330, ("v340", "v341"), team=True):
            self.assertEqual(old["shots"][:2], [262, 265])
            self.assertEqual(new["shots"][:4], [262, 277, 306, 309])
            self.assertLess(new["first"], old["first"])
            self.assertEqual(new["home"], old["home"])

    def test_keep_existing_route_after_double_is_spent(self):
        for _, old, new in self.compare(SEVEN_9Z453, 5, 3, 0, 1, (269, 287),
                                        361, ("v340", "v341"), team=True):
            self.assertEqual(new["shots"], old["shots"])

    def test_finish_scout_after_it_crosses_the_station(self):
        for _, old, new in self.compare(FIVE_ZP3TU, 8, 0, 1, 0, (162, 164, 174),
                                        226, ("v340", "v341"), team=True):
            self.assertEqual(old["scout"], 6)
            self.assertEqual(new["scout"], 0)
            self.assertGreater(new["home"], old["home"])

    def test_scout_helps_pinned_assault(self):
        for _, old, new in self.compare(CEQ6CX, 10, 2, 1, 0, (82, 86, 88), 116):
            self.assertLess(new["scout"], old["scout"])

    def test_burst_finishes_passing_assault(self):
        for _, old, new in self.compare(CEQ6CX, 11, 2, 0, 1, (92, 95, 97), 104):
            self.assertGreater(old["assault"], 0)
            self.assertEqual(new["assault"], 0)
            self.assertEqual(new["shots"], [98, 101])

    def test_reload_move_shortens_final_flight(self):
        for _, old, new in self.compare(LT2GM5, 7, 3, 0, 1, (316, 338, 340), 360):
            self.assertEqual(new["first"], old["first"])
            self.assertGreater(old["tower"], 0)
            self.assertEqual(new["tower"], 0)
            self.assertLess(new["end"], old["end"])

    def test_heavy_passes_incoming_runner(self):
        for start, old, new in self.compare(JPFJAY, 4, 2, 0, 2, (65, 68, 70, 72, 74), 125):
            self.assertIsNone(old["first"])
            if start == 65:
                self.assertLess(new["assault"], old["assault"])
            else:
                self.assertIsNotNone(new["first"])
                self.assertLessEqual(new["first"], 95)

    def test_keep_double_shot_for_final_tower(self):
        for _, old, new in self.compare(KTBGBF, 7, 9, 0, 1, (265, 270, 275), 335, ("v328", "v329")):
            self.assertAlmostEqual(old["tower"], .5)
            self.assertEqual(new["tower"], 0)
            self.assertGreater(new["home"], 0)
            self.assertEqual(new["shots"][-2:], [322, 325])

    def test_finish_at_grass_edge(self):
        for _, old, new in self.compare(KTBGBF, 2, 5, 1, 0, (129, 132, 135), 155, ("v328", "v329")):
            self.assertEqual(old["assault"], 4)
            self.assertEqual(new["assault"], 0)

    def test_keep_contact_after_first_elimination(self):
        # With the visible knockout restored V328 also removes the heavy,
        # but it breaks contact for 41 ticks between the first two shots.
        for _, old, new in self.compare(KTBGBF, 3, 2, 0, 0, (115, 118, 122), 218, ("v328", "v329")):
            self.assertEqual(old["heavy"], 36)
            self.assertEqual(new["heavy"], 0)
            self.assertEqual(new["home"], old["home"])
            self.assertEqual(new["shots"][1]-new["shots"][0], 15)

    def test_unobserved_first_elimination(self):
        # Retain the previous regression case as a sensitivity check for
        # a missing knockout effect. Do not change the cached replay.
        path = CACHE / f"{KTBGBF}-3.json"
        if not path.is_file():
            self.skipTest(f"Missing official replay {path.name}")
        records = json.loads(path.read_bytes())
        frame = records[115]["frame"]
        self.assertTrue(any(e[0] == "kill" for e in frame["fx"]))
        frame["fx"] = [e for e in frame["fx"] if e[0] != "kill"]
        for version in ("v328", "v329"):
            build_native(version)
        for start in (115, 118, 122):
            with self.subTest(start=start):
                old, new = [handover(records, 2, 0, 0, start, 252, v) for v in ("v328", "v329")]
                self.assertGreater(old["heavy"], 0)
                self.assertEqual(new["heavy"], 0)
                self.assertGreater(new["home"], old["home"])

    def test_approaching_runner_reverses(self):
        for _, old, new in self.compare(KTBGBF, 8, 7, 1, 1, (68, 72, 73), 103, ("v328", "v329")):
            self.assertLess(new["assault"], old["assault"])

    def test_reserve_burst_across_last_lock(self):
        for _, old, new in self.compare(JWEWSR, 1, 0, 1, 1, (248, 254, 261), 380, ("v329", "v330")):
            self.assertEqual(old["tower"], 7)
            self.assertEqual(new["shots"][-4:], [345, 348, 363, 378])
            self.assertEqual(new["tower"], 0)
            self.assertLess(new["end"], 380)

    def test_uncontested_scout_stays_with_pair(self):
        for _, old, new in self.compare(JWEWSR, 4, 5, 0, 0, (65, 75, 86), 160, ("v329", "v330")):
            self.assertEqual(old["tower"], 161)
            self.assertEqual(new["tower"], 150)
            self.assertEqual(new["home"], old["home"])

    def test_scout_relieves_dying_runner(self):
        for _, old, new in self.compare(JWEWSR, 5, 9, 1, 0, (155, 173, 188), 278, ("v329", "v330")):
            self.assertEqual(old["tower"], 75)
            self.assertEqual(new["tower"], 33)
            self.assertEqual(new["home"], old["home"])

    def test_heavy_waits_for_useful_damage(self):
        for _, old, new in self.compare(A2MG4N, 1, 8, 0, 2, (297, 302, 308), 349, ("v329", "v330")):
            self.assertEqual(new["shots"], [316])
            self.assertEqual(new["tower"], 0)
            self.assertLess(new["end"], old["end"])

    def test_assault_avoids_duel_before_tower_lane(self):
        for _, old, new in self.compare(A2MG4N, 6, 0, 1, 1, (235, 241, 245), 326, ("v329", "v330")):
            self.assertEqual(old["shots"][:2], [246, 249])
            self.assertEqual(new["shots"][:3], [246, 264, 267])
            self.assertEqual(new["tower"], 0)

    def test_two_shots_left_on_pinned_heavy(self):
        for _, old, new in self.compare(LT4XBP, 2, 8, 1, 0, (95, 101, 105), 181, ("v330", "v331")):
            self.assertEqual(new["heavy"], 0)
            self.assertGreater(new["home"], old["home"])
            self.assertEqual(new["tower"], old["tower"])

    def test_step_out_before_firing_double(self):
        for _, old, new in self.compare(LT4XBP, 3, 6, 0, 1, (344, 350, 354), 425, ("v330", "v331")):
            self.assertEqual(old["tower"], 7)
            self.assertEqual(new["shots"][:2], [356, 359])
            self.assertGreater(new["home"], 0)
            self.assertEqual(new["tower"], 0)

    def test_track_assault_through_grass(self):
        for _, old, new in self.compare(D4BGCM, 3, 8, 1, 0, (69, 75, 78), 180, ("v331", "v332")):
            self.assertEqual(new["shots"][0], 80)
            self.assertGreater(old["assault"], 0)
            self.assertEqual(new["assault"], 0)
            self.assertGreater(new["home"], old["home"])

    def test_one_scout_shot_completes_heavy_cycle(self):
        for _, old, new in self.compare(D4BGCM, 4, 0, 0, 0, (250, 254, 257), 297, ("v331", "v332")):
            self.assertEqual(old["tower"], 76)
            self.assertEqual(new["tower"], 75)
            self.assertEqual(new["home"], old["home"])

    def test_isolated_low_health_runner_keeps_last_burst(self):
        for _, old, new in self.compare(EIGHT_C9WH2, 3, 2, 1, 1, (230, 234, 238), 310,
                                        ("v332", "v333"), team=True):
            self.assertEqual(old["tower"], 7)
            self.assertEqual(new["shots"][:4], [247, 262, 291, 294])
            self.assertEqual(new["tower"], 0)
            self.assertEqual(new["home"], 1)
            self.assertLess(new["end"], old["end"])

    def test_ignore_outgoing_runner_while_partner_returns(self):
        for _, old, new in self.compare(EIGHT_C9WH2, 7, 7, 1, 0, (223, 225, 227), 284, ("v332", "v333")):
            self.assertLess(new["tower"], old["tower"])
            self.assertGreater(new["hp"], old["hp"])
            self.assertEqual(new["home"], old["home"])

    def test_distant_scout_does_not_delay_last_burst(self):
        for _, old, new in self.compare(EIGHT_C9WH2, 9, 0, 1, 1, (309, 318, 320), 344, ("v332", "v333")):
            self.assertEqual(old["shots"][0], 323)
            self.assertEqual(new["shots"][:2], [324, 327])
            self.assertEqual(new["tower"], 0)
            self.assertGreater(new["home"], 0)
            self.assertEqual(new["end"], 343)

    def test_station_activates_under_contact(self):
        for _, old, new in self.compare(EIGHT_C9WH2, 8, 5, 0, 0, (115, 120, 122), 151,
                                        ("v333", "v334")):
            self.assertEqual(old["heavy"], 20)
            self.assertEqual(new["heavy"], 0)
            self.assertEqual(old["shots"], new["shots"])
            self.assertEqual(new["shots"], [126, 141])
            self.assertEqual(old["home"], new["home"])

    def test_station_blocks_runner_contact(self):
        for _, old, new in self.compare(D4BGCM, 6, 2, 0, 0, (111, 117, 120), 170,
                                        ("v333", "v334")):
            self.assertEqual(old["assault"], 4)
            self.assertEqual(new["assault"], 0)
            self.assertGreater(new["home"], old["home"])

    def test_outer_lane_covers_heavy_reload(self):
        for _, old, new in self.compare(ZXE9PS, 9, 2, 1, 0, (222, 228, 232), 303,
                                        ("v333", "v334")):
            self.assertEqual(old["tower"], 86)
            self.assertEqual(new["tower"], 75)
            self.assertGreater(new["hp"], old["hp"])
            self.assertEqual(new["home"], old["home"])

    def test_intercept_column_protects_home(self):
        # Intercepting the column can cost personal HP and an early
        # tower shot. Compare the whole team at the original finish.
        path = CACHE / f"{ZXE9PS}-4.json"
        if not path.is_file():
            self.skipTest(f"Missing official replay {path.name}")
        records = json.loads(path.read_bytes())
        for version in ("v333", "v334"):
            build_native(version)
        for start in (31, 38, 43):
            with self.subTest(start=start):
                old, new = [handover(records, 5, 0, 0, start, 232, v, team=True)
                            for v in ("v333", "v334")]
                self.assertEqual(new["tower"], old["tower"])
                self.assertGreater(new["home"], old["home"])
                self.assertGreater(new["home"], new["tower"])
                self.assertLess(new["heavy"], old["heavy"])
                self.assertLess(new["max_seconds"], .2)

    def test_assault_takes_edge_before_opposing_pair_meets(self):
        for _, old, new in self.compare(EIGHT_C9WH2, 3, 2, 1, 1, (40, 43, 47), 165,
                                        ("v334", "v335"), team=True):
            self.assertEqual(old["first"], 105)
            self.assertEqual(new["first"], 80)
            self.assertEqual(old["tower"], 225)
            self.assertEqual(new["tower"], 150)
            self.assertEqual(new["home"], old["home"])

    def test_opposing_assault_stays_on_bridge(self):
        for _, old, new in self.compare(WBX7LP, 1, 2, 1, 1, (45, 48, 50), 161,
                                        ("v334", "v335"), team=True):
            self.assertEqual(old["assault"], 4)
            self.assertEqual(new["assault"], 0)
            self.assertEqual(new["home"], old["home"])
            self.assertGreater(new["hp"], old["hp"])

    def test_returning_assault_avoids_home_corner(self):
        for _, old, new in self.compare(WBX7LP, 6, 3, 0, 1, (189, 194, 199), 324,
                                        ("v334", "v335"), team=True):
            self.assertEqual(old["tower"], 1)
            self.assertIn(257, new["shots"])
            self.assertEqual(new["tower"], 0)
            self.assertEqual(new["home"], 1)
            self.assertLess(new["end"], old["end"])

    def test_scout_locks_while_heavy_skips_redundant_shot(self):
        for _, old, new in self.compare(WBX7LP, 7, 9, 1, 2, (169, 170, 172), 317,
                                        ("v335", "v336"), team=True):
            self.assertEqual(old["first"], 178)
            self.assertEqual(new["first"], old["first"])
            self.assertEqual(new["shots"], [203, 238, 273, 308])
            self.assertEqual(old["tower"], 13)
            self.assertEqual(new["tower"], 0)
            self.assertEqual(new["home"], 17)
            self.assertEqual(new["end"], 313)

    def test_no_early_heavy_shot_when_third_lock_is_covered(self):
        for _, old, new in self.compare(WBX7LP, 9, 1, 1, 2, (277, 282), 330,
                                        ("v335", "v336"), team=True):
            self.assertEqual(old["first"], new["first"])
            self.assertEqual(new["shots"], [305])
            self.assertEqual(old["home"], new["home"])
            self.assertEqual(new["tower"], 0)

    def test_late_return_keeps_bend_past_the_heavy(self):
        for _, old, new in self.compare(LAFEA3, 6, 3, 0, 1, (248, 251, 257, 262), 345,
                                        ("v335", "v336"), team=True):
            self.assertEqual(old["tower"], 23)
            self.assertEqual(new["home"], 49)
            self.assertEqual(new["tower"], 0)
            self.assertEqual(new["end"], 334)

    def test_scout_keeps_the_tower_lane_beside_a_station(self):
        for _, old, new in self.compare(LAFEA3, 2, 2, 0, 0, (248, 256, 261, 264), 381,
                                        ("v336", "v337"), team=True):
            self.assertEqual(old["tower"], 33)
            self.assertGreater(new["hp"], old["hp"])
            self.assertEqual(new["tower"], 0)
            self.assertEqual(new["home"], 75)
            self.assertLess(new["end"], old["end"])

    def test_shield_window_near_station(self):
        for _, old, new in self.compare(YMKWFU, 8, 2, 0, 0, (252, 267, 272), 341,
                                        ("v336", "v337"), team=True):
            self.assertEqual(old["tower"], 43)
            self.assertEqual(new["tower"], 23)
            self.assertGreater(new["hp"], old["hp"])
            self.assertGreater(new["home"], old["home"])

    def test_contested_rim_shot_preserves_the_next_heavy_cycle(self):
        for _, old, new in self.compare(NINE_B67TR, 5, 9, 0, 0, (290, 296, 298),
                                        371, ("v345", "v346"), team=True):
            self.assertEqual(old["shots"], new["shots"])
            self.assertEqual(old["first"], new["first"])
            self.assertEqual((old["home"], old["tower"]), (0, 13))
            self.assertEqual((new["home"], new["tower"]), (11, 0))
            self.assertEqual(new["end"], 366)

    def test_keep_double_past_distant_healthy_heavy_during_shield(self):
        for _, old, new in self.compare(YKGZW5, 4, 7, 0, 1, (213, 215, 220, 225),
                                        380, ("v345", "v346"), team=True):
            self.assertEqual(old["shots"][:2], [226, 229])
            self.assertEqual(new["shots"][:2], [226, 243])
            self.assertEqual(new["tower"], 0)
            self.assertGreaterEqual(new["home"], old["home"])
            self.assertLessEqual(new["end"], old["end"])
        for _, old, new in self.compare(LAFEA3, 3, 7, 1, 1, (230, 235), 330,
                                        ("v345", "v346"), team=True):
            self.assertEqual(new["shots"][:3], [236, 311, 314])
            self.assertEqual(new["home"], old["home"])
            self.assertLess(new["end"], old["end"])

    def test_scout_moves_before_lock_to_avoid_the_pursuer_on_landing(self):
        # Follow the respawned assault so a scout death cannot truncate the comparison.
        for _, old, new in self.compare(YKGZW5, 4, 7, 0, 1, (209, 213, 215, 217),
                                        380, ("v344", "v345"), team=True):
            self.assertEqual(new["tower"], 0)
            self.assertGreaterEqual(new["home"], old["home"])
            self.assertLess(new["end"], old["end"])

    def test_scout_covers_a_runner_slowing_down_in_flight(self):
        for _, old, new in self.compare(RB96CV, 8, 5, 0, 0, (76, 80), 186,
                                        ("v344", "v345"), team=True):
            self.assertEqual(new["shots"][0], 81)
            self.assertEqual(new["assault"], 0)
            self.assertGreater(new["home"], old["home"])
        for _, old, new in self.compare(R3U8HT, 7, 6, 1, 0, (254, 256), 261,
                                        ("v344", "v345"), team=True):
            self.assertEqual(new["shots"], [257])
            self.assertGreater(old["assault"], 0)
            self.assertEqual(new["assault"], 0)

    def test_assault_uses_shield_time_for_a_clear_pair_past_the_wall(self):
        for match, game, starts in [(RB96CV, 5, (140, 146, 148, 151, 153)), (EIGHT_W7K9S, 9, (140, 147))]:
            for _, old, new in self.compare(match, game, 7, 1, 1, starts,
                                            204, ("v343", "v344"), team=True):
                self.assertEqual(old["shots"][:2], [154, 169])
                self.assertEqual(new["shots"][:2], [159, 174])
                self.assertEqual(new["end"], 204)
                self.assertEqual(new["scout"], 0)
                self.assertGreater(new["hp"], old["hp"])

    def test_scout_uses_one_observation_before_a_turning_runner(self):
        for _, old, new in self.compare(EIGHT_W7K9S, 4, 3, 0, 0, (83, 125, 142, 143),
                                        223, ("v342", "v343"), team=True):
            self.assertIn(144, old["shots"])
            self.assertEqual([t for t in new["shots"] if 144 <= t <= 175], [145, 160, 175])
            self.assertEqual(new["assault"], 0)
            self.assertEqual(new["tower"], old["tower"])
            self.assertGreater(new["home"], old["home"])

    def test_scout_dodges_lethal_round_during_tower_reload(self):
        for start, old, new in self.compare(EIGHT_F8DRP, 8, 6, 1, 0,
                                           (230, 244, 249, 251, 252), 362,
                                           ("v348", "v349"), team=True):
            self.assertEqual((old["hp"], old["end"]), (0, 254))
            self.assertEqual((new["hp"], new["end"]), (20, 333))
            self.assertEqual((new["home"], new["tower"]), (75, 0))
            if start < 250:
                self.assertIn(250, new["shots"])

    def test_heavy_passes_scout_and_heavy_on_the_crossing(self):
        # The tracked heavy may die before the shared 148-frame deadline.
        for _, old, new in self.compare(TBTKBD, 5, 2, 1, 2, (50, 57), 148,
                                        ("v349", "v350"), team=True):
            self.assertEqual((old["hp"], old["end"]), (0, 114))
            self.assertGreater(new["hp"], 50)
            self.assertEqual((new["end"], new["tower"]), (148, 225))
            self.assertEqual(new["assault"], 0)

    def test_opening_pass_team_effect_and_counterexamples(self):
        path = CACHE / f"{TBTKBD}-5.json"
        if not path.is_file():
            self.skipTest(f"Missing official replay {path.name}")
        records = json.loads(path.read_bytes())
        for version in ("v349", "v350"):
            build_native(version)
        # Track the scout so the old heavy's knockout cannot truncate the
        # comparison. Opponents still follow recorded actions approximately.
        for start in (50, 57, 60):
            old, new = [handover(records, 2, 1, 0, start, 294, v, team=True)
                        for v in ("v349", "v350")]
            with self.subTest(game=5, start=start):
                self.assertGreater(new["home"], old["home"])
                self.assertLess(new["tower"], old["tower"])
        # This earlier starting point is a counterexample. The old team
        # finishes sooner, while the new team has one HP of tower left.
        old, new = [handover(records, 2, 1, 0, 45, 294, v, team=True)
                    for v in ("v349", "v350")]
        self.assertEqual((old["tower"], old["end"]), (0, 281))
        self.assertEqual((new["tower"], new["end"]), (1, 294))
        self.assertEqual(new["home"], old["home"])

        # A single-marker encounter on another map must retain its original
        # team result. This case regressed under the broader initial rule.
        path = CACHE / f"{TBTKBD}-1.json"
        if not path.is_file():
            self.skipTest(f"Missing official replay {path.name}")
        records = json.loads(path.read_bytes())
        for start in (45, 60):
            old, new = [handover(records, 1, 1, 0, start, 320, v, team=True)
                        for v in ("v349", "v350")]
            with self.subTest(game=1, start=start):
                for key in ("home", "tower", "end", "shots"):
                    self.assertEqual(new[key], old[key])

    def test_assault_passes_the_last_screen_outside_the_gate(self):
        for _, old, new in self.compare(CZ37SX, 7, 8, 0, 1, (330, 340, 345), 375,
                                        ("v347", "v348"), team=True):
            self.assertEqual((old["home"], old["tower"]), (0, 15))
            self.assertEqual((new["home"], new["tower"]), (43, 0))
            self.assertEqual(new["shots"][-2:], [364, 367])
            self.assertEqual(new["end"], 369)
            self.assertGreater(new["scout"], old["scout"])

    def test_intercept_crossing_assault_before_it_leaves_the_bridge(self):
        for _, old, new in self.compare(NINE_N47T5, 3, 2, 0, 1, (42, 44, 46, 47), 128,
                                        ("v346", "v347"), team=True):
            self.assertEqual(old["assault"], 36)
            self.assertEqual(new["assault"], 0)
            self.assertEqual(new["shots"][2:5], [83, 86, 101])
            self.assertEqual(new["tower"], 225)
            self.assertGreaterEqual(new["home"], old["home"])

    def test_wait_one_move_for_crossing_assault_inside_splash(self):
        for _, old, new in self.compare(FIVE_ZP3TU, 5, 2, 0, 2, (44, 47), 61,
                                        ("v346", "v347"), team=True):
            self.assertEqual(old["shots"], [48])
            self.assertEqual(new["shots"], [49])
            self.assertLessEqual(new["assault"], old["assault"] - 16)

    def test_reserve_double_while_returning_during_shield(self):
        for _, old, new in self.compare(R3U8HT, 6, 0, 0, 1, (256, 260, 263), 347,
                                        ("v341", "v342"), team=True):
            self.assertEqual(old["shots"][:2], [264, 267])
            self.assertEqual(new["shots"][:3], [264, 290, 293])
            self.assertEqual(new["home"], old["home"])
            self.assertLess(new["tower"], old["tower"])

    def test_distant_scout_does_not_cost_last_double(self):
        for _, old, new in self.compare(YMKWFU, 11, 0, 1, 1, (244, 248), 384,
                                        ("v336", "v337"), team=True):
            self.assertEqual(old["shots"][:2], [250, 253])
            self.assertEqual((old["home"], old["tower"]), (0, 0))
            self.assertEqual(new["shots"][-3:], [351, 354, 369])
            self.assertEqual((new["home"], new["tower"]), (1, 0))
            self.assertEqual(new["end"], 375)

    def test_release_pinned_scout_during_reload(self):
        path = CACHE / f"{FOUR_X27AJ}-3.json"
        if not path.is_file():
            self.skipTest(f"Missing official replay {path.name}")
        records = json.loads(path.read_bytes())
        # Spectator rounding gives the touching pair a gap of .75964.
        # At less than .76 the engine rejects even separating moves.
        # Perturb the same last recorded digit for both versions.
        for row in records[213:249]:
            row["frame"]["tanks"][2]["x"] -= .001
        for version in ("v330", "v331"):
            build_native(version)
        for start in (238, 244, 248):
            with self.subTest(start=start):
                old, new = [handover(records, 4, 0, 0, start, 256, v) for v in ("v330", "v331")]
                self.assertEqual(old["shots"], new["shots"])
                self.assertEqual(new["tower"], 0)
                self.assertLess(new["end"], old["end"])


if __name__ == "__main__":
    unittest.main()
