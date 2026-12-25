"""Tests of ranges.py, the proof that a saturate of a pixel program cannot change its argument.

The programs are written here by hand in the shape of the dialect (AGENTS rule 3: nothing of a generated or a game
shader is in the repository).
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import ranges  # noqa: E402
import translate  # noqa: E402

PLAIN_FETCH = ('Texture2D texture0 : register(t0);\n'
               'float4 Fetch0(float2 uv) { return texture0.Sample(sampler0, uv); }\n')
BLURRED_FETCH = ('Texture2D texture0 : register(t0);\n'
                 'float4 Fetch0(float2 uv) {\n'
                 '\tfloat4 sum = texture0.Sample(sampler0, uv);\n'
                 '\tif (textureScale[0].z == 0) return sum;\n'
                 '\tsum += texture0.Sample(sampler0, uv * 2);\n'
                 '\treturn sum / 2;\n'
                 '}\n')
REGISTERS = ('\tfloat4 zero = 0, v0 = i.d0, v1 = i.d1;\n'
             '\tfloat4 t0 = float4(1, 1, 1, 1);\n'
             '\tt0 = Fetch0((i.t0).xy);\n')


def program(statements, fetch=PLAIN_FETCH, registers=REGISTERS):
    return fetch + 'float4 main(V2P i) : SV_Target {\n' + registers + statements + '\treturn result;\n}\n'


def main_of(source):
    return source[source.index('float4 main('):]


class SaturateTest(unittest.TestCase):
    def check(self, expression, rewritten, fetch=PLAIN_FETCH):
        """`float4 result = <expression>;` becomes `float4 result = <rewritten>;`, and nothing else changes."""
        before = program('\tfloat4 result = %s;\n' % expression, fetch)
        after = ranges.drop_proven_saturates(before)
        self.assertEqual(after, before.replace('= %s;\n\treturn' % expression, '= %s;\n\treturn' % rewritten))

    def test_a_product_of_two_texture_reads_needs_no_saturate(self):
        self.check('saturate(t0 * t0)', '(t0 * t0)')

    def test_a_colour_input_without_its_declaration_is_not_known(self):
        self.check('saturate(t0 * v0)', 'saturate(t0 * v0)')

    def test_a_sum_is_not_in_range_but_bounds_one_side(self):
        # both addends are not negative, so only the upper bound is open
        self.check('saturate(t0 + t0)', 'min(t0 + t0, 1)')

    def test_one_minus_a_value_above_one_is_open_below_only(self):
        self.check('saturate(1 - (t0 + t0))', 'max(1 - (t0 + t0), 0)')

    def test_one_minus_a_unit_is_a_unit(self):
        self.check('saturate(1 - t0)', '(1 - t0)')

    def test_lerp_of_units_by_a_unit_is_a_unit(self):
        self.check('saturate(lerp(t0, t0 * t0, t0.a))', '(lerp(t0, t0 * t0, t0.a))')

    def test_lerp_by_something_unknown_is_unknown(self):
        self.check('saturate(lerp(t0, t0, v0.a))', 'saturate(lerp(t0, t0, v0.a))')

    def test_a_saturated_value_is_a_unit(self):
        self.check('saturate(saturate(v0) * t0)', '(saturate(v0) * t0)')

    def test_a_clamp_that_cannot_change_its_argument_goes(self):
        self.check('clamp(t0 * t0, -1, 1)', '(t0 * t0)')

    def test_a_clamp_that_can_stays(self):
        self.check('clamp(t0 * v0, -1, 1)', 'clamp(t0 * v0, -1, 1)')

    def test_a_combiner_constant_is_a_colour_of_the_host(self):
        # Jet2 host/device.cpp Unpack: every constant made from a D3DCOLOR is in [0,1]
        for name in ('constant0[3]', 'constant1[0]', 'finalConstant0', 'finalConstant1', 'textureFactor', 'fogColor'):
            self.check('saturate(%s * t0)' % name, '(%s * t0)' % name)

    def test_other_constants_are_not_known(self):
        self.check('saturate(bumpLuminance[0].x * t0)', 'saturate(bumpLuminance[0].x * t0)')

    def test_a_blurred_read_is_a_sum_and_not_known(self):
        self.check('saturate(t0 * t0)', 'saturate(t0 * t0)', fetch=BLURRED_FETCH)

    def test_a_cube_read_is_a_texture_read(self):
        before = program('\tfloat4 result = saturate(cube.Sample(s, (i.t1).xyz) * t0);\n',
                         'TextureCube cube : register(t1);\n' + PLAIN_FETCH)
        self.assertIn('float4 result = (cube.Sample(s, (i.t1).xyz) * t0);', ranges.drop_proven_saturates(before))


def struct(semantics=('COLOR0', 'COLOR1'), kind='float4'):
    """The pixel input struct with the two colours under these semantics."""
    return 'struct V2P {\n\t%s d0 : %s;\n\t%s d1 : %s;\n};\n' % (kind, semantics[0], kind, semantics[1])


class ColourInputTest(unittest.TestCase):
    """A vertex output of semantic COLOR0 or COLOR1 is kept in the parameter buffer as unsigned char4 (guide 5.5,
    Graphics_Internals_Guide.md:1068), so at every vertex it is a byte over 255, and interpolation is at full
    precision (1071): between vertices an average of such values."""

    def check(self, statements, expected, header=struct()):
        before = header + program(statements)
        self.assertEqual(main_of(ranges.drop_proven_saturates(before)), main_of(header + program(expected)))

    def test_both_colours_are_units_by_their_semantics(self):
        text = '\tfloat4 result = saturate(v0 * t0);\n\tfloat4 other = saturate(v1);\n'
        for kind in ('float4', 'half4'):
            self.check(text, text.replace('saturate', ''), struct(kind=kind))

    def test_another_semantic_is_not_known(self):
        text = '\tfloat4 result = saturate(v0 * t0);\n\tfloat4 other = saturate(v1);\n'
        self.check(text, text, struct(('TEXCOORD0', 'TEXCOORD1')))

    def test_each_colour_by_its_own(self):
        self.check('\tfloat4 result = saturate(v0);\n\tfloat4 other = saturate(v1);\n',
                   '\tfloat4 result = (v0);\n\tfloat4 other = saturate(v1);\n', struct(('COLOR0', 'TEXCOORD1')))

    def test_a_read_of_the_member_itself_is_one_too(self):
        self.check('\tfloat4 result = saturate(i.d0.rgba);\n', '\tfloat4 result = (i.d0.rgba);\n')

    def test_a_form_that_can_grow_keeps_its_upper_bound(self):
        self.check('\tfloat4 result = saturate(v0 * t0 * 4);\n\tfloat4 sum = saturate(v0 + t0);\n',
                   '\tfloat4 result = min(v0 * t0 * 4, 1);\n\tfloat4 sum = min(v0 + t0, 1);\n')
        self.check('\tfloat4 result = saturate((v0 - 0.5) * 2);\n', '\tfloat4 result = max((v0 - 0.5) * 2, 0);\n')

    def test_a_value_that_reaches_a_function_of_positive_numbers_leaves_the_program_as_it_is(self):
        # an interpolated colour may be a few units in the last place over 1, so 1 - it may be just under 0
        for call in ('pow(saturate(1 - v0.a), 2)', 'sqrt(1 - v0.a)', 'log2(t0.a)'):
            text = '\tfloat4 result = saturate(v0);\n\tfloat x = %s;\n' % call
            self.check(text, text)

    def test_a_function_of_the_fog_distance_is_no_such_reach(self):
        text = '\tfloat f = saturate(exp(-pow(i.fog * alphaReference.w, 2)));\n\tfloat4 result = saturate(v0);\n'
        self.check(text, text.replace('saturate(v0)', '(v0)'))


class StatementTest(unittest.TestCase):
    def check(self, statements, expected):
        before = program(statements)
        self.assertEqual(main_of(ranges.drop_proven_saturates(before)), main_of(program(expected)))

    def test_a_chain_of_texture_stages(self):
        first = '\t{\n\t\tfloat4 colour = t0 * v0;\n\t\tfloat4 alpha = t0 * v0;\n\t\tcurrent = saturate(float4(colour.rgb, alpha.a));\n\t}\n'
        second = '\t{\n\t\tfloat4 colour = t0 * current;\n\t\tfloat4 alpha = current;\n\t\tcurrent = %s(float4(colour.rgb, alpha.a));\n\t}\n'
        head = '\tfloat4 current = v0, temporary = 0;\n'
        tail = '\tfloat4 result = current;\n'
        self.check(head + first + second % 'saturate' + tail, head + first + second % '' + tail)

    def test_each_component_has_its_own_range(self):
        head = '\tfloat4 result = t0;\n\tresult.rgb = result.rgb + v1.rgb;\n'
        # the colour went through a sum, the alpha did not
        self.check(head + '\tfloat a = saturate(result.a);\n\tfloat b = saturate(result.r);\n',
                   head + '\tfloat a = (result.a);\n\tfloat b = saturate(result.r);\n')

    def test_a_swizzled_write_keeps_the_others(self):
        head = '\tfloat4 result = t0;\n\tresult.rgb = v0.rgb;\n'
        self.check(head + '\tfloat a = saturate(result.a);\n\tfloat3 c = saturate(result.rgb);\n',
                   head + '\tfloat a = (result.a);\n\tfloat3 c = saturate(result.rgb);\n')

    def test_a_compound_multiply_multiplies_the_ranges(self):
        for first, last in (('v0', 'saturate(result.rgb)'), ('t0', '(result.rgb)')):
            head = '\tfloat4 result = %s;\n\tresult.rgb *= saturate(v0.r);\n' % first
            self.check(head + '\tfloat3 c = saturate(result.rgb);\n', head + '\tfloat3 c = %s;\n' % last)

    def test_a_scalar_swizzled_to_a_vector(self):
        self.check('\tfloat4 result = t0;\n\tfloat3 c = saturate(result.aaa) * (result.rgb);\n',
                   '\tfloat4 result = t0;\n\tfloat3 c = (result.aaa) * (result.rgb);\n')

    def test_the_alpha_test_reads_a_known_alpha_without_its_saturate(self):
        test = ('\tfloat4 result = t0;\n\t{\n\t\tint a = (int)round(%s(result.a) * 255), r = (int)alphaReference.x;\n'
                '\t\tif (!(a > r)) discard;\n\t}\n')
        self.check(test % 'saturate', test % '')

    def test_the_kills_of_the_dialect_write_nothing(self):
        text = '\tif (t0.a == 0) discard;\n\tclip(i.t0.x);\n\tfloat4 result = saturate(t0);\n'
        self.check(text, text.replace('saturate', ''))

    def test_a_statement_it_does_not_know_leaves_the_program_as_it_is(self):
        for unknown in ('\tfor (int k = 0; k < 4; k++) result += t0;\n', '\tif (v0.x > 0) result = v0;\n',
                        '\tresult = v0.x > 0 ? v0 : t0;\n'):
            source = program('\tfloat4 result = saturate(t0);\n' + unknown)
            self.assertEqual(ranges.drop_proven_saturates(source), source, unknown)

    def test_a_vertex_program_is_left_as_it_is(self):
        source = 'V2P main(VIn i) {\n\tV2P o; o.d0 = saturate(i.a0 * 0);\n\treturn o;\n}\n'
        self.assertEqual(ranges.drop_proven_saturates(source), source)


class TranslateRangesTest(unittest.TestCase):
    SOURCE = ('float4 main(float4 v0 : COLOR0) : SV_Target {\n'
              '\tfloat4 current = saturate(v0);\n\tfloat4 result = saturate(current * current);\n\treturn result;\n}\n')

    def test_translate_drops_the_proven_saturates(self):
        cg = translate.translate(self.SOURCE).cg
        self.assertEqual(cg.count('saturate('), 1)

    def test_the_reference_keeps_them(self):
        self.assertEqual(translate.translate(self.SOURCE, reference=True).cg.count('saturate('), 2)


if __name__ == '__main__':
    unittest.main()
