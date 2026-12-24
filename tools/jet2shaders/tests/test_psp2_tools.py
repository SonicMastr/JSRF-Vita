"""psp2_tools.py: the guard that keeps the game's data out of the repository, the compiler pin, and the readers of the
SDK programs' output. With JSRF_PSP2CGC naming the pinned psp2cgc, one test checks the pin against it."""
import hashlib
import os
import sys
import tempfile
import unittest
from pathlib import Path

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

import psp2_tools  # noqa: E402

PSP2CGC = os.environ.get('JSRF_PSP2CGC', '')


def sdb(*varyings):
    """The part of psp2cgc's -xmlsdb output that check_texcoord_contiguity reads."""
    lines = ['<sdb xmlns="http://sce/sdb">', '  <resourceInfo>']
    lines += ['    <varying symbolName="v%d" semantic="%s"/>' % (i, name) for i, name in enumerate(varyings)]
    return '\n'.join(lines + ['  </resourceInfo>', '</sdb>', ''])


class TemporaryFolderTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)


class RepositoryGuardTests(TemporaryFolderTest):
    def test_a_checkout_is_known_by_its_git_folder_also_for_paths_that_do_not_exist_yet(self):
        checkout = self.root / 'checkout'
        (checkout / '.git').mkdir(parents=True)
        self.assertTrue(psp2_tools.path_inside_repository(checkout / 'sub' / 'not' / 'yet' / 'there'))
        with self.assertRaisesRegex(psp2_tools.BankError, 'inside the repository'):
            psp2_tools.require_outside_repository(checkout / 'bank', 'bank folder')

    def test_a_source_archive_is_known_by_agents_md_and_the_port(self):
        archive = self.root / 'archive'
        (archive / 'jet2' / 'port').mkdir(parents=True)
        (archive / 'AGENTS.md').write_text('x')
        self.assertTrue(psp2_tools.path_inside_repository(archive / 'deep'))

    def test_another_folder_is_not_taken_for_a_checkout(self):
        other = self.root / 'other'
        other.mkdir()
        (other / 'AGENTS.md').write_text('x')   # some other project's
        self.assertFalse(psp2_tools.path_inside_repository(other / 'deep'))

    def test_this_file_is_inside(self):
        self.assertTrue(psp2_tools.path_inside_repository(HERE))


class CompilerPinTests(TemporaryFolderTest):
    def test_pinned_constants(self):
        self.assertEqual(psp2_tools.PINNED_COMPILER_SHA256,
                         'dae6c92bb97b2b8adfa26a3f85589e80eacf4ba88d2d6189bff4eaa6c87a4e27')
        self.assertIn('build 13276', psp2_tools.PINNED_COMPILER_VERSION)

    def test_a_compiler_that_is_not_the_pinned_build_is_refused(self):
        other = self.root / 'psp2cgc.exe'
        other.write_bytes(b'not the pinned compiler')
        with self.assertRaises(psp2_tools.BankError) as raised:
            psp2_tools.check_compiler(other)
        self.assertIn(hashlib.sha256(b'not the pinned compiler').hexdigest(), str(raised.exception))
        self.assertIn(psp2_tools.PINNED_COMPILER_SHA256, str(raised.exception))
        with self.assertRaisesRegex(psp2_tools.BankError, 'pinned'):
            psp2_tools.SdkTools(compiler=other).compiler_identity()

    def test_a_missing_compiler_is_refused(self):
        with self.assertRaisesRegex(psp2_tools.BankError, 'not found'):
            psp2_tools.check_compiler(self.root / 'absent.exe')

    @unittest.skipUnless(PSP2CGC and Path(PSP2CGC).is_file(), 'JSRF_PSP2CGC not set')
    def test_the_sdk_compiler_matches_the_pin(self):
        self.assertEqual(psp2_tools.check_compiler(Path(PSP2CGC)), psp2_tools.PINNED_COMPILER_SHA256)


class ReaderTests(unittest.TestCase):
    def test_fnv1a64_known_values(self):
        self.assertEqual(psp2_tools.fnv1a64(b''), 0xCBF29CE484222325)
        self.assertEqual(psp2_tools.fnv1a64(b'a'), 0xAF63DC4C8601EC8C)
        self.assertEqual(psp2_tools.fnv1a64(b'foobar'), 0x85944171F73967E8)

    def test_shaderperf_cycles_mode_registers_and_instructions(self):
        text = ('Total estimated cost: 40 cycles, per-instance mode\n'
                'Register count: 14 PAs, 4 temps, 29 SAs *\n'
                'Texture reads:  0 non-dependent, dependent: 2 unconditional, 1 conditional\n\n'
                'High level analysis:\n- a warning\n\nSecondary program:\n 0:     lda32.fetch4    r0, [pa4, 0x0]\n\n'
                'Primary program:\n 0 : !p0 br              #4\n#4 :     lda32.fetch4    r0, [pa4, 0x0]\n'
                ' 5 :     mov.f32 r0.xy, pa0.xy\n')
        perf = psp2_tools.parse_shaderperf(text)
        self.assertEqual((perf['cycles'], perf['mode'], perf['pas'], perf['temps'], perf['sas']),
                         (40.0, 'per-instance', 14, 4, 29))
        # only the primary program counts, and a label does not hide a mnemonic
        self.assertEqual((perf['branches'], perf['lda']), (1, 1))
        self.assertEqual(perf['warnings'], ['a warning'])
        self.assertEqual(perf['texture_reads'],
                         {'non_dependent': 0, 'dependent_unconditional': 2, 'dependent_conditional': 1})

    def test_shaderperf_garbage_is_refused(self):
        with self.assertRaises(psp2_tools.BankError):
            psp2_tools.parse_shaderperf('no numbers here')

    def test_texcoord_outputs_must_be_contiguous_from_zero(self):
        self.assertEqual(psp2_tools.check_texcoord_contiguity(sdb('position0', 'color0', 'texcoord0', 'texcoord1')), 2)
        for gap in (['texcoord0', 'texcoord2'], ['texcoord1', 'texcoord2']):
            with self.assertRaisesRegex(psp2_tools.BankError, 'TEXCOORD'):
                psp2_tools.check_texcoord_contiguity(sdb(*gap))

    def test_percentile_is_the_nearest_rank(self):
        self.assertEqual(psp2_tools.percentile([4, 1, 3, 2], 0.5), 2)
        self.assertEqual(psp2_tools.percentile([4, 1, 3, 2], 0.9), 4)


if __name__ == '__main__':
    unittest.main()
