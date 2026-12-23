#!/usr/bin/env python3
"""What Jet2's host files look like after every patch list: jet2/port/device/check_patches.py writes the patched
copies and these tests read them. Needs a Jet2 clone (JET2)."""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

PORT = Path(__file__).resolve().parents[2]
JET2 = Path(os.environ.get('JET2', '/mnt/c/Users/jaylo/jsrf-ref/Jet2'))


def patched(name):
    """host/<name> after the build's, the GXM renderer's and the device layer's edits."""
    with tempfile.TemporaryDirectory() as out:
        result = subprocess.run([sys.executable, str(PORT / 'device' / 'check_patches.py'), '--jet2', str(JET2),
                                 '--out', out], capture_output=True, text=True)
        if result.returncode:
            raise AssertionError(result.stdout + result.stderr)
        return (Path(out) / name).read_text(encoding='latin-1')


def function(text, signature):
    """One function's text, from its signature to the brace that closes it at the start of a line."""
    start = text.index(signature)
    return text[start:text.index('\n}\n', start) + 3]


@unittest.skipUnless((JET2 / 'host' / 'device.cpp').is_file(), 'no Jet2 clone')
class PatchedDevice(unittest.TestCase):
    def test_placement_runs_the_program_on_the_games_constants_with_two_rows_put_back(self):
        place_of = function(patched('device.cpp'), 'static Place PlaceOf(')
        self.assertNotIn('memcpy(c', place_of)
        self.assertNotIn('static float c[192][4]', place_of)
        self.assertIn('viewportRows.write(s_constants + 58, scale, offset);', place_of)
        self.assertIn('v, s_constants, pos);', place_of)
        # declared at the function's own level before the first write, so every return below restores
        self.assertLess(place_of.index('\n\tjet2::device::TemporaryRows viewportRows;'),
                        place_of.index('if (programmed) {'))


if __name__ == '__main__':
    unittest.main()
