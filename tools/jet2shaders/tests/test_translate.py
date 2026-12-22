"""One test per translation rule of translate.py, on hand-written HLSL.

The inputs are written here by hand in the shape of the dialect (never copied from a generated or a game shader): AGENTS
rule 3 keeps game data out of the repository.
"""
import os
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
        cg = translate.rule_position_semantic('float4 pos : SV_Position;', 'vertex')
        self.assertEqual(cg, 'float4 pos : POSITION;')

    def test_position_of_a_fragment_input_is_WPOS(self):
        cg = translate.rule_position_semantic('float4 pos : SV_Position;', 'pixel')
        self.assertEqual(cg, 'float4 pos : WPOS;')

    def test_the_colour_output_is_COLOR0(self):
        cg = translate.rule_target_semantic('float4 main(V2P i) : SV_Target {')
        self.assertEqual(cg, 'float4 main(V2P i) : COLOR0 {')

    def test_the_vertex_index_is_the_INDEX_semantic(self):
        cg = translate.rule_vertex_index('V2P main(uint id : SV_VertexID) {')
        self.assertEqual(cg, 'V2P main(unsigned int id : INDEX) {')

    def test_uint_is_spelled_unsigned_int(self):
        self.assertEqual(translate.rule_unsigned_types('uint a; uint2 b;'), 'unsigned int a; unsigned int2 b;')

    def test_the_unroll_attribute_becomes_a_pragma(self):
        cg = translate.rule_unroll('\t[unroll] for (int k = 0; k < 8; k++) {')
        self.assertEqual(cg, '\t#pragma loop (unroll: always)\n\tfor (int k = 0; k < 8; k++) {')


class BoundedReadTest(unittest.TestCase):
    def test_a_checked_constant_read_loads_at_a_clamped_index_and_then_selects(self):
        # A select evaluates both sides in Cg: without the clamp the load would reach past the block.
        cg = translate.rule_bounded_constant_read(
            'float4 Constant(int index) { return (index < 0 || index > 41) ? float4(0,0,0,0) : c[index]; }\n')
        self.assertIn('c[index < 0 ? 0 : (index > 41 ? 41 : index)]', cg)
        self.assertIn('(index < 0 || index > 41) ? float4(0,0,0,0) : loaded', cg)

    def test_other_text_is_unchanged(self):
        self.assertEqual(translate.rule_bounded_constant_read('float4 x = c[3];'), 'float4 x = c[3];')


CHECKED = 'float4 Constant(int index) { return (index < 0 || index > 41) ? float4(0,0,0,0) : c[index]; }\n'


class RelativeReadTest(unittest.TestCase):
    def test_the_address_register_is_clamped_once_and_the_reads_are_direct(self):
        cg = translate.rule_relative_reads(
            CHECKED + 'a0 = (int)floor(f(x) + 0.5);\nr = Constant(3 + a0) + Constant(10 + a0);\n')
        # 3 + a0 >= 0 and 10 + a0 <= 41; written as comparisons so that a NaN takes the low end
        self.assertIn('float address = floor(f(x) + 0.5); '
                      'a0 = (int)(address >= -3.0 ? (address <= 31.0 ? address : 31.0) : -3.0);', cg)
        self.assertIn('r = c[3 + a0] + c[10 + a0];', cg)
        self.assertIn(CHECKED, cg)

    def test_each_write_of_the_address_register_is_clamped(self):
        cg = translate.rule_relative_reads(
            CHECKED + 'a0 = (int)floor(x);\nr = Constant(0 + a0);\na0 = (int)floor(y);\ns = Constant(0 + a0);\n')
        self.assertEqual(cg.count('a0 = (int)(address >= 0.0 ? (address <= 41.0 ? address : 41.0) : 0.0);'), 2)
        self.assertEqual(cg.count('{ float address = floor('), 2)

    def test_a_read_of_another_shape_keeps_every_check(self):
        source = CHECKED + 'a0 = (int)floor(x);\nr = Constant(3 + a0) + Constant(b * 2);\n'
        self.assertEqual(translate.rule_relative_reads(source), source)

    def test_a_write_of_another_shape_keeps_every_check(self):
        source = CHECKED + 'a0 = (int)floor(x);\na0 = 7 + k;\nr = Constant(3 + a0);\n'
        self.assertEqual(translate.rule_relative_reads(source), source)

    def test_offsets_no_address_could_satisfy_keep_every_check(self):
        source = CHECKED + 'a0 = (int)floor(x);\nr = Constant(0 + a0) + Constant(60 + a0);\n'
        self.assertEqual(translate.rule_relative_reads(source), source)


