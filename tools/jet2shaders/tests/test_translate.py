"""One test per translation rule of translate.py, on hand-written HLSL.

The inputs are written here by hand in the shape of the dialect (never copied from a generated or a game shader): AGENTS
rule 3 keeps game data out of the repository.
"""
import bisect
import os
import re
import struct
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import translate  # noqa: E402


def squeeze(text):
    """The text with every run of white space as one space, so a test does not depend on indentation."""
    return ' '.join(text.split())


class BlockTest(unittest.TestCase):
    def test_cbuffer_members_become_uniforms_of_buffer_0(self):
        cg = translate.rule_constant_blocks(
            'cbuffer A : register(b0) {\n'
            '\tfloat4 one;   // a comment\n'
            '\tfloat4 many[3];\n'
            '};\n')
        self.assertIn('uniform float4 one : BUFFER[0];', cg)
        self.assertIn('uniform float4 many[3] : BUFFER[0];', cg)
        self.assertNotIn('cbuffer', cg)

    def test_register_b1_is_also_buffer_0_because_the_stages_have_their_own_tables(self):
        cg = translate.rule_constant_blocks('cbuffer B : register(b1) { float4 k; };\n')
        self.assertIn('uniform float4 k : BUFFER[0];', cg)

    def test_several_names_on_one_line_become_one_uniform_each_in_order(self):
        cg = translate.rule_constant_blocks('cbuffer A : register(b0) { float4 first, second[2]; };\n')
        self.assertLess(cg.index('uniform float4 first : BUFFER[0];'), cg.index('uniform float4 second[2] : BUFFER[0];'))

    def test_a_matrix_keeps_its_row_major_storage(self):
        cg = translate.rule_constant_blocks(
            'cbuffer A : register(b0) { row_major float4x4 m; row_major float4x4 many[2]; };\n')
        self.assertIn('uniform row_major float4x4 m : BUFFER[0];', cg)
        self.assertIn('uniform row_major float4x4 many[2] : BUFFER[0];', cg)

    def test_a_struct_declared_in_the_block_moves_in_front_of_the_uniforms(self):
        cg = translate.rule_constant_blocks(
            'cbuffer A : register(b0) {\n'
            '\tfloat4 head;\n'
            '\tstruct Thing {\n\t\tfloat4 a, b;\n\t} things[2];\n'
            '};\n')
        self.assertLess(cg.index('struct Thing {'), cg.index('uniform float4 head'))
        self.assertIn('uniform Thing things[2] : BUFFER[0];', cg)

    def test_the_hlsl_layout_counts_sixteen_byte_rows(self):
        layout = translate.block_layout(
            'cbuffer A : register(b0) {\n'
            '\tfloat4 head;\n'
            '\trow_major float4x4 m;\n'
            '\tstruct Thing { float4 a, b; } things[2];\n'
            '\tfloat4 tail[3];\n'
            '};\n')
        self.assertEqual(layout['head'], 0)
        self.assertEqual(layout['m'], 16)
        self.assertEqual(layout['things[0].a'], 80)
        self.assertEqual(layout['things[1].b'], 80 + 32 + 16)
        self.assertEqual(layout['things'], 80)
        self.assertEqual(layout['tail'], 80 + 64)
        self.assertEqual(layout[translate.BLOCK_BYTES], 80 + 64 + 48)

    def test_a_member_that_is_not_a_multiple_of_a_row_is_refused(self):
        with self.assertRaises(translate.TranslateError):
            translate.block_layout('cbuffer A : register(b0) { float2 half_a_row; };\n')

    def test_a_source_without_a_block_is_unchanged_and_has_an_empty_layout(self):
        self.assertEqual(translate.rule_constant_blocks('float4 x;\n'), 'float4 x;\n')
        self.assertEqual(translate.block_layout('float4 x;\n'), {translate.BLOCK_BYTES: 0})


class TextureTest(unittest.TestCase):
    def test_texture_declarations_become_samplers_on_the_same_unit(self):
        cg, samplers = translate.rule_texture_declarations(
            'Texture2D texture1 : register(t1);\nTextureCube texture2 : register(t2);\n')
        self.assertIn('uniform sampler2D texture1 : TEXUNIT1;', cg)
        self.assertIn('uniform samplerCUBE texture2 : TEXUNIT2;', cg)
        self.assertEqual(samplers, {'texture1': (1, '2D'), 'texture2': (2, 'CUBE')})

    def test_a_volume_texture_is_bound_as_its_first_slice(self):
        # libgxm has no volume textures; renderer design 2.2.
        cg, samplers = translate.rule_texture_declarations('Texture3D texture0 : register(t0);\n')
        self.assertIn('uniform sampler2D texture0 : TEXUNIT0;', cg)
        self.assertEqual(samplers['texture0'], (0, '3D'))

    def test_sampler_state_declarations_are_removed(self):
        cg = translate.rule_sampler_states('SamplerState sampler3 : register(s3);\nfloat4 x;\n')
        self.assertNotIn('SamplerState', cg)
        self.assertIn('float4 x;', cg)

    def test_a_declaration_of_both_on_one_line(self):
        cg, _ = translate.rule_texture_declarations('Texture2D t : register(t0); SamplerState s : register(s0);\n')
        cg = translate.rule_sampler_states(cg)
        self.assertEqual(squeeze(cg), 'uniform sampler2D t : TEXUNIT0;')

    def test_sample_becomes_tex2D(self):
        cg = translate.rule_sample_calls('a = t.Sample(s, uv + float2(1, f(2)));', {'t': (0, '2D')})
        self.assertEqual(cg, 'a = tex2D(t, uv + float2(1, f(2)));')

    def test_sample_of_a_cube_becomes_texCUBE(self):
        cg = translate.rule_sample_calls('a = t.Sample(s, (c).xyz);', {'t': (0, 'CUBE')})
        self.assertEqual(cg, 'a = texCUBE(t, (c).xyz);')

    def test_sample_of_a_volume_reads_xy(self):
        cg = translate.rule_sample_calls('a = t.Sample(s, (c).xyz);', {'t': (0, '3D')})
        self.assertEqual(cg, 'a = tex2D(t, ((c).xyz).xy);')

    def test_sample_level_becomes_tex2Dlod_with_the_level_in_w(self):
        cg = translate.rule_sample_calls('a = t.SampleLevel(s, uv * 2, 0) * 3;', {'t': (0, '2D')})
        self.assertEqual(cg, 'a = tex2Dlod(t, float4(uv * 2, 0, 0)) * 3;')

    def test_sample_of_an_undeclared_texture_is_refused(self):
        with self.assertRaises(translate.TranslateError):
            translate.rule_sample_calls('a = t.Sample(s, uv);', {})


class SemanticTest(unittest.TestCase):
    def test_position_of_a_vertex_output_is_POSITION(self):
        cg = translate.rule_position_semantic('float4 place : SV_Position;', 'vertex')
        self.assertEqual(cg, 'float4 place : POSITION;')

    def test_position_of_a_fragment_input_is_WPOS(self):
        cg = translate.rule_position_semantic('float4 place : SV_Position;', 'pixel')
        self.assertEqual(cg, 'float4 place : WPOS;')

    def test_the_colour_output_is_COLOR0(self):
        cg = translate.rule_target_semantic('float4 main(Out i) : SV_Target {')
        self.assertEqual(cg, 'float4 main(Out i) : COLOR0 {')

    def test_the_vertex_index_is_the_INDEX_semantic(self):
        cg = translate.rule_vertex_index('Out main(uint number : SV_VertexID) {')
        self.assertEqual(cg, 'Out main(unsigned int number : INDEX) {')

    def test_uint_is_spelled_unsigned_int(self):
        self.assertEqual(translate.rule_unsigned_types('uint a; uint2 b;'), 'unsigned int a; unsigned int2 b;')

    def test_the_unroll_attribute_becomes_a_pragma(self):
        cg = translate.rule_unroll('\t[unroll] for (int k = 0; k < 8; k++) {')
        self.assertEqual(cg, '\t#pragma loop (unroll: always)\n\tfor (int k = 0; k < 8; k++) {')


CHECKED = (
    'float4 Pick(int slot) {\n'
    '\tif (slot > 41 || slot < 0) return 0;\n'
    '\treturn table[slot];\n'
    '}\n')


class BoundedReadTest(unittest.TestCase):
    def test_a_checked_read_loads_at_a_clamped_index_and_then_selects(self):
        # A select evaluates both sides in Cg: without the clamp the load would reach past the block.
        cg = translate.rule_bounded_constant_read(CHECKED)
        self.assertIn('table[slot < 0 ? 0 : (slot > 41 ? 41 : slot)]', cg)
        self.assertIn('(slot < 0 || slot > 41) ? float4(0,0,0,0) : loaded', cg)

    def test_other_text_is_unchanged(self):
        self.assertEqual(translate.rule_bounded_constant_read('float4 x = table[3];'), 'float4 x = table[3];')


