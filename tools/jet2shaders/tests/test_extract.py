"""extract.py on hand-written stand-ins of the game's and the host's sources (never game data, AGENTS rule 3)."""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import extract  # noqa: E402

GAME = '''
void Thing::Make() {
    for (i = 0; i < 2; i++) {
        for (j = 0; j < 2; j++) {
            gl->CreateVertexShader(g_aLayouts[i], (DWORD *)g_aPrograms[i][j], 1, &this->a[i][j]);
        }
        gl->CreateVertexShader(g_aLayouts[i], (DWORD *)g_bPrograms[i], 1, &this->b[i]);
    }
    gl->CreateVertexShader(0x112, g_single, 1, &this->single);
}
DWORD g_p0[5] = { 0x00012078, 1, 2, 3, 4 };
DWORD g_p1[5] = { 0x00012078, 5, 6, 7, 8 };
DWORD g_single[9] = { 0x00022078, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17 };
BYTE g_pixelProgram0[248] = { 0x50, 0x53, 0x42, 0x30, 0x01, 0x02, 0x03, 0x04 };
DWORD g_aLayouts[2] = { 0x1316, 0x112 };
void * g_aPrograms[2][2] = { { &g_p0, &g_p1 }, { &g_p1, &g_p1 } };
void * g_bPrograms[2] = { &g_p0, &g_single };
'''


class ParseTest(unittest.TestCase):
    def test_arrays_keep_their_values(self):
        arrays = extract.parse_arrays(GAME)
        self.assertEqual(arrays['g_p1'], [0x00012078, 5, 6, 7, 8])
        self.assertEqual(arrays['g_aLayouts'], [0x1316, 0x112])

    def test_pointer_tables_keep_their_rows(self):
        tables = extract.parse_pointer_tables(GAME)
        self.assertEqual(tables['g_aPrograms'], [['g_p0', 'g_p1'], ['g_p1', 'g_p1']])
        self.assertEqual(tables['g_bPrograms'], ['g_p0', 'g_single'])

    def test_each_call_is_expanded_with_the_layout_of_its_row(self):
        uses = extract.shader_uses(GAME)
        self.assertEqual(uses, [('g_p0', 0x1316), ('g_p1', 0x1316), ('g_p1', 0x112), ('g_p1', 0x112),
                                ('g_p0', 0x1316), ('g_single', 0x112), ('g_single', 0x112)])


class LayoutTest(unittest.TestCase):
    def test_the_attribute_mask_counts_the_registers_of_a_format(self):
        # position (XYZ) and normal
        self.assertEqual(extract.layout_mask(0x012), 0x3)
        # position with one blend weight, normal and one texture coordinate set
        self.assertEqual(extract.layout_mask(0x116), 0xF)
        # position with two weights as UBYTE4 and FLOAT1 (0x1000), no normal
        self.assertEqual(extract.layout_mask(0x1008), 0x7)
        # two weights as a FLOAT2, diffuse, specular, two sets
        self.assertEqual(extract.layout_mask(0x2C8), 0x3F)
        self.assertEqual(extract.layout_mask(0x004), 0x1)

    def test_an_invalid_position_is_refused(self):
        with self.assertRaises(extract.ExtractError):
            extract.layout_mask(0x000)


class ProgramTest(unittest.TestCase):
    def test_the_words_of_a_program_are_its_header_length_in_instructions(self):
        self.assertEqual(extract.program_words([0x00012078, 1, 2, 3, 4, 9]), [1, 2, 3, 4])

    def test_a_program_shorter_than_its_header_says_is_refused(self):
        with self.assertRaises(extract.ExtractError):
            extract.program_words([0x00022078, 1, 2, 3, 4])

    def test_a_pixel_definition_is_the_sixty_words_after_the_tag(self):
        bytes_ = [0x50, 0x53, 0x42, 0x30] + [1, 0, 0, 0] + [0] * 236 + [2, 0, 0, 0]
        words = extract.pixel_definition(bytes_)
        self.assertEqual(len(words), 60)
        self.assertEqual(words[0], 1)

    def test_a_pixel_array_without_the_tag_is_refused(self):
        with self.assertRaises(extract.ExtractError):
            extract.pixel_definition([0] * 248)


HOST = '''
static void DrawThing(int a) {
    static const char vertex[] =
        "struct V { float4 p : SV_Position; };\\n"   // a comment
        "V main() { V o; return o; }\\n";
    static const char pixel[] = "float4 main() : SV_Target { return 1; }\\n";
    (void)a;
}
'''


def instruction(ilu=0, mac=0, constant=0, a_mux=1, c_mux=1, out_mask=0, out_address=0, from_ilu=0):
    """An NV2A instruction from the fields the particle programs' patch looks at (C++'s test of the same)."""
    return [0, ilu << 25 | mac << 21 | constant << 13 | 0x1B, a_mux << 26 | 0x1B << 17 | 1 << 11 | 0x1B << 2,
            c_mux << 28 | out_mask << 12 | 1 << 11 | out_address << 3 | from_ilu << 2]


