#!/usr/bin/env python3
"""JET2_SAMPLE_PROFILE: the sample profile the units are compiled with (build/config.py, build/flags.py).

    python3 jet2/port/tests/build/test_sample_profile_flags.py
"""
import sys
import tempfile
import types
import unittest
from pathlib import Path

PORT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(PORT / 'build'))
import config  # noqa: E402
import flags  # noqa: E402

SDK = Path('/usr/local/vitasdk')


class SampleProfile(unittest.TestCase):
    def test_no_variable_is_no_profile_and_no_flag(self):
        self.assertIsNone(config.sample_profile_of({}))
        self.assertIsNone(config.sample_profile_of({'JET2_SAMPLE_PROFILE': ''}))
        self.assertEqual(flags.profile_use(None), [])

    def test_a_file_outside_the_repository_is_the_profile(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'title.prof'
            path.write_text('f:1:1\n 1: 1\n')
            found = config.sample_profile_of({'JET2_SAMPLE_PROFILE': str(path)})
            self.assertEqual(found, path.resolve())
            self.assertEqual(flags.profile_use(found), [f'-fprofile-sample-use={path.resolve()}'])

    def test_a_missing_file_stops_the_build(self):
        with tempfile.TemporaryDirectory() as folder:
            with self.assertRaises(SystemExit):
                config.sample_profile_of({'JET2_SAMPLE_PROFILE': str(Path(folder) / 'none.prof')})

    def test_a_profile_inside_the_repository_stops_the_build(self):
        # made from the game's code as it was compiled: it has no place in the repository (AGENTS rule 3)
        with self.assertRaises(SystemExit):
            config.sample_profile_of({'JET2_SAMPLE_PROFILE': str(Path(__file__).resolve())})

    def test_a_build_from_a_mirror_keeps_out_of_the_real_repository_too(self):
        with tempfile.TemporaryDirectory() as folder:
            real, elsewhere = Path(folder, 'repo').resolve(), Path(folder, 'out').resolve()
            for place in (real, elsewhere):
                place.mkdir()
                (place / 'title.prof').write_text('f:1:1\n 1: 1\n')
            given = {'JET2_REAL_REPO': str(real)}
            with self.assertRaises(SystemExit):
                config.sample_profile_of({**given, 'JET2_SAMPLE_PROFILE': str(real / 'title.prof')})
            self.assertIsNotNone(config.sample_profile_of({**given, 'JET2_SAMPLE_PROFILE': str(elsewhere / 'title.prof')}))
            folders = config.protected(given, Path('/mirror/port'))
            self.assertEqual(config.inside(real, folders), real)
            self.assertEqual(config.inside(real / 'jet2' / 'out', folders), real)
            self.assertIsNone(config.inside(elsewhere, folders))

    @unittest.skipUnless((SDK / 'arm-vita-eabi' / 'include' / 'c++').is_dir(), 'needs VitaSDK')
    def test_game_and_host_units_are_compiled_with_it(self):
        with tempfile.TemporaryDirectory() as folder:
            folder = Path(folder)
            (folder / 'VERSION').write_text('0\n')
            (folder / 'title.prof').write_text('f:1:1\n 1: 1\n')
            paths = types.SimpleNamespace(sdk=SDK, jet2=folder, source=folder, xdk_copy=folder, host_source=folder,
                                          host_patched=folder, out=folder)
            flag = f'-fprofile-sample-use={folder / "title.prof"}'
            before = config.SAMPLE_PROFILE
            config.SAMPLE_PROFILE = folder / 'title.prof'
            try:
                self.assertIn(flag, flags.game(paths))
                self.assertIn(flag, flags.host(paths))
            finally:
                config.SAMPLE_PROFILE = before
            self.assertNotIn(flag, flags.game(paths))
            self.assertNotIn(flag, flags.host(paths))


if __name__ == '__main__':
    unittest.main()
