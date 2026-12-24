#!/usr/bin/env python3
"""build/layout.py: hot functions of several files end up together, in the list's order. Run in WSL with clang 18 and
VitaSDK:

    python3 jet2/port/tests/build/test_layout.py
"""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

BUILD = Path(__file__).resolve().parents[2] / 'build'
sys.path.insert(0, str(BUILD))
import layout  # noqa: E402

SDK = Path('/usr/local/vitasdk/bin')


class Names(unittest.TestCase):
    def test_headings_comments_and_repeats_are_left_out(self):
        self.assertEqual(layout.names('# head\n[device]\nb\na  # why\n\n[game]\na\nc\n'), ['b', 'a', 'c'])

    def test_the_committed_list_has_the_draw_threads_functions(self):
        listed = layout.names(layout.LIST.read_text(encoding='utf-8'))
        self.assertGreater(len(listed), 100)
        self.assertLess(listed.index('_ZL8DrawKeptjjPKtj'), 60)


@unittest.skipUnless((SDK / 'arm-vita-eabi-g++').is_file(), 'needs VitaSDK')
class Link(unittest.TestCase):
    def test_the_linker_puts_them_first_and_in_order(self):
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            objects = []
            for unit, functions in {'one': ['cold_one', 'hot_b'], 'two': ['cold_two', 'hot_a.llvm.77', 'hot_c']}.items():
                assembly = '.syntax unified\n.thumb\n' + ''.join(
                    f'.section ".text.{f}","ax",%progbits\n.global "{f}"\n.thumb_func\n"{f}": bx lr\n' for f in functions)
                (folder / f'{unit}.s').write_text(assembly)
                objects.append(folder / f'{unit}.o')
                subprocess.run([SDK / 'arm-vita-eabi-as', folder / f'{unit}.s', '-o', objects[-1]], check=True)
            order = folder / 'order.ld'
            order.write_text(layout.ordering(['hot_a', 'gone', 'hot_b', 'hot_c']))
            elf = folder / 'out.elf'
            subprocess.run([SDK / 'arm-vita-eabi-ld', '-e', '0', f'--section-ordering-file={order}', '-o', elf, *objects],
                           check=True)
            listing = subprocess.run([SDK / 'arm-vita-eabi-nm', '-n', elf], capture_output=True, text=True, check=True)
            found = [line.split()[2] for line in listing.stdout.splitlines() if ' T ' in line]
            self.assertEqual([f for f in found if 'hot' in f or 'cold' in f],
                             ['hot_a.llvm.77', 'hot_b', 'hot_c', 'cold_one', 'cold_two'])


if __name__ == '__main__':
    unittest.main()
