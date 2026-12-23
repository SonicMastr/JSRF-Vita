#!/usr/bin/env python3
"""build/edits.py's edit of Jet2's frame statistics line in host/device.cpp: the Vita's printf knows no %zu.

    python3 jet2/port/tests/build/test_log_format_edits.py

JET2 names the Jet2 clone (only read); without it the test is skipped.
"""
import os
import sys
import unittest
from pathlib import Path

sys.dont_write_bytecode = True   # nothing of ours into the Jet2 clone or the source tree
BUILD = Path(__file__).resolve().parents[2] / 'build'
sys.path.insert(0, str(BUILD))
import edits  # noqa: E402

DEVICE = Path(os.environ.get('JET2', '/mnt/c/Users/jaylo/jsrf-ref/Jet2')) / 'host' / 'device.cpp'


@unittest.skipUnless(DEVICE.is_file(), 'no Jet2 clone at %s' % DEVICE)
class LogFormatEdits(unittest.TestCase):
    def test_the_frame_statistics_print_the_kept_megabytes(self):
        text = DEVICE.read_text(encoding='latin-1')
        for name, old, new, count, why in edits.BUILD_HOST_EDITS:
            if name != 'device.cpp':
                continue
            self.assertEqual(text.count(old), count, why)
            text = text.replace(old, new)
        self.assertNotIn('%zu MB kept', text)
        self.assertEqual(text.count('indices; %u MB kept",'), 1)
        self.assertEqual(text.count('(unsigned)(GeometryKept() >> 20));'), 1)


if __name__ == '__main__':
    unittest.main()
