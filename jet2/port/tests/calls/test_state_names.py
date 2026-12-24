#!/usr/bin/env python3
"""Every write of the game's two state arrays leaves its mark (calls/state_marks.h): the names mean the marking classes
in all of the game's code that names the arrays. The tests read the user's Jet2 clone and XDK headers (JET2, XDK_INCLUDE)
and write nothing. Run through jet2/port/tests/calls/run_py.sh."""
import os
import re
import sys
import unittest
from pathlib import Path

PORT = Path(__file__).resolve().parents[2]
JET2 = Path(os.environ.get('JET2', '/mnt/c/Users/jaylo/jsrf-ref/Jet2'))
XDK = Path(os.environ.get('XDK_INCLUDE', JET2.parent / 'xdk' / 'include'))
sys.path.insert(0, str(PORT / 'build'))
import patch_xdk  # noqa: E402

NAMES = re.compile(r'D3D__(?:RenderState|TextureState)\b')
# the folders of the port build's units (build/units.py) that are the game's
FOLDERS = [JET2 / 'src', JET2 / 'Jet2Decomp' / 'src' / 'JSRF', JET2 / 'Jet2Decomp' / 'src' / 'MUSASHI',
           JET2 / 'Jet2Decomp' / 'src' / 'CRI', JET2 / 'Jet2Decomp' / 'src' / 'ENGINE']


def naming_files():
    """The game's sources and headers that name an array, with their texts."""
    for folder in FOLDERS:
        for path in sorted(folder.rglob('*')) if folder.is_dir() else []:
            if path.suffix.lower() in ('.c', '.cpp', '.h', '.hpp', '.inl'):
                text = path.read_text(encoding='latin-1')
                if NAMES.search(text):
                    yield path, text


@unittest.skipUnless((JET2 / 'src').is_dir(), f'no Jet2 clone at {JET2}')
class TheGamesCode(unittest.TestCase):
    def test_no_c_source_names_the_arrays(self):
        """In C the names stay the arrays, so a write there would leave no mark."""
        files = list(naming_files())
        self.assertGreaterEqual(len(files), 4)
        self.assertEqual([path.name for path, _ in files if path.suffix.lower() == '.c'], [])

    def test_no_source_declares_the_arrays_itself(self):
        """The names are defined after d3d8.h's declarations: a declaration of a file's own would not compile, or come
        before them and escape."""
        for path, text in naming_files():
            self.assertNotRegex(text, r'extern[^;]*D3D__(?:RenderState|TextureState)', path.name)
            self.assertNotRegex(text, r'#\s*(?:define|undef)\s+D3D__(?:RenderState|TextureState)', path.name)


class ThePatchOfTheHeader(unittest.TestCase):
    TEXT = ('D3DEXTERN DWORD D3D__RenderState[D3DRS_MAX];\n\n'
            'D3DEXTERN DWORD D3D__TextureState[D3DTSS_MAXSTAGES][D3DTSS_MAX];\n\nD3DEXTERN DWORD D3D__DirtyFlags;\n')

    def test_the_names_follow_the_declarations(self):
        text = patch_xdk.d3d8(self.TEXT)
        declared = text.index('D3D__TextureState[D3DTSS_MAXSTAGES]')
        marks, names = text.index('state_marks.h"'), text.index('state_names.h"')
        self.assertTrue(declared < marks < names < text.index('D3D__DirtyFlags'))
        self.assertIn('#ifdef __cplusplus\n#include', text)
        for included in re.findall(r'#include "([^"]+)"', text):
            self.assertTrue(Path(included).is_file(), included)

    def test_another_header_stops_the_build(self):
        with self.assertRaises(SystemExit):
            patch_xdk.d3d8('D3DEXTERN DWORD D3D__RenderState[D3DRS_MAX];\n')

    def test_the_users_header_fits(self):
        header = next((XDK / name for name in ('D3D8.h', 'd3d8.h') if (XDK / name).is_file()), None)
        if header is None:
            self.skipTest(f'no D3D8.h in {XDK}')
        text = patch_xdk.d3d8(header.read_text(encoding='latin-1'))
        self.assertEqual(NAMES.search(text[:text.index('state_marks.h"')]).start(),
                         text.index('D3D__RenderState'))   # nothing uses an array before the names change


if __name__ == '__main__':
    unittest.main()
