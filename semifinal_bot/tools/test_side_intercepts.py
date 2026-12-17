"""Short, fixed-command regressions for two observed map-side decisions."""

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


class SideIntercepts(unittest.TestCase):
    def replay(self, key):
        path = CACHE / f"{key}.json"
        if not path.is_file():
            self.skipTest(f"Missing cached replay {key}")
        return json.loads(path.read_bytes())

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


if __name__ == "__main__":
    unittest.main()
