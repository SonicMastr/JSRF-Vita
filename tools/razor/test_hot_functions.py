#!/usr/bin/env python3
"""hot_functions.py: the samples to functions, and the functions to threads.

    python3 -m unittest discover -s tools/razor -p 'test_*.py'
"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import hot_functions  # noqa: E402

LISTING = '''81000100 00000010 T first
81000110 00000004 t second.llvm.123
81000200 00000100 W third
81000300 00000004 D data
         U missing
'''


class HotFunctions(unittest.TestCase):
    def test_a_sample_belongs_to_the_function_it_lies_in(self):
        functions = hot_functions.symbols(LISTING)
        self.assertEqual([f[2] for f in functions], ['first', 'second.llvm.123', 'third'])
        hits = [(0x81034100, 5), (0x8103410F, 1), (0x81034110, 7), (0x81034180, 9), (0x810342FF, 2), (0x81034300, 4)]
        self.assertEqual(hot_functions.samples(functions, hits, 0x34000), {0: 6, 1: 7, 2: 2})

    def test_a_capture_each_with_its_own_place(self):
        self.assertEqual(hot_functions.captures_of(['a.db', '0x81034000', 'b.db', '0x81044000']),
                         [('a.db', 0x34000), ('b.db', 0x44000)])

    def test_the_file_says_the_thread(self):
        for source, thread in [('/x/host_patched/device.cpp:12', 'device'), ('/x/jet2/port/gxm/encode.cpp:1', 'device'),
                               ('/x/jet2/port/gxm/decider.cpp:1', 'encode'), ('/x/jet2/port/calls/engine.cpp:1', 'game'),
                               ('/x/jet2/port/include/../audio/sinc_frame.h:5', 'mixer'),
                               ('/x/jet2/port/gxm/gxm_sink.cpp:1', 'render'), ('/x/host_patched/sound.cpp:3', 'mixer'),
                               ('/x/src/JSRF/Stage/CStage.cpp:9', 'game'), ('??:0', 'game')]:
            self.assertEqual(hot_functions.thread_of(source), thread, source)

    def test_the_most_samples_a_byte_come_first_and_the_last_few_are_left(self):
        counted = [(50, 1000, 'big'), (45, 100, 'small.llvm.7'), (4, 1, 'tiny'), (1, 1, 'rest')]
        self.assertEqual(hot_functions.hottest(counted, 0.99), ['tiny', 'small', 'big'])


if __name__ == '__main__':
    unittest.main()
