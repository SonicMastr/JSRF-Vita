#!/usr/bin/env python3
"""build/mirror.py: the copy the build reads. Run in WSL:

    python3 jet2/port/tests/build/test_mirror.py
"""
import sys
import tempfile
import unittest
from pathlib import Path

BUILD = Path(__file__).resolve().parents[2] / 'build'
sys.path.insert(0, str(BUILD))
import mirror  # noqa: E402


class Mirror(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory(prefix='jet2-mirror-')
        self.addCleanup(folder.cleanup)
        self.source, self.target = Path(folder.name) / 'from', Path(folder.name) / 'to'
        for name, text in (('src/a.cpp', 'a'), ('src/deep/b.h', 'b'), ('src/tests/t.cpp', 't'), ('build.py', 'c'),
                           ('other/d.h', 'd')):
            (self.source / name).parent.mkdir(parents=True, exist_ok=True)
            (self.source / name).write_text(text)

    def run_it(self):
        return mirror.mirror(self.source, self.target, ['src', 'build.py'])

    def files(self):
        return sorted(p.relative_to(self.target).as_posix() for p in self.target.rglob('*') if p.is_file())

    def test_the_named_files_are_copied_without_the_tests(self):
        self.assertEqual(self.run_it(), (3, 3, 0))
        self.assertEqual(self.files(), ['.jet2-mirror', 'build.py', 'src/a.cpp', 'src/deep/b.h'])
        self.assertEqual((self.target / 'src/deep/b.h').read_text(), 'b')

    def test_only_what_changed_is_copied_again(self):
        self.run_it()
        self.assertEqual(self.run_it(), (3, 0, 0))
        (self.source / 'src/a.cpp').write_text('longer')
        self.assertEqual(self.run_it(), (3, 1, 0))
        self.assertEqual((self.target / 'src/a.cpp').read_text(), 'longer')

    def test_what_is_gone_goes(self):
        self.run_it()
        (self.source / 'src/deep/b.h').unlink()
        self.assertEqual(self.run_it(), (2, 0, 1))
        self.assertEqual(self.files(), ['.jet2-mirror', 'build.py', 'src/a.cpp'])

    def test_a_folder_it_did_not_make_is_left_alone(self):
        self.target.mkdir()
        (self.target / 'work.txt').write_text('mine')
        with self.assertRaises(SystemExit):
            self.run_it()
        self.assertEqual(self.files(), ['work.txt'])

    def test_a_name_that_is_not_there_stops_it(self):
        with self.assertRaises(SystemExit):
            mirror.mirror(self.source, self.target, ['nothing'])


if __name__ == '__main__':
    unittest.main()
