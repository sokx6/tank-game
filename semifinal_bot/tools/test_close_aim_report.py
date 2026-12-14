import unittest
from close_aim_report import reaches


class ShotGeometryTests(unittest.TestCase):
    def test_check_the_segment_in_the_correct_frame(self):
        self.assertTrue(reaches(0j, 1, [2.3+.6j, 2.3+.39j]))
        self.assertFalse(reaches(0j, 1, [2.3+.39j, 2.3+.6j]))
        self.assertFalse(reaches(0j, 1, [-1, -2, -3]))

    def test_both_sides_and_muzzle_offset(self):
        for axis in (1, -1, 1j, -1j):
            self.assertTrue(reaches(12+9j, 4*axis, [12+9j+axis*2.11]))
            self.assertFalse(reaches(12+9j, 4*axis, [12+9j+axis*2.13]))
            self.assertFalse(reaches(12+9j, 4*axis, [12+9j+axis*.05]))


if __name__ == "__main__":
    unittest.main()
