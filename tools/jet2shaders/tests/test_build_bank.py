"""build_bank.py with a stand-in for the SDK's programs, on hand-written HLSL. With JSRF_PSP2CGC set to the pinned
compiler, one test compiles a hand-written pair for real."""
import json
import os
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(HERE)), 'gxmbank'))

import build_bank  # noqa: E402
import gxmbank  # noqa: E402

VERTEX = (
    'struct Out { float4 place : SV_Position; float4 tint : COLOR0; };\n'
    'cbuffer C : register(b0) { float4 offset; float4 scale[2]; };\n'
    'struct In {\n\tfloat4 point : ATTR0;\n\tfloat4 shade : ATTR3;\n};\n'
    'Out main(In i) { Out o; o.place = i.point * scale[1] + offset; o.tint = i.shade; return o; }\n')

PIXEL = (
    'struct Out { float4 place : SV_Position; float4 uv : TEXCOORD0; };\n'
    'cbuffer C : register(b1) { float4 textureScale[4]; };\n'
    'SamplerState ps : register(s0);\n'
    'Texture2D paint : register(t0);\n'
    'float4 Tap(float2 at) {\n'
    '\tfloat2 spread = textureScale[0].zw;\n'
    '\tfloat4 total = paint.Sample(ps, at);\n'
    '\tif (spread.x == 0) return total;\n'
    '\treturn total + paint.Sample(ps, at + spread);\n'
    '}\n'
    'float4 main(Out i) : SV_Target { return Tap(i.uv.xy); }\n')

def scaled(body):
    """A pixel program with a blurred fetch and `body` as its main, in the generator's shape."""
    return ('struct V2P { float4 place : SV_Position; float4 t0 : TEXCOORD0; };\n'
            'cbuffer C : register(b1) { float4 textureScale[4]; };\n'
            'SamplerState ps : register(s0);\n'
            'Texture2D paint : register(t0);\n'
            'float4 Fetch0(float2 at) {\n'
            '\tfloat2 spread = textureScale[0].zw;\n'
            '\tfloat4 total = paint.Sample(ps, at);\n'
            '\tif (spread.x == 0) return total;\n'
            '\treturn total + paint.Sample(ps, at + spread);\n'
            '}\n'
            'float4 main(V2P i) : SV_Target {\n' + body + '}\n')


SCALED = scaled('\treturn Fetch0((i.t0).xy * textureScale[0].xy);\n')
SCALED_AND_TESTED = scaled('\tfloat4 result = Fetch0((i.t0).xy * textureScale[0].xy);\n'
                           '\t{\n\t\tint a = (int)round(saturate(result.a) * 255), r = (int)alphaReference.x;\n'
                           '\t\tif (!(a > r)) discard;\n\t}\n'
                           '\treturn result;\n')

# A vertex program that writes four outputs, with the uniforms and attributes of VERTEX, so that the same psp2cgnm
# listing describes it: the source of the wanted programs.
TRIMMABLE = (
    'struct V2P { float4 place : SV_Position; float4 tint : COLOR0; float4 t0 : TEXCOORD0; float4 t1 : TEXCOORD1; };\n'
    'cbuffer C : register(b0) { float4 offset; float4 scale[2]; };\n'
    'struct In {\n\tfloat4 point : ATTR0;\n\tfloat4 shade : ATTR3;\n};\n'
    'V2P main(In i) { V2P o; o.place = i.point * scale[1] + offset; o.tint = i.shade; o.t0 = i.shade; o.t1 = i.point; '
    'return o; }\n')

CGNM = ('#attr <name> <semantic> <type> <resource>\n'
        'attr i.point ATTR0 float4 0\nattr i.shade ATTR3 float4 4\n'
        '#unibuf <resource> <byte_size>\nunibuf 0 48\n'
        'uni offset float4 1 0 0\nuni scale float4 2 4 0\n')

PIXEL_CGNM = 'unibuf 0 64\nsmp paint 2D none 4 0\nuni textureScale float4 4 0 0\n'


def sdb(*semantics):
    inner = ''.join('<varying symbolName="main.x" semantic="%s" declID="1"/>' % name for name in semantics)
    return ('<sdb><resourceInfo>%s</resourceInfo></sdb>' % inner).encode()


def gxp(tag, size=0x50):
    return b'GXP\0' + bytes([1, 4, 0, 0]) + size.to_bytes(4, 'little') + tag[:4].ljust(4, b'\0') + bytes(size - 16)


