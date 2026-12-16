"""Reproduce daily strategy changes with the example engine, offline only.

The passage examples use fixed initial positions. Tests involving complete
recorded controls require the corresponding cached official games.
"""

import json
import math
import unittest
from contextlib import closing

from local_native import Action, NativePlayer, build_native
from replay_race import field, frames_of, recorded_driver
from review_ranked import CACHE
from test_crossing import setup


def passage(version, tick, mirror):
    # D2RUXA game 6, controlled pursuit. At tick 74 the marker is
    # behind the corner and does not have the same line as at 76.
    poses = {
        74: {0: (18.557, 19.262, 103.33, 151.7, 150, 15),
             4: (17.673, 19.447, 6.75, 212.53, 84, 0)},
        76: {0: (18.5, 19.5, 121.47, 223.7, 150, 13),
             4: (17.428, 19.398, 353.25, 212.92, 84, 0)},
        78: {0: (18.287, 19.589, 157.47, 295.7, 150, 11),
             4: (16.983, 19.592, 337.5, 214.66, 84, 0)},
        80: {0: (17.788, 19.609, 179.82, 327.54, 150, 9),
             4: (16.528, 19.7, 337.5, 216.18, 84, 0)},
    }
    arena = setup(3, tick, poses[tick], mirror)
    side = 0 if mirror else 1
    runner, marker = arena.tanks[3*side+1], arena.tanks[3*(1-side)]
    marker.shield_until, marker.shield_hp = 91, 64
    crossed = None
    with closing(NativePlayer(version, side)) as player:
        while arena.tick < 116:
            dx, dy = runner.x-marker.x, runner.y-marker.y
            follow = Action(10*dx, 10*dy, aim=math.atan2(dy, dx), fire=True)
            arena.step({runner.id: player.decide(arena)[runner.id], marker.id: follow})
            if crossed is None and (36-runner.x if mirror else runner.x) < 13.59:
                crossed = arena.tick
    return crossed, arena.towers[1-side].hp


def replay(match_id, game, index):
    path = CACHE / f"{match_id}-{game}.json"
    if not path.is_file():
        raise unittest.SkipTest(f"Missing official replay {path.name}")
    records = json.loads(path.read_bytes())
    if records[0]["map"]["name"] != field(index).terrain.name:
        raise ValueError("Unexpected map")
    return frames_of(records)


def platform(frames, version, tick, shift, vehicle=0, until=None):
    return tower_segment(frames, version, tick, shift, vehicle, until, index=2, side=0)


def tower_segment(frames, version, tick, shift, vehicle, until, *, index, side):
    # Recreate both teams and towers, without pre-existing projectiles
    # or guessed skill cooldowns. Replay only the other team's controls.
    arena = field(index)
    arena.tick = tick
    start = frames[tick]
    for tank in arena.tanks:
        obs = start["tanks"][tank.id]
        tank.x, tank.y, tank.hp = obs["x"], obs["y"], obs["hp"]
        tank.h, tank.turret_heading = obs["heading"], obs["turret_heading"]
        tank.respawn = obs["respawn"] if not tank.hp else 0
        tank.boost_ready_at = tank.skill_ready_at = 999
        period = 35 if tank.role == "heavy" else 15
        tank.reload = max([0] + [t+period-tick for t in range(tick-period, tick+1)
                                for fx in frames[t]["fx"] if fx[0] == "fire" and fx[4] == tank.id])
    arena.tanks[vehicle].y += shift
    for tower in arena.towers:
        obs = start["towers"][tower.side]
        tower.hp = obs["hp"]
        tower.shield_until = tick + obs["shield_ticks"]
        tower.shields_used = 3 - obs["locks"]
    with closing(NativePlayer(version, side)) as player:
        while not arena.result and arena.tick < (until or len(frames)-1):
            actions = player.decide(arena)
            actions.update(recorded_driver(arena, frames, 1-side))
            arena.step(actions)
    return arena.towers[1-side].hp


