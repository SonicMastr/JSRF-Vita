"""Tests of tools/gxmbank/gxmbank.py (spec M17-D10, D11; plan Task 24). ctest name: gxmbank.

The unit tests run the builder against fake SDK tools and a fake emitter, so they need nothing installed. With
`--emit-tool <gxm_emit_tool>` they also run the real C++ emitter on synthetic keys (hand-encoded programs, no game
data), pack a bank with a fake compiler and open it with the C++ BankView. With JSRF_PSP2CGC naming the pinned
psp2cgc they run the real compiler, psp2cgnm and psp2shaderperf on the same synthetic keys.
"""
import hashlib
import json
import os
from pathlib import Path
import struct
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gxmbank as gb  # noqa: E402
from test_support import make_test_gxp, make_test_perf, make_test_sdb  # noqa: E402

EMIT_TOOL = None
if '--emit-tool' in sys.argv:
    index = sys.argv.index('--emit-tool')
    EMIT_TOOL = Path(sys.argv[index + 1])
    del sys.argv[index:index + 2]
PSP2CGC = os.environ.get('JSRF_PSP2CGC', '')
REAL_COMPILER = bool(PSP2CGC) and Path(PSP2CGC).is_file()

IDENTITY = {'emitter_sha256': 'ab' * 32, 'format': 1, 'fast_vertex_lowering': 0, 'cg_options_mask': 0}
SYNTHETIC = [('PresentVertex', 'libs/rhi/src/gxm/m17/shaders/present.vert.cg', 'sce_vp_psp2'),
             ('PresentFragment', 'libs/rhi/src/gxm/m17/shaders/present.frag.cg', 'sce_fp_psp2'),
             ('ClearVertex', 'libs/rhi/src/gxm/m17/shaders/clear.vert.cg', 'sce_vp_psp2'),
             ('ClearFragment', 'libs/rhi/src/gxm/m17/shaders/clear.frag.cg', 'sce_fp_psp2'),
             ('MagentaFragment', 'libs/rhi/src/gxm/m17/shaders/magenta.frag.cg', 'sce_fp_psp2')]

# Canonical key bytes (program_keys.h encode_key) of synthetic keys. Only the family byte and, for a vertex NV2A key,
# the lowering and points bytes matter to the builder; the fake emitter never decodes the rest.
def nv2a_key(tag, lowering=0, points=0, gles2_arithmetic=0):
    return bytes([0, lowering, points, gles2_arithmetic]) + struct.pack('<I', 1) + struct.pack('<I', tag)

def fixed_key(tag, gles2_arithmetic=0):
    # family, mode, lighting, tex_source[2], tex_matrix[2], diffuse, specular, point size, points, stage_fragment,
    # gles2_arithmetic (bank format 3); the tag rides in the stage_fragment byte's place.
    return bytes([1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, tag, gles2_arithmetic])

def combiner_key(tag):
    return bytes([2, 0]) + bytes([tag]) * 8

def stage_key(tag):
    return bytes([3, 0]) + bytes([tag]) * 8

def identity_text(key, fvl=0, family=None):
    families = {0: 'nv2a-vertex', 1: 'fixed-vertex', 2: 'combiner', 3: 'stage'}
    return ('jsrf-gxm-identity 1\nfamily: %s\nkey: %s\nstate: both\nfast-vertex-lowering: %d\nlevers:\n'
            'description: synthetic test key\n') % (family or families[key[0]], key.hex(), fvl)

def write_identity(folder, key, fvl=0, name=None):
    folder.mkdir(parents=True, exist_ok=True)
    path = folder / (name or '%016x.gxmkey' % gb.fnv1a64(key))
    path.write_text(identity_text(key, fvl), encoding='utf-8', newline='\n')
    return path

def valid_gxp(profile, seed=b'', size=300):
    """A byte string with the header fields the builder checks (see gxmbank.check_gxp)."""
    return make_test_gxp(profile, seed, size)


class FakeTools(gb.Tools):
    """The emitter and the SDK tools replaced by deterministic fakes."""

    def __init__(self, work_root, identity=None):
        self.root = work_root
        self.identity_value = dict(identity or IDENTITY)
        self.compiler_path = None
        self.emit_suffix = ''
        self.fail_level = lambda entry_key, profile, level, options: None   # returns an error text to fail
        self.compile_calls = []
        self.perf = {}                 # key hex -> shaderperf text (default: a clean parallel program)
        self.perf_calls = 0
        self.cgnm_override = {}        # key hex -> cgnm text
        self.xvs_scan = []             # key bytes returned by scan_xbe
        self.repo = work_root / 'repo'
        (self.repo / 'libs/rhi/src/gxm/m17/shaders').mkdir(parents=True, exist_ok=True)
        for _, path, _ in SYNTHETIC:
            (self.repo / path).write_text('// synthetic source %s\n' % path, newline='\n')

    # emitter
    def identity(self):
        return dict(self.identity_value)

    def synthetic_list(self):
        return list(SYNTHETIC)

    def repository_root(self):
        return self.repo

    def emit(self, key_hex, out_path):
        key = bytes.fromhex(key_hex)
        profile = 'sce_vp_psp2' if key[0] < 2 else 'sce_fp_psp2'
        Path(out_path).write_text('// cg of %s\n%s' % (key_hex, self.emit_suffix), newline='\n')
        return {'family': ['nv2a-vertex', 'fixed-vertex', 'combiner', 'stage'][key[0]], 'profile': profile}

    def describe(self, key_hex):
        key = bytes.fromhex(key_hex)
        info = {'family': ['nv2a-vertex', 'fixed-vertex', 'combiner', 'stage'][key[0]], 'uniforms': [],
                'attributes_read': None, 'block_bytes': None}
        if key[0] == 2:
            info['uniforms'] = [('stage_c0_0', 0, 16), ('alpha_test', 16, 16)]
            info['block_bytes'] = 32
        return info

    def scan_xbe(self, xbe, out_path, lowering):
        Path(out_path).write_text(''.join('vertex %s\n' % k.hex() for k in self.xvs_scan), newline='\n')
        return {'programs': len(self.xvs_scan), 'rejected': 0, 'bounded-refused': 0}

    def check_bank(self, bank, keys_file):
        return {'ok': True}

    # SDK
    def compile(self, cwd, key_hex, profile, level, options, timeout):
        self.compile_calls.append((key_hex, level, tuple(options)))
        error = self.fail_level(key_hex, profile, level, options)
        if error:
            return gb.CompileResult(False, error, None, None)
        gxp = valid_gxp(profile, (Path(cwd) / 'program.cg').read_bytes() + bytes([level]))
        sdb = make_test_sdb(profile, level, options, varyings=['position0', 'color0', 'texcoord0', 'texcoord1'])
        return gb.CompileResult(True, '', gxp, sdb)

    def shaderperf(self, gxp_path, timeout):
        self.perf_calls += 1
        key_hex = Path(gxp_path).parent.name
        return self.perf.get(key_hex, make_test_perf())

    def cgnm(self, gxp_path):
        return self.cgnm_override.get(Path(gxp_path).parent.name, '')


def key_id(key):
    return '%016x' % gb.fnv1a64(key)