class ReflectionTest(unittest.TestCase):
    def test_samplers_and_properties_of_psp2cgnm(self):
        parsed = build_bank.parse_reflection(
            'discard 1\ndepth_write 1\nsmp texture0 2D none 4 1\n' + CGNM)
        self.assertEqual(parsed['samplers'], [('texture0', '2D', 1)])
        self.assertTrue(parsed['discard'])
        self.assertTrue(parsed['depth_write'])
        self.assertEqual(parsed['attrs'][1], ('i.shade', 'ATTR3', 'float4', 4))

    def test_uniforms_at_their_hlsl_offsets_pass(self):
        build_bank.check_layout({'offset': 0, 'scale': 16, build_bank.translate.BLOCK_BYTES: 48},
                                build_bank.parse_reflection(CGNM))

    def test_a_uniform_at_another_offset_is_refused(self):
        with self.assertRaises(gxmbank.BankError):
            build_bank.check_layout({'offset': 0, 'scale': 32, build_bank.translate.BLOCK_BYTES: 64},
                                    build_bank.parse_reflection(CGNM))

    def test_an_attribute_outside_the_mask_is_refused(self):
        with self.assertRaises(gxmbank.BankError):
            build_bank.check_attributes(0x1, build_bank.parse_reflection(CGNM))
        build_bank.check_attributes(0x9, build_bank.parse_reflection(CGNM))


class ErrorKindTest(unittest.TestCase):
    def test_the_kind_is_the_code_and_message_without_names(self):
        log = "program.cg(3,5) : error D5476: ambiguous call to 'clamp'. Found 3 possible candidates:\n  more"
        self.assertEqual(build_bank.error_kind(log), "D5476 ambiguous call to '...'. Found N possible candidates:")

    def test_a_log_without_an_error_line(self):
        self.assertEqual(build_bank.error_kind('psp2cgc timed out after 9 s'), 'psp2cgc timed out after N s')


class FakeTools(gxmbank.Tools):
    compiler_path = Path('fake')

    def __init__(self, fail=False, varyings=('position0', 'color0', 'texcoord0'), per_instance=()):
        self.fail = fail
        self.varyings = varyings
        self.per_instance = per_instance   # name prefixes psp2shaderperf reports in per-instance mode
        self.compiled = []
        self.measured = []

    def shaderperf(self, gxp_path, timeout):
        name = Path(gxp_path).stem
        self.measured.append(name)
        mode = 'per-instance' if name.startswith(tuple(self.per_instance)) else 'parallel'
        return 'Total estimated cost: 10 cycles, %s mode\nRegister count: 4 PAs, 4 temps, 8 SAs\n' % mode

    def compiler_identity(self):
        return {'version': 'fake', 'sha256': '00' * 32}

    def compile(self, cwd, key_hex, profile, level, options, timeout):
        self.compiled.append(Path(cwd).name)
        if self.fail:
            return gxmbank.CompileResult(False, 'program.cg(1,1) : error D1000: no', None, None)
        return gxmbank.CompileResult(True, '', gxp(Path(cwd).name.encode()), sdb(*self.varyings))

    def cgnm(self, gxp_path):
        name = Path(gxp_path).name
        if name.startswith(tuple(build_bank.bank_name(source.encode()) for source in (VERTEX, TRIMMABLE))):
            return CGNM
        if name.endswith('-fallback.gxp'):
            return ''
        return PIXEL_CGNM


class BuildTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary.name)
        (self.root / 'hlsl').mkdir()
        (self.root / 'hlsl' / 'a.hlsl').write_bytes(VERTEX.encode())
        (self.root / 'hlsl' / 'b.hlsl').write_bytes(PIXEL.encode())

    def tearDown(self):
        self.temporary.cleanup()

    def test_each_source_is_compiled_under_its_hash_with_a_variant_for_blur(self):
        tools = FakeTools()
        manifest = build_bank.build(self.root / 'hlsl', self.root / 'bank', tools, jobs=2, fallbacks=False,
                                    log=lambda text: None)
        vertex, pixel = build_bank.bank_name(VERTEX.encode()), build_bank.bank_name(PIXEL.encode())
        self.assertEqual(sorted(tools.compiled), sorted([vertex, pixel, pixel + '-noblur']))
        self.assertTrue((self.root / 'bank' / (pixel + '-noblur.gxp')).is_file())
        entries = {(e['hash'], e['variant']): e for e in manifest['entries']}
        self.assertEqual(entries[(vertex, 'full')]['attribute_mask'], 0x9)
        self.assertEqual(entries[(vertex, 'full')]['stage'], 'vertex')
        self.assertEqual(entries[(pixel, 'noblur')]['samplers'], [['paint', '2D', 0]])
        self.assertEqual(json.loads((self.root / 'bank' / 'manifest.json').read_text())['entries'], manifest['entries'])

    def test_a_second_build_compiles_nothing_again(self):
        build_bank.build(self.root / 'hlsl', self.root / 'bank', FakeTools(), jobs=1, fallbacks=False, log=lambda text: None)
        again = FakeTools()
        build_bank.build(self.root / 'hlsl', self.root / 'bank', again, jobs=1, fallbacks=False, log=lambda text: None)
        self.assertEqual(again.compiled, [])

    def test_an_internal_compiler_error_is_retried_at_lower_levels(self):
        class CrashesAtThree(FakeTools):
            def compile(self, cwd, key_hex, profile, level, options, timeout):
                if level == 3:
                    return gxmbank.CompileResult(False, 'error D0409: fatal internal compiler error', None, None)
                return super().compile(cwd, key_hex, profile, level, options, timeout)

        manifest = build_bank.build(self.root / 'hlsl', self.root / 'bank', CrashesAtThree(), jobs=1,
                                    fallbacks=False, log=lambda text: None)
        self.assertTrue(all(e['ok'] and e['options'][0] == '-O2' for e in manifest['entries']))
        again = CrashesAtThree()
        build_bank.build(self.root / 'hlsl', self.root / 'bank', again, jobs=1, fallbacks=False, log=lambda text: None)
        self.assertEqual(again.compiled, [])

    def test_failures_are_listed_by_kind(self):
        lines = []
        manifest = build_bank.build(self.root / 'hlsl', self.root / 'bank', FakeTools(fail=True), jobs=1,
                                    fallbacks=False, log=lines.append)
        self.assertTrue(all(not e['ok'] for e in manifest['entries']))
        self.assertIn('3 x D1000 no', '\n'.join(lines))

    def test_a_folder_inside_a_repository_is_refused(self):
        with self.assertRaises(gxmbank.BankError):
            build_bank.build(self.root / 'hlsl', Path(HERE) / 'bank', FakeTools(), jobs=1, fallbacks=False, log=lambda text: None)


class ReferenceBuildTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary.name)
        (self.root / 'hlsl').mkdir()
        (self.root / 'hlsl' / 'a.hlsl').write_bytes(VERTEX.encode())
        (self.root / 'hlsl' / 'b.hlsl').write_bytes(PIXEL.encode())

    def tearDown(self):
        self.temporary.cleanup()

    def modes(self, **options):
        """The `reference` translate() was given, a program at a time."""
        seen = []
        real = build_bank.translate.translate

        def spy(source, **asked):
            seen.append(asked.get('reference'))
            return real(source, **asked)

        with mock.patch.object(build_bank.translate, 'translate', spy):
            build_bank.build(self.root / 'hlsl', self.root / 'bank', FakeTools(), jobs=1, fallbacks=False,
                             log=lambda text: None, **options)
        return seen

    def test_a_reference_build_translates_every_program_in_reference_mode(self):
        self.assertEqual(self.modes(reference=True), [True, True, True])

    def test_a_build_is_not_a_reference_unless_asked(self):
        self.assertEqual(self.modes(), [False, False, False])

    def test_the_command_line_asks_for_a_reference_build(self):
        arguments = ['build_bank.py', '--hlsl', 'h', '--out', 'o', '--psp2cgc', 'c', '--reference']
        with mock.patch.object(build_bank, 'build', return_value={'entries': []}) as built, \
                mock.patch.object(sys, 'argv', arguments):
            self.assertEqual(build_bank.main(), 0)
        self.assertTrue(built.call_args.kwargs['reference'])


class HalfPrecisionBuildTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary.name)
        (self.root / 'hlsl').mkdir()
        (self.root / 'hlsl' / 'a.hlsl').write_bytes(VERTEX.encode())
        (self.root / 'hlsl' / 'b.hlsl').write_bytes(PIXEL.encode())

    def tearDown(self):
        self.temporary.cleanup()

    def asked(self, **options):
        """The `half` translate() was given, a program at a time."""
        seen = []
        real = build_bank.translate.translate

        def spy(source, **asked):
            seen.append(asked.get('half'))
            return real(source, **asked)

        with mock.patch.object(build_bank.translate, 'translate', spy):
            build_bank.build(self.root / 'hlsl', self.root / 'bank', FakeTools(), jobs=1, fallbacks=False,
                             log=lambda text: None, **options)
        return seen

    def test_a_half_precision_build_asks_it_of_every_program(self):
        self.assertEqual(self.asked(half=True), [True, True, True])

    def test_a_build_computes_in_floats_unless_asked(self):
        self.assertEqual(self.asked(), [False, False, False])

    def test_the_command_line_asks_for_half_precision(self):
        arguments = ['build_bank.py', '--hlsl', 'h', '--out', 'o', '--psp2cgc', 'c', '--half']
        with mock.patch.object(build_bank, 'build', return_value={'entries': []}) as built, \
                mock.patch.object(sys, 'argv', arguments):
            self.assertEqual(build_bank.main(), 0)
        self.assertTrue(built.call_args.kwargs['half'])


class ParallelModeTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary.name)
        (self.root / 'hlsl').mkdir()
        (self.root / 'hlsl' / 'a.hlsl').write_bytes(VERTEX.encode())
        (self.root / 'hlsl' / 'b.hlsl').write_bytes(PIXEL.encode())
        self.vertex = build_bank.bank_name(VERTEX.encode())

    def tearDown(self):
        self.temporary.cleanup()

    def build(self, tools, **options):
        return build_bank.build(self.root / 'hlsl', self.root / 'bank', tools, jobs=1, log=lambda text: None,
                                **options)

    def failed(self, manifest):
        return [(e['name'], e['error_kind']) for e in manifest['entries'] if not e['ok']]

    def test_every_vertex_program_is_measured_and_no_other(self):
        tools = FakeTools()
        self.build(tools, fallbacks=False)
        self.assertEqual(tools.measured, [self.vertex])

    def test_a_vertex_program_in_per_instance_mode_fails_the_build(self):
        manifest = self.build(FakeTools(per_instance=(self.vertex,)), fallbacks=False)
        self.assertEqual(self.failed(manifest), [(self.vertex, 'perf: per-instance mode')])

    def test_the_fallback_vertex_programs_are_checked_too(self):
        manifest = self.build(FakeTools(per_instance=('0000000000000003-fallback',)))
        self.assertEqual(self.failed(manifest), [('0000000000000003-fallback', 'perf: per-instance mode')])

    def test_a_reference_build_is_not_checked(self):
        tools = FakeTools(per_instance=(self.vertex,))
        manifest = self.build(tools, fallbacks=False, reference=True)
        self.assertEqual(self.failed(manifest), [])
        self.assertEqual(tools.measured, [])

    def test_an_unchanged_program_is_checked_again_without_being_measured_again(self):
        self.build(FakeTools(), fallbacks=False)
        again = FakeTools()
        self.assertEqual(self.failed(self.build(again, fallbacks=False)), [])
        self.assertEqual(again.measured, [])


class NoScaleVariantTest(unittest.TestCase):
    def test_a_source_with_a_plain_read_gets_the_variants_without_the_scale(self):
        self.assertEqual(build_bank.variants_of(SCALED), ('full', 'noblur', 'noblur-noscale'))
        self.assertEqual(build_bank.variants_of(SCALED_AND_TESTED),
                         ('full', 'noblur', 'notest', 'noblur-notest', 'noblur-noscale', 'noblur-notest-noscale'))

    def test_a_reference_build_and_a_source_without_a_plain_read_get_none(self):
        self.assertEqual(build_bank.variants_of(SCALED, reference=True), ('full', 'noblur'))
        self.assertEqual(build_bank.variants_of(PIXEL), ('full', 'noblur'))

    def test_the_variant_reads_the_coordinate_as_it_is_and_is_packed_as_5(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / 'hlsl').mkdir()
            (root / 'hlsl' / 'b.hlsl').write_bytes(SCALED.encode())
            build_bank.build(root / 'hlsl', root / 'bank', FakeTools(), jobs=1, fallbacks=False,
                             log=lambda text: None)
            name = build_bank.bank_name(SCALED.encode()) + '-noblur-noscale'
            cg = (root / 'bank' / 'work' / name / 'program.cg').read_text()
            self.assertIn('Fetch0((i.t0).xy);', cg)
            _, entries = read_bank((root / 'bank' / build_bank.BANK_FILE).read_bytes())
            self.assertEqual(sorted(e['variant'] for e in entries), [0, 1, 5])


class MissFileTest(unittest.TestCase):
    def record(self, data, stage='pixel', mask=0, digest=None):
        return ('miss %s %04x %s %d\n' % (stage, mask, digest or build_bank.bank_name(data), len(data))).encode() \
            + data + b'\n'

    def test_the_records_give_back_their_sources(self):
        data = self.record(PIXEL.encode()) + self.record(VERTEX.encode(), 'vertex', 9)
        self.assertEqual(build_bank.parse_miss_file(data), [PIXEL.encode(), VERTEX.encode()])

    def test_a_record_cut_short_at_the_end_is_dropped(self):
        data = self.record(PIXEL.encode()) + self.record(VERTEX.encode())[:-20]
        self.assertEqual(build_bank.parse_miss_file(data), [PIXEL.encode()])

    def test_a_record_whose_hash_is_not_its_source_is_refused(self):
        with self.assertRaises(gxmbank.BankError):
            build_bank.parse_miss_file(self.record(PIXEL.encode(), digest='0' * 16))


def read_bank(data):
    """The packed file as (header fields, entries), read the way bank.h describes it."""
    header = struct.unpack_from('<8sIIIIII32s', data)
    magic, version, size, count, table, reflection, reflection_size, compiler = header
    entries = []
    for index in range(count):
        fields = struct.unpack_from('<QBBHIIIHBBBBH', data, table + 32 * index)
        entry = dict(zip(('hash', 'stage', 'variant', 'mask', 'offset', 'size', 'reflection', 'buffer_bytes',
                          'samplers', 'cubes', 'attribute_count', 'flags', 'outputs'), fields))
        entry['attributes'] = [struct.unpack_from('<BBH', data, entry['reflection'] + 4 * n)
                               for n in range(entry['attribute_count'])]
        entries.append(entry)
    return {'magic': magic, 'version': version, 'size': size}, entries


class PackTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary.name)
        (self.root / 'hlsl').mkdir()
        (self.root / 'hlsl' / 'a.hlsl').write_bytes(VERTEX.encode())
        (self.root / 'hlsl' / 'b.hlsl').write_bytes(PIXEL.encode())

    def tearDown(self):
        self.temporary.cleanup()

    def build(self, **options):
        return build_bank.build(self.root / 'hlsl', self.root / 'bank', FakeTools(varyings=('position0',)), jobs=2,
                                log=lambda text: None, **options)

    def test_the_bank_holds_every_program_sorted_by_its_key_and_aligned(self):
        self.build()
        data = (self.root / 'bank' / build_bank.BANK_FILE).read_bytes()
        header, entries = read_bank(data)
        self.assertEqual((header['magic'], header['version'], header['size']), (b'JET2GXMB', 2, len(data)))
        self.assertEqual(len(entries), 3 + len(build_bank.FALLBACKS))
        keys = [(e['hash'], e['stage'], e['variant'], e['mask'], e['outputs']) for e in entries]
        self.assertEqual(keys, sorted(keys))
        for entry in entries:
            self.assertEqual(entry['offset'] % 16, 0)
            self.assertEqual(data[entry['offset']:entry['offset'] + 4], b'GXP\0')

    def test_a_vertex_entry_reflects_its_attributes_at_the_offsets_of_the_whole_mask(self):
        self.build(fallbacks=False)
        _, entries = read_bank((self.root / 'bank' / build_bank.BANK_FILE).read_bytes())
        vertex = [e for e in entries if e['stage'] == 0][0]
        self.assertEqual((vertex['mask'], vertex['outputs'], vertex['buffer_bytes']), (0x9, 0x7FF, 48))
        self.assertEqual(vertex['attributes'], [(0, 0, 0), (3, 4, 16)])
        pixel = [e for e in entries if e['stage'] == 1 and e['variant'] == 0][0]
        self.assertEqual((pixel['samplers'], pixel['cubes'], pixel['mask'], pixel['outputs']), (1, 0, 0, 0x7FF))

    def test_an_attribute_the_compiler_removed_leaves_the_stride_and_the_offsets(self):
        self.assertEqual(build_bank.attribute_offset(0b1011, 0), 0)
        self.assertEqual(build_bank.attribute_offset(0b1011, 3), 32)
        self.assertEqual(build_bank.stride_of(0b1011), 48)

    def test_the_fallbacks_are_the_programs_of_our_own_sources(self):
        manifest = self.build()
        fallbacks = [e for e in manifest['entries'] if e['variant'] == 'fallback']
        self.assertEqual([e['hash'] for e in fallbacks], ['%016x' % n for n in range(10)])
        cg = (self.root / 'bank' / 'work' / '0000000000000007-fallback' / 'program.cg').read_text()
        self.assertIn('#define HAS_COLOUR 1', cg)
        self.assertIn('#define HAS_TEXCOORD 1', cg)
        self.assertIn('#define TRANSFORMED 0', cg)
        for number, without in ((8, 0), (9, 1)):   # the quads' pixel program has its discard compiled out
            pixel = (self.root / 'bank' / 'work' / ('%016x-fallback' % number) / 'program.cg').read_text()
            self.assertIn('#define NO_DISCARD %d' % without, pixel)
        self.assertEqual([e['attribute_mask'] for e in fallbacks], [1, 9, 0x201, 0x209] * 2 + [0, 0])

    def test_a_vertex_program_with_a_gap_in_its_texture_coordinates_is_refused(self):
        # The device gives the patcher no vertex program, so it could not remap around the gap (guide 4.5).
        manifest = build_bank.build(self.root / 'hlsl', self.root / 'bank', FakeTools(varyings=('texcoord1',)),
                                    jobs=1, fallbacks=False, log=lambda text: None)
        failed = [e for e in manifest['entries'] if not e['ok']]
        self.assertEqual([(e['stage'], e['error_kind'].split(':')[0]) for e in failed], [('vertex', 'reflection')])

    def test_misses_are_compiled_with_the_folder(self):
        missed = VERTEX.replace('scale[1]', 'scale[0]').encode()
        record = b'miss vertex 0009 %s %d\n%s\n' % (build_bank.bank_name(missed).encode(), len(missed), missed)
        (self.root / 'misses.bin').write_bytes(record)
        manifest = self.build(fallbacks=False, misses=[self.root / 'misses.bin'])
        self.assertIn(build_bank.bank_name(missed), [e['hash'] for e in manifest['entries']])


# A translated pixel program written by hand: it reads two components of t0, three of t1 (the division by w makes it
# four), the colour and the fog; the rest of its struct is declared and not read.
NARROWABLE = (
    'struct V2P {\n\tfloat4 pos : WPOS;\n\tfloat4 d0 : COLOR0;\n\tfloat4 d1 : COLOR1;\n'
    '\tfloat4 t0 : TEXCOORD0;\n\tfloat4 t1 : TEXCOORD1;\n\tfloat4 t2 : TEXCOORD2;\n\tfloat4 t3 : TEXCOORD3;\n'
    '\tfloat fog : TEXCOORD4;\n};\n'
    'uniform sampler2D paint : TEXUNIT0;\nuniform sampler2D light : TEXUNIT1;\nuniform float4 tint : BUFFER[0];\n'
    'float4 main(V2P i) : COLOR0 {\n'
    '\treturn tex2D(paint, (i.t0).xy) * tex2D(light, (i.t1).xy / (i.t1).w) * i.d0 * tint + i.fog;\n}\n')


