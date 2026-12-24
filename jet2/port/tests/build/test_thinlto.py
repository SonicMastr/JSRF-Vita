#!/usr/bin/env python3
"""build/thinlto.py on small units. Run in WSL with clang 18, libLTO 18 and VitaSDK (nm, objdump):

    python3 jet2/port/tests/build/test_thinlto.py
"""
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

BUILD = Path(__file__).resolve().parents[2] / 'build'
sys.path.insert(0, str(BUILD))
import thinlto  # noqa: E402

FLAGS = ['--target=armv7a-none-eabihf', '-mcpu=cortex-a9', '-mfpu=neon', '-mfloat-abi=hard', '-mthumb', '-O2']
SDK = Path('/usr/local/vitasdk/bin')

# `level` is only ever written by code outside these units (the host's): it must still be read at run time.
# `twice` is defined by the host too: the link takes the host's, so no unit may inline this one.
UNITS = {
    'helpers': 'int level = 5;\n'
               'int helper(int x) { return x * 3; }\n',
    'override': 'int twice(int x) { return x * 2; }\n',
    'vectors': 'void add(float *restrict a, const float *restrict b) '
               '{ a[0] += b[0]; a[1] += b[1]; a[2] += b[2]; a[3] += b[3]; }\n'
               'void add_words(int *restrict a, const int *restrict b) '
               '{ a[0] += b[0]; a[1] += b[1]; a[2] += b[2]; a[3] += b[3]; }\n'
               'void scale(float *restrict a, int n) { for (int i = 0; i < n; i++) a[i] *= 3.0f; }\n',
    'caller': 'extern int level; int helper(int); int twice(int);\n'
              'int uses_helper(void) { return helper(level); }\n'
              'int uses_twice(int x) { return twice(x) + 1; }\n',
}


class ThinLto(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        out = Path(cls.folder.name)
        modules, objects = [], []
        for name, source in UNITS.items():
            (out / f'{name}.c').write_text(source)
            subprocess.run(['clang', *FLAGS, '-fno-vectorize', '-fno-slp-vectorize', '-flto=thin', '-c',
                            out / f'{name}.c', '-o', out / f'{name}.bc'], check=True)
            modules.append(str(out / f'{name}.bc'))
            objects.append(str(out / f'{name}.o'))
        job = {'modules': modules, 'objects': objects, 'overridden': ['twice'], 'jobs': 2,
               'natives': str(out / 'natives.json'), 'cache': str(out / 'cache')}
        (out / 'job.json').write_text(json.dumps(job))
        subprocess.run([sys.executable, str(BUILD / 'thinlto.py'), str(out / 'job.json')], check=True)
        cls.natives = json.loads((out / 'natives.json').read_text())
        for module, target in cls.natives:
            subprocess.run(['clang', *FLAGS, '-x', 'ir', module, '-c', '-o', target], check=True)
        cls.out = out

    @classmethod
    def tearDownClass(cls):
        cls.folder.cleanup()

    def test_the_cache_is_used_and_belongs_to_the_options(self):
        folder = thinlto.cache_folder(self.out / 'cache')
        self.assertTrue(list(folder.glob('llvmcache-*')))
        self.assertNotEqual(folder, thinlto.cache_folder(self.out / 'cache', options=[b'-vectorize-loops=true']))
        self.assertNotEqual(folder, thinlto.cache_folder(self.out / 'cache', cpu=b'cortex-a8'))

    def test_an_object_that_is_the_same_keeps_its_time(self):
        target = self.out / 'kept.txt'
        thinlto.write_if_other(target, b'one')
        before = target.stat().st_ino, target.stat().st_mtime_ns
        thinlto.write_if_other(target, b'one')
        self.assertEqual(before, (target.stat().st_ino, target.stat().st_mtime_ns))
        thinlto.write_if_other(target, b'two')
        self.assertEqual(target.read_bytes(), b'two')

    def symbols(self, unit):
        listing = subprocess.run([SDK / 'arm-vita-eabi-nm', self.out / f'{unit}.o'], capture_output=True, text=True,
                                 check=True).stdout
        return {line.split()[-1]: line.split()[-2] for line in listing.splitlines()}

    def code(self, unit, function):
        listing = subprocess.run([SDK / 'arm-vita-eabi-objdump', '-dr', self.out / f'{unit}.o'], capture_output=True,
                                 text=True, check=True).stdout
        return listing.split(f'<{function}>:\n')[1].split('\n\n')[0]

    def test_a_helper_of_another_unit_is_inlined(self):
        self.assertNotIn('helper', self.code('caller', 'uses_helper').replace('uses_helper', ''))

    def test_a_global_written_from_outside_is_still_read(self):
        self.assertRegex(self.code('caller', 'uses_helper'), r'\blevel\b')

    def test_every_definition_is_kept(self):
        self.assertEqual(self.symbols('helpers'), {'helper': 'T', 'level': 'D'})

    def test_nothing_is_vectorized(self):
        # as the units are compiled (-fno-vectorize): NEON's floats flush denormals to zero and replace NaNs
        for function in ('add', 'add_words', 'scale'):
            self.assertNotRegex(self.code('vectors', function), r'\bq\d+\b|v(add|mul)\.f32\s+d')

    def test_a_name_the_host_defines_is_not_inlined(self):
        self.assertEqual([Path(target).name for _, target in self.natives], ['override.o'])
        self.assertIn('twice', self.code('caller', 'uses_twice').replace('uses_twice', ''))


if __name__ == '__main__':
    unittest.main()