class BankTestCase(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.tools = FakeTools(self.root)
        self.ids = self.root / 'ids'
        self.work = self.root / 'work'

    def builder(self):
        return gb.Builder(self.work, self.tools, log=lambda *_: None)

    def collect(self, keys, fvl=0):
        for key in keys:
            write_identity(self.ids, key, fvl)
        b = self.builder()
        b.collect([self.ids], None)
        return b

    def through_emit(self, keys):
        b = self.collect(keys)
        b.emit()
        return b

    def manifest(self):
        return json.loads((self.work / 'manifest.json').read_text(encoding='utf-8'))


class RepositoryRefusalTests(BankTestCase):
    def fake_repository(self):
        repo = self.root / 'checkout'
        (repo / '.git').mkdir(parents=True)
        (repo / 'sub').mkdir()
        return repo

    def test_detects_a_checkout_by_git_or_by_source_archive_files(self):
        repo = self.fake_repository()
        self.assertTrue(gb.path_inside_repository(repo / 'sub' / 'not' / 'yet' / 'there'))
        archive = self.root / 'archive'
        archive.mkdir()
        (archive / 'AGENTS.md').write_text('x')
        (archive / 'CMakePresets.json').write_text('{}')
        self.assertTrue(gb.path_inside_repository(archive / 'deep'))
        self.assertFalse(gb.path_inside_repository(self.root / 'plain' / 'folder'))
        self.assertTrue(gb.path_inside_repository(HERE))

    def test_identity_folder_inside_the_repository_is_refused(self):
        repo = self.fake_repository()
        write_identity(repo / 'sub', nv2a_key(1))
        with self.assertRaisesRegex(gb.BankError, 'inside the repository'):
            self.builder().collect([repo / 'sub'], None)
        self.assertFalse((self.work / 'manifest.json').exists())

    def test_xbe_inside_the_repository_is_refused(self):
        repo = self.fake_repository()
        (repo / 'sub' / 'default.xbe').write_bytes(b'XBEH')
        write_identity(self.ids, nv2a_key(1))
        with self.assertRaisesRegex(gb.BankError, 'inside the repository'):
            self.builder().collect([self.ids], repo / 'sub' / 'default.xbe')

    def test_work_folder_inside_the_repository_is_refused(self):
        repo = self.fake_repository()
        write_identity(self.ids, nv2a_key(1))
        builder = gb.Builder(repo / 'sub' / 'work', self.tools, log=lambda *_: None)
        with self.assertRaisesRegex(gb.BankError, 'inside the repository'):
            builder.collect([self.ids], None)

    def test_bank_output_inside_the_repository_is_refused_before_anything_is_written(self):
        repo = self.fake_repository()
        b = self.through_emit([combiner_key(1)])
        with self.assertRaisesRegex(gb.BankError, 'inside the repository'):
            b.pack(repo / 'sub' / 'bank.bin')
        self.assertEqual(list((repo / 'sub').iterdir()), [])


class CompilerPinTests(BankTestCase):
    def test_pinned_constants(self):
        self.assertEqual(gb.PINNED_COMPILER_SHA256,
                         'dae6c92bb97b2b8adfa26a3f85589e80eacf4ba88d2d6189bff4eaa6c87a4e27')
        self.assertIn('build 13276', gb.PINNED_COMPILER_VERSION)

    def test_a_compiler_that_is_not_the_pinned_build_is_refused(self):
        other = self.root / 'psp2cgc.exe'
        other.write_bytes(b'not the pinned compiler')
        with self.assertRaises(gb.BankError) as raised:
            gb.check_compiler(other)
        text = str(raised.exception)
        self.assertIn(hashlib.sha256(b'not the pinned compiler').hexdigest(), text)
        self.assertIn(gb.PINNED_COMPILER_SHA256, text)

    def test_a_missing_compiler_is_refused(self):
        with self.assertRaisesRegex(gb.BankError, 'not found'):
            gb.check_compiler(self.root / 'absent.exe')

    def test_compile_refuses_an_unpinned_compiler_before_running_it(self):
        b = self.through_emit([combiner_key(1)])
        other = self.root / 'psp2cgc.exe'
        other.write_bytes(b'x')
        self.tools.compiler_path = other
        with self.assertRaisesRegex(gb.BankError, 'pinned'):
            b.compile()
        self.assertEqual(self.tools.compile_calls, [])

    @unittest.skipUnless(REAL_COMPILER, 'JSRF_PSP2CGC not set')
    def test_the_sdk_compiler_matches_the_pin(self):
        self.assertEqual(gb.check_compiler(Path(PSP2CGC)), gb.PINNED_COMPILER_SHA256)


class FnvAndIdentityFileTests(BankTestCase):
    def test_fnv1a64_known_values(self):
        self.assertEqual(gb.fnv1a64(b''), 0xCBF29CE484222325)
        self.assertEqual(gb.fnv1a64(b'a'), 0xAF63DC4C8601EC8C)
        self.assertEqual(gb.fnv1a64(b'foobar'), 0x85944171F73967E8)

    def test_identity_file_parses_all_fields(self):
        key = combiner_key(5)
        ident = gb.parse_identity_file(identity_text(key), 'x.gxmkey')
        self.assertEqual(ident.key, key)
        self.assertEqual(ident.family, 'combiner')
        self.assertEqual(ident.fast_vertex_lowering, 0)

    def test_identity_file_with_crlf_is_read(self):
        key = stage_key(2)
        ident = gb.parse_identity_file(identity_text(key).replace('\n', '\r\n'), 'x.gxmkey')
        self.assertEqual(ident.key, key)

    def test_wrong_version_wrong_order_or_family_mismatch_is_refused(self):
        key = combiner_key(5)
        text = identity_text(key)
        for bad in (text.replace('identity 1', 'identity 2'),
                    text.replace('family: combiner\nkey:', 'key:').replace('state: both', 'family: combiner\nstate: both'),
                    identity_text(key, family='stage'),
                    text.replace(key.hex(), key.hex()[:-1]),
                    text.replace(key.hex(), 'zz' + key.hex()[2:])):
            with self.assertRaises(gb.BankError):
                gb.parse_identity_file(bad, 'x.gxmkey')

    def test_collect_checks_the_file_name_against_the_key_hash(self):
        write_identity(self.ids, nv2a_key(1), name='0000000000000000.gxmkey')
        with self.assertRaisesRegex(gb.BankError, 'file name'):
            self.builder().collect([self.ids], None)

    def test_collect_refuses_keys_collected_with_another_fast_vertex_lowering(self):
        write_identity(self.ids, nv2a_key(1), fvl=1)
        with self.assertRaisesRegex(gb.BankError, 'fast-vertex-lowering'):
            self.builder().collect([self.ids], None)


class CollectTests(BankTestCase):
    def test_a_build_with_the_lowering_on_accepts_identities_collected_with_it_off(self):
        # The PC routes' identities were collected with the lowering off. Every key in them is a strict NV2A program or
        # a non-vertex program, all valid in a bank of a build with the lowering on, whose XBE scan adds the bounded ones.
        self.tools.identity_value['fast_vertex_lowering'] = 1
        self.tools.xvs_scan = [nv2a_key(9, lowering=1), nv2a_key(9)]
        xbe = self.root / 'default.xbe'
        xbe.write_bytes(b'XBEH')
        write_identity(self.ids, nv2a_key(9), fvl=0)
        write_identity(self.ids, combiner_key(2), fvl=0)
        self.builder().collect([self.ids], xbe)
        keys = {e['key_hex'] for e in self.manifest()['entries'] if e['family'] == 'nv2a-vertex'}
        # The bounded program's native twin joins it (spec M27-D2).
        self.assertEqual(keys, {nv2a_key(9, lowering=1).hex(), nv2a_key(9).hex(), nv2a_key(9, lowering=2).hex()})
        self.assertEqual(len([e for e in self.manifest()['entries'] if e['family'] == 'combiner']), 1)

    def test_merges_folders_dedups_and_adds_synthetic_programs(self):
        other = self.root / 'ids2'
        write_identity(self.ids, nv2a_key(1))
        write_identity(self.ids, combiner_key(2))
        write_identity(other, combiner_key(2))
        write_identity(other, stage_key(3))
        self.builder().collect([self.ids, other], None)
        manifest = self.manifest()
        kinds = sorted(e['family'] for e in manifest['entries'])
        self.assertEqual(kinds, sorted(['nv2a-vertex', 'combiner', 'stage'] + ['synthetic'] * 5))
        combiner = [e for e in manifest['entries'] if e['family'] == 'combiner'][0]
        self.assertEqual(sorted(combiner['origins']), ['identities:ids', 'identities:ids2'])
        self.assertEqual(manifest['identity'], IDENTITY)
        self.assertEqual(manifest['compiler']['sha256'], gb.PINNED_COMPILER_SHA256)

    def test_a_bounded_key_brings_its_strict_and_native_twins(self):
        # Spec M17-D11: the strict twin is the fallback; spec M27-D2: the native twin is what a run with
        # --gxm-native-vertex-math draws for the same bounded-qualified draw.
        self.tools.identity_value['fast_vertex_lowering'] = 1
        bounded = nv2a_key(7, lowering=1, points=1)
        write_identity(self.ids, bounded, fvl=1)
        self.builder().collect([self.ids], None)
        entries = {e['key_hex']: e for e in self.manifest()['entries'] if e['family'] == 'nv2a-vertex'}
        native = nv2a_key(7, lowering=2, points=1)
        self.assertEqual(set(entries), {bounded.hex(), nv2a_key(7, lowering=0, points=1).hex(), native.hex()})
        self.assertEqual(entries[native.hex()]['lowering'], 'native')
        self.assertEqual(entries[native.hex()]['origins'], ['native-twin'])

    def test_a_native_key_brings_its_strict_twin(self):
        self.tools.identity_value['fast_vertex_lowering'] = 1
        native = nv2a_key(8, lowering=2)
        write_identity(self.ids, native, fvl=1)
        self.builder().collect([self.ids], None)
        keys = {e['key_hex'] for e in self.manifest()['entries'] if e['family'] == 'nv2a-vertex'}
        self.assertEqual(keys, {native.hex(), nv2a_key(8).hex()})

    def test_a_stage_key_the_certificate_can_flip_brings_its_other_compare(self):
        # Spec M27-D3: the region certificate makes a stage key's compare depend on the draw's UVs and camera, so a draw
        # may key Always where every collected run keyed Greater, or the reverse: the bank holds both.
        def stage(compare, tag):
            return bytes([3, compare]) + bytes([tag]) * 7 + bytes([compare])
        write_identity(self.ids, stage(4, 1))   # Greater
        write_identity(self.ids, stage(7, 2))   # Always
        write_identity(self.ids, stage(6, 3))   # GreaterEqual: the certificate never covers it
        self.builder().collect([self.ids], None)
        keys = {e['key_hex'] for e in self.manifest()['entries'] if e['family'] == 'stage'}
        self.assertEqual(keys, {stage(4, 1).hex(), stage(7, 1).hex(), stage(7, 2).hex(), stage(4, 2).hex(),
                                stage(6, 3).hex()})

    def test_a_native_vertex_program_is_compiled_as_a_bounded_one(self):
        entry = {'family': 'nv2a-vertex', 'lowering': 'native'}
        self.assertEqual(gb.Builder.options_for(entry, 3), ['-O3', '-nofastmath'])
        self.assertEqual(gb.Builder.requested_level(entry, 1), 3)

    def test_xbe_scan_keys_join_the_set(self):
        self.tools.xvs_scan = [nv2a_key(9), nv2a_key(9, points=1)]
        xbe = self.root / 'default.xbe'
        xbe.write_bytes(b'XBEH')
        write_identity(self.ids, nv2a_key(9))
        self.builder().collect([self.ids], xbe)
        entries = [e for e in self.manifest()['entries'] if e['family'] == 'nv2a-vertex']
        self.assertEqual(len(entries), 2)
        origins = {e['key_hex']: sorted(e['origins']) for e in entries}
        self.assertEqual(origins[nv2a_key(9).hex()], ['identities:ids', 'xbe-scan'])
        self.assertEqual(origins[nv2a_key(9, points=1).hex()], ['xbe-scan'])

    def test_entries_record_vertex_lowering_and_points(self):
        write_identity(self.ids, nv2a_key(1, lowering=0, points=1))
        self.builder().collect([self.ids], None)
        entry = [e for e in self.manifest()['entries'] if e['family'] == 'nv2a-vertex'][0]
        self.assertEqual((entry['lowering'], entry['points']), ('strict', True))

    def test_an_empty_input_is_refused(self):
        self.ids.mkdir()
        with self.assertRaisesRegex(gb.BankError, 'no identity files'):
            self.builder().collect([self.ids], None)


class MissFileTests(BankTestCase):
    """The device's miss file (spec M17-D11, miss_policy.h: "vertex <hex>" / "fragment <hex>") feeds the next bank."""

    def write_misses(self, *lines, name='gxm-misses.txt'):
        path = self.root / 'device' / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(''.join(line + '\n' for line in lines), encoding='utf-8', newline='\n')
        return path

    def test_missed_keys_join_the_set_and_merge_with_identities(self):
        write_identity(self.ids, combiner_key(2))
        misses = self.write_misses('fragment ' + combiner_key(2).hex(), 'fragment ' + stage_key(3).hex(),
                                   'vertex ' + fixed_key(4).hex(), '', 'vertex ' + nv2a_key(5).hex())
        self.builder().collect([self.ids], None, [misses])
        manifest = self.manifest()
        by_key = {e['key_hex']: e for e in manifest['entries'] if e['family'] != 'synthetic'}
        self.assertEqual(set(by_key), {combiner_key(2).hex(), stage_key(3).hex(), fixed_key(4).hex(), nv2a_key(5).hex()})
        self.assertEqual(sorted(by_key[combiner_key(2).hex()]['origins']), ['identities:ids', 'misses:gxm-misses.txt'])
        self.assertEqual(by_key[stage_key(3).hex()]['origins'], ['misses:gxm-misses.txt'])
        self.assertEqual(manifest['sources']['miss_files'], ['gxm-misses.txt'])

    def test_a_miss_file_alone_is_enough(self):
        misses = self.write_misses('fragment ' + stage_key(3).hex())
        self.builder().collect([], None, [misses])
        self.assertEqual(len([e for e in self.manifest()['entries'] if e['family'] == 'stage']), 1)

    def test_a_bounded_miss_brings_its_strict_and_native_twins(self):
        self.tools.identity_value['fast_vertex_lowering'] = 1
        misses = self.write_misses('vertex ' + nv2a_key(7, lowering=1).hex())
        self.builder().collect([], None, [misses])
        keys = {e['key_hex'] for e in self.manifest()['entries'] if e['family'] == 'nv2a-vertex'}
        self.assertEqual(keys, {nv2a_key(7, lowering=1).hex(), nv2a_key(7).hex(), nv2a_key(7, lowering=2).hex()})

    def test_a_native_miss_is_refused_by_a_build_without_the_lowering(self):
        misses = self.write_misses('vertex ' + nv2a_key(7, lowering=2).hex())
        with self.assertRaisesRegex(gb.BankError, 'fast-vertex-lowering'):
            self.builder().collect([], None, [misses])

    def test_a_bounded_miss_is_refused_by_a_build_without_the_lowering(self):
        misses = self.write_misses('vertex ' + nv2a_key(7, lowering=1).hex())
        with self.assertRaisesRegex(gb.BankError, 'fast-vertex-lowering'):
            self.builder().collect([], None, [misses])

    def test_malformed_lines_are_refused_naming_the_line(self):
        for line, reason in (('vertex', 'vertex <hex>'), ('texture 00', 'vertex <hex>'), ('vertex zz', 'hexadecimal'),
                             ('vertex ' + combiner_key(2).hex(), 'fragment key'),
                             ('fragment ' + nv2a_key(1).hex(), 'vertex key'), ('fragment 09', 'family')):
            with self.subTest(line=line):
                misses = self.write_misses(line)
                with self.assertRaisesRegex(gb.BankError, r'gxm-misses\.txt:1.*' + reason):
                    self.builder().collect([], None, [misses])

    def test_a_missing_file_is_refused(self):
        with self.assertRaisesRegex(gb.BankError, 'does not exist'):
            self.builder().collect([], None, [self.root / 'device' / 'nothing.txt'])

    def test_a_miss_file_inside_the_repository_is_refused(self):
        repo = self.root / 'checkout'
        (repo / '.git').mkdir(parents=True)
        path = repo / 'misses.txt'
        path.write_text('fragment ' + stage_key(3).hex() + '\n', encoding='utf-8')
        with self.assertRaisesRegex(gb.BankError, 'inside the repository'):
            self.builder().collect([], None, [path])


class EmitAndRegenerationTests(BankTestCase):
    def test_emit_writes_one_cg_per_entry_with_its_digest(self):
        b = self.through_emit([combiner_key(1), nv2a_key(2)])
        for entry in self.manifest()['entries']:
            cg = (self.work / 'e' / entry['id'] / 'program.cg').read_bytes()
            self.assertEqual(entry['cg_sha256'], hashlib.sha256(cg).hexdigest())
            self.assertIn(entry['profile'], ('sce_vp_psp2', 'sce_fp_psp2'))

    def test_synthetic_programs_come_from_the_repository_sources(self):
        self.through_emit([combiner_key(1)])
        entry = [e for e in self.manifest()['entries'] if e.get('name') == 'MagentaFragment'][0]
        cg = (self.work / 'e' / entry['id'] / 'program.cg').read_bytes()
        self.assertEqual(cg, (self.tools.repo / SYNTHETIC[4][1]).read_bytes())
        self.assertEqual(entry['profile'], 'sce_fp_psp2')

    def test_compile_refuses_cg_that_differs_from_the_current_emitter(self):
        b = self.through_emit([combiner_key(1)])
        self.tools.emit_suffix = '// the emitter changed'
        with self.assertRaisesRegex(gb.BankError, 'differs from the current emitter'):
            b.compile()
        self.assertEqual(self.tools.compile_calls, [])

    def test_compile_refuses_cg_edited_on_disk(self):
        b = self.through_emit([combiner_key(1)])
        entry = [e for e in self.manifest()['entries'] if e['family'] == 'combiner'][0]
        path = self.work / 'e' / entry['id'] / 'program.cg'
        path.write_text(path.read_text() + '// edited', newline='\n')
        with self.assertRaisesRegex(gb.BankError, 'differs'):
            b.compile()

    def test_pack_refuses_when_the_emitter_changed_after_compile(self):
        b = self.through_emit([combiner_key(1)])
        b.compile()
        b.verify()
        self.tools.emit_suffix = '// later change'
        with self.assertRaisesRegex(gb.BankError, 'differs from the current emitter'):
            b.pack(self.root / 'bank.bin')
        self.assertFalse((self.root / 'bank.bin').exists())

    def test_a_changed_build_identity_is_refused_at_pack(self):
        b = self.through_emit([combiner_key(1)])
        b.compile()
        b.verify()
        self.tools.identity_value['emitter_sha256'] = 'cd' * 32
        with self.assertRaisesRegex(gb.BankError, 'build identity'):
            b.pack(self.root / 'bank.bin')


class CompileTests(BankTestCase):
    def test_manifest_records_level_and_options_per_family(self):
        keys = [combiner_key(1), stage_key(2), fixed_key(3), nv2a_key(4, lowering=0), nv2a_key(5, lowering=1)]
        b = self.through_emit(keys)
        b.compile()
        by_family = {}
        for entry in self.manifest()['entries']:
            by_family.setdefault((entry['family'], entry.get('lowering')), entry['compile'])
        self.assertEqual(by_family[('combiner', None)]['options'], ['-O3', '-nofastmath'])
        self.assertEqual(by_family[('stage', None)]['options'], ['-O3', '-nofastmath'])
        self.assertEqual(by_family[('fixed-vertex', None)]['options'], ['-O3'])
        self.assertEqual(by_family[('nv2a-vertex', 'strict')]['options'], ['-O3', '-nofastmath'])
        self.assertEqual(by_family[('nv2a-vertex', 'bounded')]['options'], ['-O3', '-nofastmath'])
        for compile_info in by_family.values():
            self.assertEqual(compile_info['level'], 3)
            self.assertIsNone(compile_info['fallback'])
            self.assertEqual(len(compile_info['gxp_sha256']), 64)
        for _, options in [(c[0], c[2]) for c in self.tools.compile_calls]:
            self.assertNotIn('-fastprecision', options)

    def test_a_gles2_arithmetic_twin_is_compiled_as_vitagl_compiles_fixed_vert(self):
        # Spec M17-D1 "vertex arithmetic": the twin of --gxm-gles2-compat at vitaGL's -O1 with fast math (shaderseed's
        # psp2cgc_arguments), the ordinary fixed-function program at -O3.
        b = self.through_emit([fixed_key(3), fixed_key(4, gles2_arithmetic=1)])
        b.compile()
        compiled = {entry['key_hex']: entry['compile'] for entry in self.manifest()['entries'] if 'key_hex' in entry}
        self.assertEqual(compiled[fixed_key(3).hex()]['options'], ['-O3'])
        self.assertEqual(compiled[fixed_key(3).hex()]['level'], 3)
        self.assertEqual(compiled[fixed_key(4, gles2_arithmetic=1).hex()]['options'], ['-O1', '-bestprecision', '-fastmath'])
        self.assertEqual(compiled[fixed_key(4, gles2_arithmetic=1).hex()]['level'], 1)

    def test_an_nv2a_gles2_arithmetic_twin_is_compiled_as_vitagl_compiles_nv2a_pairs(self):
        # Spec M17-D1 "vertex arithmetic": GLES2 compiles every NV2A pair at -O1 with fast math off.
        b = self.through_emit([nv2a_key(5, lowering=1), nv2a_key(6, lowering=1, gles2_arithmetic=1),
                               nv2a_key(7, gles2_arithmetic=1)])
        b.compile(strict_level=2)
        compiled = {entry['key_hex']: entry for entry in self.manifest()['entries'] if 'key_hex' in entry}
        self.assertEqual(compiled[nv2a_key(5, lowering=1).hex()]['compile']['options'], ['-O3', '-nofastmath'])
        for twin in (nv2a_key(6, lowering=1, gles2_arithmetic=1), nv2a_key(7, gles2_arithmetic=1)):
            self.assertTrue(compiled[twin.hex()]['gles2_arithmetic'])
            self.assertEqual(compiled[twin.hex()]['compile']['options'], ['-O1', '-bestprecision', '-nofastmath'])
            self.assertEqual(compiled[twin.hex()]['compile']['level'], 1)

    def test_strict_level_is_an_option_and_recorded(self):
        b = self.through_emit([nv2a_key(4), combiner_key(1)])
        b.compile(strict_level=1)
        entries = {e['family']: e for e in self.manifest()['entries']}
        self.assertEqual(entries['nv2a-vertex']['compile']['options'], ['-O1', '-nofastmath'])
        self.assertEqual(entries['nv2a-vertex']['compile']['level'], 1)
        # Fragment and bounded programs stay at -O3.
        self.assertEqual(entries['combiner']['compile']['options'], ['-O3', '-nofastmath'])

    def test_o3_failure_falls_back_to_o2_and_is_recorded(self):
        key = combiner_key(1)
        self.tools.fail_level = lambda k, profile, level, options: 'error E9999: out of registers' \
            if k == key.hex() and level == 3 else None
        b = self.through_emit([key])
        b.compile()
        entry = [e for e in self.manifest()['entries'] if e['family'] == 'combiner'][0]
        self.assertEqual(entry['compile']['level'], 2)
        self.assertEqual(entry['compile']['options'], ['-O2', '-nofastmath'])
        self.assertEqual(entry['compile']['fallback']['from'], 3)
        self.assertIn('out of registers', entry['compile']['fallback']['reason'])
        self.assertEqual([c[1] for c in self.tools.compile_calls if c[0] == key.hex()], [3, 2])

    def test_a_program_that_fails_every_level_fails_the_compile_and_names_it(self):
        key = stage_key(1)
        self.tools.fail_level = lambda k, profile, level, options: 'error' if k == key.hex() else None
        b = self.through_emit([key])
        with self.assertRaises(gb.BankError) as raised:
            b.compile()
        self.assertIn(key_id(key), str(raised.exception))
        entry = [e for e in self.manifest()['entries'] if e['family'] == 'stage'][0]
        self.assertFalse(entry['compile']['ok'])

    def test_compile_is_not_repeated_for_unchanged_entries(self):
        b = self.through_emit([combiner_key(1)])
        b.compile()
        calls = len(self.tools.compile_calls)
        b.compile()
        self.assertEqual(len(self.tools.compile_calls), calls)

    def test_a_gxp_built_with_other_options_is_compiled_again(self):
        # A work folder from a builder that compiled bounded NV2A programs with fast math on: the same Cg and level,
        # other options. The GXP is rebuilt with the options this builder gives.
        b = self.through_emit([nv2a_key(5, lowering=1)])
        b.compile()
        manifest = self.manifest()
        entry = [e for e in manifest['entries'] if e.get('lowering') == 'bounded'][0]
        entry['compile']['options'] = ['-O3']
        b.save(manifest)
        calls = len(self.tools.compile_calls)
        b.compile()
        self.assertEqual(len(self.tools.compile_calls), calls + 1)
        self.assertEqual(self.tools.compile_calls[-1][2], ('-O3', '-nofastmath'))
        rebuilt = [e for e in self.manifest()['entries'] if e.get('lowering') == 'bounded'][0]
        self.assertEqual(rebuilt['compile']['options'], ['-O3', '-nofastmath'])


class IncrementalTests(BankTestCase):
    def test_a_second_build_reuses_unchanged_results_and_redoes_changed_ones(self):
        keys = [combiner_key(1), nv2a_key(2)]
        b = self.collect(keys)
        b.emit()
        b.compile()
        b.verify()
        compiles, analyses = len(self.tools.compile_calls), self.tools.perf_calls
        b.collect([self.ids], None)
        b.emit()
        b.compile()
        b.verify()
        self.assertEqual(len(self.tools.compile_calls), compiles)
        self.assertEqual(self.tools.perf_calls, analyses)
        # A new emitter output invalidates compile and verify of every program.
        self.tools.emit_suffix = '// new emitter'
        b.emit()
        b.compile()
        self.assertGreater(len(self.tools.compile_calls), compiles)

    def test_a_changed_strict_level_recompiles_only_strict_programs(self):
        b = self.through_emit([combiner_key(1), nv2a_key(2)])
        b.compile(strict_level=3)
        before = len(self.tools.compile_calls)
        b.compile(strict_level=2)
        recompiled = {call[0] for call in self.tools.compile_calls[before:]}
        self.assertEqual(recompiled, {nv2a_key(2).hex()})

    def test_nv2a_identity_keys_outside_the_xbe_scan_are_counted(self):
        self.tools.xvs_scan = [nv2a_key(9)]
        xbe = self.root / 'default.xbe'
        xbe.write_bytes(b'XBEH')
        write_identity(self.ids, nv2a_key(1))
        write_identity(self.ids, nv2a_key(9))
        messages = []
        gb.Builder(self.work, self.tools, log=messages.append).collect([self.ids], xbe)
        self.assertEqual(self.manifest()['sources']['xbe']['scan']['identity_keys_outside_scan'], 1)
        self.assertTrue(any('not in the XBE scan' in m for m in messages))


class PerfParsingTests(unittest.TestCase):
    def test_parses_cycles_mode_registers_and_instructions(self):
        text = make_test_perf(cycles=40, mode='per-instance', pas=14, temps=4, sas=29, branches=2, lda=3)
        perf = gb.parse_shaderperf(text)
        self.assertEqual((perf['cycles'], perf['mode'], perf['pas'], perf['temps'], perf['sas']),
                         (40.0, 'per-instance', 14, 4, 29))
        self.assertEqual((perf['branches'], perf['lda']), (2, 3))
        self.assertEqual(perf['texture_reads'], {'non_dependent': 0, 'dependent_unconditional': 0, 'dependent_conditional': 0})

    def test_only_the_primary_program_counts_lda_and_labels_do_not_hide_mnemonics(self):
        text = ('Total estimated cost: 1 cycles, parallel mode\nRegister count: 1 PAs, 0 temps, 2 SAs *\n\n'
                'Secondary program:\n 0:     lda32.fetch4    r0, [pa4, 0x0]\n\nPrimary program:\n'
                ' 0 : !p0 br              #4\n#4 :     lda32.fetch4    r0, [pa4, 0x0]\n 5 :     mov.f32 r0.xy, pa0.xy\n')
        perf = gb.parse_shaderperf(text)
        self.assertEqual((perf['branches'], perf['lda']), (1, 1))

    def test_garbage_is_refused(self):
        with self.assertRaises(gb.BankError):
            gb.parse_shaderperf('no numbers here')


def cgnm_for(unibuf=None, uniforms=(), attrs=(), samplers=()):
    lines = ['#attr <name> <semantic> <type> <resource>']
    lines += ['attr %s %s float4 %d' % a for a in attrs]
    if unibuf is not None:
        lines += ['#unibuf <resource> <byte_size>', 'unibuf 0 %d' % unibuf]
    lines += ['#uni <name> <type> <array_size> <resource> <container>']
    lines += ['uni %s float4 %d %d %s' % u for u in uniforms]
    return '\n'.join(lines) + '\n'


class VerifyTests(BankTestCase):
    def prepared(self, keys):
        b = self.through_emit(keys)
        b.compile()
        return b

    def entry(self, family, lowering=None):
        return [e for e in self.manifest()['entries']
                if e['family'] == family and (lowering is None or e.get('lowering') == lowering)][0]

    def test_clean_programs_verify_and_record_perf(self):
        b = self.prepared([combiner_key(1), stage_key(2), nv2a_key(3, lowering=1)])
        self.tools.cgnm_override = {}
        b.verify()
        entry = self.entry('combiner')
        self.assertTrue(entry['verify']['ok'])
        self.assertEqual(entry['verify']['perf']['mode'], 'parallel')
        self.assertIn('cycles', entry['verify']['perf'])
        self.assertEqual(entry['verify']['perf']['source'], 'psp2shaderperf')

    def test_a_fragment_program_in_per_instance_mode_fails(self):
        key = combiner_key(1)
        self.tools.perf[key_id(key)] = make_test_perf(mode='per-instance', branches=1)
        b = self.prepared([key])
        with self.assertRaisesRegex(gb.BankError, 'data-dependent branch'):
            b.verify()
        self.assertFalse(self.entry('combiner')['verify']['ok'])

    def test_a_bounded_vertex_program_with_a_branch_fails(self):
        key = nv2a_key(3, lowering=1)
        self.tools.perf[key_id(key)] = make_test_perf(mode='per-instance', branches=4)
        b = self.prepared([key])
        with self.assertRaisesRegex(gb.BankError, 'data-dependent branch'):
            b.verify()

    def test_a_gles2_arithmetic_twin_is_recorded_not_failed_by_the_cost_rules(self):
        # Spec M17-D1 "vertex arithmetic": a twin is drawn only by --gxm-gles2-compat and compiled as vitaGL compiles;
        # M17-D9's parallel-mode, branch and lda rules are for the programs production draws.
        bounded_twin = nv2a_key(3, lowering=1, gles2_arithmetic=1)
        fixed_twin = fixed_key(4, gles2_arithmetic=1)
        self.tools.perf[key_id(bounded_twin)] = make_test_perf(mode='per-instance', branches=4, lda=2, sas=20)
        self.tools.perf[key_id(fixed_twin)] = gb.PerfTimeout()
        b = self.prepared([bounded_twin, fixed_twin])
        b.verify()
        self.assertEqual(self.entry('nv2a-vertex', 'bounded')['verify']['perf']['branches'], 4)
        self.assertEqual(self.entry('fixed-vertex')['verify']['perf']['source'], 'timeout')

    def test_a_strict_program_is_recorded_not_failed_when_it_has_branches(self):
        key = nv2a_key(3, lowering=0)
        self.tools.perf[key_id(key)] = make_test_perf(mode='per-instance', branches=9)
        b = self.prepared([key])
        b.verify()
        perf = self.entry('nv2a-vertex')['verify']['perf']
        self.assertEqual((perf['mode'], perf['branches']), ('per-instance', 9))

    def test_a_strict_program_whose_shaderperf_times_out_is_scanned_in_its_source(self):
        key = nv2a_key(3, lowering=0)
        self.tools.perf[key_id(key)] = gb.PerfTimeout()
        b = self.prepared([key])
        b.verify()
        perf = self.entry('nv2a-vertex')['verify']['perf']
        self.assertEqual(perf['source'], 'timeout')
        self.assertIsNone(perf['cycles'])
        self.assertIn('branches_in_cg', perf)

    def test_a_fragment_program_whose_shaderperf_times_out_fails(self):
        key = stage_key(2)
        self.tools.perf[key_id(key)] = gb.PerfTimeout()
        b = self.prepared([key])
        with self.assertRaisesRegex(gb.BankError, 'timed out'):
            b.verify()

    def test_lda_in_a_register_buffer_program_that_fits_in_128_sa_fails(self):
        key = combiner_key(1)
        self.tools.perf[key_id(key)] = make_test_perf(sas=40, lda=2)
        b = self.prepared([key])
        with self.assertRaisesRegex(gb.BankError, 'lda'):
            b.verify()

    def test_lda_in_a_program_that_does_not_fit_is_reported_as_demoted(self):
        key = nv2a_key(3, lowering=1)
        self.tools.perf[key_id(key)] = make_test_perf(sas=128, lda=6)
        b = self.prepared([key])
        b.verify()
        perf = self.entry('nv2a-vertex', 'bounded')['verify']['perf']
        self.assertEqual(perf['demoted_lda'], 6)

    def test_gxp_header_checks(self):
        good = valid_gxp('sce_vp_psp2')
        gb.check_gxp(good, 'sce_vp_psp2')
        for bad, pattern in ((b'XXXX' + good[4:], 'magic'),
                             (good[:8] + struct.pack('<I', len(good) + 40) + good[12:], 'size'),
                             (good[:4] + b'\x09\x09' + good[6:], 'version'),
                             (good[:20], 'short'),
                             (valid_gxp('sce_fp_psp2'), 'program type')):
            with self.assertRaisesRegex(gb.BankError, pattern):
                gb.check_gxp(bad, 'sce_vp_psp2')

    def test_sdb_options_must_match_the_recorded_ones(self):
        sdb = make_test_sdb('sce_fp_psp2', 3, ['-O3'], varyings=['color0'])
        gb.check_sdb_options(sdb, 'sce_fp_psp2', 3, ['-O3'])
        with self.assertRaisesRegex(gb.BankError, 'optimizationlevel'):
            gb.check_sdb_options(sdb, 'sce_fp_psp2', 2, ['-O2'])
        with self.assertRaisesRegex(gb.BankError, 'fastmath'):
            gb.check_sdb_options(sdb, 'sce_fp_psp2', 3, ['-O3', '-nofastmath'])
        with self.assertRaisesRegex(gb.BankError, 'profile'):
            gb.check_sdb_options(sdb, 'sce_vp_psp2', 3, ['-O3'])

    def test_fragment_reflection_matches_the_cpu_layout(self):
        key = combiner_key(1)
        b = self.prepared([key])
        good = cgnm_for(unibuf=32, uniforms=[('stage_c0_0', 1, 0, 0), ('alpha_test', 1, 4, 0)])
        self.tools.cgnm_override[key_id(key)] = good
        b.verify()
        self.assertEqual(self.entry('combiner')['verify']['reflection']['uniforms'], 2)

    def test_fragment_reflection_with_a_wrong_offset_fails(self):
        key = combiner_key(1)
        b = self.prepared([key])
        self.tools.cgnm_override[key_id(key)] = cgnm_for(
            unibuf=32, uniforms=[('stage_c0_0', 1, 0, 0), ('alpha_test', 1, 8, 0)])
        with self.assertRaisesRegex(gb.BankError, 'alpha_test'):
            b.verify()

    def test_fragment_reflection_with_an_undeclared_uniform_or_oversized_buffer_fails(self):
        key = combiner_key(1)
        b = self.prepared([key])
        self.tools.cgnm_override[key_id(key)] = cgnm_for(unibuf=32, uniforms=[('mystery', 1, 0, 0)])
        with self.assertRaisesRegex(gb.BankError, 'mystery'):
            b.verify()
        self.tools.cgnm_override[key_id(key)] = cgnm_for(unibuf=64, uniforms=[('stage_c0_0', 1, 0, 0)])
        with self.assertRaisesRegex(gb.BankError, 'unibuf'):
            b.verify()

    def test_texcoord_outputs_must_be_contiguous_from_zero(self):
        # The vertex program reflection reads the SDB's varyings.
        sdb_good = make_test_sdb('sce_vp_psp2', 3, ['-O3'], varyings=['position0', 'color0', 'texcoord0', 'texcoord1'])
        self.assertEqual(gb.check_texcoord_contiguity(sdb_good), 2)
        for gap in (['texcoord0', 'texcoord2'], ['texcoord1', 'texcoord2']):
            with self.assertRaisesRegex(gb.BankError, 'TEXCOORD'):
                gb.check_texcoord_contiguity(make_test_sdb('sce_vp_psp2', 3, ['-O3'], varyings=gap))

    def test_nv2a_static_constants_must_sit_in_declaration_order(self):
        cg = ('#pragma register_buffer BUFFER[0]\nuniform float4 nv_constant_3 : BUFFER[0];\n'
              'uniform float4 nv_constant_9 : BUFFER[0];\nuniform float4 nv_special;\n'
              'void main(float4 nv_input_0 : ATTR0, float4 nv_input_5 : ATTR5, out float4 p : POSITION) {}\n')
        good = cgnm_for(unibuf=32, attrs=[('nv_input_0', 'ATTR0', 0), ('nv_input_5', 'ATTR5', 4)],
                        uniforms=[('nv_special', 1, 0, 'default'), ('nv_constant_3', 1, 0, 0),
                                  ('nv_constant_9', 1, 4, 0)])
        self.assertEqual(gb.check_nv2a_reflection(cg, good)['constants'], 2)
        swapped = good.replace('nv_constant_9 float4 1 4 0', 'nv_constant_9 float4 1 8 0')
        with self.assertRaisesRegex(gb.BankError, 'nv_constant_9'):
            gb.check_nv2a_reflection(cg, swapped)
        wrong_attr = good.replace('nv_input_5 ATTR5 float4 4', 'nv_input_6 ATTR6 float4 4')
        with self.assertRaisesRegex(gb.BankError, 'attribute'):
            gb.check_nv2a_reflection(cg, wrong_attr)
        bad_default = good.replace('nv_special float4 1 0 default', 'nv_other float4 1 0 default')
        with self.assertRaisesRegex(gb.BankError, 'nv_other'):
            gb.check_nv2a_reflection(cg, bad_default)

    def test_nv2a_relative_constants_are_the_192_entry_array(self):
        cg = ('#pragma memory_buffer BUFFER[0]\nuniform float4 nv_constants[192] : BUFFER[0];\n'
              'void main(float4 nv_input_0 : ATTR0, out float4 p : POSITION) {}\n')
        good = cgnm_for(unibuf=3072, attrs=[('nv_input_0', 'ATTR0', 0)], uniforms=[('nv_constants', 192, 0, 0)])
        self.assertTrue(gb.check_nv2a_reflection(cg, good)['relative'])
        with self.assertRaisesRegex(gb.BankError, 'nv_constants'):
            gb.check_nv2a_reflection(cg, good.replace('nv_constants float4 192 0 0', 'nv_constants float4 100 0 0'))

    def test_nv2a_bounded_relative_constants_are_the_padded_194_entry_array(self):
        # A zero row, the 192 registers, a zero row: 3,104 bytes (UniformPlanner::nv2a_constants).
        cg = ('#pragma memory_buffer BUFFER[0]\nuniform float4 nv_constants[194] : BUFFER[0];\n'
              'void main(float4 nv_input_0 : ATTR0, out float4 p : POSITION) {}\n')
        good = cgnm_for(unibuf=3104, attrs=[('nv_input_0', 'ATTR0', 0)], uniforms=[('nv_constants', 194, 0, 0)])
        self.assertTrue(gb.check_nv2a_reflection(cg, good)['relative'])
        # The array the program reflects must be the one its source declares.
        with self.assertRaisesRegex(gb.BankError, 'nv_constants'):
            gb.check_nv2a_reflection(cg, good.replace('nv_constants float4 194 0 0', 'nv_constants float4 192 0 0'))
        with self.assertRaisesRegex(gb.BankError, 'unibuf'):
            gb.check_nv2a_reflection(cg, good.replace('unibuf 0 3104', 'unibuf 0 3120'))

    def test_fixed_vertex_reflection_checks_offsets_and_attribute_set(self):
        described = {'uniforms': [('world_view_proj', 0, 64), ('world_view', 64, 64), ('light_direction', 256, 16)],
                     'attributes_read': (1 << 0) | (1 << 4)}
        good = cgnm_for(unibuf=352, attrs=[('in_position', 'ATTR0', 0), ('in_uv0', 'ATTR4', 4)],
                        uniforms=[('world_view_proj', 4, 0, 0), ('world_view', 4, 16, 0),
                                  ('light_direction', 1, 64, 0)])
        self.assertEqual(gb.check_fixed_reflection(described, good)['uniforms'], 3)
        with self.assertRaisesRegex(gb.BankError, 'light_direction'):
            gb.check_fixed_reflection(described, good.replace('light_direction float4 1 64 0',
                                                              'light_direction float4 1 60 0'))
        with self.assertRaisesRegex(gb.BankError, 'attribute'):
            gb.check_fixed_reflection(described, good.replace('in_uv0 ATTR4 float4 4', 'in_uv0 ATTR5 float4 4'))
        with self.assertRaisesRegex(gb.BankError, 'attribute'):
            gb.check_fixed_reflection(described, good.replace('in_uv0 ATTR4 float4 4', 'in_uv0 ATTR4 float4 8'))


class PackTests(BankTestCase):
    def packed(self, keys):
        b = self.through_emit(keys)
        b.compile()
        b.verify()
        out = self.root / 'out' / 'bank.bin'
        b.pack(out)
        return b, out

    def test_pack_layout_round_trips_through_the_python_reader(self):
        keys = [combiner_key(1), stage_key(2), fixed_key(3), nv2a_key(4), nv2a_key(5, points=1)]
        b, out = self.packed(keys)
        data = out.read_bytes()
        bank = gb.read_bank(data)
        h = bank['header']
        self.assertEqual(h['magic'], b'JSRFGXMB')
        self.assertEqual(h['format'], 1)
        self.assertEqual(h['emitter_sha256'].hex(), IDENTITY['emitter_sha256'])
        self.assertEqual((h['fast_vertex_lowering'], h['cg_options_mask']), (0, 0))
        self.assertEqual(h['entry_count'], 5)
        self.assertEqual(h['table_offset'], 128)
        self.assertEqual(h['file_size'], len(data))
        self.assertEqual(h['reserved'], bytes(24))
        hashes = [e['hash'] for e in bank['entries']]
        self.assertEqual(hashes, sorted(hashes))
        self.assertEqual({e['key'] for e in bank['entries']}, set(keys))
        for entry in bank['entries']:
            self.assertEqual(entry['hash'], gb.fnv1a64(entry['key']))
            self.assertEqual(entry['gxp_offset'] % 16, 0)
            self.assertTrue(entry['gxp'].startswith(b'GXP\0'))
        self.assertEqual(len(bank['synthetic']), 5)
        for slot in bank['synthetic']:
            self.assertEqual(slot['offset'] % 16, 0)
            self.assertTrue(slot['gxp'].startswith(b'GXP\0'))
        # Entries' GXPs are the compiled bytes recorded in the manifest.
        for entry in self.manifest()['entries']:
            if entry['family'] == 'synthetic':
                continue
            found = [e for e in bank['entries'] if e['key'] == bytes.fromhex(entry['key_hex'])][0]
            self.assertEqual(hashlib.sha256(found['gxp']).hexdigest(), entry['compile']['gxp_sha256'])

    def test_pack_is_deterministic_and_independent_of_collection_order(self):
        keys = [combiner_key(1), stage_key(2), fixed_key(3)]
        _, first = self.packed(keys)
        second_root = self.root / 'second'
        second_root.mkdir()
        tools = FakeTools(second_root)
        for key in reversed(keys):
            write_identity(second_root / 'ids', key)
        other = gb.Builder(second_root / 'work', tools, log=lambda *_: None)
        other.collect([second_root / 'ids'], None)
        other.emit()
        other.compile()
        other.verify()
        second = second_root / 'bank.bin'
        other.pack(second)
        self.assertEqual(first.read_bytes(), second.read_bytes())

    def test_pack_writes_a_manifest_beside_the_bank_with_level_and_options(self):
        _, out = self.packed([nv2a_key(4)])
        sidecar = json.loads(Path(str(out) + '.manifest.json').read_text(encoding='utf-8'))
        entry = [e for e in sidecar['entries'] if e['family'] == 'nv2a-vertex'][0]
        self.assertEqual(entry['compile']['options'], ['-O3', '-nofastmath'])
        self.assertEqual(entry['compile']['level'], 3)
        self.assertEqual(sidecar['bank_sha256'], hashlib.sha256(out.read_bytes()).hexdigest())

    def test_pack_refuses_entries_that_did_not_verify(self):
        b = self.through_emit([combiner_key(1)])
        b.compile()
        with self.assertRaisesRegex(gb.BankError, 'not verified'):
            b.pack(self.root / 'bank.bin')
        self.assertFalse((self.root / 'bank.bin').exists())

    def test_reader_refuses_a_bad_bank(self):
        _, out = self.packed([combiner_key(1)])
        data = out.read_bytes()
        for bad in (data[:100], data + b'\0', b'XXXXXXXX' + data[8:],
                    data[:100] + struct.pack('<I', len(data) + 1) + data[104:]):
            with self.assertRaises(gb.BankError):
                gb.read_bank(bad)

    def test_check_passes_and_names_a_changed_gxp(self):
        b, out = self.packed([combiner_key(1), stage_key(2)])
        summary = b.check(out)
        self.assertEqual(summary['entries'], 2)
        data = bytearray(out.read_bytes())
        bank = gb.read_bank(bytes(data))
        offset = bank['entries'][0]['gxp_offset'] + 40
        data[offset] ^= 0xFF
        out.write_bytes(bytes(data))
        with self.assertRaisesRegex(gb.BankError, 'differs from the manifest'):
            b.check(out)

    def test_check_refuses_a_bank_of_another_build_identity(self):
        b, out = self.packed([combiner_key(1)])
        self.tools.identity_value['fast_vertex_lowering'] = 1
        with self.assertRaisesRegex(gb.BankError, 'build identity'):
            b.check(out)


class ReportTests(BankTestCase):
    def test_report_counts_levels_percentiles_and_bytes_per_family(self):
        keys = [combiner_key(i) for i in range(1, 6)] + [nv2a_key(9)]
        for i, key in enumerate(keys[:5]):
            self.tools.perf[key_id(key)] = make_test_perf(cycles=10 * (i + 1))
        self.tools.fail_level = lambda k, p, level, o: 'error' if k == combiner_key(5).hex() and level == 3 else None
        b = self.through_emit(keys)
        b.compile()
        b.verify()
        report = b.report()
        combiner = report['families']['combiner']
        self.assertEqual(combiner['entries'], 5)
        self.assertEqual(combiner['levels'], {'3': 4, '2': 1})
        self.assertEqual(combiner['cycles']['max'], 50.0)
        self.assertEqual(combiner['cycles']['p50'], 30.0)
        self.assertGreater(combiner['gxp_bytes'], 0)
        self.assertEqual(report['families']['nv2a-vertex']['entries'], 1)
        self.assertEqual(report['failures'], 0)


@unittest.skipUnless(EMIT_TOOL, 'needs --emit-tool')
class RealEmitterTests(unittest.TestCase):
    """The real C++ emitter on synthetic keys, a fake compiler, and the C++ BankView on the packed bank."""

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.sdk = gb.SdkTools(EMIT_TOOL)
        subprocess = __import__('subprocess')
        self.ids = self.root / 'ids'
        subprocess.run([str(EMIT_TOOL), '--synthetic-keys', str(self.ids)], check=True, capture_output=True)

    def test_identity_comes_from_the_emit_tool(self):
        identity = self.sdk.identity()
        self.assertEqual(len(identity['emitter_sha256']), 64)
        self.assertEqual(identity['format'], 4)   # gxm_build_identity.cmake JSRF_GXM_BANK_FORMAT
        self.assertIn(identity['fast_vertex_lowering'], (0, 1))

    def test_synthetic_list_names_the_five_repository_programs(self):
        listed = self.sdk.synthetic_list()
        self.assertEqual([name for name, _, _ in listed], [s[0] for s in SYNTHETIC])
        for _, path, _ in listed:
            self.assertTrue((self.sdk.repository_root() / path).is_file(), path)

    def test_every_synthetic_key_emits_and_describes(self):
        for path in sorted(self.ids.glob('*.gxmkey')):
            ident = gb.parse_identity_file(path.read_text(encoding='utf-8'), path.name)
            self.assertEqual(path.name, '%016x.gxmkey' % gb.fnv1a64(ident.key))
            out = self.root / (path.stem + '.cg')
            info = self.sdk.emit(ident.key.hex(), out)
            self.assertTrue(out.read_text().strip())
            self.assertIn(info['profile'], ('sce_vp_psp2', 'sce_fp_psp2'))
            described = self.sdk.describe(ident.key.hex())
            self.assertEqual(described['family'], ident.family)

    def test_an_emit_tool_failure_is_a_bank_error(self):
        with self.assertRaises(gb.BankError):
            self.sdk.emit('00' * 4, self.root / 'x.cg')

    def full_pipeline(self, tools, extra_identity=None):
        b = gb.Builder(self.root / 'work', tools, log=lambda *_: None)
        b.collect([self.ids], None)
        b.emit()
        return b

    def test_python_packed_bank_opens_in_the_cpp_bankview(self):
        class FakeCompiler(gb.SdkTools):
            def compiler_identity(self_inner):
                return {'version': gb.PINNED_COMPILER_VERSION, 'sha256': gb.PINNED_COMPILER_SHA256}

            def compile(self_inner, cwd, key_hex, profile, level, options, timeout):
                cg = (Path(cwd) / 'program.cg').read_bytes()
                return gb.CompileResult(True, '', valid_gxp(profile, cg), make_test_sdb(
                    profile, level, options, varyings=['position0', 'color0', 'texcoord0']))

            def shaderperf(self_inner, gxp_path, timeout):
                return make_test_perf()

            def cgnm(self_inner, gxp_path):
                return ''
        tools = FakeCompiler(EMIT_TOOL)
        b = self.full_pipeline(tools)
        b.compile()
        b.verify(reflection=False)
        out = self.root / 'bank.bin'
        b.pack(out)
        summary = b.check(out)       # the Python reader, then gxm_emit_tool --check-bank (BankView)
        self.assertEqual(summary['entries'], 10)   # the synthetic keys, the strict twin and the bounded key's native twin
        self.assertTrue(summary['bankview'])
        # A bank for another build identity is refused by BankView with its message.
        data = bytearray(out.read_bytes())
        data[12] ^= 1
        bad = self.root / 'bad.bin'
        bad.write_bytes(bytes(data))
        keys_file = self.root / 'keys.txt'
        keys_file.write_text('vertex %s\n' % nv2a_key_hex_from_folder(self.ids), newline='\n')
        with self.assertRaisesRegex(gb.BankError, 'emitter digest mismatch'):
            tools.check_bank(bad, keys_file)


def nv2a_key_hex_from_folder(folder):
    for path in sorted(folder.glob('*.gxmkey')):
        ident = gb.parse_identity_file(path.read_text(encoding='utf-8'), path.name)
        if ident.key[0] == 0:
            return ident.key.hex()
    raise AssertionError('no NV2A key')


@unittest.skipUnless(EMIT_TOOL and REAL_COMPILER, 'needs --emit-tool and JSRF_PSP2CGC')
class RealCompilerTests(unittest.TestCase):
    """The pinned psp2cgc, psp2cgnm and psp2shaderperf on the synthetic keys (no game data)."""

    def test_synthetic_bank_builds_verifies_packs_and_opens(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            ids = root / 'ids'
            __import__('subprocess').run([str(EMIT_TOOL), '--synthetic-keys', str(ids)], check=True, capture_output=True)
            tools = gb.SdkTools(EMIT_TOOL, compiler=Path(PSP2CGC))
            b = gb.Builder(root / 'work', tools, log=lambda *_: None)
            b.collect([ids], None)
            b.emit()
            b.compile()
            # The bounded Cg is branch-free (spec M17-D9), so the synthetic bounded program verifies like the rest.
            b.verify(perf_timeout=15, jobs=4)
            out = root / 'bank.bin'
            b.pack(out)
            summary = b.check(out)
            self.assertTrue(summary['bankview'])
            # Reproducible: a second build in another folder gives the same bytes.
            b2 = gb.Builder(root / 'work2', tools, log=lambda *_: None)
            b2.collect([ids], None)
            b2.emit()
            b2.compile()
            b2.verify(perf_timeout=15, jobs=4)
            out2 = root / 'bank2.bin'
            b2.pack(out2)
            self.assertEqual(out.read_bytes(), out2.read_bytes())


if __name__ == '__main__':
    unittest.main()
