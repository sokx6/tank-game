import unittest

from contact_windows import contact_window


def frame(health=100, distance=2.0, fire=False, hit=False):
    scout = dict(id=0, x=10, y=5, hp=150, side=0)
    runner = dict(id=4, x=10+distance, y=5, hp=health, side=1)
    fx = []
    if fire:
        fx.append(["fire", 0, 10.5, 5, 0])
    if hit:
        fx.append(["kill" if not health else "hit", 1, runner["x"], runner["y"]])
    return {"tanks": [runner, scout], "fx": fx}


class ContactTests(unittest.TestCase):
    def test_only_first_contact_per_game_contributes_to_latency(self):
        far = frame(distance=6)
        early = contact_window([far] * 90 + [frame(), far, frame()], 0)
        late = contact_window([far] * 91 + [frame()], 0)
        missed = contact_window([far] * 91 + [frame()], 0, end=90)
        self.assertEqual(early["entries"], 2)
        self.assertEqual(missed["games_in_contact"], 0)
        combined = early + late + missed
        self.assertEqual(combined["games_in_contact"], 2)
        self.assertEqual(combined["first_contact_total"], 181)
        self.assertEqual(combined["early_contact"], 1)

    def test_count_heavy_separately_from_assault(self):
        rows = [frame(), frame(100, fire=True, hit=True)]
        for i, row in enumerate(rows):
            row["tanks"].append(dict(id=5, side=1, x=12, y=5, hp=100-16*i))
        self.assertEqual(contact_window(rows, 0)["likely_hits"], 0)
        self.assertEqual(contact_window(rows, 0, role="heavy")["likely_hits"], 1)

    def test_hit_estimate_requires_fire_event_damage_and_position(self):
        rows = [frame(), frame(84, 1, True, True), frame(68, 1, True),
                frame(52, 1, False, True), frame(52, 1, True, True)]
        stats = contact_window(rows, 0)
        self.assertEqual((stats["frames"], stats["touch"]), (4, 4))
        self.assertEqual((stats["shots"], stats["likely_hits"]), (3, 1))

    def test_count_the_last_hit_but_exclude_dead_frames_and_late_events(self):
        rows = [frame(), frame(0, fire=True, hit=True), frame(0), frame(100),
                frame(100, 2.13), frame(100, 2.11), frame(84, 1, True, True)]
        stats = contact_window(rows, 0, end=5)
        self.assertEqual((stats["frames"], stats["entries"]), (2, 2))
        self.assertEqual(stats["likely_hits"], 1)


if __name__ == "__main__":
    unittest.main()