class RelativeReadTest(unittest.TestCase):
    def test_the_address_is_clamped_once_and_the_reads_are_direct(self):
        cg = translate.rule_relative_reads(
            CHECKED + 'at = (int)floor(f(x) + 0.5);\nr = Pick(3 + at) + Pick(10 + at);\n')
        # 3 + at >= 0 and 10 + at <= 41; written as comparisons so that a NaN takes the low end
        self.assertIn('float address = floor(f(x) + 0.5); float top = min(address, 31.0); '
                      'float pick = address >= -3.0 ? top : -3.0; at = (int)pick;', cg)
        self.assertIn('r = table[3 + at] + table[10 + at];', cg)
        self.assertIn(CHECKED, cg)

    def test_each_write_of_the_address_is_clamped(self):
        cg = translate.rule_relative_reads(
            CHECKED + 'at = 0;\nat = (int)floor(x);\nr = Pick(0 + at);\nat = (int)floor(y);\ns = Pick(0 + at);\n')
        self.assertEqual(cg.count('float pick = address >= 0.0 ? top : 0.0; at = (int)pick;'), 2)
        self.assertEqual(cg.count('{ float address = floor('), 2)

    def test_the_reference_keeps_the_nested_selects(self):
        cg = translate.rule_relative_reads(CHECKED + 'at = (int)floor(x);\nr = Pick(0 + at);\n', branchless=False)
        self.assertIn('at = (int)(address >= 0.0 ? (address <= 41.0 ? address : 41.0) : 0.0);', cg)

    def test_a_read_of_another_shape_keeps_every_check(self):
        source = CHECKED + 'at = (int)floor(x);\nr = Pick(3 + at) + Pick(b * 2);\n'
        self.assertEqual(translate.rule_relative_reads(source), source)

    def test_a_write_of_another_shape_keeps_every_check(self):
        source = CHECKED + 'at = (int)floor(x);\nat = 7 + k;\nr = Pick(3 + at);\n'
        self.assertEqual(translate.rule_relative_reads(source), source)

    def test_reads_through_two_addresses_keep_every_check(self):
        source = CHECKED + 'at = (int)floor(x);\nbt = (int)floor(y);\nr = Pick(3 + at) + Pick(3 + bt);\n'
        self.assertEqual(translate.rule_relative_reads(source), source)

    def test_offsets_no_address_could_satisfy_keep_every_check(self):
        source = CHECKED + 'at = (int)floor(x);\nr = Pick(0 + at) + Pick(60 + at);\n'
        self.assertEqual(translate.rule_relative_reads(source), source)


class ZeroProductTest(unittest.TestCase):
    def test_a_product_with_the_zero_rule_is_one_vector_test(self):
        cg = translate.rule_zero_product(
            'float4 Times(float4 left, float4 right) {\n'
            '\tif (left.x == 0 || right.x == 0) return 0;\n'
            '\treturn left * right;\n'
            '}\nrest;\n')
        self.assertEqual(squeeze(cg), 'float4 Times(float4 left, float4 right) { '
                                      'float4 smallest = min(abs(left), abs(right)); '
                                      'return (smallest == 0) ? float4(0,0,0,0) : left * right; } rest;')

    def test_a_product_without_the_rule_is_unchanged(self):
        source = 'float4 Times(float4 left, float4 right) { return left * right; }'
        self.assertEqual(translate.rule_zero_product(source), source)


def block(a, b, c, mac='', ilu='', writes=''):
    lines = ['float4 A = (%s), B = (%s), C = (%s);' % (a, b, c)]
    if mac:
        lines.append('float4 M = %s;' % mac)
    if ilu:
        lines.append('float4 L = %s;' % ilu)
    return '\t{\n' + ''.join('\t\t%s\n' % line for line in lines + [writes]) + '\t}\n'


def program(*blocks):
    return 'V2P main(VIn i) {\n' + ''.join(blocks) + '}\n'


DOT = block('r11.xyzw', 'r11.xyzw', 'v0.xyzw', 'dot(A.xyz, B.xyz).xxxx', writes='r0.x = M.x;')
ROOT = block('v0.xyzw', 'v0.xyzw', 'r0.xxxx', ilu='Rsq(C.x)', writes='r1.x = L.x;')
SCALE = block('r11.xyzw', 'r1.xxxx', 'v0.xyzw', 'Mul(A, B)', writes='r2.xyz = M.xyz;')


class CanMakeInfinityTest(unittest.TestCase):
    def test_a_normalise_cannot(self):
        self.assertFalse(translate.can_make_infinity(program(DOT, ROOT, SCALE)))

    def test_a_square_root_used_otherwise_can(self):
        other = SCALE.replace('r11.xyzw', 'r5.xyzw')
        self.assertTrue(translate.can_make_infinity(program(DOT, ROOT, other)))
        of_attribute = ROOT.replace('r0.xxxx', 'v3.xxxx')
        self.assertTrue(translate.can_make_infinity(program(of_attribute, SCALE)))
        summed = block('r11.xyzw', 'r1.xxxx', 'v0.xyzw', 'A + B', writes='r2.xyz = M.xyz;')
        self.assertTrue(translate.can_make_infinity(program(DOT, ROOT, summed)))

    def test_a_reciprocal_can_and_a_clamped_one_cannot(self):
        rcp = block('v0.xyzw', 'v0.xyzw', 'r0.xxxx', ilu='Rcp(C.x)', writes='r1.x = L.x;')
        self.assertTrue(translate.can_make_infinity(program(rcp)))
        self.assertFalse(translate.can_make_infinity(program(rcp.replace('Rcp(C.x)', 'Rcc(C.x).xxxx'))))


BLUR = (
    'float4 Tap(float2 at) {\n'
    '\tfloat2 spread = textureScale[1].zw;\n'
    '\tfloat4 total = paint.Sample(ps, at);\n'
    '\tif (spread.x == 0) return total;\n'
    '\ttotal += paint.SampleLevel(ps, at + spread, 0);\n'
    '\treturn total * 0.5;\n'
    '}\n'
    'float4 after;\n')


class NoBlurTest(unittest.TestCase):
    def test_the_variant_without_blur_is_the_first_sample_alone(self):
        cg = translate.rule_drop_blur(BLUR)
        self.assertEqual(squeeze(cg), 'float4 Tap(float2 at) { return paint.Sample(ps, at); } float4 after;')

    def test_has_blur(self):
        self.assertTrue(translate.has_blur(BLUR))
        self.assertFalse(translate.has_blur('float4 Tap(float2 at) { return paint.Sample(ps, at); }'))


TESTED = ('float4 result = current;\n'
          '\t{\n\t\tint a = (int)round(saturate(result.a) * 255), r = (int)alphaReference.x;\n'
          '\t\tif (!(a > r)) discard;\n\t}\n'
          '\treturn result;\n')


class NoAlphaTestTest(unittest.TestCase):
    def test_the_variant_without_the_alpha_test_loses_its_discard_alone(self):
        self.assertTrue(translate.has_alpha_test(TESTED))
        self.assertEqual(translate.rule_drop_alpha_test(TESTED), 'float4 result = current;\n\treturn result;\n')

    def test_other_comparisons_keep_their_test(self):
        for other in ('a < r', 'a == r', 'a != r', 'a <= r', 'false', 'true'):
            self.assertFalse(translate.has_alpha_test(TESTED.replace('a > r', other)), other)
        self.assertTrue(translate.has_alpha_test(TESTED.replace('a > r', 'a >= r')))


VERTEX = (
    'struct Out { float4 place : SV_Position; float4 tint : COLOR0; };\n'
    'cbuffer C : register(b0) { float4 k; };\n'
    'struct In {\n\tfloat4 point : ATTR0;\n\tfloat4 shade : ATTR3;\n};\n'
    'Out main(In i) { Out o; o.place = i.point + k; o.tint = i.shade; return o; }\n')

PIXEL = (
    'struct Out { float4 place : SV_Position; float4 tint : COLOR0; };\n'
    'cbuffer C : register(b1) { float4 k; };\n'
    'SamplerState ps : register(s0);\n'
    'Texture2D paint : register(t0);\n'
    'float4 main(Out i) : SV_Target { return paint.Sample(ps, i.tint.xy) * k; }\n')


class TranslateTest(unittest.TestCase):
    def test_a_vertex_shader(self):
        result = translate.translate(VERTEX)
        self.assertEqual(result.stage, 'vertex')
        self.assertEqual(result.attribute_mask, (1 << 0) | (1 << 3))
        self.assertIn('float4 place : POSITION;', result.cg)
        self.assertEqual(result.layout['k'], 0)

    def test_a_pixel_shader(self):
        result = translate.translate(PIXEL)
        self.assertEqual(result.stage, 'pixel')
        self.assertEqual(result.attribute_mask, 0)
        self.assertEqual(result.samplers, {'paint': (0, '2D')})
        self.assertIn('float4 place : WPOS;', result.cg)
        self.assertIn('tex2D(paint, i.tint.xy)', result.cg)
        self.assertNotIn('SamplerState', result.cg)

    def test_a_construct_left_over_from_hlsl_is_refused(self):
        with self.assertRaises(translate.TranslateError):
            translate.translate('float4 main(float4 p : SV_Position) : SV_Target { uint2 q; Buffer<float4> b; }')