def compiled_program(tools, folder, cg, profile):
    """One Cg program compiled in its own folder, which holds program.gxp afterwards."""
    folder.mkdir()
    (folder / 'program.cg').write_text(cg, newline='\n')
    compiled, _ = build_bank.compile_program(tools, folder, 'program', profile, 3, 600)
    assert compiled.ok, compiled.log
    return compiled


# A vertex program in the generator's shape that writes all eight outputs, written by hand.
EVERY_OUTPUT = (
    'struct V2P { float4 pos : SV_Position; float4 d0 : COLOR0; float4 d1 : COLOR1; float4 t0 : TEXCOORD0;\n'
    '\tfloat4 t1 : TEXCOORD1; float4 t2 : TEXCOORD2; float4 t3 : TEXCOORD3; float fog : TEXCOORD4; };\n'
    'cbuffer C : register(b0) { float4 k[4]; };\n'
    'struct VIn { float4 a0 : ATTR0; float4 a9 : ATTR9; float4 a10 : ATTR10; };\n'
    'V2P main(VIn i) {\n\tV2P o;\n'
    '\to.pos = float4(dot(i.a0, k[0]), dot(i.a0, k[1]), dot(i.a0, k[2]), dot(i.a0, k[3]));\n'
    '\to.d0 = i.a9; o.d1 = i.a10;\n\to.fog = saturate(o.pos.w);\n'
    '\to.t0 = float4(i.a9.xy * k[0].xy, 0, 1);\n\to.t1 = float4(i.a10.xy + k[1].xy, 0, 1);\n'
    '\to.t2 = i.a9 * k[2];\n\to.t3 = i.a10 * k[3];\n\treturn o;\n}\n')


def want(source, word, mask=0x9):
    """A line of a wanted list, as the device writes it."""
    return 'want %04x %s %03x\n' % (mask, build_bank.bank_name(source.encode()), word)


class WantLineTest(unittest.TestCase):
    # jet2/port/tests/bank/test_bank.cpp has the same literal line: what the device writes is what the builder reads.
    LINE = b'want 0601 b76ba700eac1443e 605\n'
    WANT = (0x0601, 'b76ba700eac1443e', 0x605)

    def test_the_line_the_device_writes(self):
        self.assertEqual(build_bank.parse_wanted(self.LINE), {self.WANT})
        self.assertEqual(build_bank.parse_miss_file(self.LINE), [])

    def test_a_list_written_by_hand_may_hold_comments_and_empty_lines(self):
        data = b'# the pairs of the title\r\n\r\n' + self.LINE + b'\n' + self.LINE.rstrip(b'\n')
        self.assertEqual(build_bank.parse_wanted(data), {self.WANT})

    def test_want_lines_and_miss_records_share_one_file(self):
        source = PIXEL.encode()
        record = b'miss pixel 0000 %s %d\n%s\n' % (build_bank.bank_name(source).encode(), len(source), source)
        data = record + self.LINE + record
        self.assertEqual(build_bank.parse_miss_file(data), [source, source])
        self.assertEqual(build_bank.parse_wanted(data), {self.WANT})

    def test_a_line_cut_short_at_the_end_is_dropped(self):
        self.assertEqual(build_bank.parse_wanted(self.LINE + self.LINE[:-4]), {self.WANT})

    def test_a_damaged_want_line_is_refused_naming_its_byte(self):
        for damaged in (b'want 0601 b76ba700eac1443e 60\n', b'want 601 b76ba700eac1443e 605\n',
                        b'want 0601 b76ba700eac1443x 605\n'):
            with self.assertRaisesRegex(gxmbank.BankError, 'byte %d' % len(self.LINE)):
                build_bank.parse_wanted(self.LINE + damaged)
            with self.assertRaises(gxmbank.BankError):
                build_bank.parse_miss_file(self.LINE + damaged)


class WantedBuildTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary.name)
        (self.root / 'hlsl').mkdir()
        (self.root / 'hlsl' / 'a.hlsl').write_bytes(TRIMMABLE.encode())
        (self.root / 'hlsl' / 'b.hlsl').write_bytes(SCALED.encode())
        self.vertex, self.pixel = build_bank.bank_name(TRIMMABLE.encode()), build_bank.bank_name(SCALED.encode())

    def tearDown(self):
        self.temporary.cleanup()

    def build(self, tools=None, lines=None, **options):
        if lines is not None:
            (self.root / 'wanted.txt').write_bytes(lines.encode())
            options['wanted'] = [self.root / 'wanted.txt']
        return build_bank.build(self.root / 'hlsl', self.root / 'bank', tools or FakeTools(), jobs=1,
                                fallbacks=False, **dict({'log': lambda text: None}, **options))

    def packed(self):
        return read_bank((self.root / 'bank' / build_bank.BANK_FILE).read_bytes())

    def test_every_entry_records_the_outputs_it_reads_or_writes(self):
        manifest = self.build()
        words = {(e['hash'], e['variant']): e['outputs'] for e in manifest['entries']}
        self.assertEqual(words[(self.vertex, 'full')], 0x7FF)
        for variant in ('full', 'noblur', 'noblur-noscale'):
            self.assertEqual(words[(self.pixel, variant)], 0x001, variant)
        entries = self.packed()[1]
        self.assertEqual(sorted({(e['stage'], e['outputs']) for e in entries}), [(0, 0x7FF), (1, 0x001)])

    def test_a_want_builds_one_more_vertex_program_for_its_word(self):
        tools = FakeTools()
        manifest = self.build(tools, want(TRIMMABLE, 0x201))
        name = self.vertex + '-out201'
        self.assertIn(name, tools.compiled)
        entry = [e for e in manifest['entries'] if e['variant'] == 'outputs']
        self.assertEqual([(e['name'], e['hash'], e['outputs'], e['ok']) for e in entry],
                         [(name, self.vertex, 0x201, True)])
        self.assertEqual((self.root / 'bank' / 'work' / name / 'program.cg').read_bytes(),
                         build_bank.translate.translate(TRIMMABLE, outputs=0x201).cg.encode())
        packed = [e for e in self.packed()[1] if e['variant'] == 7]
        self.assertEqual([(e['mask'], e['outputs']) for e in packed], [(0x9, 0x201)])

    def test_a_second_build_compiles_no_wanted_program_again(self):
        self.build(lines=want(TRIMMABLE, 0x201))
        again = FakeTools()
        self.build(again, want(TRIMMABLE, 0x201))
        self.assertEqual(again.compiled, [])

    def test_an_entry_of_an_older_manifest_takes_its_word_without_compiling_again(self):
        self.build()
        path = self.root / 'bank' / 'manifest.json'
        older = json.loads(path.read_text())
        for entry in older['entries']:
            del entry['outputs']
        path.write_text(json.dumps(older))
        again = FakeTools()
        manifest = self.build(again)
        self.assertEqual(again.compiled, [])
        self.assertEqual({e['outputs'] for e in manifest['entries']}, {0x001, 0x7FF})

    def test_the_want_lines_of_a_miss_file_count_too(self):
        (self.root / 'misses.bin').write_bytes(want(TRIMMABLE, 0x201).encode())
        manifest = self.build(misses=[self.root / 'misses.bin'])
        self.assertIn(self.vertex + '-out201', [e['name'] for e in manifest['entries']])

    def test_one_word_wanted_twice_is_one_program_and_each_word_its_own(self):
        lines = want(TRIMMABLE, 0x201) + want(TRIMMABLE, 0x201) + want(TRIMMABLE, 0x000) + want(TRIMMABLE, 0x7FF)
        manifest = self.build(lines=lines)
        self.assertEqual(sorted(e['outputs'] for e in manifest['entries'] if e['variant'] == 'outputs'), [0x000, 0x201])

    def test_the_variants_sort_by_their_word_after_the_attributes(self):
        self.build(lines=want(TRIMMABLE, 0x201) + want(TRIMMABLE, 0x000) + want(TRIMMABLE, 0x005))
        keys = [(e['hash'], e['stage'], e['variant'], e['mask'], e['outputs']) for e in self.packed()[1]]
        self.assertEqual(keys, sorted(keys))
        self.assertEqual([k[4] for k in keys if k[2] == 7], [0x000, 0x005, 0x201])

    def test_a_want_without_its_source_here_is_reported_and_builds_nothing(self):
        lines = []
        manifest = self.build(lines=want(VERTEX, 0x201) + want(TRIMMABLE, 0x201, mask=0x1) + want(SCALED, 0x201, mask=0),
                              log=lines.append)
        self.assertEqual([e for e in manifest['entries'] if e['variant'] == 'outputs'], [])
        self.assertIn('bank: 3 wanted vertex programs have no source here', lines)

    def test_a_word_that_is_not_closed_is_refused(self):
        with self.assertRaisesRegex(gxmbank.BankError, self.vertex):
            self.build(lines=want(TRIMMABLE, 0x030))
        with self.assertRaises(gxmbank.BankError):
            self.build(lines=want(TRIMMABLE, 0x800))

    def test_the_command_line_takes_wanted_lists(self):
        arguments = ['build_bank.py', '--hlsl', 'h', '--out', 'o', '--psp2cgc', 'c', '--wanted', 'w', '--wanted', 'x']
        with mock.patch.object(build_bank, 'build', return_value={'entries': []}) as built, \
                mock.patch.object(sys, 'argv', arguments):
            self.assertEqual(build_bank.main(), 0)
        self.assertEqual(built.call_args.kwargs['wanted'], [Path('w'), Path('x')])