class ZeroProductTest(unittest.TestCase):
    def test_the_componentwise_product_is_one_vector_test(self):
        cg = translate.rule_zero_product(
            'float4 Mul(float4 a, float4 b) { return float4(a.x == 0 || b.x == 0 ? 0 : a.x * b.x, 0, 0, 0); }\nrest;\n')
        self.assertEqual(squeeze(cg), 'float4 Mul(float4 a, float4 b) { float4 smallest = min(abs(a), abs(b)); '
                                      'return (smallest == 0) ? float4(0,0,0,0) : a * b; } rest;')

    def test_a_source_without_the_helper_is_unchanged(self):
        self.assertEqual(translate.rule_zero_product('float4 x = a * b;'), 'float4 x = a * b;')


BLUR = (
    'float4 Fetch1(float2 uv) {\n'
    '\tfloat2 step = textureScale[1].zw;\n'
    '\tfloat4 sum = texture1.Sample(sampler1, uv);\n'
    '\tif (step.x == 0) return sum;\n'
    '\tfor (int k = 0; k < 2; k++) { sum += sum; }\n'
    '\treturn sum / 3;\n'
    '}\n'
    'float4 after;\n')


class NoBlurTest(unittest.TestCase):
    def test_the_variant_without_blur_is_a_single_fetch(self):
        cg = translate.rule_drop_blur(BLUR)
        self.assertEqual(squeeze(cg), 'float4 Fetch1(float2 uv) { return texture1.Sample(sampler1, uv); } float4 after;')

    def test_has_blur(self):
        self.assertTrue(translate.has_blur(BLUR))
        self.assertFalse(translate.has_blur('float4 Fetch1(float2 uv) { return texture1.Sample(sampler1, uv); }'))


VERTEX = (
    'struct V2P { float4 pos : SV_Position; float4 d0 : COLOR0; };\n'
    'cbuffer C : register(b0) { float4 k; };\n'
    'struct VIn {\n\tfloat4 a0 : ATTR0;\n\tfloat4 a3 : ATTR3;\n};\n'
    'V2P main(VIn i) { V2P o; o.pos = i.a0 + k; o.d0 = i.a3; return o; }\n')

PIXEL = (
    'struct V2P { float4 pos : SV_Position; float4 d0 : COLOR0; };\n'
    'cbuffer C : register(b1) { float4 k; };\n'
    'SamplerState sampler0 : register(s0);\n'
    'Texture2D texture0 : register(t0);\n'
    'float4 main(V2P i) : SV_Target { return texture0.Sample(sampler0, i.d0.xy) * k; }\n')


class TranslateTest(unittest.TestCase):
    def test_a_vertex_shader(self):
        result = translate.translate(VERTEX)
        self.assertEqual(result.stage, 'vertex')
        self.assertEqual(result.attribute_mask, (1 << 0) | (1 << 3))
        self.assertIn('float4 pos : POSITION;', result.cg)
        self.assertEqual(result.layout['k'], 0)

    def test_a_pixel_shader(self):
        result = translate.translate(PIXEL)
        self.assertEqual(result.stage, 'pixel')
        self.assertEqual(result.attribute_mask, 0)
        self.assertEqual(result.samplers, {'texture0': (0, '2D')})
        self.assertIn('float4 pos : WPOS;', result.cg)
        self.assertIn('tex2D(texture0, i.d0.xy)', result.cg)
        self.assertNotIn('SamplerState', result.cg)

    def test_a_construct_left_over_from_hlsl_is_refused(self):
        with self.assertRaises(translate.TranslateError):
            translate.translate('float4 main(float4 p : SV_Position) : SV_Target { uint2 q; Buffer<float4> b; }')


if __name__ == '__main__':
    unittest.main()
