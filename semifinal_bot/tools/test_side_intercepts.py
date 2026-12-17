"""Short, fixed-command regressions for observed map-side decisions."""

from contextlib import closing
import json
import unittest

from build import BUILD, build
from local_match import ProcessPlayer
from replay_race import CACHE, MAPS, field, frames_of, recorded_driver


def replay_segment(records, side, version, end):
    arena = field(next(i for i in range(MAPS)
                       if field(i).terrain.name == records[0]["map"]["name"]))
    frames = frames_of(records)
    if not (BUILD / f"{version}.exe").exists():
        build(version)
    with closing(ProcessPlayer(BUILD / f"{version}.exe", side)) as player:
        while arena.tick < end and not arena.result:
            actions = player.decide(arena)
            actions.update(recorded_driver(arena, frames, 1-side))
            arena.step(actions)
    return arena


def branch_mortar(records, side, version, start, end):
    """Warm the driver with observed hulls, then replay with skills disabled.

    Commands, existing projectiles, respawns and visibility are approximate.
    Use this to compare reactions to a late pursuit, not to infer live wins.
    """
    arena = field(next(i for i in range(MAPS)
                       if field(i).terrain.name == records[0]["map"]["name"]))
    frames = frames_of(records)
    if not (BUILD / f"{version}.exe").exists():
        build(version)
    last = [-99] * 6
    launches = []
    with closing(ProcessPlayer(BUILD / f"{version}.exe", side)) as player:
        while arena.tick < end and not arena.result:
            tick = arena.tick
            if tick <= start:
                frame = frames[tick]
                for row in frame["towers"]:
                    tower = arena.towers[row["side"]]
                    tower.hp = row["hp"]
                    tower.shields_used = 3 - row["locks"]
                    tower.shield_until = tick + row["shield_ticks"]
                for event in frame["fx"]:
                    if event[0] == "fire" and len(event) > 4:
                        last[event[4]] = tick
                for row in frame["tanks"]:
                    tank = arena.tanks[row["id"]]
                    tank.x, tank.y, tank.hp = row["x"], row["y"], row["hp"]
                    tank.h, tank.turret_heading = row["heading"], row["turret_heading"]
                    tank.respawn = tick + 10 * row["respawn"] if tank.hp <= 0 else 0
                    tank.shield_until = tick + int(row["shield"])
                    tank.skill_ready_at = tank.boost_ready_at = 500
                    cycle = 35 if tank.role == "heavy" else 15
                    tank.reload = max(0, last[tank.id] + cycle - tick)
            actions = player.decide(arena)
            actions.update(recorded_driver(arena, frames, 1-side))
            arena.step(actions)
            if tick >= start and arena.tanks[side*3 + 2].fired:
                launches.append(arena.tick)
    return arena, launches