def opening(frames, version, index, side, tick):
    # Check both towers to detect a tradeoff. The recorded driver cannot
    # react to changed trajectories after our first different action.
    arena = field(index)
    with closing(NativePlayer(version, side)) as player:
        while arena.tick < tick and not arena.result:
            actions = player.decide(arena)
            actions.update(recorded_driver(arena, frames, 1-side))
            arena.step(actions)
    return arena.towers[side].hp, arena.towers[1-side].hp, arena.tanks[3*(1-side)+1].hp


class ReplayTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v311", "v312", "v313", "v314", "v315", "v316", "v319", "v320"):
            build_native(version)

    def test_last_shield_leaves_time_for_the_second_heavy_hit(self):
        frames = replay("c28c26c482bcf48b6043d7e40430338c", 5, 5)
        for tick in (273, 275, 280):
            for shift in (-.05, 0., .05):
                with self.subTest(tick=tick, shift=shift):
                    def remaining(version, until):
                        return tower_segment(frames, version, tick, shift, 5, until, index=5, side=1)

                    self.assertEqual(remaining("v319", 334), 13)
                    self.assertEqual(remaining("v320", 303), 33)
                    self.assertEqual(remaining("v320", 334), 0)

    def test_pin_at_a_narrow_passage(self):
        for mirror in (False, True):
            self.assertEqual(passage("v312", 74, mirror), passage("v313", 74, mirror))
            for tick in (76, 78, 80):
                with self.subTest(tick=tick, mirror=mirror):
                    self.assertEqual(passage("v312", tick, mirror), (None, 300))
                    crossed, hp = passage("v313", tick, mirror)
                    self.assertIsNotNone(crossed)
                    self.assertLessEqual(crossed, 93)
                    self.assertLessEqual(hp, 284)

    def test_two_scout_hits_on_last_shield(self):
        frames = replay("f6d31722a1a59e30472a45ec7a5a30bc", 3, 2)
        self.assertEqual(platform(frames, "v311", 273, 0.), 11)
        for tick in (259, 270, 273, 280):
            for shift in (-.06, 0., .06):
                with self.subTest(tick=tick, shift=shift):
                    self.assertEqual(platform(frames, "v312", tick, shift), 0)

    def test_cut_across_instead_of_trailing_behind_the_wall(self):
        frames = replay("61496464aa08a5b53f8baab45f6b9405", 1, 6)
        before, target, runner = opening(frames, "v313", 6, 1, 160)
        after, next_target, next_runner = opening(frames, "v314", 6, 1, 160)
        self.assertGreaterEqual(after-before, 60)
        self.assertLessEqual(next_target, target)
        self.assertGreater(runner, 0)
        self.assertEqual(next_runner, 0)

    def test_share_the_grass_strip(self):
        match_id = "4d6514c8a698c685bef330f71714786c"
        frames = replay(match_id, 11, 8)
        before, target, runner = opening(frames, "v314", 8, 0, 165)
        after, next_target, next_runner = opening(frames, "v315", 8, 0, 165)
        self.assertGreaterEqual(after, before)
        self.assertGreaterEqual(target-next_target, 60)
        self.assertGreater(runner, 0)
        self.assertEqual(next_runner, 0)
        # Same field, other side. The assault is already ahead of the
        # entrance and must not turn back to pick up the scout.
        frames = replay(match_id, 2, 8)
        self.assertEqual(opening(frames, "v314", 8, 1, 200), opening(frames, "v315", 8, 1, 200))

    def test_save_the_shot_for_shield_expiry(self):
        frames = replay("85385c4e6b2e989dd9e3f70c601cb31a", 2, 2)
        self.assertEqual(platform(frames, "v315", 164, 0., 1, 169), 225)
        for tick in (155, 160, 164):
            for shift in (-.05, 0., .05):
                with self.subTest(tick=tick, shift=shift):
                    self.assertEqual(platform(frames, "v316", tick, shift, 1, 169), 209)
                    self.assertEqual(platform(frames, "v316", tick, shift, 1, 199), 150)


if __name__ == "__main__":
    unittest.main()
