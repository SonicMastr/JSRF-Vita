"""build_bank.py with a stand-in for the SDK's programs, on hand-written HLSL. With JSRF_PSP2CGC set to the pinned
compiler, one test compiles a hand-written pair for real."""
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(HERE)), 'gxmbank'))

import build_bank  # noqa: E402
import gxmbank  # noqa: E402

VERTEX = (
    'struct V2P { float4 pos : SV_Position; float4 d0 : COLOR0; };\n'
    'cbuffer C : register(b0) { float4 offset; float4 scale[2]; };\n'
    'struct VIn {\n\tfloat4 a0 : ATTR0;\n\tfloat4 a3 : ATTR3;\n};\n'
    'V2P main(VIn i) { V2P o; o.pos = i.a0 * scale[1] + offset; o.d0 = i.a3; return o; }\n')

PIXEL = (
    'struct V2P { float4 pos : SV_Position; float4 t0 : TEXCOORD0; };\n'
    'cbuffer C : register(b1) { float4 textureScale[4]; };\n'
    'SamplerState sampler0 : register(s0);\n'
    'Texture2D texture0 : register(t0);\n'
    'float4 Fetch0(float2 uv) {\n'
    '\tfloat2 step = textureScale[0].zw;\n'
    '\tfloat4 sum = texture0.Sample(sampler0, uv);\n'
    '\tif (step.x == 0) return sum;\n'
    '\treturn sum + texture0.Sample(sampler0, uv + step);\n'
    '}\n'
    'float4 main(V2P i) : SV_Target { return Fetch0(i.t0.xy); }\n')

CGNM = ('#attr <name> <semantic> <type> <resource>\n'
        'attr i.a0 ATTR0 float4 0\nattr i.a3 ATTR3 float4 4\n'
        '#unibuf <resource> <byte_size>\nunibuf 0 48\n'
        'uni offset float4 1 0 0\nuni scale float4 2 4 0\n')


class ReflectionTest(unittest.TestCase):
    def test_samplers_and_properties_of_psp2cgnm(self):
        parsed = build_bank.parse_reflection(
            'discard 1\ndepth_write 1\nsmp texture0 2D none 4 1\n' + CGNM)
        self.assertEqual(parsed['samplers'], [('texture0', '2D', 1)])
        self.assertTrue(parsed['discard'])
        self.assertTrue(parsed['depth_write'])
        self.assertEqual(parsed['attrs'][1], ('i.a3', 'ATTR3', 'float4', 4))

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

    def __init__(self, fail=False):
        self.fail = fail
        self.compiled = []

    def compiler_identity(self):
        return {'version': 'fake', 'sha256': '00'}

    def compile(self, cwd, key_hex, profile, level, options, timeout):
        self.compiled.append(Path(cwd).name)
        if self.fail:
            return gxmbank.CompileResult(False, 'program.cg(1,1) : error D1000: no', None, None)
        return gxmbank.CompileResult(True, '', b'GXP\0' + bytes(8), None)

    def cgnm(self, gxp_path):
        if Path(gxp_path).name.startswith(build_bank.bank_name(VERTEX.encode())):
            return CGNM
        return 'unibuf 0 64\nsmp texture0 2D none 4 0\nuni textureScale float4 4 0 0\n'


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
        manifest = build_bank.build(self.root / 'hlsl', self.root / 'bank', tools, jobs=2, log=lambda text: None)
        vertex, pixel = build_bank.bank_name(VERTEX.encode()), build_bank.bank_name(PIXEL.encode())
        self.assertEqual(sorted(tools.compiled), sorted([vertex, pixel, pixel + '-noblur']))
        self.assertTrue((self.root / 'bank' / (pixel + '-noblur.gxp')).is_file())
        entries = {(e['hash'], e['variant']): e for e in manifest['entries']}
        self.assertEqual(entries[(vertex, 'full')]['attribute_mask'], 0x9)
        self.assertEqual(entries[(vertex, 'full')]['stage'], 'vertex')
        self.assertEqual(entries[(pixel, 'noblur')]['samplers'], [['texture0', '2D', 0]])
        self.assertEqual(json.loads((self.root / 'bank' / 'manifest.json').read_text())['entries'], manifest['entries'])

    def test_a_second_build_compiles_nothing_again(self):
        build_bank.build(self.root / 'hlsl', self.root / 'bank', FakeTools(), jobs=1, log=lambda text: None)
        again = FakeTools()
        build_bank.build(self.root / 'hlsl', self.root / 'bank', again, jobs=1, log=lambda text: None)
        self.assertEqual(again.compiled, [])

    def test_an_internal_compiler_error_is_retried_at_lower_levels(self):
        class CrashesAtThree(FakeTools):
            def compile(self, cwd, key_hex, profile, level, options, timeout):
                if level == 3:
                    return gxmbank.CompileResult(False, 'error D0409: fatal internal compiler error', None, None)
                return super().compile(cwd, key_hex, profile, level, options, timeout)

        manifest = build_bank.build(self.root / 'hlsl', self.root / 'bank', CrashesAtThree(), jobs=1,
                                    log=lambda text: None)
        self.assertTrue(all(e['ok'] and e['options'][0] == '-O2' for e in manifest['entries']))
        again = CrashesAtThree()
        build_bank.build(self.root / 'hlsl', self.root / 'bank', again, jobs=1, log=lambda text: None)
        self.assertEqual(again.compiled, [])

    def test_failures_are_listed_by_kind(self):
        lines = []
        manifest = build_bank.build(self.root / 'hlsl', self.root / 'bank', FakeTools(fail=True), jobs=1,
                                    log=lines.append)
        self.assertTrue(all(not e['ok'] for e in manifest['entries']))
        self.assertIn('3 x D1000 no', '\n'.join(lines))

    def test_a_folder_inside_a_repository_is_refused(self):
        with self.assertRaises(gxmbank.BankError):
            build_bank.build(self.root / 'hlsl', Path(HERE) / 'bank', FakeTools(), jobs=1, log=lambda text: None)


@unittest.skipUnless(os.environ.get('JSRF_PSP2CGC'), 'JSRF_PSP2CGC not set')
class RealCompilerTest(unittest.TestCase):
    def test_the_hand_written_pair_compiles_and_keeps_the_layout(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / 'hlsl').mkdir()
            (root / 'hlsl' / 'a.hlsl').write_bytes(VERTEX.encode())
            (root / 'hlsl' / 'b.hlsl').write_bytes(PIXEL.encode())
            tools = build_bank.sdk_tools(os.environ['JSRF_PSP2CGC'])
            manifest = build_bank.build(root / 'hlsl', root / 'bank', tools, jobs=2, log=lambda text: None)
            self.assertEqual([e['ok'] for e in manifest['entries']], [True, True, True])


if __name__ == '__main__':
    unittest.main()