class SideIntercepts(unittest.TestCase):
    def replay(self, key):
        path = CACHE / f"{key}.json"
        if not path.is_file():
            self.skipTest(f"Missing cached replay {key}")
        return json.loads(path.read_bytes())

    def test_red_grass_screens_opening_burst_without_losing_our_volley(self):
        data = self.replay("4cd32c96b9c300a96d7483b715d4b0aa-1")
        old, new = (replay_segment(data, 0, v, 84) for v in ("v383", "v384"))
        self.assertEqual(old.towers[0].hp, 268)
        self.assertEqual(new.towers[0].hp, 300)
        self.assertEqual(new.towers[1].hp, old.towers[1].hp)
        self.assertEqual(new.towers[1].hp, 268)

    def test_moon_return_advances_three_consecutive_launches(self):
        data = self.replay("321df0650b0510211b0362ee47fa3a74-2")
        old, before = branch_mortar(data, 1, "v386", 235, 381)
        new, after = branch_mortar(data, 1, "v387", 235, 381)
        self.assertEqual(before[:3], [272, 307, 342])
        self.assertEqual(after[:3], [267, 302, 337])
        self.assertEqual(old.towers[0].hp, 13)
        self.assertEqual(new.towers[0].hp, 0)

    def test_station_runner_passes_below_oncoming_runner(self):
        data = self.replay("b65f9cd18a94410cf560c9c9c508755a-7")
        old, new = (replay_segment(data, 0, v, 114) for v in ("v386", "v387"))
        self.assertGreater(old.towers[1].hp, 225)
        self.assertEqual(new.towers[1].hp, 225)

    def test_roof_runner_waits_for_double_and_converts_last_hit(self):
        data = self.replay("d150f3bd35f506f45ee015a1ed070725-4")
        old, new = (replay_segment(data, 0, v, 259) for v in ("v387", "v388"))
        self.assertEqual(old.towers[1].hp, 1)
        self.assertEqual(new.towers[1].hp, 0)
        self.assertGreater(new.towers[0].hp, 0)
        self.assertLess(new.tick, old.tick)

    def test_grove_scout_joins_mortar_after_runner_interception(self):
        data = self.replay("d150f3bd35f506f45ee015a1ed070725-3")
        old, new = (replay_segment(data, 1, v, 195) for v in ("v387", "v388"))
        self.assertGreater(old.towers[0].hp, 150)
        self.assertEqual(new.towers[0].hp, 150)
        self.assertGreaterEqual(new.towers[1].hp, old.towers[1].hp)

    def test_wire_mortar_evades_scout_without_skipping_a_shot(self):
        data = self.replay("321df0650b0510211b0362ee47fa3a74-4")
        old, before = branch_mortar(data, 1, "v386", 126, 181)
        new, after = branch_mortar(data, 1, "v387", 126, 181)
        self.assertEqual(before, [146, 181])
        self.assertEqual(before, after)
        self.assertGreater(new.tanks[5].hp, old.tanks[5].hp)
        self.assertEqual(new.towers[0].hp, old.towers[0].hp)

    def test_grass_second_mortar_uses_top_edge_of_divider(self):
        data = self.replay("321df0650b0510211b0362ee47fa3a74-7")
        old, before = branch_mortar(data, 0, "v386", 262, 370)
        new, after = branch_mortar(data, 0, "v387", 262, 370)
        self.assertGreater(new.tanks[2].hp, old.tanks[2].hp)
        self.assertLess(after[-1], before[-1])
        self.assertLess(new.towers[1].hp, old.towers[1].hp)

    def test_gate_runner_crosses_open_slot_below_shield_duel(self):
        data = self.replay("b6bc88fb5935536846a8471637afa54a-2")
        old, new = (replay_segment(data, 0, v, 96) for v in ("v385", "v386"))
        self.assertLess(old.tanks[1].x, 17)
        self.assertGreater(new.tanks[1].x, 21)
        self.assertGreaterEqual(new.tanks[1].hp, old.tanks[1].hp)

    def test_station_runner_clears_lower_scout_and_starts_second_phase(self):
        data = self.replay("b6bc88fb5935536846a8471637afa54a-3")
        old, new = (replay_segment(data, 1, v, 128) for v in ("v385", "v386"))
        self.assertGreater(new.tanks[4].hp, old.tanks[4].hp)
        self.assertGreater(old.towers[0].hp, 225)
        self.assertEqual(new.towers[0].hp, 225)

    def test_moon_scout_splits_from_blocked_runner(self):
        data = self.replay("b6bc88fb5935536846a8471637afa54a-9")
        old, new = (replay_segment(data, 1, v, 222) for v in ("v385", "v386"))
        self.assertGreater(old.towers[0].hp, 225)
        self.assertLess(new.towers[0].hp, 200)
        self.assertGreaterEqual(new.towers[1].hp, old.towers[1].hp)

    def test_wire_advances_the_next_reload_under_second_shield(self):
        frames = frames_of(self.replay("fc7eafe6b8a07915db15fbd2dcffa410-5"))

        def replay_volley(version):
            arena = field(6)
            arena.tick = 228
            for tower, state in zip(arena.towers, frames[228]["towers"]):
                tower.hp = state["hp"]
                tower.shields_used = 3 - state["locks"]
                tower.shield_until = 228 + state["shield_ticks"]
            # Last shots before the second shield were at 226 and 213
            # for our live units. Keep skills off for both variants.
            delays = (13, 0, 20, 0, 0, 15)
            for tank, row, delay in zip(arena.tanks, frames[228]["tanks"], delays):
                tank.x, tank.y, tank.hp = row["x"], row["y"], row["hp"]
                tank.h, tank.turret_heading = row["heading"], row["turret_heading"]
                tank.reload = delay
                tank.boost_ready_at = tank.skill_ready_at = 399
                if not tank.hp:
                    tank.respawn = 271
            if not (BUILD / f"{version}.exe").exists():
                build(version)
            releases = []
            with closing(ProcessPlayer(BUILD / f"{version}.exe", 0)) as player:
                while arena.tick < 361 and not arena.result:
                    actions = player.decide(arena)
                    actions.update(recorded_driver(arena, frames, 1))
                    arena.step(actions)
                    if arena.tanks[2].fired:
                        releases.append(arena.tick)
            return releases, arena.towers[1].hp

        self.assertEqual(replay_volley("v385"), ([253, 288, 323, 358], 13))
        self.assertEqual(replay_volley("v386"), ([249, 284, 319, 354], 0))

    def test_roof_heavy_crosses_inside_when_lower_lane_has_only_a_mortar(self):
        data = self.replay("214d5e8f9e552560a2b5bdd611d4ed45-5")
        old, new = (replay_segment(data, 1, v, 120) for v in ("v384", "v385"))
        self.assertLess(old.tanks[5].hp, 16)
        self.assertEqual(new.tanks[5].hp, 100)
        self.assertLess(new.towers[0].hp, old.towers[0].hp)
        self.assertGreaterEqual(new.towers[1].hp, old.towers[1].hp)

    def test_moon_mortar_escapes_last_pocket_before_marker_reaches_it(self):
        data = self.replay("214d5e8f9e552560a2b5bdd611d4ed45-6")
        frames = frames_of(data)
        arena = field(4)
        arena.tick = 300
        for tower, hp, locks, shield in zip(arena.towers, (86, 75), (1, 0), (0, 30)):
            tower.hp, tower.shields_used, tower.shield_until = hp, 3-locks, 300+shield
        for tank, state in zip(arena.tanks, frames[300]["tanks"]):
            tank.x, tank.y, tank.hp = state["x"], state["y"], state["hp"]
            tank.h, tank.turret_heading = state["heading"], state["turret_heading"]
            tank.skill_ready_at = tank.boost_ready_at = 440
            tank.reload = 30 if tank.id == 2 else 10
            if not tank.hp:
                tank.respawn = 360
        if not (BUILD / "v385.exe").exists():
            build("v385")
        with closing(ProcessPlayer(BUILD / "v385.exe", 0)) as player:
            while arena.tick < 345:
                actions = player.decide(arena)
                actions.update(recorded_driver(arena, frames, 1))
                arena.step(actions)
        self.assertLess(arena.tanks[2].x, 24)
        self.assertGreaterEqual(arena.tanks[2].hp, 68)
        self.assertLessEqual(arena.towers[1].hp, 43)

    def test_blue_grass_stops_the_mortar_before_the_supply_pad(self):
        data = self.replay("a43a968d4a0fe982eefb87edd003b07a-3")
        old, new = (replay_segment(data, 1, v, 160) for v in ("v380", "v381"))
        self.assertTrue(old.tanks[2].alive)
        self.assertFalse(new.tanks[2].alive)
        self.assertGreater(new.towers[1].hp, old.towers[1].hp)
        self.assertLessEqual(new.towers[0].hp, 225)

    def test_red_grove_passes_below_the_screen_and_breaks_first_lock(self):
        data = self.replay("e57a183d3f00905fcee24e3a808e679a-2")
        old, new = (replay_segment(data, 0, v, 120) for v in ("v381", "v382"))
        self.assertGreater(old.towers[1].hp, 225)
        self.assertEqual(new.towers[1].hp, 225)
        self.assertGreater(new.tanks[1].hp, old.tanks[1].hp)
        self.assertGreater(new.tanks[1].x, 18)

    def test_wire_runner_escapes_rounded_wall_tangent(self):
        data = self.replay("e57a183d3f00905fcee24e3a808e679a-7")
        old, new = (replay_segment(data, 1, v, 132) for v in ("v382", "v383"))
        self.assertFalse(old.tanks[4].alive)
        self.assertTrue(new.tanks[4].alive)
        self.assertLess(new.tanks[4].x, 11)

    def test_contested_runner_leaves_mortar_loaded_for_next_lock(self):
        # THCV5R game 6, frame 166. Only the release timing is under
        # test. Other inputs and incoming fire are intentionally omitted.
        def simulate(version, reload_ticks):
            arena = field(9)
            arena.tick = 166
            for tower, hp in zip(arena.towers, (177, 151)):
                tower.hp, tower.shields_used = hp, 1
            positions = [(22.125, 16.5, 330.26, 330.26, 150, 9),
                         (28.406, 12.873, 225, 331.29, 36, reload_ticks),
                         (25.564, 12.444, 93.72, 354.29, 55.5, 1),
                         (29.165, 13.624, 32.69, 223.01, 126, 1),
                         (33.5, 16, 180, 180, 0, 0),
                         (14.5, 8.5, 182.55, 157.62, 100, 15)]
            for tank, state in zip(arena.tanks, positions):
                tank.x, tank.y, tank.h, tank.turret_heading, tank.hp, tank.reload = state
                tank.skill_ready_at = tank.boost_ready_at = 400
            arena.tanks[4].respawn = 225
            if not (BUILD / f"{version}.exe").exists():
                build(version)
            with closing(ProcessPlayer(BUILD / f"{version}.exe", 0)) as player:
                arena.step(player.decide(arena))
                fired = arena.tanks[2].fired
                while arena.tick < 198:
                    arena.step(player.decide(arena))
            return fired, arena.towers[1].hp

        self.assertEqual(simulate("v382", 2), (True, 124))
        self.assertEqual(simulate("v383", 2), (False, 92))
        self.assertTrue(simulate("v383", 12)[0])

    def test_crossing_reaches_upper_runner_before_second_lock(self):
        data = self.replay("6d4c60a4f7de4b9c5f3ae2ae1287c8f8-2")
        old, new = (replay_segment(data, 1, v, 175) for v in ("v369", "v370"))
        self.assertTrue(old.tanks[1].alive)
        self.assertFalse(new.tanks[1].alive)
        self.assertTrue(new.tanks[3].alive)
        self.assertLessEqual(new.towers[0].hp, old.towers[0].hp)

    def test_hold_damaged_mortar_without_delaying_attack(self):
        data = self.replay("fd789faa22942264366917e2ac829cf8-1")
        old, new = (replay_segment(data, 0, v, 135) for v in ("v371", "v372"))
        self.assertTrue(old.tanks[5].alive)
        self.assertFalse(new.tanks[5].alive)
        self.assertEqual(old.towers[1].hp, new.towers[1].hp)
        self.assertTrue(new.tanks[0].alive)

    def test_roof_runner_clears_the_north_lane_and_takes_the_tower_shot(self):
        for key in ("468325539cdad2de9f2336bfd2c103e7-7",
                    "a6dcafb6022dd49afc86818a1ccc21a8-2"):
            with self.subTest(game=key):
                data = self.replay(key)
                old, new = (replay_segment(data, 0, v, 227) for v in ("v395", "v396"))
                self.assertLessEqual(new.towers[1].hp, 75)
                self.assertLessEqual(new.towers[1].hp, old.towers[1].hp)

    def test_roof_mortar_turns_behind_the_wall_without_delaying_fire(self):
        data = self.replay("c3a1344d367e177a577528bb267d75bb-9")
        old, before = branch_mortar(data, 1, "v395", 151, 220)
        new, after = branch_mortar(data, 1, "v396", 151, 220)
        self.assertLess(old.tanks[5].y, 11)
        self.assertGreater(new.tanks[5].y, 12)
        self.assertLess(new.tanks[5].x, 9)
        self.assertEqual(before, after)
        self.assertEqual(old.towers[0].hp, new.towers[0].hp)

    def test_red_grass_mortar_passes_an_assault_at_the_divider(self):
        data = self.replay("64a2500dd07ee7088c888be20e4201b3-4")
        old, _ = branch_mortar(data, 0, "v395", 57, 126)
        new, _ = branch_mortar(data, 0, "v396", 57, 126)
        self.assertGreater(old.towers[1].hp, 225)
        self.assertEqual(new.towers[1].hp, 225)
        self.assertGreaterEqual(new.tanks[2].hp, old.tanks[2].hp)

    def test_blue_grass_scout_covers_a_fast_burst_while_mortar_passes_above(self):
        for game in ("5d7964d1730e17e1e82279c9703c51c2-6",
                     "fc7eafe6b8a07915db15fbd2dcffa410-4"):
            with self.subTest(game=game):
                data = self.replay(game)
                early = replay_segment(data, 1, "v396", 70)
                self.assertEqual(early.towers[1].hp, 300)
                self.assertEqual(early.tanks[5].hp, 100)
                self.assertLess(early.tanks[5].y, 8.)
                old, new = (replay_segment(data, 1, v, 150) for v in ("v395", "v396"))
                self.assertGreater(new.tanks[5].hp, old.tanks[5].hp)
                self.assertGreater(old.towers[0].hp, 225)
                self.assertEqual(new.towers[0].hp, 225)

    def test_blue_grass_keeps_fast_tower_route_against_delayed_crossing(self):
        data = self.replay("468325539cdad2de9f2336bfd2c103e7-6")
        self.assertEqual(replay_segment(data, 1, "v396", 211).towers[0].hp, 75)

    def test_blue_grass_runner_clears_the_corner_before_the_screen(self):
        for game in ("d25420f3ffdb3f5ba6aba1bc6ddfe30c-4",
                     "468325539cdad2de9f2336bfd2c103e7-6"):
            with self.subTest(game=game):
                data = self.replay(game)
                old, new = (replay_segment(data, 1, v, 211) for v in ("v394", "v395"))
                self.assertGreater(old.towers[0].hp, 75)
                self.assertEqual(new.towers[0].hp, 75)

    def test_platform_uses_both_bridges_against_the_north_trap(self):
        data = self.replay("d25420f3ffdb3f5ba6aba1bc6ddfe30c-9")
        old, new = (replay_segment(data, 0, v, 130) for v in ("v393", "v394"))
        self.assertLess(old.tanks[1].y, 8.)
        self.assertGreater(new.tanks[1].y, 16.)
        self.assertGreater(new.tanks[1].hp, old.tanks[1].hp)
        self.assertLess(new.tanks[0].y, 8.)

    def test_blue_grove_mortar_avoids_the_spawn_during_a_chase(self):
        data = self.replay("d25420f3ffdb3f5ba6aba1bc6ddfe30c-8")
        old, before = branch_mortar(data, 1, "v393", 112, 180)
        new, after = branch_mortar(data, 1, "v394", 112, 180)
        self.assertLess(old.tanks[5].x, 6.)
        self.assertGreater(new.tanks[5].x, 10.)
        self.assertEqual(before, after)
        self.assertEqual(new.towers[0].hp, old.towers[0].hp)

    def test_blue_grove_escorts_the_runner_to_the_first_lock(self):
        data = self.replay("468325539cdad2de9f2336bfd2c103e7-2")
        old, new = (replay_segment(data, 1, v, 120) for v in ("v392", "v393"))
        self.assertGreater(old.towers[0].hp, 225)
        self.assertEqual(new.towers[0].hp, 225)
        self.assertLess(new.tanks[4].y, 12.)

    def test_runner_enters_open_top_half_when_both_guards_go_low(self):
        data = self.replay("659cba4e68eb6e301fded31d5ceb4f5b-4")
        old, new = (replay_segment(data, 0, v, 120) for v in ("v391", "v392"))
        self.assertGreater(old.towers[1].hp, 225)
        self.assertEqual(new.towers[1].hp, 225)

    def test_gate_takes_one_step_to_save_a_full_reload(self):
        data = self.replay("25bfe0f524f48ff28384cc103928daae-5")
        old, before = branch_mortar(data, 0, "v390", 68, 80)
        new, after = branch_mortar(data, 0, "v391", 68, 80)
        self.assertEqual((before, after), ([69], [70]))
        self.assertGreater(old.towers[1].hp, 283.)
        self.assertLess(new.towers[1].hp, 283.)
        old, new = (replay_segment(data, 0, v, 128) for v in ("v390", "v391"))
        self.assertGreater(old.towers[1].hp, 225)
        self.assertEqual(new.towers[1].hp, 225)

    def test_roof_mortar_takes_the_ramp_before_the_upper_ambush(self):
        data = self.replay("57e2c05179fc6586c88ea396dc0d204a-4")
        old, new = (replay_segment(data, 1, v, 140) for v in ("v389", "v390"))
        self.assertFalse(old.tanks[5].alive)
        self.assertTrue(new.tanks[5].alive)
        self.assertLessEqual(new.towers[0].hp, 225)

    def test_print_mortar_escapes_two_sided_crossfire(self):
        data = self.replay("57e2c05179fc6586c88ea396dc0d204a-1")
        old, _ = branch_mortar(data, 0, "v389", 56, 105)
        new, _ = branch_mortar(data, 0, "v390", 56, 105)
        self.assertGreater(new.tanks[2].hp, old.tanks[2].hp)
        self.assertLess(new.tanks[2].y, 14.)
        self.assertLess(new.towers[1].hp, old.towers[1].hp)

    def test_final_mortar_shortens_only_a_lethal_unshielded_flight(self):
        def impact(version, hp, shield):
            arena = field(1)
            arena.tick = 300
            for tank in arena.tanks:
                if tank.id != 2:
                    tank.hp, tank.respawn = 0, 500
            mortar = arena.tanks[2]
            mortar.x, mortar.y, mortar.h, mortar.turret_heading = 22., 12., 0., 0.
            mortar.reload = 0
            tower = arena.towers[1]
            tower.shields_used, tower.hp, tower.shield_until = 3, hp, 300 + shield
            if not (BUILD / f"{version}.exe").exists():
                build(version)
            with closing(ProcessPlayer(BUILD / f"{version}.exe", 0)) as player:
                while not arena.result and arena.tick < 312:
                    arena.step(player.decide(arena))
            return arena.tick, tower.hp

        self.assertEqual(impact("v389", 13, 0), (310, 0))
        self.assertEqual(impact("v390", 13, 0), (307, 0))
        self.assertEqual(impact("v390", 32, 0), (309, 0))
        self.assertEqual(impact("v390", 13, 10), (310, 0))
        self.assertEqual(impact("v390", 65, 0), (312, 33))

    def test_platform_mortar_changes_wall_sides_before_the_respawn_attack(self):
        data = self.replay("55011c24e7edca75c71afaed5accba17-6")
        old, before = branch_mortar(data, 1, "v388", 199, 266)
        new, after = branch_mortar(data, 1, "v389", 199, 266)
        self.assertLess(new.tanks[5].y, 13)
        self.assertGreater(new.tanks[5].hp, old.tanks[5].hp)
        self.assertEqual(old.towers[0].hp, new.towers[0].hp)
        self.assertLessEqual(after[1], before[1])

    def test_red_spool_scout_meets_the_outer_runner_before_the_wall(self):
        data = self.replay("55011c24e7edca75c71afaed5accba17-7")
        old, new = (replay_segment(data, 0, v, 132) for v in ("v388", "v389"))
        self.assertGreater(old.towers[1].hp, 225)
        self.assertEqual(new.towers[1].hp, 225)

    def test_blue_bend_relieves_a_wounded_runner_before_the_final_lock(self):
        data = self.replay("2ef1e494f7c28dabf15d0119f742fb5e-7")
        (old, before), (new, after) = (
            branch_mortar(data, 1, v, 157, 208) for v in ("v387", "v388"))
        self.assertGreater(old.tanks[3].x, 14)
        self.assertLess(new.tanks[3].x, 11)
        self.assertEqual(old.tanks[3].hp, new.tanks[3].hp)
        self.assertEqual(before, after)

    def test_scout_clears_upper_gate_without_cutting_off_mortar(self):
        data = self.replay("b740681cb2bd639bc2c173c22de368c2-5")
        old, new = (replay_segment(data, 0, v, 90) for v in ("v374", "v375"))
        self.assertLess(old.tanks[1].x, 19)
        self.assertGreater(new.tanks[1].x, 21)
        self.assertGreater(new.tanks[1].hp, old.tanks[1].hp)
        # The mortar strikes a slightly different point on the rim.
        self.assertAlmostEqual(new.towers[1].hp, old.towers[1].hp, delta=0.1)
        self.assertLessEqual(replay_segment(data, 0, "v375", 110).towers[1].hp, 225)

    def test_red_lake_runner_passes_single_guard_on_the_bank(self):
        data = self.replay("e9f745182051da526d84967311bc434b-4")
        old, new = (replay_segment(data, 0, v, 135) for v in ("v375", "v376"))
        self.assertGreater(new.tanks[1].x, 25)
        self.assertGreater(new.tanks[1].hp, old.tanks[1].hp)
        self.assertLess(new.towers[1].hp, old.towers[1].hp)

    def test_blue_grass_mortar_crosses_before_the_first_lock(self):
        data = self.replay("c1223913fadf31191a8f45d4fc715e2e-8")
        old, new = (replay_segment(data, 1, v, 123) for v in ("v375", "v376"))
        self.assertEqual(new.towers[0].hp, 225)
        self.assertGreater(old.towers[0].hp, 225)
        self.assertTrue(new.tanks[5].alive)

    def test_grove_counter_rotates_when_enemy_column_hunts_runner(self):
        data = self.replay("8f1adde4ec8a1c5f5c2652cee7cc95bc-8")
        old, new = (replay_segment(data, 0, v, 155) for v in ("v379", "v380"))
        self.assertTrue(old.tanks[4].alive)
        self.assertFalse(new.tanks[4].alive)
        self.assertTrue(new.tanks[1].alive)
        self.assertGreater(new.towers[0].hp, old.towers[0].hp)
        self.assertLessEqual(new.towers[1].hp, 225)


if __name__ == "__main__":
    unittest.main()
