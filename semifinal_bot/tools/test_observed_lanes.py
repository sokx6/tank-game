import unittest

from check_observed_lanes import distinct_lanes


class ObservedLaneTests(unittest.TestCase):
    def test_only_identical_per_side_driver_inputs_collapse(self):
        def lane(source, side=0, name="A", x=1.0):
            return dict(source=source, side=side, map=name,
                        paths={"scout": [[x, 2]], "heavy": [[3, 4]], "assault": [[5, 6]]})

        first = lane("first")
        same = lane("second", x=1.0001)
        same["paths"] = dict(reversed(list(same["paths"].items())))
        others = [lane("other_side", side=1), lane("other_map", name="B"),
                  lane("other_input", x=1.001)]
        self.assertEqual(list(distinct_lanes([first, same, *others])), [first, *others])


if __name__ == "__main__":
    unittest.main()
