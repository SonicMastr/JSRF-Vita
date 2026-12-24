#!/usr/bin/env python3
"""What Jet2's host files look like after every patch list: jet2/port/device/check_patches.py writes the patched
copies and these tests read them. Needs a Jet2 clone (JET2)."""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

PORT = Path(__file__).resolve().parents[2]
JET2 = Path(os.environ.get('JET2', '/mnt/c/Users/jaylo/jsrf-ref/Jet2'))


def patched(name):
    """host/<name> after the build's, the GXM renderer's and the device layer's edits."""
    with tempfile.TemporaryDirectory() as out:
        result = subprocess.run([sys.executable, str(PORT / 'device' / 'check_patches.py'), '--jet2', str(JET2),
                                 '--out', out], capture_output=True, text=True)
        if result.returncode:
            raise AssertionError(result.stdout + result.stderr)
        return (Path(out) / name).read_text(encoding='latin-1')


def function(text, signature):
    """One function's text, from its signature to the brace that closes it at the start of a line."""
    start = text.index(signature)
    return text[start:text.index('\n}\n', start) + 3]


@unittest.skipUnless((JET2 / 'host' / 'device.cpp').is_file(), 'no Jet2 clone')
class PatchedDevice(unittest.TestCase):
    def test_placement_runs_the_program_on_the_games_constants_with_two_rows_put_back(self):
        place_of = function(patched('device.cpp'), 'static Place PlaceOf(')
        self.assertNotIn('memcpy(c', place_of)
        self.assertNotIn('static float c[192][4]', place_of)
        self.assertIn('viewportRows.write(s_constants + 58, scale, offset);', place_of)
        self.assertIn('v, s_constants, pos);', place_of)
        # declared at the function's own level before the first write, so every return below restores
        self.assertLess(place_of.index('\n\tjet2::device::TemporaryRows viewportRows;'),
                        place_of.index('if (programmed) {'))

    def test_placement_runs_the_position_program_built_with_the_shader(self):
        device = patched('device.cpp')
        place_of = function(device, 'static Place PlaceOf(')
        self.assertIn('object->position.run(v, s_constants, pos);', place_of)
        self.assertNotIn('RunVertexProgram(', place_of)
        # built once, right after the game's words are stored, from those words
        create = function(device, 'D3DDevice_CreateVertexShader(const DWORD * declaration')
        self.assertIn('shader->position.build((const uint32_t *)shader->program.data(), length);', create)
        self.assertLess(create.index('shader->program.assign(function + 1, function + 1 + 4 * length);'),
                        create.index('shader->position.build('))
        self.assertIn('\tstd::vector<DWORD> program;\n\tjet2::device::PositionProgram position;', device)

    def test_a_title_draw_that_cannot_stretch_is_placed_by_its_first_vertex(self):
        device = patched('device.cpp')
        place_of = function(device, 'static Place PlaceOf(')
        self.assertIn('static Place PlaceOf(uint16_t attributes, UINT count, bool firstVertexOnly = false) {', place_of)
        # the one-vertex call leaves right after PlaceOf's own early exit, before a second vertex is read
        self.assertIn('return PLACE_MIDDLE;\n\t\tif (firstVertexOnly) return PLACE_UNKNOWN;', place_of)
        helper = function(device, 'static Place PlaceFromFirstVertex(')
        self.assertIn('if (vertexCount > 24 || !TitleDraw()) return PLACE_UNKNOWN;', helper)
        self.assertIn('if (StateMayStretch(XDecodeTexture(s_renderTarget), transformed)) return PLACE_UNKNOWN;', helper)
        self.assertIn('return PlaceOf(Fetch(firstVertex, 1, nullptr, 0), vertexCount, true);', helper)
        kept = function(device, 'static bool DrawKept(')
        self.assertIn('if (place == PLACE_UNKNOWN) place = PlaceFromFirstVertex(e.vertexCount, first + e.low);\n'
                      '\tif (place == PLACE_UNKNOWN) return false;', kept)
        # one rule for what the state allows, for PlaceOf and for the helper
        self.assertEqual(device.count('jet2::device::may_stretch('), 1)
        self.assertIn('const bool jet2_stretchable = StateMayStretch(jet2_target, transformed);', place_of)

    def test_the_address_check_sees_every_draws_vertices_and_every_relative_read(self):
        device = patched('device.cpp')
        self.assertIn('if (Dumping() || jet2::device::address_check.on) return false;',
                      function(device, 'static bool DrawKept('))
        self.assertIn('if (jet2::device::address_check.on) CheckAddressRegister(attributes, vertexCount);',
                      function(device, 'static void Submit('))
        self.assertIn('RunVertexProgram(object->program.data(), instructions, v, c, pos);',
                      function(device, 'static void CheckAddressRegister('))
        self.assertIn('jet2::device::address_check.read(a0, index);', patched('shaders.cpp'))
        # with the check off a draw pays for the flag alone: the check stays out of line, and Submit stays inlined in
        # the draw calls, which clang stops doing once Submit holds the test and the call
        self.assertIn('__attribute__((noinline))\nstatic void CheckAddressRegister(', device)
        self.assertIn('__attribute__((always_inline))\nstatic void Submit(', device)

    def test_a_draw_copies_the_registers_written_since_its_last_copy(self):
        device = patched('device.cpp')
        prepare = function(device, 'static bool Prepare(')
        self.assertIn('const jet2::device::CopiedRegisters::Rows rows = '
                      'jet2::device::copied_registers.stale(count, s_constantMode);\n\t\t'
                      'if (rows.count) memcpy(s_programConstants.c[rows.first], s_constants[rows.first], '
                      'rows.count * 16);', prepare)
        self.assertNotIn('memcpy(s_programConstants.c, s_constants', device)
        # every write of the registers goes through the setter that tells the rows it changed
        setter = function(device, 'static void GxmSetRegisters(size_t first, const void * from, size_t bytes) {')
        self.assertIn('GxmSet(s_constants[first], from, bytes);', setter)
        self.assertIn('jet2::device::copied_registers.written((uint32_t)first, (uint32_t)((bytes + 15) / 16));',
                      setter)
        self.assertIn('\tGxmSetRegisters(first, data, count * 16);\n}', device)
        self.assertIn('GxmSetRegisters(address, values.data(), values.size() * 4);', device)
        # and nothing else writes them but placement's two rows, which it puts back (TemporaryRows)
        writes = [line.strip() for line in device.splitlines()
                  if 'GxmSet(s_constants' in line or 'memcpy(s_constants' in line or 'memset(s_constants' in line
                  or 'viewportRows.write(s_constants' in line]
        self.assertEqual(writes, ['GxmSet(s_constants[first], from, bytes);',
                                  'viewportRows.write(s_constants + 58, scale, offset);'])

    def test_every_draw_is_prepared_by_the_mode_the_option_names(self):
        # prepare/run.sh runs the patched Prepare itself; here: nothing goes past PrepareDraw
        device = patched('device.cpp')
        placed = function(device, 'static void DrawPlaced(')
        self.assertEqual(placed.count('PrepareDraw(attributes, passes[i], r)'), 2)
        self.assertNotIn('= Prepare(', placed)
        self.assertEqual(device.count('Prepare(attributes, place, r)'), 3)   # PrepareChecked's two, PrepareDraw's one

    def test_a_kept_draw_reads_one_sampled_place_of_each_buffer_at_a_use(self):
        device = patched('device.cpp')
        kept = function(device, 'static bool DrawKept(')
        self.assertIn('const bool sampleSame = e.samples.same_at_next_place(vertices, vertexBytes, indices, '
                      'indexBytes);', kept)
        self.assertIn('|| !sampleSame || jet2::device::tracker.geometry_due(', kept)
        # hashed and found as it was kept: all the places are read again
        self.assertIn('e.vertexWritten = vertexWritten;\n\t\te.samples.take(vertices, vertexBytes, indices, '
                      'indexBytes);', kept)
        self.assertNotIn('Sample(', kept)
        # and when the draw is kept
        watch = function(device, 'static void Watch(')
        self.assertIn('e.samples.take(vertices, vertexBytes, indices, indexBytes);', watch)
        self.assertNotIn('e.sample =', device)
        entry = device[device.index('struct GeometryEntry {'):]
        self.assertIn('jet2::device::GeometrySample samples;', entry[:entry.index('\n};\n')])

    def test_a_draw_steps_over_the_debug_paths_nothing_switched_on(self):
        device = patched('device.cpp')
        # the test that says no is inline; the rest of Dumping stays a call
        self.assertIn('static inline __attribute__((always_inline)) bool Dumping() {\n'
                      '\treturn (s_report || jet2::device::frame_dumps) && DumpingThisFrame();', device)
        self.assertIn('static bool DumpingThisFrame() {\n\tstatic long frame = ', device)
        placed = function(device, 'static void DrawPlaced(')
        fast = placed.index('if (!jet2_switches && !Dumping()) g_gpu->Submit(d);\n\t\telse {\n')
        skip = placed.index('// DEBUG: JSRF_SKIP=a-b')
        submit = placed.index('(only < 0 || drawIndex == only || drawIndex < 3))\n\t\tg_gpu->Submit(d);\n\t\t}\n')
        self.assertLess(fast, skip)
        self.assertLess(skip, submit)
        self.assertEqual(placed.count('g_gpu->Submit(d);'), 2)

    def test_the_reversed_depth_is_made_again_only_after_a_write_of_the_projection(self):
        device = patched('device.cpp')
        self.assertIn('static uint32_t s_projectionWrites = 1;', device)
        reverse = function(device, 'static void ReverseDepth(float out[4]) {')
        made = reverse.index('if (jet2_madeFor != s_projectionWrites) {')
        matrix = reverse.index('const XMatrix & p = s_transforms[TS_PROJECTION];')
        kept = reverse.index('memcpy(jet2_made, out, sizeof jet2_made);\n\t}\n')
        given = reverse.index('memcpy(out, jet2_made, sizeof jet2_made);')
        bias = reverse.index('out[3] = ')
        self.assertTrue(made < matrix < kept < given < bias)
        # both writers of the projection count
        self.assertEqual(device.count('s_projectionWrites++;'), 2)
        set_transform = function(device, 'void __stdcall D3DDevice_SetTransform(DWORD state, const XMatrix * matrix) {')
        self.assertIn('if (state == TS_PROJECTION) s_projectionWrites++;', set_transform)

    def test_the_scissor_rounds_up_without_libm(self):
        device = patched('device.cpp')
        self.assertNotIn('ceilf(', function(device, 'static bool Prepare('))
        self.assertEqual(device.count('(LONG)jet2::device::ceil_to_int('), 3)

    def test_the_pixel_key_clears_the_words_it_uses(self):
        shaders = patched('shaders.cpp')
        make = function(shaders, 'void MakePixelKey(uint32_t * key, bool combiners, const int * dimensions) {')
        self.assertIn('static_assert(PIXEL_KEY_HDR < 48', make)
        self.assertIn('memset(key, 0, 48 * sizeof *key);', make)
        self.assertNotIn('PIXEL_KEY_SIZE * sizeof *key', make)
        device = patched('device.cpp')
        self.assertIn('static_assert(PIXEL_KEY_USED == 48', device)
        self.assertIn('\tstatic uint32_t pixelKey[PIXEL_KEY_SIZE];', device)
        self.assertEqual(device.count('MakePixelKey('), 1)

    def test_every_tick_is_asked_before_the_skip_rule(self):
        body = function(patched('device.cpp'), 'extern "C" int HostSkipDraw(void) {')
        asked = body.index('if (jet2::device::every_tick()) return 0;')
        # after the tick is counted and the tick rate applied, so only the decision to skip changes
        self.assertTrue(body.index('ApplyTickRate();') < asked <
                        body.index('if (!s_device || s_fast || net::Session()) return 0;'))

    def test_a_drawn_frame_holds_at_most_the_ticks_the_option_allows(self):
        device = patched('device.cpp')
        body = function(device, 'extern "C" int HostSkipDraw(void) {')
        self.assertIn('if (jet2::device::skip_tick(now, s_next, period, skipped, jet2::device::max_ticks()) && '
                      '!jet2::device::late_tick.hid_last_tick() && '
                      '!(per > 1 && phase == per - 1 && !drawn)) {', body)
        self.assertNotIn('skipped + 1 < g_options.logic / 30', body)   # Jet2's cap of one late tick at 60 Hz
        # the early returns come first, as before
        self.assertLess(body.index('if (!s_device || s_fast || net::Session()) return 0;'),
                        body.index('jet2::device::skip_tick('))

    def test_every_tick_is_counted_for_the_frame_phases_line(self):
        device = patched('device.cpp')
        body = function(device, 'extern "C" int HostSkipDraw(void) {')
        # before anything that leaves the function, so drawn and undrawn ticks count alike
        counted = body.index('jet2_phase_tick();')
        self.assertLess(body.index('s_ticked = true;'), counted)
        self.assertLess(counted, body.index('if (jet2::device::every_tick()) return 0;'))
        self.assertEqual(device.count('jet2_phase_tick();'), 1)

    def test_the_draw_distance_factor_is_kept_with_its_distance(self):
        window = patched('window.cpp')
        distance = function(window, 'extern "C" float HostDrawDistance(void) {')
        kept = distance.index('if (g_options.objectDistance == jet2_distance) return jet2_factor;')
        read = distance.index('ReadOptions();')
        made = distance.index('jet2_distance = g_options.objectDistance;\n'
                              '\treturn jet2_factor = g_options.objectDistance / 500.0f;')
        self.assertTrue(kept < read < made)
        self.assertIn('static int jet2_distance = -1;', distance)

    def test_a_geometry_left_alone_is_kept_at_its_second_frame_and_hashed_once(self):
        watch = function(patched('device.cpp'), 'static void Watch(')
        written = watch.index('if (jet2::device::tracker.geometry_written_since(')
        sampled = watch.index('\t\te.samples.take(vertices, vertexBytes, indices, indexBytes);\n'
                              '\t\te.seenFrame = s_drawFrame;\n\t\treturn;\n')
        waits = watch.index('if (e.seenFrame == s_drawFrame || !s_keepRoom) return;')
        compared = watch.index('if (!e.samples.same_at_every_place(')
        hashed = watch.index('uint64_t indexHash = indices ? HashBytes(')
        made = watch.index('g_gpu->CreateGeometry(')
        self.assertTrue(written < sampled < waits < compared < hashed < made)
        self.assertNotIn('e.stable', watch)
        # nothing between the hash and the geometry waits for another frame
        self.assertNotIn('return', watch[hashed:made])

    def test_a_kept_draw_wholly_outside_the_picture_is_left_out_or_marked(self):
        device = patched('device.cpp')
        kept = function(device, 'static bool DrawKept(')
        self.assertIn('jet2::device::kept_draw();\n\tconst jet2::device::CullAction cull = '
                      'jet2::device::view_cull.mode == jet2::device::CullMode::kOff\n'
                      '\t\t? jet2::device::CullAction::kDraw : CullKept(place, e);   '
                      '// out of line: off, it is one compare a draw\n'
                      '\tif (cull == jet2::device::CullAction::kLeaveOut) return true;\n'
                      '\tjet2::device::view_cull.marking = cull == jet2::device::CullAction::kDrawMarked;\n'
                      '\tDrawPlaced(place, e.attributes, ', kept)
        self.assertIn('e.indexCount);\n\tjet2::device::view_cull.marking = false;', kept)
        self.assertIn('d.provenOutside = jet2::device::view_cull.marking;', function(device, 'static void DrawPlaced('))
        # the box is made from the vertices the geometry is made of
        watch = function(device, 'static void Watch(')
        self.assertIn('if (jet2::device::view_cull.mode != jet2::device::CullMode::kOff)\n'
                      '\t\tjet2::device::bound_geometry(e.bounds, s_fetched.data(), vertexCount, attributes);', watch)
        entry = device[device.index('struct GeometryEntry {'):]
        # the entry's last field: what every kept draw compares stays together in the cache
        fields = [line for line in entry[:entry.index('\n};\n')].split('\n') if line.split('//')[0].strip()]
        self.assertIn('jet2::device::GeometryBounds bounds;', fields[-1])

    def test_a_texture_that_is_no_target_is_not_looked_up(self):
        device = patched('device.cpp')
        self.assertIn('static jet2::device::TargetMap<Target *> s_colourTargets;', device)
        self.assertIn('static jet2::device::TargetMap<bool> s_sceneTargets;', device)
        # the hooks' include comes before the first of them
        self.assertLess(device.index('device/hooks.h"'), device.index('TargetMap<Target *>'))

    def test_the_cull_judges_a_draw_with_what_prepare_gives_the_gpu(self):
        # view_cull.h's proof is about Prepare's way back to clip space: a change there is a change in CullKept
        device = patched('device.cpp')
        prepare = function(device, 'static bool Prepare(')
        cull = function(device, 'static jet2::device::CullAction CullKept(')
        for line in ('float wide = (b.colour->wide && place != PLACE_STRETCH) ? s_wideScale : 1.0f;',
                     'if (b.colour != BackTarget() && s_sceneTargets.count(s_renderTarget->Data) &&',
                     '!jet2_boost_view(b.colour->width, b.colour->height) &&',
                     '(s_viewport.X != 0 || s_viewport.Y != 0 || s_viewport.Width < b.colour->width || '
                     's_viewport.Height < b.colour->height))',
                     'wide = 1.0f;',
                     'float shift = 0;',
                     'if (wide < 1.0f && place == PLACE_MIDDLE) shift = s_placeMove * 2.0f / b.colour->width * wide;',
                     'if (!(s_constantMode & 0x10)) {',
                     'float scale[4] = { s_viewport.Width * 0.5f, s_viewport.Height * -0.5f, s_viewport.MaxZ - '
                     's_viewport.MinZ, 0 };',
                     'float offset[4] = { s_viewport.X + s_viewport.Width * 0.5f, s_viewport.Y + s_viewport.Height * '
                     '0.5f, s_viewport.MinZ, 0 };'):
            self.assertIn(line, prepare)
            self.assertIn(line, cull)
        for given, judged in (('head.screen[0] = 2.0f / b.colour->width;', 'draw.map.screen[0] = 2.0f / b.colour->width;'),
                              ('head.screen[1] = 2.0f / b.colour->height;',
                               'draw.map.screen[1] = 2.0f / b.colour->height;'),
                              ('head.screen[2] = wide;', 'draw.map.screen[2] = wide;'),
                              ('head.screen[3] = shift;', 'draw.map.screen[3] = shift;'),
                              ('head.depthRange[2] = 1.0f / b.colour->hostWidth;',
                               'draw.map.half_pixel[0] = 1.0f / b.colour->hostWidth;'),
                              ('head.depthRange[3] = 1.0f / b.colour->hostHeight;',
                               'draw.map.half_pixel[1] = 1.0f / b.colour->hostHeight;')):
            self.assertIn(given, prepare)
            self.assertIn(judged, cull)
        # the only thing a draw does beside its fragments: a copy of its own target, and the draws that have one are
        # not left out
        self.assertEqual(prepare.count('r.copyTo = '), 1)
        self.assertIn('if (target == b.colour) {', prepare)
        self.assertIn('it->second == b.colour) draw.feedback = true;', cull)
        # a program's draw is never the HUD's first (both need a transformed draw), so nothing of that is skipped
        self.assertIn('bool transformed = !object && (s_vertexHandle & 0xE) == 4;', prepare)
        for flag in ('s_hdrOverlay = ', 's_scaleOverlay = '):
            self.assertIn('transformed && b.colour == BackTarget()', prepare[prepare.index(flag):].split('\n')[0])
        # what DrawPlaced marks after a draw, a draw left out marks too
        self.assertIn('Bound b = CurrentTargets();', prepare)
        self.assertIn('d.colour = b.colour->texture;\n\td.depth = b.depth;', prepare)
        placed = function(device, 'static void DrawPlaced(')
        self.assertIn('if (s_hdr && !s_hdrSceneDrawn && (!s_menu || s_stage) && d.depth && d.colour == '
                      'BackTarget()->texture)\n\t\t\ts_hdrSceneDrawn = true;', placed)
        self.assertIn('if (!s_scaleScene && !s_menu && d.depth && d.colour == BackTarget()->texture) '
                      's_scaleScene = true;', placed)
        self.assertIn('if (action == CullAction::kLeaveOut && b.depth && b.colour->texture == BackTarget()->texture) {\n'
                      '\t\tif (s_hdr && !s_hdrSceneDrawn && (!s_menu || s_stage)) s_hdrSceneDrawn = true;\n'
                      '\t\tif (!s_scaleScene && !s_menu) s_scaleScene = true;', cull)

    def test_the_boosts_small_picture_is_made_at_the_frames_end(self):
        device = patched('device.cpp')
        asked = function(device, 'extern "C" void HostShrinkScene(void * from, void * to) {')
        self.assertIn('jet2_shrink = { src, dst };', asked)
        self.assertNotIn('Submit(', asked)
        made = function(device, 'static void jet2_shrink_now() {')
        self.assertEqual(made.count('g_gpu->Submit(d);'), 1)
        self.assertLess(made.index('jet2_shrink = {};'), made.index('g_gpu->Submit(d);'))
        # after the game's last draw, with the frame's scene closed
        self.assertEqual(device.count('jet2_shrink_now();'), 2)   # its declaration, and Present's call
        self.assertIn('\tNextScene();\n\tTarget * back = BackTarget();\n\tjet2_shrink_now();', device)
        # a target let go is not drawn from or into
        forgotten = function(device, 'static void ForgetTargets(size_t data) {')
        self.assertIn('if (jet2_shrink.from == t || jet2_shrink.to == t) jet2_shrink = {};', forgotten)
        self.assertLess(forgotten.index('jet2_shrink = {};'), forgotten.index('delete t;'))

    def test_the_boosts_view_is_wide_and_whole_as_the_screens(self):
        # game_patches.py draws a boost's scene in the rows of its square target that the screen shows. The picture is
        # as wide as before (Prepare and CullKept, above), and a fade still covers it from side to side.
        device = patched('device.cpp')
        for name in ('static Place PlaceQuick(UINT count) {', 'static Place PlaceOf(',
                     'static bool StateMayStretch('):
            self.assertEqual(function(device, name).count('jet2_boost_view(target.width, target.height)'), 1, name)
        first = min(device.index(name) for name in ('static Place PlaceQuick(', 'static bool Prepare('))
        self.assertLess(device.index('static bool jet2_boost_view(UINT width, UINT height) {'), first)

    def test_the_small_picture_is_blurred_once(self):
        device = patched('device.cpp')
        made = function(device, 'static void jet2_shrink_now() {')
        self.assertIn('ps = g_gpu->CreateShader(gpu::STAGE_PIXEL, jet2::device::kShrinkBlurPixel, 0);', made)
        self.assertIn('dst->jet2_blurred = true;',
                      function(device, 'extern "C" void HostShrinkScene(void * from, void * to) {'))
        self.assertIn('if (info.width * 2 <= s_guestWidth && !target->jet2_blurred) {',
                      function(device, 'static bool Prepare('))
        self.assertLess(device.index('/shrink_shader.h"'), device.index('jet2::device::kShrinkBlurPixel'))

    def test_a_setting_of_the_pause_screen_waits_for_the_device_thread_first(self):
        # g_options is what the device thread draws with, and it may still be playing the frame before (spec M30-D21)
        window = patched('window.cpp')
        change = function(window, 'extern "C" void HostGraphicsChange(int item, int direction) {')
        self.assertLess(change.index('jet2_calls_wait_played();'), change.index('ReadOptions();'))
        self.assertEqual(window.count('jet2_calls_wait_played();'), 1)
        self.assertLess(window.index('extern "C" void jet2_calls_wait_played(void);'), window.index(change))


if __name__ == '__main__':
    unittest.main()
