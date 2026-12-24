#!/usr/bin/env python3
"""build/edits.py's edit of Jet2's ModFiles (host/files.cpp): the disc is listed only when the player has mods.

    python3 jet2/port/tests/build/test_mods_edit.py

JET2 names the Jet2 clone (only read); without it the test is skipped. What counts as a mod is jet2::has_mods, tested in
tests/platform/test_files.cpp.
"""
import os
import sys
import unittest
from pathlib import Path

sys.dont_write_bytecode = True   # nothing of ours into the Jet2 clone or the source tree
BUILD = Path(__file__).resolve().parents[2] / 'build'
sys.path.insert(0, str(BUILD))
import edits  # noqa: E402

FILES = Path(os.environ.get('JET2', '/mnt/c/Users/jaylo/jsrf-ref/Jet2')) / 'host' / 'files.cpp'


@unittest.skipUnless(FILES.is_file(), 'no Jet2 clone at %s' % FILES)
class ModsEdit(unittest.TestCase):
    def test_the_disc_is_listed_for_mods_only(self):
        text = FILES.read_text(encoding='latin-1')
        for name, old, new, count, why in edits.HOST_EDITS:
            if name != 'files.cpp':
                continue
            self.assertEqual(text.count(old), count, why)
            text = text.replace(old, new)
        listing = text.index('ListFiles(DataFolder() + L"Media')
        self.assertTrue(text[:listing].rstrip().endswith('if (jet2::has_mods(ModsFolder().c_str()))\n#endif'))
        # the names has_mods passes over are those ModFiles passes over
        self.assertIn('top == L"music" || top == L"graffiti" || top == L"skins" || '
                      'lower.find(L"__macosx") != std::wstring::npos', text)
        self.assertIn("name[0] == L'.') continue;", text)


if __name__ == '__main__':
    unittest.main()
