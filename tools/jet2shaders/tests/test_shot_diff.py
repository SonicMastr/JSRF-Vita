import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

import shot_diff  # noqa: E402


class ShotDiffTest(unittest.TestCase):
    def test_counts_differing_pixels_and_their_box(self):
        changed = bytearray(16)
        changed[12:15] = bytes((0, 3, 20))
        count, largest, box, pixels = shot_diff.difference((2, 2, bytes(16)), (2, 2, bytes(changed)))
        self.assertEqual((count, largest, box), (1, 20, (1, 1, 1, 1)))
        self.assertEqual(pixels[12:16], bytes((0, 48, 255, 255)))

    def test_equal_pictures(self):
        a = (1, 1, bytes(4))
        self.assertEqual(shot_diff.difference(a, a)[:3], (0, 0, None))
