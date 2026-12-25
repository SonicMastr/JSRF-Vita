#!/usr/bin/env python3
"""build/unit_cache.py: which change compiles a unit again, and which does not. Run in WSL:

    python3 jet2/port/tests/build/test_unit_cache.py
"""
import os
import sys
import tempfile
import time
import unittest
from pathlib import Path

BUILD = Path(__file__).resolve().parents[2] / 'build'
sys.path.insert(0, str(BUILD))
import unit_cache  # noqa: E402


class Dependencies(unittest.TestCase):
    def test_a_rule_over_several_lines(self):
        text = 'out/a.o: /src/a.cpp /src/b.h \\\n  /with\\ space/c.h \\\n  /price$$/d.h\n'
        self.assertEqual(unit_cache.read_dependencies(text),
                         ['/src/a.cpp', '/src/b.h', '/with space/c.h', '/price$/d.h'])


class Cache(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory(prefix='jet2-unit-cache-')
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        for name in ('first', 'second', 'src'):
            (self.root / name).mkdir()
        self.unit = self.root / 'src' / 'a.cpp'
        self.header = self.root / 'second' / 'gpu.h'
        self.unit.write_text('unit')
        self.header.write_text('header')
        self.search = [str(self.root / 'first'), str(self.root / 'second')]
        self.compiled = 0

    def cache(self):
        """The cache of a build that begins now, a minute after the last edit."""
        edited = time.time() - 60
        for folder in ('first', 'second', 'src'):
            for path in (self.root / folder).iterdir():
                os.utime(path, (edited, edited))
        return unit_cache.UnitCache(self.root / 'cache')

    def build(self, command=('clang', '-O2'), tools='1'):
        """What compiler.py does with a unit: returns its object's bytes. Every build reads the files anew."""
        cache = self.cache()
        identity = cache.identity(command, self.unit, tools)
        kept = cache.find(identity, self.search)
        if kept is None:
            self.compiled += 1
            fresh = self.root / 'cache' / 'fresh.o'
            fresh.write_text(self.unit.read_text() + self.header.read_text())
            kept = cache.store(identity, self.search, fresh, [str(self.unit), str(self.header)])
        return kept.read_text()

    def test_an_unchanged_unit_is_compiled_once(self):
        self.assertEqual([self.build(), self.build()], ['unitheader', 'unitheader'])
        self.assertEqual(self.compiled, 1)

    def test_a_changed_header_compiles_it_again_and_going_back_does_not(self):
        self.build()
        self.header.write_text('other')
        self.assertEqual(self.build(), 'unitother')
        self.header.write_text('header')
        self.assertEqual(self.build(), 'unitheader')
        self.assertEqual(self.compiled, 2)

    def test_a_header_it_does_not_read_changes_nothing(self):
        self.build()
        (self.root / 'second' / 'unrelated.h').write_text('new')
        self.build()
        self.assertEqual(self.compiled, 1)

    def test_a_new_header_of_the_same_name_in_a_searched_folder_compiles_it_again(self):
        self.build()
        (self.root / 'first' / 'gpu.h').write_text('an edited copy')
        self.build()
        self.assertEqual(self.compiled, 2)

    def test_a_new_header_of_the_same_name_beside_the_unit_compiles_it_again(self):
        self.build()
        (self.root / 'src' / 'gpu.h').write_text('nearer')
        self.build()
        self.assertEqual(self.compiled, 2)

    def test_the_command_and_the_tools_are_part_of_it(self):
        self.build()
        self.build(command=('clang', '-O3'))
        self.build(tools='2')
        self.assertEqual(self.compiled, 3)

    def test_a_header_that_is_gone_compiles_it_again(self):
        self.build()
        self.header.rename(self.root / 'second' / 'away.h')
        cache = unit_cache.UnitCache(self.root / 'cache')
        self.assertIsNone(cache.find(cache.identity(('clang', '-O2'), self.unit, '1'), self.search))

    def test_only_the_latest_versions_are_kept(self):
        for number in range(unit_cache.VERSIONS_KEPT + 3):
            self.header.write_text(str(number))
            self.build()
        self.assertEqual(len(list((self.root / 'cache').glob('*.o'))), unit_cache.VERSIONS_KEPT)

    def edited_during_a_build(self, text, before_the_compile):
        """A build in which the header changes: after it was looked up and before the compiler reads it, or after."""
        cache = self.cache()
        identity = cache.identity(('clang', '-O2'), self.unit, '1')
        self.assertIsNone(cache.find(identity, self.search))
        if before_the_compile:
            self.header.write_text(text)
        fresh = self.root / 'cache' / 'fresh.o'
        fresh.write_text(self.unit.read_text() + self.header.read_text())
        if not before_the_compile:
            self.header.write_text(text)
        return cache.store(identity, self.search, fresh, [str(self.unit), str(self.header)]).read_text()

    def test_an_object_of_a_header_edited_before_its_compile_is_not_kept_for_the_text_before(self):
        self.build()
        self.header.write_text('second')
        self.assertEqual(self.edited_during_a_build('third', True), 'unitthird')
        self.header.write_text('second')
        self.assertEqual(self.build(), 'unitsecond')

    def test_an_object_of_a_header_edited_after_its_compile_is_not_kept_for_the_text_after(self):
        self.assertEqual(self.edited_during_a_build('second', False), 'unitheader')
        self.assertEqual(self.build(), 'unitsecond')

    def test_what_no_build_used_goes(self):
        self.build()
        cache = unit_cache.UnitCache(self.root / 'cache')
        cache.prune()
        self.assertEqual(len(list((self.root / 'cache').iterdir())), 2)
        cache.prune(time.time() + (unit_cache.UNUSED_DAYS + 1) * 86400)
        self.assertEqual(os.listdir(self.root / 'cache'), [])


if __name__ == '__main__':
    unittest.main()