def alpha_block(compare):
    """The generator's alpha test of `compare`, written here by hand."""
    return ('\t{\n\t\tint a = (int)round(saturate(result.a) * 255), r = (int)alphaReference.x;\n'
            '\t\tif (!(%s)) discard;\n\t}\n' % compare)


def alpha_tested(compare):
    """A pixel program with the generator's alpha test of `compare`."""
    return ('float4 main(float4 tint : COLOR0) : SV_Target {\n'
            '\tfloat4 result = tint;\n' + alpha_block(compare) + '\treturn result;\n}\n')


# Every number a half can hold in [0, 1], as a multiple of 2^-24.
HALF_UNITS = sorted(list(range(1024)) + [(1024 + f) << s for s in range(14) for f in range(1024)] + [1 << 24])
HALVES = [units / 2 ** 24 for units in HALF_UNITS]
OPERATORS = ('a > r', 'a >= r', 'a < r', 'a <= r', 'a == r', 'a != r')
HALF_BOUND = re.compile(r'max\(\(half\)intBitsToFloat\(\(floatToRawIntBits\(\(alphaReference\.x ([+-]) 0\.5\) / 255\) '
                        r'\+ (0x[0-9A-F]+)\) & ~(0x[0-9A-F]+)\), \(half\)-1\)$')
FLOAT_BOUND = re.compile(r'\(alphaReference\.x ([+-]) 0\.5\) / 255 \* (0\.\d+)$')


def f32(value):
    return struct.unpack('<f', struct.pack('<f', value))[0]


def f32_bits(value):
    return struct.unpack('<i', struct.pack('<f', value))[0]


def f32_from_bits(bits):
    return struct.unpack('<f', struct.pack('<i', bits))[0]


def moved(value, ulps):
    """The float32 `ulps` steps from `value` away from zero (towards it when negative)."""
    return f32_from_bits(f32_bits(value) + ulps) if value else value


def quotient(r, k):
    return f32(f32(r + k) / 255)


def product_and_sum(r, k):
    return f32(f32(r * f32(1 / 255)) + f32(k / 255))


def fused(r, k):
    return f32(r * f32(1 / 255) + f32(k / 255))


# How the compiler may compute (r + k) / 255 in the secondary program, and errors of a few units in the last place.
BOUND_MODELS = [quotient, product_and_sum, fused] + [
    (lambda r, k, model=model, ulps=ulps: moved(model(r, k), ulps))
    for model in (quotient, fused) for ulps in (-8, 8)]


def emitted_test(cg):
    """(bounds, condition) of the alpha test in `cg`: {name: function of (model, r)} and the discard condition as a
    Python expression over the names, `a` (result.a) and `s` (saturate(result.a))."""
    block = re.search(r'\t\{\n((?:\t\t(?:half|float) \w+ = [^\n]*;\n)+)\t\tif \(([^\n]*)\) discard;\n\t\}\n', cg)
    bounds = {}
    for kind, name, right in re.findall(r'(half|float) (\w+) = ([^\n]*);', block.group(1)):
        if kind == 'half':
            sign, add, mask = HALF_BOUND.match(right).groups()

            def bound(model, r, k=0.5 if sign == '+' else -0.5, add=int(add, 16), mask=int(mask, 16)):
                rounded = f32_from_bits((f32_bits(model(r, k)) + add) & ~mask)
                return max(rounded, -1.0)   # exact: the low 13 bits of the fraction are 0, as in a half
        else:
            sign, factor = FLOAT_BOUND.match(right).groups()

            def bound(model, r, k=0.5 if sign == '+' else -0.5, factor=f32(float(factor))):
                return f32(model(r, k) * factor)
        bounds[name] = bound
    condition = block.group(2).replace('saturate(result.a)', 's').replace('result.a', 'a')
    return bounds, compile(condition.replace('&&', 'and').replace('!(', 'not ('), 'alpha test', 'eval')


def exact_discards(compare, a, r):
    """!(a_int OP r) with a_int = round(saturate(a) * 255) in exact arithmetic."""
    units = min(max(int(a * 2 ** 24), 0), 1 << 24)
    return not eval(compare, {'a': (255 * units + (1 << 23)) >> 24, 'r': r})


