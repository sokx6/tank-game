"""V454 regression checks. A replay handover tests one vehicle, not a PvP result."""

import json
import unittest

from local_native import build_native
from replay_race import CACHE
from test_burst_followup import contact, opening
from test_replay_handover import handover


class MortarInterceptTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for version in ("v453", "v454"):
            build_native(version)

    def test_followup_tracks_crossing_scout(self):
        old, new = (contact(v, moving=True) for v in ("v453", "v454"))
        self.assertEqual(old[0], new[0])
        self.assertEqual((old[-1][1], new[-1][1]), (126, 102))
        for transition in ("death", "shield"):
            self.assertEqual(contact("v453", transition=transition),
                             contact("v454", transition=transition))

    def test_opening_bursts(self):
        for index in (0, 8):
            self.assertEqual(opening("v453", index), opening("v454", index))

    def pair(self, game, index, side, role, start, end):
        path = CACHE / f"91e169e8fac1c07015c8e78fbc8f6832-{game}.json"
        if not path.exists():
            self.skipTest(f"HBJCZ6 game {game} not cached")
        records = json.loads(path.read_bytes())
        return [handover(records, index, side, role, start, end, version)
                for version in ("v453", "v454")]

    def test_full_tower_damage_also_clears_scout(self):
        old, new = self.pair(6, 2, 1, 2, 189, 211)
        for field in ("shots", "tower", "home"):
            self.assertEqual(old[field], new[field])
        self.assertEqual((old["scout"], new["scout"]), (6, 0))
        self.assertEqual(new["hp"] - old["hp"], 16)

    def test_intercept_stops_mortar_before_second_lock(self):
        old, new = self.pair(5, 8, 0, 0, 88, 172)
        self.assertLess(new["heavy"], old["heavy"])
        self.assertGreater(new["home"], old["home"])
        self.assertEqual(new["tower"], old["tower"])

    def test_queued_second_shell(self):
        for game, field, start, end in ((6, 2, 109, 159), (8, 7, 107, 132)):
            with self.subTest(game=game):
                old, new = self.pair(game, field, 1, 1, start, end)
                self.assertEqual(old["shots"][:2], new["shots"][:2])
                self.assertLess(new["scout"], old["scout"])
                self.assertEqual(old["tower"], new["tower"])


if __name__ == "__main__":
    unittest.main()
