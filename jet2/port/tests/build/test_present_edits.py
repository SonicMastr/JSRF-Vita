#!/usr/bin/env python3
"""build/edits.py's edits of Present and the Watchdog in Jet2's host/device.cpp: the Vita copies no back buffer into the
front buffer, and a frame that ends while the watchdog looks is not a stall.

    python3 jet2/port/tests/build/test_present_edits.py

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
COPY_LINES = (
    '\tTarget * front = ColourTarget(s_frontSurface);\n',
    '\tif (front->hostWidth == back->hostWidth && front->hostHeight == back->hostHeight) '
    'g_gpu->Copy(front->texture, back->texture);\n',
    '\telse ScaledCopy(front->texture, front->hostWidth, front->hostHeight, back->texture, back->hostWidth, '
    'back->hostHeight);\n',
)


@unittest.skipUnless(DEVICE.is_file(), 'no Jet2 clone at %s' % DEVICE)
class PresentEdits(unittest.TestCase):
    def edited(self):
        text = DEVICE.read_text(encoding='latin-1')
        for name, old, new, count, why in edits.BUILD_HOST_EDITS:
            if name != 'device.cpp':
                continue
            self.assertEqual(text.count(old), count, why)
            text = text.replace(old, new)
        return text

    def test_the_watchdog_reads_the_last_frames_time_before_the_clock(self):
        text = self.edited()
        start = text.index('static unsigned __stdcall Watchdog(void *) {')
        watchdog = text[start:text.index('\n}\n', start)]
        self.assertTrue(0 < watchdog.index('= s_lastPresent;') < watchdog.index('if (GetTickCount() - jet2_last > 8000)'))

    def test_the_copy_to_the_front_buffer_is_left_out_on_the_vita(self):
        text = self.edited()
        guard = text.index('#ifndef __vita__   // Present')
        end = text.index('#endif\n', guard)
        for line in COPY_LINES:
            self.assertEqual(text.count(line), 1, line)
            self.assertTrue(guard < text.index(line) < end, line)
        self.assertGreater(text.index('g_gpu->EndFrame(', end), end)   # the frame still ends with the back buffer


if __name__ == '__main__':
    unittest.main()
