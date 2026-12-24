#!/usr/bin/env python3
"""ab_lines.py: which lines count for which side, and which differences are told.

    python3 -m unittest discover -s tools/razor -p 'test_*.py'
"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ab_lines  # noqa: E402


def log(sides, seconds=4):
    """A run whose side changes every `seconds`; sides gives (on's value, off's value) for a line a second."""
    lines, time = ['[   0.500] frame: 99.0 ms, 7 draws in D24S8'], 1.0
    for turn in range(6):
        on = turn % 2 == 0
        lines.append(f'[{time:8.3f}] ab: {"on" if on else "off"}')
        for second in range(seconds):
            # the first line after a change still holds the side before
            value = sides[0] if on else sides[1]
            value = 50.0 if second == 0 else value + 0.1 * (second % 2)
            lines.append(f'[{time + 0.5 + second:8.3f}] frame: {value:.1f} ms, 7 draws in D24S8')
        time += seconds
    return lines


class Lines(unittest.TestCase):
    def test_a_difference_is_told_with_its_uncertainty(self):
        report = ab_lines.compare(ab_lines.read(log((12.0, 15.0)), 0, 1e9))
        self.assertEqual(len(report), 1)
        self.assertIn('12.07 on', report[0])
        self.assertIn('15.07 off', report[0])
        self.assertIn('-3.00', report[0])
        self.assertIn('[9/9]', report[0])

    def test_no_difference_is_none(self):
        self.assertEqual(ab_lines.compare(ab_lines.read(log((12.0, 12.0)), 0, 1e9)), [])

    def test_all_prints_the_same_numbers_too(self):
        self.assertEqual(len(ab_lines.compare(ab_lines.read(log((12.0, 12.0)), 0, 1e9), True)), 4)

    def test_only_the_asked_seconds_count(self):
        self.assertIn('[3/3]', ab_lines.compare(ab_lines.read(log((12.0, 15.0)), 9, 17), False)[0])

    def test_a_run_without_a_switch_has_none(self):
        self.assertEqual(ab_lines.read(['[   1.000] frame: 1.0 ms'], 0, 1e9), {})


if __name__ == '__main__':
    unittest.main()
