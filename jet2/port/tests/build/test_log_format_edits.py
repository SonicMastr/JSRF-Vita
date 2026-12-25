#!/usr/bin/env python3
"""The Vita's printf knows no %zu: it prints the letters, and the arguments after it are read from the wrong place (a %s
among them stops the program). build/edits.py's edit of Jet2's frame statistics line in host/device.cpp, and the port's
own sources.

    python3 jet2/port/tests/build/test_log_format_edits.py

JET2 names the Jet2 clone (only read); without it the test is skipped.
"""
import os
import re
import sys
import unittest
from pathlib import Path

sys.dont_write_bytecode = True   # nothing of ours into the Jet2 clone or the source tree
BUILD = Path(__file__).resolve().parents[2] / 'build'
sys.path.insert(0, str(BUILD))
import edits  # noqa: E402

PORT = Path(__file__).resolve().parents[2]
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


class PortFormats(unittest.TestCase):
    def test_no_source_of_the_vita_build_formats_with_a_size_letter(self):
        letter = re.compile(r'"[^"\n]*%[-+ #0-9.*]*[zjt][diuxX][^"\n]*"')
        found = []
        for source in sorted(PORT.rglob('*')):
            # tests/ and asm_diff/ run on the PC only
            if source.suffix not in ('.cpp', '.h', '.inc') or source.relative_to(PORT).parts[0] in ('tests', 'asm_diff'):
                continue
            for number, line in enumerate(source.read_text(encoding='utf-8').splitlines(), 1):
                if letter.search(line):
                    found.append('%s:%d' % (source.relative_to(PORT).as_posix(), number))
        self.assertEqual(found, [])


if __name__ == '__main__':
    unittest.main()