@unittest.skipUnless(os.environ.get('JSRF_PSP2CGC'), 'JSRF_PSP2CGC not set')
class RealCompilerTest(unittest.TestCase):
    def test_narrowing_the_declarations_changes_nothing_in_the_program(self):
        narrowed, word = build_bank.translate.rule_pixel_inputs(NARROWABLE)
        self.assertEqual(word, 0x30D)
        self.assertIn('float2 t0 : TEXCOORD0;', narrowed)
        with tempfile.TemporaryDirectory() as temporary:
            tools = build_bank.sdk_tools(os.environ['JSRF_PSP2CGC'])
            programs = [compiled_program(tools, Path(temporary) / str(number), cg, 'sce_fp_psp2').gxp
                        for number, cg in enumerate((NARROWABLE, narrowed))]
        # bytes 0x10 to 0x13 of the header are a hash of the source text, which the narrowing changes
        self.assertEqual(programs[0][:0x10] + programs[0][0x14:], programs[1][:0x10] + programs[1][0x14:])

    def test_a_vertex_program_for_fewer_outputs_is_parallel_and_costs_no_more(self):
        with tempfile.TemporaryDirectory() as temporary:
            tools = build_bank.sdk_tools(os.environ['JSRF_PSP2CGC'])
            perf = {}
            for word in (build_bank.translate.ALL_OUTPUTS, 0x605):
                folder = Path(temporary) / str(word)
                cg = build_bank.translate.translate(EVERY_OUTPUT, outputs=word).cg
                compiled = compiled_program(tools, folder, cg, 'sce_vp_psp2')
                gxmbank.check_texcoord_contiguity(compiled.sdb)
                perf[word] = gxmbank.parse_shaderperf(tools.shaderperf(folder / 'program.gxp', 120))
        self.assertEqual(perf[0x605]['mode'], 'parallel')
        self.assertLessEqual(perf[0x605]['cycles'], perf[build_bank.translate.ALL_OUTPUTS]['cycles'])

    def test_the_hand_written_pair_compiles_and_keeps_the_layout(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / 'hlsl').mkdir()
            (root / 'hlsl' / 'a.hlsl').write_bytes(VERTEX.encode())
            (root / 'hlsl' / 'b.hlsl').write_bytes(PIXEL.encode())
            tools = build_bank.sdk_tools(os.environ['JSRF_PSP2CGC'])
            manifest = build_bank.build(root / 'hlsl', root / 'bank', tools, jobs=4, log=lambda text: None)
            self.assertEqual([(e['name'], e.get('messages')) for e in manifest['entries'] if not e['ok']], [])
            self.assertEqual(len(manifest['entries']), 3 + len(build_bank.FALLBACKS))
            self.assertTrue((root / 'bank' / build_bank.BANK_FILE).is_file())

    def test_the_variant_without_the_scale_reads_without_dependence(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / 'hlsl').mkdir()
            (root / 'hlsl' / 'b.hlsl').write_bytes(SCALED.encode())
            tools = build_bank.sdk_tools(os.environ['JSRF_PSP2CGC'])
            manifest = build_bank.build(root / 'hlsl', root / 'bank', tools, jobs=3, perf=True, fallbacks=False,
                                        log=lambda text: None)
            reads = {e['variant']: e['perf']['texture_reads'] for e in manifest['entries']}
            self.assertEqual(reads['noblur']['non_dependent'], 0)
            self.assertEqual(reads['noblur-noscale']['non_dependent'], 1)
            self.assertEqual(reads['noblur-noscale']['dependent_unconditional'], 0)

    def test_the_float_alpha_test_compiles_for_every_compare_function_and_costs_less(self):
        program = ('struct V2P { float4 place : SV_Position; float4 tint : COLOR0; };\n'
                   'cbuffer C : register(b1) { float4 alphaReference; };\n'
                   'float4 main(V2P i) : SV_Target {\n'
                   '\tfloat4 result = i.tint;\n'
                   '\t{\n\t\tint a = (int)round(saturate(result.a) * 255), r = (int)alphaReference.x;\n'
                   '\t\tif (!(%s)) discard;\n\t}\n'
                   '\treturn result;\n}\n')
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / 'hlsl').mkdir()
            for number, compare in enumerate(('a > r', 'a >= r', 'a < r', 'a <= r', 'a == r', 'a != r')):
                (root / 'hlsl' / ('%d.hlsl' % number)).write_bytes((program % compare).encode())
            tools = build_bank.sdk_tools(os.environ['JSRF_PSP2CGC'])
            cycles = {}
            for reference in (False, True):
                manifest = build_bank.build(root / 'hlsl', root / str(reference), tools, jobs=4, perf=True,
                                            fallbacks=False, log=lambda text: None, reference=reference)
                self.assertEqual([(e['name'], e.get('messages')) for e in manifest['entries'] if not e['ok']], [])
                cycles[reference] = {e['source']: e['perf']['cycles'] for e in manifest['entries']
                                     if e['variant'] == 'full'}
            for name in ('0.hlsl', '1.hlsl'):   # greater and greater-or-equal, the forms the title uses
                self.assertLess(cycles[False][name], cycles[True][name], name)


if __name__ == '__main__':
    unittest.main()
