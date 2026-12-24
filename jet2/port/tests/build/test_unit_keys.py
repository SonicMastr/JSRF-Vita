#!/usr/bin/env python3
"""build/compiler.py's shared_digest: what every unit's key holds besides its own quoted includes. Run anywhere with
Python 3:

    python3 jet2/port/tests/build/test_unit_keys.py
"""
import sys
import tempfile
import types
import unittest
from pathlib import Path
from unittest import mock

BUILD = Path(__file__).resolve().parents[2] / 'build'
sys.path.insert(0, str(BUILD))
import compiler  # noqa: E402
import config  # noqa: E402
import patch_xdk  # noqa: E402


class SharedDigest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        root = Path(folder.name)
        self.port = root / 'port'
        (self.port / 'calls').mkdir(parents=True)
        (self.port / 'build').mkdir()
        (self.port / 'build' / 'x86_float_casts.py').write_text('# the pass\n')
        for name in patch_xdk.MARK_HEADERS:
            (self.port / 'calls' / name).write_text('// one\n')
        self.paths = types.SimpleNamespace(jet2=root / 'jet2', xdk_copy=root / 'xdk', host_patched=root / 'host')
        patcher = mock.patch.object(config, 'PORT', self.port)
        patcher.start()
        self.addCleanup(patcher.stop)

    def test_the_headers_that_the_xdk_copy_includes_from_calls_change_every_units_key(self):
        # d3d8.h of the XDK copy includes them (patch_xdk.d3d8), so the game's units see them, which closure() does
        # not follow through -idirafter
        self.assertTrue(patch_xdk.MARK_HEADERS)
        for name in patch_xdk.MARK_HEADERS:
            before = compiler.shared_digest(self.paths)
            (self.port / 'calls' / name).write_text('// two\n')
            self.assertNotEqual(compiler.shared_digest(self.paths), before, name)

    def test_the_d3d8_header_includes_exactly_the_hashed_headers(self):
        declared = 'D3DEXTERN DWORD D3D__TextureState[D3DTSS_MAXSTAGES][D3DTSS_MAX];\n'
        included = [line.rsplit('/', 1)[1].rstrip('"')
                    for line in patch_xdk.d3d8(declared).splitlines() if line.startswith('#include')]
        self.assertEqual(included, list(patch_xdk.MARK_HEADERS))


if __name__ == '__main__':
    unittest.main()