class ParticleProgramTest(unittest.TestCase):
    """The programs of a particle system's one draw (jet2/port/game/particle_batch.h makes the same words)."""

    COLOUR = instruction(ilu=1, mac=13, constant=97, c_mux=3, out_mask=15, out_address=3, from_ilu=1)
    POSITION = instruction(mac=1, a_mux=2, out_mask=15)

    def test_the_colour_is_read_from_v5_and_nothing_else_changes(self):
        words = self.COLOUR + self.POSITION
        patched = extract.colour_from_vertex(words)
        expected = list(words)
        expected[1] |= 5 << 9
        expected[3] = (expected[3] & ~(3 << 28)) | 2 << 28
        self.assertEqual(patched, expected)
        self.assertEqual(words, self.COLOUR + self.POSITION)   # the game's array is not written

    def test_another_shape_is_refused(self):
        second = instruction(mac=1, a_mux=2, out_mask=1, out_address=3)
        for words in (self.POSITION, self.COLOUR + second,
                      instruction(ilu=1, mac=13, constant=97, a_mux=2, c_mux=3, out_mask=15, out_address=3,
                                  from_ilu=1)):
            with self.assertRaises(extract.ExtractError):
                extract.colour_from_vertex(words)

    def test_each_of_the_four_programs_is_keyed_with_v5_in_its_mask(self):
        program = [len(self.COLOUR + self.POSITION) // 4 << 16 | 0x2078] + self.COLOUR + self.POSITION + [0]
        arrays = {name: program for name in extract.PARTICLE_PROGRAMS}
        arrays['g_progressLayouts'] = [0x1118, 0x1118, 0x1116, 0x1116]
        programs = extract.particle_programs(arrays)
        self.assertEqual([mask for mask, _, _ in programs], [0x3F, 0x3F, 0x2F, 0x2F])
        for _, words, _ in programs:
            self.assertEqual(words, extract.colour_from_vertex(self.COLOUR + self.POSITION))
        self.assertEqual(extract.particle_programs({}), [])


class HostTest(unittest.TestCase):
    def test_adjacent_string_literals_are_joined_with_their_escapes(self):
        text = extract.string_literal_after(HOST, 'static void DrawThing', 'vertex')
        self.assertEqual(text, 'struct V { float4 p : SV_Position; };\nV main() { V o; return o; }\n')

    def test_a_missing_anchor_is_refused(self):
        with self.assertRaises(extract.ExtractError):
            extract.string_literal_after(HOST, 'static void NoSuchThing', 'vertex')

    def test_the_ports_own_shaders_are_read_from_this_repository(self):
        shaders = dict(extract.port_shaders())
        self.assertEqual(sorted(shaders), ['boostpicture_pixel', 'boostpicture_vertex', 'shrinkblur_pixel',
                                           'shrinkblur_vertex'])
        # the boost's one draw: the bump map and the scene's picture are read with the vertex program's coordinates,
        # in .xy, and only the small picture's waits for the bump map
        vertex, pixel = shaders['boostpicture_vertex'], shaders['boostpicture_pixel']
        self.assertEqual(vertex.count('TEXCOORD'), 3)
        self.assertEqual(pixel.count('.Sample('), 3)
        for plain in ('t0.Sample(s0, i.bump)', 't2.Sample(s2, i.scene)'):
            self.assertIn(plain, pixel)
        self.assertNotIn('discard', pixel)
        shrink = shaders['shrinkblur_pixel']
        self.assertTrue(shrink.startswith('Texture2D t : register(t0);'))
        # seventeen reads, every coordinate an interpolant: ten from .xy, issued before the program runs, and
        # seven from .zw
        self.assertEqual(shrink.count('t.Sample('), 17)
        for n in range(10):
            self.assertEqual(shrink.count('t.Sample(s, i.c%d.xy)' % n), 1, n)
        for n in range(7):
            self.assertEqual(shrink.count('t.Sample(s, i.c%d.zw)' % n), 1, n)
        # the weights of the places in the order of shrink_constants: the middle 4, the next eight 2, the rest 1
        inner = shrink[shrink.index('float4 inner ='):shrink.index('float4 outer =')]
        self.assertEqual([n for n in range(10) if 'i.c%d.xy' % n in inner], list(range(1, 9)))
        self.assertNotIn('.zw', inner)
        self.assertIn('return t.Sample(s, i.c0.xy) * (4.0 / 28) + inner * (2.0 / 28) + outer * (1.0 / 28);', shrink)
        self.assertEqual(shaders['shrinkblur_vertex'].count(': TEXCOORD'), 10)


if __name__ == '__main__':
    unittest.main()
