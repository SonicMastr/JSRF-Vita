#!/usr/bin/env python3
"""build/edits.py's edit of the lock in Jet2's host/crt.cpp: on the Vita a waiter of the game heap's table sleeps.

    python3 jet2/port/tests/build/test_heap_lock_edits.py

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

CRT = Path(os.environ.get('JET2', '/mnt/c/Users/jaylo/jsrf-ref/Jet2')) / 'host' / 'crt.cpp'
SPIN = 'static void Lock(volatile long * lock) { while (__sync_lock_test_and_set(lock, 1)) {} }\n'


@unittest.skipUnless(CRT.is_file(), 'no Jet2 clone at %s' % CRT)
class HeapLockEdits(unittest.TestCase):
    def edited(self):
        text = CRT.read_text(encoding='latin-1')
        for name, old, new, count, why in edits.BUILD_HOST_EDITS:
            if name != 'crt.cpp':
                continue
            self.assertEqual(text.count(old), count, why)
            text = text.replace(old, new)
        return text

    def test_the_vita_takes_the_lock_that_sleeps(self):
        text = self.edited()
        vita = text.index('#ifdef __vita__\n// a waiter that only spins')
        other = text.index('#else\n', vita)
        end = text.index('#endif\n', other)
        branch = text[vita:other]
        self.assertIn('static void Lock(volatile long * lock) { jet2_word_lock(lock); }\n', branch)
        self.assertIn('static void Unlock(volatile long * lock) { jet2_word_unlock(lock); }\n', branch)
        self.assertNotIn('__sync_lock_test_and_set', branch)
        # the spinning lock is left to the other systems of the same branch of Jet2's file, and is there once
        self.assertEqual(text.count(SPIN), 1)
        self.assertTrue(other < text.index(SPIN) < end)

    def test_the_table_of_blocks_still_takes_that_lock(self):
        text = self.edited()
        for call in ('\tLock(&s_blocksLock);\n', '\tUnlock(&s_blocksLock);\n'):
            self.assertEqual(text.count(call), 2, call)   # in Keep and in Forget


if __name__ == '__main__':
    unittest.main()