def exact_boundaries(r):
    """The indices in HALVES where the exact integer passes r and passes r + 1."""
    return [bisect.bisect_left(HALF_UNITS, -((-((n << 24) - (1 << 23))) // 255)) for n in (r, r + 1)]


class AlphaCompareTest(unittest.TestCase):
    def differences(self, compare, cg, models):
        """How many (a, r), a a half in [0, 1], the emitted test treats unlike the exact one. Both are constant
        between the boundaries of either, so each stretch is tried once."""
        bounds, condition = emitted_test(cg)
        count = 0
        for model in models:
            for r in range(256):
                values = {name: bound(model, r) for name, bound in bounds.items()}
                edges = {0, len(HALVES)}
                edges.update(bisect.bisect_left(HALVES, value) for value in values.values())
                edges.update(exact_boundaries(r))
                edges = sorted(edges)
                for start, end in zip(edges, edges[1:]):
                    a = HALVES[start]
                    if bool(eval(condition, dict(values, a=a, s=a))) != exact_discards(compare, a, r):
                        count += end - start
        return count

    def check_exact(self, source, half):
        for compare in OPERATORS:
            cg = translate.translate(source(compare), half=half).cg
            self.assertEqual(self.differences(compare, cg, BOUND_MODELS), 0, (compare, cg))

    def test_the_halved_test_is_exact_on_every_half_and_reference(self):
        def source(compare):
            return ('cbuffer C : register(b1) { float4 textureScale[4]; float4 alphaReference; };\n'
                    'SamplerState ps : register(s0);\nTexture2D paint : register(t0);\n'
                    + pixel_program(REGISTERS + '\tfloat4 result = paint.Sample(ps, (i.t0).xy) * v0;\n'
                                    + alpha_block(compare) + '\treturn result;\n'))
        self.assertIn('half4 result', translate.translate(source('a > r'), half=True).cg)
        self.check_exact(source, True)

    def test_the_float_test_is_exact_on_every_half_and_reference(self):
        self.check_exact(alpha_tested, False)

    def test_the_bound_of_a_halved_program_is_a_half_so_one_compare_of_halves(self):
        def cg_of(compare):
            source = ('cbuffer C : register(b1) { float4 alphaReference; };\n'
                      + pixel_program(REGISTERS + '\tfloat4 result = v0;\n' + alpha_block(compare)
                                      + '\treturn result;\n'))
            return translate.translate(source, half=True).cg
        cg = cg_of('a >= r')
        self.assertIn('half bound = max((half)intBitsToFloat((floatToRawIntBits((alphaReference.x - 0.5) / 255) '
                      '+ 0x1FF0) & ~0x1FFF), (half)-1);', cg)
        self.assertIn('if (result.a < bound) discard;', cg)   # v0 is proven to need no saturate (ranges.py)
        self.assertNotIn('(int)', cg)
        self.assertEqual(cg.count('if ('), 1)

    def test_a_proven_alpha_needs_no_saturate(self):
        source = ('float4 main(float4 tint : COLOR0) : SV_Target {\n\tfloat4 result = saturate(tint);\n'
                  + alpha_block('a > r') + '\treturn result;\n}\n')
        cg = translate.translate(source).cg
        self.assertIn('if (result.a < bound) discard;', cg)

    def test_an_unknown_alpha_is_saturated_before_it_is_compared(self):
        cg = translate.translate(alpha_tested('a < r')).cg
        bounds, condition = emitted_test(cg)
        for a, saturated in ((-2.0, 0.0), (1.5, 1.0)):
            for r in (0, 1, 255):
                values = {name: bound(quotient, r) for name, bound in bounds.items()}
                self.assertEqual(bool(eval(condition, dict(values, a=a, s=saturated))),
                                 exact_discards('a < r', saturated, r), (a, r))
        self.assertIn('saturate(result.a)', cg)

    def test_an_alpha_bounded_on_one_side_only_is_still_compared(self):
        # what ranges.py leaves of the saturate: a min or a max
        for value, left in (('saturate(tint) + saturate(tint)', 'min(result.a, 1)'),
                            ('1 - saturate(tint) - saturate(tint)', 'max(result.a, 0)')):
            source = ('float4 main(float4 tint : COLOR0) : SV_Target {\n\tfloat4 result = %s;\n' % value
                      + alpha_block('a > r') + '\treturn result;\n}\n')
            cg = translate.translate(source).cg
            self.assertIn('if (%s < bound) discard;' % left, cg)
            self.assertNotIn('(int)', cg)

    def test_an_alpha_just_under_zero_is_taken_as_zero(self):
        # ranges.py drops the saturate of 1 - an interpolated colour, which may then be a few units under 0: with
        # r = 0 it must still pass `>=` and fail `<`, as 0 does
        for compare in ('a >= r', 'a < r'):
            for source, half in ((alpha_tested(compare), False),
                                 (pixel_program(REGISTERS + '\tfloat4 result = 1 - v0;\n' + alpha_block(compare)
                                                + '\treturn result;\n'), True)):
                bounds, condition = emitted_test(translate.translate(source, half=half).cg)
                values = {name: bound(quotient, 0) for name, bound in bounds.items()}
                for a in (-2.0 ** -24, -3e-7, -1e-4, 0.0):
                    self.assertEqual(bool(eval(condition, dict(values, a=a, s=max(a, 0.0)))),
                                     exact_discards(compare, 0.0, 0), (compare, half, a))

    def test_never_and_always_stay_as_written(self):
        for compare in ('false', 'true'):
            self.assertIn('if (!(%s)) discard;' % compare, translate.translate(alpha_tested(compare)).cg)

    def test_a_reference_translation_keeps_the_integers(self):
        cg = translate.translate(alpha_tested('a > r'), reference=True).cg
        self.assertIn('int a = (int)round(saturate(result.a) * 255), r = (int)alphaReference.x;', cg)

    def test_the_variant_without_the_test_is_still_found_and_made(self):
        source = alpha_tested('a >= r')
        self.assertTrue(translate.has_alpha_test(source))
        self.assertNotIn('discard', translate.translate(source, alpha_test=False).cg)


# The end of the generator's transforming vertex programs (the guest viewport, the widescreen scale, the depth).
SCREEN_TAIL = ('\tfloat sx = clip.x * screenView.z * 0.5 + clip.w * (screenView.x + screenView.z * 0.5);\n'
               '\tfloat sy = -clip.y * screenView.w * 0.5 + clip.w * (screenView.y + screenView.w * 0.5);\n'
               '\tfloat cx = sx * screen.x - clip.w;\n'
               '\tfloat cy = clip.w - sy * screen.y;\n'
               '\t// a comment between\n'
               '\tfloat zr = reverse.z != 0 ? reverse.x * clip.w + reverse.y : clip.w - clip.z;\n'
               '\tfloat z = clip.w * (1 - depthRange.y) + (depthRange.y - depthRange.x) * zr + reverse.w * clip.w;\n'
               '\to.pos = float4(cx * screen.z + screen.w * clip.w, cy, z, clip.w);\n')


class ScreenTailTest(unittest.TestCase):
    ONE_LIGHT = '\to.d0 = lights[0].diffuse;\n'
    DIRECTIONAL_PAIR = ('\tfloat3 specular = lights[0].specular.rgb + lights[1].position.xyz;\n'
                        '\tspecular += lights[1].specular.rgb;\n')

    def program(self, rest=''):
        # the declaration of the array of lights is not one of the program's lights
        return 'cbuffer C { Light lights[8]; };\nV2P main(VIn i) {\n' + SCREEN_TAIL + rest + '\treturn o;\n}\n'

    def folded(self, rest=''):
        return translate.rule_screen_tail(self.program(rest))

    def numbers(self, cg):
        """The scale and the shift the folded program computes, for one viewport."""
        pair = re.search(r'float2 screenScale = float2\(([^;]*)\);\s*float2 screenShift = float2\(([^;]*)\);', cg)
        text = '%s, %s' % pair.groups() if pair else re.search(r'float4 screenTail = float4\(([^;]*)\);', cg).group(1)
        return eval('(%s)' % text, {'screen': Four((2 / 960, 2 / 544, 0.75, 0.125)),
                                    'screenView': Four((64.0, 32.0, 640.0, 480.0))})

    def test_x_and_y_are_one_multiply_add_with_uniform_coefficients(self):
        cg = self.folded(self.ONE_LIGHT)
        self.assertNotIn('float sx', cg)
        self.assertIn('o.pos = float4(clip.xy * screenScale + clip.w * screenShift, z, clip.w);', cg)
        # the depth stays exactly as written: a game's own vertex program computes it the same way, and two programs
        # drawing one surface must give it the same depth
        for line in SCREEN_TAIL.splitlines():
            if line.startswith(('\tfloat zr', '\tfloat z ')):
                self.assertIn(line + '\n', cg)

    def test_the_folded_position_is_the_same_point_in_either_packing(self):
        screen = (2 / 960, 2 / 544, 0.75, 0.125)
        view = (64.0, 32.0, 640.0, 480.0)
        clip = (13.5, -7.25, 3.0, 11.0)
        sx = clip[0] * view[2] * 0.5 + clip[3] * (view[0] + view[2] * 0.5)
        sy = -clip[1] * view[3] * 0.5 + clip[3] * (view[1] + view[3] * 0.5)
        cx, cy = sx * screen[0] - clip[3], clip[3] - sy * screen[1]
        for rest in ('', self.DIRECTIONAL_PAIR):
            a, b, c, d = self.numbers(self.folded(rest))
            self.assertAlmostEqual(clip[0] * a + clip[3] * c, cx * screen[2] + screen[3] * clip[3], delta=1e-9)
            self.assertAlmostEqual(clip[1] * b + clip[3] * d, cy, delta=1e-9)

    def test_a_program_of_two_lights_or_more_packs_them_in_one_where_that_is_cheaper(self):
        self.assertIn('float4 screenTail', self.folded(self.DIRECTIONAL_PAIR))
        for rest in ('', self.ONE_LIGHT,
                     self.DIRECTIONAL_PAIR.replace('.specular', '.diffuse'),   # no specular
                     self.DIRECTIONAL_PAIR + '\to.d1 = lights[0].position;\n'):   # the first light is a point light
            self.assertIn('float2 screenScale', self.folded(rest), rest)

    def test_a_program_that_uses_the_parts_elsewhere_stays(self):
        source = self.program('\to.t0 = float2(cx, cy);\n')
        self.assertEqual(translate.rule_screen_tail(source), source)

    def test_translate_folds_it_except_in_the_reference(self):
        source = ('cbuffer C : register(b0) { float4 screen; float4 screenView; float4 depthRange; float4 reverse; };\n'
                  'struct V2P { float4 pos : SV_Position; };\n'
                  'V2P main(float4 p : ATTR0) {\n\tV2P o;\n\tfloat4 clip = p;\n' + SCREEN_TAIL + '\treturn o;\n}\n')
        self.assertNotIn('float sx', translate.translate(source).cg)
        self.assertIn('float sx', translate.translate(source, reference=True).cg)


# The end of a game vertex program: window coordinates in r12 to the target's clip space.
PROGRAM_TAIL = ('\tfloat w = r12.w;\n'
                '\tfloat2 ndc = float2(r12.x * screen.x - 1 + depthRange.z, 1 - r12.y * screen.y - depthRange.w);\n'
                '\t// the depth\n'
                '\tfloat zr = (1 - r12.z) * w;\n'
                '\to.pos = float4((ndc.x * screen.z + screen.w) * w, ndc.y * w, zr + reverse.w * w, w);\n')


class ProgramTailTest(unittest.TestCase):
    def folded(self, rest=''):
        return translate.rule_screen_tail('V2P main(VIn i) {\n' + PROGRAM_TAIL + rest + '\treturn o;\n}\n')

    def test_x_and_y_are_a_multiply_add_of_the_window_position(self):
        cg = self.folded()
        self.assertNotIn('ndc', cg)
        self.assertIn('o.pos = float4((r12.xy * screenScale + screenShift) * w, zr + reverse.w * w, w);', cg)
        self.assertIn('\tfloat zr = (1 - r12.z) * w;\n', cg)

    def test_the_folded_position_is_the_same_point(self):
        cg = self.folded()
        names = {'screen': Four((2 / 960, 2 / 544, 0.75, 0.125)), 'depthRange': Four((0, 1, 1 / 960, 1 / 544))}
        scale = eval('(%s)' % re.search(r'float2 screenScale = float2\(([^;]*)\);', cg).group(1), names)
        shift = eval('(%s)' % re.search(r'float2 screenShift = float2\(([^;]*)\);', cg).group(1), names)
        screen, edges = names['screen'], names['depthRange']
        for x, y in ((0.0, 0.0), (320.5, 240.5), (-100.0, 900.0)):
            ndc = (x * screen.x - 1 + edges.z, 1 - y * screen.y - edges.w)
            self.assertAlmostEqual(x * scale[0] + shift[0], ndc[0] * screen.z + screen.w, delta=1e-12)
            self.assertAlmostEqual(y * scale[1] + shift[1], ndc[1], delta=1e-12)

    def test_a_program_that_reads_ndc_elsewhere_stays(self):
        source = 'V2P main(VIn i) {\n' + PROGRAM_TAIL + '\to.t0 = ndc;\n\treturn o;\n}\n'
        self.assertEqual(translate.rule_screen_tail(source), source)


class Four:
    """A float4 uniform by the names of its parts."""
    def __init__(self, values):
        self.x, self.y, self.z, self.w = values


class F32(float):
    """A float32 whose operations round as one, with the infinities of a division by zero."""
    def __new__(cls, value):
        try:
            return float.__new__(cls, f32(value))
        except OverflowError:
            return float.__new__(cls, float('inf') if value > 0 else float('-inf'))

    def __neg__(self):
        return F32(-float(self))

    def __add__(self, other):
        return F32(float(self) + float(other))

    def __sub__(self, other):
        return F32(float(self) - float(other))

    def __mul__(self, other):
        return F32(float(self) * float(other))

    def __truediv__(self, other):
        return F32(float(self) / float(other) if float(other) else float('inf') * (1 if float(self) >= 0 else -1))

    def __rtruediv__(self, other):
        return F32(other) / self


def saturated(value):
    return F32(min(max(float(value), 0.0), 1.0))   # max() keeps its first argument against a NaN


LINEAR_FOG = 'saturate((alphaReference.z - i.fog) / (alphaReference.z - alphaReference.y))'


class TagDepthTest(unittest.TestCase):
    """The painted tags lie on their wall: their program puts them a thousandth nearer (rule_tag_depth)."""
    HEAD = ('cbuffer C : register(b0) { float4 screen; float4 screenView; float4 depthRange; float4 reverse; '
            'float4 c[192]; };\n'
            'float4 Constant(int index) { return (index < 0 || index > 191) ? float4(0,0,0,0) : c[index]; }\n'
            'struct V2P { float4 pos : SV_Position; };\n'
            'V2P main(float4 p : ATTR0) {\n\tV2P o;\n\tint a0 = (int)floor(p.w);\n')

    def program(self, row):
        return self.HEAD + '\tfloat4 r12 = p + Constant(%d + a0);\n' % row + PROGRAM_TAIL + '\treturn o;\n}\n'

    def test_the_tags_program_is_nearer_with_and_without_the_cost_rules(self):
        for reference in (False, True):
            cg = translate.translate(self.program(118), reference=reference).cg
            self.assertEqual(cg.count('zr * 1.001 + reverse.w * w'), 1)
            self.assertNotIn('zr + reverse.w * w', cg)

    def test_every_other_program_keeps_its_depth(self):
        for row in (107, 108, 110):
            cg = translate.translate(self.program(row)).cg
            self.assertIn('zr + reverse.w * w', cg)
            self.assertNotIn('1.001', cg)

    def test_a_tags_program_with_another_end_is_refused(self):
        source = self.program(118).replace('zr + reverse.w * w', 'zr')
        with self.assertRaises(translate.TranslateError):
            translate.translate(source)


class FogTest(unittest.TestCase):
    SOURCE = ('cbuffer C : register(b1) { float4 alphaReference; };\n'
              'float4 main(float fog : TEXCOORD4) : SV_Target {\n'
              '\tfloat fogFactor = saturate((alphaReference.z - i.fog) / (alphaReference.z - alphaReference.y));\n'
              '\treturn float4(fogFactor, 0, 0, 1);\n}\n')

    def emitted(self):
        """The fog factor of the translated program as a function of (fog, start, end): alphaReference.y and .z."""
        cg = translate.translate(self.SOURCE).cg
        scale = re.search(r'float fogScale = ([^\n]*);\n', cg).group(1)
        factor = re.search(r'float fogFactor = ([^\n]*);\n', cg).group(1)

        def python(text):
            text = text.replace('alphaReference.z', 'z').replace('alphaReference.y', 'y').replace('i.fog', 'fog')
            text = re.sub(r'\b(\d+\.\d+|\d+)\b', r'F32(\1)', text)
            return compile(text.replace('saturate(', 'saturated('), 'fog', 'eval')
        scale, factor = python(scale), python(factor)

        def fog_factor(fog, start, end):
            names = {'F32': F32, 'saturated': saturated, 'min': lambda a, b: F32(min(float(a), float(b))),
                     'fog': F32(fog), 'y': F32(start), 'z': F32(end)}
            names['fogScale'] = eval(scale, names)
            return float(eval(factor, names))
        return fog_factor

    def test_it_is_one_multiply_add_of_the_fog_distance(self):
        cg = translate.translate(self.SOURCE).cg
        self.assertIn('float fogFactor = saturate(i.fog * -fogScale + alphaReference.z * fogScale);', cg)
        self.assertNotIn(LINEAR_FOG, cg)

    def test_it_is_within_a_colour_step_of_the_division(self):
        factor = self.emitted()
        for start, end in ((0, 1), (1, 1000), (500, 100), (-50, 50), (9000, 10000), (0.25, 0.5), (3, 3.001)):
            for n in range(-20, 121):
                fog = start + (end - start) * n / 100
                exact = min(max((f32(end) - f32(fog)) / (f32(end) - f32(start)), 0.0), 1.0)
                self.assertAlmostEqual(factor(fog, start, end), exact, delta=1 / 255, msg=(start, end, fog))

    def test_a_start_equal_to_its_end_is_a_step_as_the_division_by_zero_made_it(self):
        factor = self.emitted()
        for end in (0, 1, 100, -3.5):
            for fog in (end - 10, end - 1 / 64, end + 1 / 64, end + 1000):
                self.assertEqual(factor(fog, end, end), 1.0 if fog < end else 0.0, (end, fog))
            self.assertEqual(factor(end, end, end), 0.0)

    def test_a_halved_program_keeps_the_scale_in_floats(self):
        source = ('cbuffer C : register(b1) { float4 textureScale[4]; float4 alphaReference; };\n'
                  + pixel_program(REGISTERS + '\tfloat fogFactor = ' + LINEAR_FOG + ';\n'
                                  + '\tfloat4 result = v0 * fogFactor;\n\treturn result;\n'))
        cg = translate.translate(source, half=True).cg
        self.assertIn('float fogScale = min(1 / (alphaReference.z - alphaReference.y), 18446744073709551616.0);', cg)
        self.assertIn('half fogFactor = saturate(i.fog * -fogScale + alphaReference.z * fogScale);', cg)

    def test_a_program_with_blur_taps_keeps_the_division_and_compares_in_floats(self):
        # its secondary program takes none of this, so both rules would only add instructions for every pixel
        source = ('cbuffer C : register(b1) { float4 textureScale[4]; float4 alphaReference; };\n'
                  'SamplerState s0 : register(s0);\nTexture2D texture0 : register(t0);\n'
                  'float4 Fetch0(float2 uv) {\n\tfloat2 step = textureScale[0].zw;\n'
                  '\tfloat4 sum = texture0.Sample(s0, uv);\n\tif (step.x == 0) return sum;\n'
                  '\tsum += texture0.SampleLevel(s0, uv + step, 0);\n\treturn sum / 2;\n}\n'
                  + pixel_program(REGISTERS + '\tfloat fogFactor = ' + LINEAR_FOG + ';\n'
                                  '\tfloat4 result = Fetch0((i.t0).xy) * fogFactor;\n' + alpha_block('a > r')
                                  + '\treturn result;\n'))
        self.assertTrue(translate.has_blur(source))
        cg = translate.translate(source, half=True).cg
        self.assertIn(LINEAR_FOG, cg)
        self.assertIn('float bound = (alphaReference.x + 0.5) / 255 * 0.999998;', cg)
        cg = translate.translate(source, half=True, blur=False).cg
        self.assertIn('fogScale', cg)
        self.assertIn('half bound = max(', cg)

    def test_the_reference_keeps_the_division(self):
        self.assertIn(LINEAR_FOG, translate.translate(self.SOURCE, reference=True).cg)


def stage(colour, alpha, target='current'):
    """One texture stage as the stage path writes it."""
    return ('\t{\n\t\tfloat4 colour = %s;\n\t\tfloat4 alpha = %s;\n'
            '\t\t%s = saturate(float4(colour.rgb, alpha.a));\n\t}\n' % (colour, alpha, target))


STAGES_HEAD = '\tfloat4 current = v0, temporary = 0;\n'
PASSED = stage('current', 'current')
MODULATE = stage('t0 * current', 't0 * current')


class RepeatedSaturateTest(unittest.TestCase):
    def test_a_pass_through_after_a_saturating_stage_is_dropped(self):
        source = STAGES_HEAD + MODULATE + PASSED + PASSED + '\tfloat4 result = current;\n'
        self.assertEqual(translate.rule_drop_repeated_saturate(source),
                         STAGES_HEAD + MODULATE + '\tfloat4 result = current;\n')

    def test_the_first_saturation_of_a_chain_stays(self):
        self.assertEqual(translate.rule_drop_repeated_saturate(STAGES_HEAD + PASSED + PASSED), STAGES_HEAD + PASSED)

    def test_a_write_of_temporary_does_not_saturate_current(self):
        source = STAGES_HEAD + stage('t0', 't0', 'temporary') + PASSED
        self.assertEqual(translate.rule_drop_repeated_saturate(source), source)

    def test_a_stage_that_computes_something_is_kept(self):
        for block in (stage('current', 't0'), stage('temporary', 'current'), stage('current', 'current', 'temporary')):
            source = STAGES_HEAD + MODULATE + block
            self.assertEqual(translate.rule_drop_repeated_saturate(source), source)

    def test_translate_drops_it_except_in_the_reference(self):
        source = ('float4 main(float4 v0 : COLOR0) : SV_Target {\n' + STAGES_HEAD
                  + stage('v0 * v0', 'v0') + PASSED + '\treturn current;\n}\n')
        self.assertEqual(translate.translate(source).cg.count('current = saturate('), 1)
        self.assertEqual(translate.translate(source, reference=True).cg.count('current = saturate('), 2)


RECIPROCAL = ('float Inverse(float v) {\n'
              '\tfloat q = v == 0 ? 100.0 : 1.0 / v;\n'
              '\treturn q > 0 ? clamp(q, 0.5, 100.0) : clamp(q, -100.0, -0.5);\n'
              '}\n')


class ParallelVertexTest(unittest.TestCase):
    def test_the_clamped_reciprocal_selects_between_locals(self):
        self.assertEqual(squeeze(translate.rule_parallel_vertex(RECIPROCAL)),
                         'float Inverse(float v) { float inverse = 1.0 / v; float q = v == 0 ? 100.0 : inverse; '
                         'float above = clamp(q, 0.5, 100.0); float below = clamp(q, -100.0, -0.5); '
                         'return q > 0 ? above : below; }')

    def test_the_attenuation_selects_a_quotient_computed_first(self):
        cg = translate.rule_parallel_vertex(
            '\t\tfloat atten = dist > lamps[2].reach.w ? 0 : 1.0 / max(dot(k, float3(1, dist, dist * dist)), 1e-6);\n')
        self.assertEqual(cg, '\t\tfloat falloff = 1.0 / max(dot(k, float3(1, dist, dist * dist)), 1e-6);\n'
                             '\t\tfloat atten = dist > lamps[2].reach.w ? 0 : falloff;\n')

    def test_the_specular_term_is_summed_first_and_selected(self):
        cg = translate.rule_parallel_vertex('\t\tif (nl > 0) specular += atten * tint * pow(x, 4);\n')
        self.assertEqual(cg, '\t\tfloat3 litSpecular = specular + (atten * tint * pow(x, 4));\n'
                             '\t\tspecular = nl > 0 ? litSpecular : specular;\n')

    def test_the_edge_shift_is_assigned_under_ifs(self):
        cg = translate.rule_parallel_vertex(
            '\tfloat2 ndc = float2(v0.x * 2 - 1 + (v0.x <= 0 ? 0 : depthRange.z), '
            '1 - v0.y * 2 - (v0.y <= 0 ? 0 : depthRange.w));\n')
        self.assertEqual(cg, '\tfloat shiftX = depthRange.z, shiftY = depthRange.w;\n'
                             '\tif (v0.x <= 0) shiftX = 0;\n'
                             '\tif (v0.y <= 0) shiftY = 0;\n'
                             '\tfloat2 ndc = float2(v0.x * 2 - 1 + shiftX, 1 - v0.y * 2 - shiftY);\n')

    def test_a_reference_translation_keeps_the_ternaries(self):
        source = RECIPROCAL + 'float4 main(float4 p : ATTR0) : SV_Position { return p * Inverse(p.w); }\n'
        self.assertIn('return q > 0 ? clamp', translate.translate(source, reference=True).cg)
        self.assertIn('return q > 0 ? above : below;', translate.translate(source).cg)


class PlainReadTest(unittest.TestCase):
    def test_a_plain_read_takes_the_coordinate_as_it_is(self):
        self.assertEqual(translate.rule_plain_reads('t1 = Fetch1((i.t1).xy * textureScale[1].xy);'),
                         't1 = Fetch1((i.t1).xy);')

    def test_a_projected_read_keeps_its_arithmetic(self):
        source = 't0 = Fetch0((i.t0).xy / (i.t0).w * textureScale[0].xy);'
        self.assertEqual(translate.rule_plain_reads(source), source)
        self.assertFalse(translate.has_plain_read(source))

    def test_a_read_of_another_coordinate_keeps_its_scale(self):
        source = 't2 = Fetch2((offset).xy * textureScale[2].xy);'
        self.assertEqual(translate.rule_plain_reads(source), source)


def pixel_program(body):
    """A pixel program in the shape of the generator's: the eight inputs, and `body` in main."""
    return ('struct V2P {\n'
            '\tfloat4 pos : SV_Position;\n'
            '\tfloat4 d0 : COLOR0;\n\tfloat4 d1 : COLOR1;\n'
            '\tfloat4 t0 : TEXCOORD0;\n\tfloat4 t1 : TEXCOORD1;\n\tfloat4 t2 : TEXCOORD2;\n\tfloat4 t3 : TEXCOORD3;\n'
            '\tfloat fog : TEXCOORD4;\n};\n'
            'float4 main(V2P i) : SV_Target {\n' + body + '}\n')


def members_of(cg):
    """The declarations of struct V2P in cg, one string each."""
    body = cg.split('struct V2P {', 1)[1].split('}', 1)[0]
    return [' '.join(line.split()) for line in body.split(';') if line.strip()]


class PixelInputsTest(unittest.TestCase):
    def word_of(self, body):
        return translate.pixel_inputs(pixel_program(body))

    def test_a_program_declares_only_what_it_reads_at_the_width_it_reads(self):
        cg, word = translate.rule_pixel_inputs(pixel_program('\treturn f((i.t0).xy) + i.d0;\n'))
        self.assertEqual(word, 0x201)
        self.assertEqual(members_of(cg), ['float4 pos : SV_Position', 'float4 d0 : COLOR0', 'float2 t0 : TEXCOORD0'])

    def test_the_width_is_the_highest_component_any_use_reads(self):
        for body, width in (('\treturn i.t1.xyz.xxxx;\n', 3), ('\treturn f(i.t1);\n', 4),
                            ('\treturn i.t1.w;\n', 4), ('\treturn i.t1.y;\n', 2), ('\treturn i.t1.x;\n', 2),
                            ('\treturn i.t1.rg.xyxy;\n', 2), ('\treturn i.t1.a;\n', 4)):
            self.assertEqual(translate.texcoord_width(self.word_of(body), 1), width, body)

    def test_the_projective_read_reads_four_components(self):
        body = '\treturn Fetch0((i.t0).xy / (i.t0).w * textureScale[0].xy);\n'
        self.assertEqual(self.word_of(body), 0x003)

    def test_two_uses_of_one_input_take_the_wider(self):
        self.assertEqual(self.word_of('\treturn i.t0.x + i.t0.xyz.x;\n'), 0x002)

    def test_the_fog_and_the_colours_set_their_bits(self):
        self.assertEqual(self.word_of('\treturn i.d1 * i.fog;\n'),
                         translate.FOG_OUTPUT | translate.COLOR1_OUTPUT)
        self.assertEqual(self.word_of('\treturn saturate(i.fog) + (i.fog);\n'), translate.FOG_OUTPUT)

    def test_an_input_named_in_a_comment_is_not_read(self):
        self.assertEqual(self.word_of('\t// i.t3 is not read\n\treturn /* i.t2 */ i.d0;\n'), translate.COLOR0_OUTPUT)

    def test_the_position_is_always_declared(self):
        cg, word = translate.rule_pixel_inputs(pixel_program('\treturn 1;\n'))
        self.assertEqual((word, members_of(cg)), (0, ['float4 pos : SV_Position']))

    def test_a_swizzle_after_a_call_leaves_the_input_whole(self):
        # `f(i.t0).x` swizzles the call's result, not the input
        for body in ('\treturn f(i.t0).x;\n', '\treturn (offset + i.t0).x;\n'):
            self.assertEqual(self.word_of(body), 0x003, body)

    def test_a_use_that_cannot_be_classed_reads_the_input_whole(self):
        self.assertEqual(self.word_of('\treturn i.t0[index];\n'), 0x003)

    def test_the_struct_passed_whole_reads_everything(self):
        for body in ('\treturn Shade(i);\n', '\tV2P k = i;\n\treturn k.d0;\n', '\treturn i.unknown;\n'):
            source = pixel_program(body)
            cg, word = translate.rule_pixel_inputs(source)
            self.assertEqual(word, translate.ALL_OUTPUTS, body)
            self.assertEqual(members_of(cg), members_of(source), body)

    def test_a_program_without_the_struct_of_the_generator_reads_everything(self):
        source = 'float4 main(float4 tint : COLOR0, float2 at : TEXCOORD0) : SV_Target { return tint; }\n'
        self.assertEqual(translate.pixel_inputs(source), translate.ALL_OUTPUTS)
        self.assertEqual(translate.rule_pixel_inputs(source)[0], source)

    def test_a_texture_coordinate_of_another_name_is_counted_by_its_semantic(self):
        source = ('struct V2P { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n'
                  'float4 main(V2P i) : SV_Target { return t.Sample(s, i.uv + k); }\n')
        cg, word = translate.rule_pixel_inputs(source)
        self.assertEqual(word, 0x001)
        self.assertEqual(members_of(cg), ['float4 pos : SV_Position', 'float2 uv : TEXCOORD0'])

    def test_a_use_wider_than_the_declaration_is_refused(self):
        source = ('struct V2P { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n'
                  'float4 main(V2P i) : SV_Target { return i.uv.z; }\n')
        with self.assertRaisesRegex(translate.TranslateError, 'uv'):
            translate.rule_pixel_inputs(source)

    def test_translate_returns_the_word_and_narrows_every_variant_and_the_reference(self):
        source = ('cbuffer C : register(b1) { float4 textureScale[4]; float4 alphaReference; };\n'
                  'SamplerState ps : register(s0);\nTexture2D paint : register(t0);\n'
                  + pixel_program('\tfloat4 result = paint.Sample(ps, (i.t0).xy * textureScale[0].xy);\n'
                                  '\t{\n\t\tint a = (int)round(saturate(result.a) * 255), r = (int)alphaReference.x;\n'
                                  '\t\tif (!(a > r)) discard;\n\t}\n\treturn result;\n'))
        for options in ({}, {'blur': False}, {'alpha_test': False}, {'scale': False}, {'reference': True}):
            result = translate.translate(source, **options)
            self.assertEqual(result.outputs, 0x001, options)
            self.assertIn('float2 t0 : TEXCOORD0;', result.cg)
            self.assertNotIn('d0', result.cg)

    def test_a_vertex_program_writes_everything(self):
        self.assertEqual(translate.translate(VERTEX).outputs, translate.ALL_OUTPUTS)


class CloseOutputsTest(unittest.TestCase):
    def test_the_widths_of_a_word(self):
        word = translate.with_texcoord_width(translate.with_texcoord_width(0, 0, 2), 3, 4)
        self.assertEqual(word, 0x0C1)
        self.assertEqual([translate.texcoord_width(word, n) for n in range(4)], [2, 0, 0, 4])
        self.assertEqual(translate.with_texcoord_width(word, 3, 0), 0x001)

    def test_the_texture_coordinates_below_the_highest_read_are_written_at_two(self):
        self.assertEqual(translate.close_outputs(0x201), 0x201)
        self.assertEqual(translate.close_outputs(0x030), 0x035)

    def test_the_fog_coordinate_is_texcoord4_so_all_four_are_written(self):
        self.assertEqual(translate.close_outputs(0x101), 0x155)
        self.assertEqual(translate.close_outputs(translate.ALL_OUTPUTS), translate.ALL_OUTPUTS)


def vertex_program(body):
    """A vertex program in the shape of the generator's: the eight outputs, the position, then `body`."""
    return ('struct V2P {\n'
            '\tfloat4 pos : SV_Position;\n'
            '\tfloat4 d0 : COLOR0;\n\tfloat4 d1 : COLOR1;\n'
            '\tfloat4 t0 : TEXCOORD0;\n\tfloat4 t1 : TEXCOORD1;\n\tfloat4 t2 : TEXCOORD2;\n\tfloat4 t3 : TEXCOORD3;\n'
            '\tfloat fog : TEXCOORD4;\n};\n'
            'struct VIn { float4 a0 : ATTR0; float4 a9 : ATTR9; };\n'
            'V2P main(VIn i) {\n\tV2P o;\n\to.pos = i.a0;\n' + body + '\treturn o;\n}\n')


WRITES = ('\to.d0 = i.a9;\n\to.d1 = i.a9.wzyx;\n\to.fog = i.a9.w;\n'
          '\to.t0 = oT0; o.t1 = oT1; o.t2 = oT2; o.t3 = oT3;\n')


class VertexOutputsTest(unittest.TestCase):
    def trimmed(self, word, body=WRITES):
        return translate.rule_vertex_outputs(vertex_program(body), word)

    def test_only_the_outputs_of_the_word_are_declared_and_written(self):
        cg = self.trimmed(0x605)
        self.assertEqual(members_of(cg), ['float4 pos : SV_Position', 'float4 d0 : COLOR0', 'float4 d1 : COLOR1',
                                          'float2 t0 : TEXCOORD0', 'float2 t1 : TEXCOORD1'])
        self.assertIn('o.pos = i.a0;', cg)
        self.assertIn('o.d0 = i.a9;', cg)
        self.assertIn('o.t0 = (oT0).xy; o.t1 = (oT1).xy;', cg)
        for gone in ('o.fog', 'o.t2', 'o.t3'):
            self.assertNotIn(gone, cg)

    def test_the_word_is_closed_first(self):
        cg = self.trimmed(0x030)
        self.assertEqual(members_of(cg), ['float4 pos : SV_Position', 'float2 t0 : TEXCOORD0',
                                          'float2 t1 : TEXCOORD1', 'float4 t2 : TEXCOORD2'])
        self.assertIn('o.t0 = (oT0).xy; o.t1 = (oT1).xy; o.t2 = oT2;', cg)

    def test_the_fog_keeps_all_four_texture_coordinates(self):
        cg = self.trimmed(translate.FOG_OUTPUT)
        self.assertEqual(members_of(cg), ['float4 pos : SV_Position', 'float2 t0 : TEXCOORD0',
                                          'float2 t1 : TEXCOORD1', 'float2 t2 : TEXCOORD2',
                                          'float2 t3 : TEXCOORD3', 'float fog : TEXCOORD4'])
        self.assertIn('o.fog = i.a9.w;', cg)

    def test_a_colour_the_word_does_not_hold_is_not_written(self):
        cg = self.trimmed(translate.COLOR0_OUTPUT)
        self.assertEqual(members_of(cg), ['float4 pos : SV_Position', 'float4 d0 : COLOR0'])
        self.assertNotIn('o.d1', cg)

    def test_a_narrowed_write_keeps_its_expression_inside_parentheses(self):
        cg = self.trimmed(0x002, '\to.t0 = float4(saturate(i.a9.xy + (1, 2)), 0, 1);\n')
        self.assertIn('o.t0 = (float4(saturate(i.a9.xy + (1, 2)), 0, 1)).xyz;', cg)

    def test_a_comment_is_not_a_use(self):
        cg = self.trimmed(0x001, '\t// o.t2 = x\n\to.t0 = oT0; /* then o.t1.x */\n')
        self.assertIn('o.t0 = (oT0).xy; /* then o.t1.x */', cg)
        self.assertIn('// o.t2 = x', cg)

    def test_any_other_use_of_an_output_that_changes_is_refused(self):
        for body in ('\to.t0.xy = oT0.xy;\n', '\tx = o.t1;\n', '\to.t2 += oT0;\n', '\tif (x) o.t2 = oT0;\n',
                     '\to.t2[0] = 1;\n', '\to.t0 = o.t1 = oT0;\n'):
            with self.assertRaisesRegex(translate.TranslateError, 't[012]', msg=body):
                self.trimmed(0x201, body)

    def test_a_use_of_an_output_that_stays_as_it_is_is_left_alone(self):
        cg = self.trimmed(0x605, '\to.d0 = oD0;\n\to.d0.a = 1;\n\to.d1 = o.d0;\n')
        self.assertIn('o.d0.a = 1;', cg)

    def test_the_whole_word_leaves_the_text_as_it_is(self):
        source = vertex_program(WRITES)
        self.assertEqual(translate.rule_vertex_outputs(source, translate.ALL_OUTPUTS), source)

    def test_a_program_without_the_struct_of_the_generator_cannot_be_trimmed(self):
        with self.assertRaises(translate.TranslateError):
            translate.rule_vertex_outputs(VERTEX, 0x201)

    def test_translate_writes_the_closed_word(self):
        source = vertex_program(WRITES.replace('oT', 'i.a'))
        result = translate.translate(source, outputs=0x030)
        self.assertEqual(result.outputs, 0x035)
        self.assertIn('o.t1 = (i.a1).xy;', result.cg)
        self.assertEqual(translate.translate(source).outputs, translate.ALL_OUTPUTS)

    def test_translate_refuses_a_word_for_a_pixel_program(self):
        with self.assertRaises(translate.TranslateError):
            translate.translate(pixel_program('\treturn i.d0;\n'), outputs=0x605)


HALF_HEAD = ('struct V2P {\n'
             '\tfloat4 pos : WPOS;\n\tfloat4 d0 : COLOR0;\n\tfloat4 d1 : COLOR1;\n'
             '\tfloat4 t0 : TEXCOORD0;\n\tfloat2 t1 : TEXCOORD1;\n\tfloat fog : TEXCOORD4;\n};\n\n'
             'uniform float4 constant0[8] : BUFFER[0];\nuniform float4 fogColor : BUFFER[0];\n'
             'uniform float4 textureFactor : BUFFER[0];\nuniform float4 alphaReference : BUFFER[0];\n'
             'uniform float4 textureScale[4] : BUFFER[0];\nuniform float4 bumpMatrix[4] : BUFFER[0];\n\n'
             'uniform sampler2D texture0 : TEXUNIT0;\n'
             'float4 Fetch0(float2 uv) { return tex2D(texture0, uv); }\n'
             'uniform sampler2D texture1 : TEXUNIT1;\n'
             'float4 Fetch1(float2 uv) { return tex2D(texture1, uv); }\n')


REGISTERS = '\tfloat4 zero = 0, v0 = i.d0, v1 = i.d1;\n'   # how the generator's main begins


def half_program(body, head=HALF_HEAD):
    """A translated pixel program (Cg) in the shape the other rules leave: the inputs, the constants, the reads, and
    in main the generator's registers and `body`."""
    return head + 'float4 main(V2P i) : COLOR0 {\n' + REGISTERS + body + '}\n'


class HalfPrecisionTest(unittest.TestCase):
    def halved(self, body, head=HALF_HEAD):
        return translate.rule_half_precision(half_program(body, head))

    def test_the_colours_come_in_as_halves_and_the_coordinates_stay_floats(self):
        cg = self.halved('\treturn i.d0;\n')
        self.assertEqual(members_of(cg), ['float4 pos : WPOS', 'half4 d0 : COLOR0', 'half4 d1 : COLOR1',
                                          'float4 t0 : TEXCOORD0', 'float2 t1 : TEXCOORD1', 'float fog : TEXCOORD4'])

    def test_the_constants_keep_their_rows(self):
        # the block's layout is the processor's too (block_layout): a half4 member would take half a row
        cg = self.halved('\treturn i.d0;\n')
        for line in HALF_HEAD.split('\n'):
            if line.startswith('uniform'):
                self.assertIn(line + '\n', cg)

    def test_a_read_returns_halves_from_a_float_coordinate(self):
        cg = self.halved('\treturn Fetch0((i.t0).xy);\n')
        self.assertIn('half4 Fetch0(float2 uv) { return tex2D(texture0, uv); }\n', cg)
        self.assertIn('half4 Fetch1(float2 uv) { return tex2D(texture1, uv); }\n', cg)

    def test_main_computes_and_returns_halves(self):
        cg = self.halved('\tfloat4 t0 = float4(1, 1, 1, 1);\n'
                         '\tfloat3 cab = t0.rgb * v0.rgb;\n\tfloat aab = t0.a;\n'
                         '\treturn float4(cab, aab);\n')
        self.assertIn('half4 main(V2P i) : COLOR0 {\n'
                      '\thalf4 zero = 0, v0 = i.d0, v1 = i.d1;\n\thalf4 t0 = half4(1, 1, 1, 1);\n'
                      '\thalf3 cab = t0.rgb * v0.rgb;\n\thalf aab = t0.a;\n\treturn half4(cab, aab);\n', cg)

    def test_the_coordinate_of_a_read_keeps_its_float_arithmetic(self):
        for read in ('Fetch0((i.t0).xy / (i.t0).w * textureScale[0].xy)',
                     'Fetch1((float3(i.t1.xy + offset1, 0, 0)).xy * textureScale[1].xy)',
                     'tex2D(texture1, ((i.t0).xyz).xy)', 'texCUBE(texture1, (i.t0).xyz)'):
            cg = self.halved('\tfloat4 t1 = float4(1, 1, 1, 1);\n\tt1 = %s;\n\treturn t1;\n' % read)
            self.assertIn('\thalf4 t1 = half4(1, 1, 1, 1);\n\tt1 = %s;\n\treturn t1;\n' % read, cg, read)

    def test_the_offset_of_a_bumped_read_stays_a_float(self):
        offset = ('\tfloat2 offset1 = float2(dot(bumpMatrix[1].xy, t0.bg * 2 - 1), '
                  'dot(bumpMatrix[1].zw, t0.bg * 2 - 1));\n')
        cg = self.halved('\tfloat4 t0 = Fetch0((i.t0).xy);\n' + offset + '\treturn t0;\n')
        self.assertIn('\thalf4 t0 = Fetch0((i.t0).xy);\n' + offset, cg)

    def test_the_fog_factor_is_computed_from_floats(self):
        # the fog input is a distance: beyond a half's range and precision
        for factor in ('saturate(i.fog)', 'saturate((alphaReference.z - i.fog) / (alphaReference.z - alphaReference.y))',
                       'saturate(exp(-pow(i.fog * alphaReference.w, 2)))'):
            cg = self.halved('\tfloat fogFactor = %s;\n\treturn fogFactor;\n' % factor)
            self.assertIn('\thalf fogFactor = %s;\n' % factor, cg, factor)

    def test_a_colour_constant_is_made_a_half_where_main_uses_it(self):
        # float and half operands in one expression make it a float one, or (lerp) one the compiler refuses
        cg = self.halved('\tfloat4 r0 = constant0[1] * i.d0 + textureFactor;\n'
                         '\tr0.rgb = lerp(fogColor.rgb, r0.rgb, textureFactor.a);\n\treturn r0;\n')
        self.assertIn('\thalf4 r0 = half4(constant0[1]) * i.d0 + half4(textureFactor);\n'
                      '\tr0.rgb = lerp(half4(fogColor).rgb, r0.rgb, half4(textureFactor).a);\n', cg)

    def test_the_alpha_test_reads_its_reference_as_it_is(self):
        test = '\t\tfloat y = saturate(result.a) * 255 + 0.5, r = alphaReference.x;\n\t\tif (y < r + 1) discard;\n'
        cg = self.halved('\tfloat4 result = i.d0;\n\t{\n' + test + '\t}\n\treturn result;\n')
        self.assertIn('\t\thalf y = saturate(result.a) * 255 + 0.5, r = alphaReference.x;\n'
                      '\t\tif (y < r + 1) discard;\n', cg)

    def test_the_taps_of_a_blurred_read_stay_floats_and_their_sum_is_a_half(self):
        blur = ('float4 Fetch0(float2 uv) {\n\tfloat2 step = textureScale[0].zw;\n'
                '\tfloat4 sum = tex2D(texture0, uv);\n'
                '\tfor (int k = 0; k < 4; k++) {\n\t\tfloat a = k * 1.5, b = a + 0.7;\n'
                '\t\tsum += tex2Dlod(texture0, float4(uv + float2(cos(a), sin(a)) * step * 1.5, 0, 0)) * 2;\n'
                '\t}\n\treturn sum / 9;\n}\n')
        head = HALF_HEAD.replace('float4 Fetch0(float2 uv) { return tex2D(texture0, uv); }\n', blur)
        cg = self.halved('\treturn Fetch0((i.t0).xy);\n', head)
        self.assertIn(blur.replace('float4 Fetch0(', 'half4 Fetch0(').replace('float4 sum', 'half4 sum'), cg)

    def test_a_read_that_sets_the_alpha_makes_a_half(self):
        opaque = ('float4 FetchRaw0(float2 uv) { return tex2D(texture0, uv); }\n'
                  'float4 Fetch0(float2 uv) { return float4(FetchRaw0(uv).rgb, 1); }\n')
        head = HALF_HEAD.replace('float4 Fetch0(float2 uv) { return tex2D(texture0, uv); }\n', opaque)
        cg = self.halved('\treturn Fetch0((i.t0).xy);\n', head)
        self.assertIn('half4 FetchRaw0(float2 uv) { return tex2D(texture0, uv); }\n'
                      'half4 Fetch0(float2 uv) { return half4(FetchRaw0(uv).rgb, 1); }\n', cg)

    def test_a_function_of_another_kind_is_refused(self):
        # nothing says which of its values are colours: better no bank than a silent mix of precisions
        head = HALF_HEAD + 'float4 Shade(float4 colour) { return colour * 2; }\n'
        with self.assertRaisesRegex(translate.TranslateError, 'Shade'):
            self.halved('\treturn Shade(i.d0);\n', head)

    def test_a_read_at_a_colours_value_leaves_the_program_as_it_is(self):
        # the colour is the coordinate there: as a half it could land on the next texel of the table it looks up
        for read in ('Fetch1((float3(t0.ar, 0, 0)).xy * textureScale[1].xy)',
                     'Fetch1((float3(t0.gb, 0, 0)).xy * textureScale[1].xy)'):
            source = half_program('\tfloat4 t0 = Fetch0((i.t0).xy);\n\tfloat4 t1 = %s;\n\treturn t1;\n' % read)
            self.assertEqual(translate.rule_half_precision(source), source, read)

    def test_a_program_of_another_shape_is_left_as_it_is(self):
        # without the generator's registers a local may carry a coordinate, or the sum of many reads
        for source in ('struct V2P { float4 pos : WPOS; float2 uv : TEXCOORD0; };\nuniform sampler2D t : TEXUNIT0;\n'
                       'float4 main(V2P i) : COLOR0 {\n\tfloat2 uv = i.uv;\n\tfloat4 c = 0;\n'
                       '\tfor (int k = 0; k < 64; k++) c += tex2D(t, uv + k);\n\treturn c / 64;\n}\n',
                       'uniform sampler2D t : TEXUNIT0;\n'
                       'float4 main(float4 tint : COLOR0, float2 at : TEXCOORD0) : COLOR0 { return tint; }\n'):
            self.assertEqual(translate.rule_half_precision(source), source)

    def test_translate_halves_a_pixel_program_only_when_asked(self):
        source = ('cbuffer C : register(b1) { float4 textureScale[4]; float4 alphaReference; };\n'
                  'SamplerState ps : register(s0);\nTexture2D paint : register(t0);\n'
                  + pixel_program(REGISTERS +
                                  '\tfloat4 result = paint.Sample(ps, (i.t0).xy * textureScale[0].xy) * v0;\n'
                                  '\treturn result;\n'))
        self.assertNotIn('half', translate.translate(source).cg)
        cg = translate.translate(source, half=True).cg
        self.assertIn('half4 d0 : COLOR0;', cg)
        self.assertIn('float2 t0 : TEXCOORD0;', cg)
        self.assertIn('half4 result = tex2D(paint, (i.t0).xy * textureScale[0].xy) * v0;', cg)
        self.assertIn('half4 main(V2P i) : COLOR0', cg)

    def test_translate_leaves_a_vertex_program_in_floats(self):
        self.assertEqual(translate.translate(VERTEX, half=True).cg, translate.translate(VERTEX).cg)


if __name__ == '__main__':
    unittest.main()
