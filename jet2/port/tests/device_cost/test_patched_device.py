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


class EditLists(unittest.TestCase):
    def test_every_list_of_edits_is_applied(self):
        # a list left out of HOST_EDITS changes nothing and fails nothing: only its speed is gone
        sys.path.insert(0, str(PORT / 'device'))
        import device_patches
        applied = {id(edit) for edit in device_patches.HOST_EDITS + device_patches.GAME_EDITS}
        for name, value in vars(device_patches).items():
            if name.isupper() and isinstance(value, list):
                self.assertEqual([edit[-1] for edit in value if id(edit) not in applied], [], name)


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
        # and marks them for the renderer's encode thread (gxm/packets.h)
        self.assertIn('const jet2::device::CopiedRegisters::Rows rows = '
                      'jet2::device::copied_registers.stale(count, s_constantMode);\n\t\t'
                      'if (rows.count) {\n\t\t\t'
                      'memcpy(s_programConstants.c[rows.first], s_constants[rows.first], rows.count * 16);\n\t\t\t'
                      'jet2_gxm_constant_rows(sizeof(VertexHeader) / 16 + rows.first, rows.count);', prepare)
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
        # the look goes to the worker while the entry was never found changed; else the draw reads the two words itself
        device = patched('device.cpp')
        kept = function(device, 'static bool DrawKept(')
        self.assertIn('const bool sampleSame = (!e.changes &&\n\t\t\t'
                      'jet2::device::tracker.look_later(e.samples, e.verify, { vertices, vertexBytes }, '
                      '{ indices, indexBytes }, buffer->Data, vertexWritten)) ||\n\t\t'
                      'e.samples.same_at_next_place(vertices, vertexBytes, indices, indexBytes);', kept)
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

    def test_a_draw_from_the_table_checks_what_the_long_way_checks_and_the_long_way_drops_the_copy_first(self):
        device = patched('device.cpp')
        hot = function(device, 'static int DrawHot(')
        for check in ('indexWritten != hot.index_written || vertexWritten != hot.vertex_written',
                      'jet2::device::tracker.schedule.frame() - hot.turn', 'tracker.suspected(e->verify)',
                      'jet2::device::tracker.look_later(words, hot.next_place, e->verify',
                      '!jet2::device::GeometrySample::same_next(words, hot.next_place, vertices, vertexBytes, indices, indexBytes)',
                      # a change this draw found itself is hashed by the long way
                      'jet2::device::tracker.suspect(e->verify);'):
            self.assertIn(check, hot)
        # the words are looked at every second frame; the writes, the turn and the suspects at every use
        looks = hot.index('const bool looks = s_kept.looks_in(slot, jet2::device::tracker.schedule.frame());')
        self.assertLess(hot.index('tracker.suspected(e->verify)'), looks)
        self.assertLess(looks, hot.index('if (looks && !jet2::device::tracker.look_later('))
        kept = function(device, 'static bool DrawKept(')
        dropped = kept.index('s_kept.forget(key);')
        self.assertLess(kept.index('tracker.geometry_demoted(buffer->Data)'), kept.index('DrawHot(key,'))
        self.assertLess(dropped, kept.index('GeometryEntry & e = s_recentGeometry.of('))
        self.assertLess(kept.index('Changed(e);'), kept.index('KeepHot(key, e);'))
        # an entry found changed once is never copied, and the sweep that erases entries clears the copies first
        self.assertIn('if (e.changes || ', function(device, 'static void KeepHot('))
        sweep = function(device, 'static void GeometryFrame() {')
        self.assertLess(sweep.index('s_kept.clear();'), sweep.index('it = s_geometry.erase(it);'))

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

    def test_the_fog_setting_changes_the_constants_and_no_shader(self):
        device = patched('device.cpp')
        # the draw's state, and so its shaders, are the same with the fog off
        self.assertNotIn('if (g_options.noFog) D3D__RenderState[RS_FOGENABLE] = 0;', device)
        prepare = function(device, 'static bool Prepare(')
        self.assertNotIn('g_options.noFog << 1', prepare)
        # a change of the setting has the constants made again
        marked = prepare.index('jet2::device::prepared_parts.changed(jet2::device::kPartPixelConstants);')
        self.assertLess(marked, prepare.index('prepared_parts.pixel_constants_unchanged('))
        # and they are made from the values without fog, not from the state's
        read = prepare.index('now.fogDensity = rs[RS_FOGDENSITY];')
        off = prepare.index('now.fogDensity = none.density;')
        used = prepare.index('pc.alphaReference[1] = AsFloat(now.fogStart);')
        self.assertTrue(read < off < used)
        self.assertNotIn('AsFloat(rs[RS_FOG', prepare)

    def test_the_pixel_key_clears_the_words_it_uses(self):
        shaders = patched('shaders.cpp')
        make = function(shaders, 'void MakePixelKey(uint32_t * key, bool combiners, const int * dimensions) {')
        self.assertIn('static_assert(PIXEL_KEY_HDR < 48', make)
        self.assertIn('memset(key, 0, 48 * sizeof *key);', make)
        self.assertNotIn('PIXEL_KEY_SIZE * sizeof *key', make)
        device = patched('device.cpp')
        self.assertIn('static_assert(PIXEL_KEY_USED == 48', device)
        self.assertIn('\tstatic uint32_t pixelKey[PIXEL_KEY_SIZE];', device)
        # by the draw that needs a new shader, and for a dump that prints the key of a shader the memo knew
        self.assertEqual(device.count('MakePixelKey(pixelKey, s_pixelShader != nullptr, dimensions);'), 2)
        self.assertEqual(device.count('MakePixelKey('), 2)
        self.assertIn('if (Dumping() && !jet2_keyMade) {', device)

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
        # the early returns come first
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

    def test_a_kept_mesh_hands_the_games_vertex_types_over_and_counts_what_the_arena_gave(self):
        device = patched('device.cpp')
        watch = function(device, 'static void Watch(')
        handed = watch.index('jet2_gxm_vertex_types(types, attributes);')
        made = watch.index('g_gpu->CreateGeometry(')
        self.assertLess(handed, made)
        self.assertIn('types[i] = CurrentLayout().slot[i].type;', watch[:handed])
        self.assertIn('\te.bytes = jet2_gxm_geometry_bytes(bytes);\n\ts_geometryBytes += e.bytes;\n', watch[made:])
        # what a frame may convert is counted as before
        self.assertIn('s_keepRoom -= std::min(s_keepRoom, bytes);', watch)
        self.assertLess(device.index('extern "C" void jet2_gxm_vertex_types('), device.index('static void Watch('))

    def test_a_refused_geometry_ends_the_keeping_and_unused_ones_go_at_the_next_frame(self):
        device = patched('device.cpp')
        watch = function(device, 'static void Watch(')
        made = watch.index('g_gpu->CreateGeometry(')
        refused = watch.index('\tif (!e.geometry) {\n\t\ts_keepPolicy.refused(s_drawFrame);\n\t\ts_keepRoom = 0;\n'
                              '\t\treturn;\n\t}\n')
        self.assertTrue(made < refused < watch.index('s_keepRoom -= '))
        frame = function(device, 'static void GeometryFrame() {')
        room = frame.index('s_keepRoom = s_keepPolicy.may_keep(s_drawFrame) ? KEEP_A_FRAME : 0;')
        age = frame.index('const unsigned age = s_keepPolicy.age_to_drop(s_drawFrame, s_geometryBytes);\n\tif (!age) return;')
        self.assertTrue(room < age < frame.index('if (s_drawFrame - e.frame > age) {'))
        self.assertNotIn('% 512', frame)

    def test_a_texture_that_is_no_target_is_not_looked_up(self):
        device = patched('device.cpp')
        self.assertIn('static jet2::device::TargetMap<Target *> s_colourTargets;', device)
        self.assertIn('static jet2::device::TargetMap<bool> s_sceneTargets;', device)
        # the hooks' include comes before the first of them
        self.assertLess(device.index('device/hooks.h"'), device.index('TargetMap<Target *>'))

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
        # as wide as before, and a fade still covers it from side to side.
        device = patched('device.cpp')
        self.assertIn('\tif (b.colour != BackTarget() && s_sceneTargets.count(s_renderTarget->Data) &&\n'
                      '\t    !jet2_boost_view(b.colour->width, b.colour->height) &&', function(device, 'static bool Prepare('))
        for name in ('static Place PlaceQuick(UINT count) {', 'static Place PlaceOf(',
                     'static bool StateMayStretch('):
            self.assertEqual(function(device, name).count('jet2_boost_view(target.width, target.height)'), 1, name)
        first = min(device.index(name) for name in ('static Place PlaceQuick(', 'static bool Prepare('))
        self.assertLess(device.index('static bool jet2_boost_view(UINT width, UINT height) {'), first)

    def test_the_small_picture_is_blurred_once(self):
        device = patched('device.cpp')
        made = function(device, 'static void jet2_shrink_now() {')
        self.assertIn('ps = g_gpu->CreateShader(gpu::STAGE_PIXEL, jet2::device::kShrinkBlurPixel, 0);', made)
        # the port's vertex program makes the seventeen coordinates, over the three bands of rows
        self.assertIn('vs = g_gpu->CreateShader(gpu::STAGE_VERTEX, jet2::device::kShrinkBlurVertex, 0);', made)
        self.assertIn('jet2::device::shrink_constants((float)dst->hostWidth, (float)dst->hostHeight)', made)
        self.assertIn('d.indices = jet2::device::kShrinkIndices;', made)
        self.assertIn('d.indexCount = 18;', made)
        self.assertIn('d.vertexConstants = &k;', made)
        self.assertNotIn('d.pixelConstants', made)
        # the port's vertex program makes the seventeen coordinates, over the three bands of rows
        self.assertIn('vs = g_gpu->CreateShader(gpu::STAGE_VERTEX, jet2::device::kShrinkBlurVertex, 0);', made)
        self.assertIn('jet2::device::shrink_constants((float)dst->hostWidth, (float)dst->hostHeight)', made)
        self.assertIn('d.indices = jet2::device::kShrinkIndices;', made)
        self.assertIn('d.indexCount = 18;', made)
        self.assertIn('d.vertexConstants = &k;', made)
        self.assertNotIn('d.pixelConstants', made)
        self.assertIn('dst->jet2_blurred = true;',
                      function(device, 'extern "C" void HostShrinkScene(void * from, void * to) {'))
        self.assertIn('if (info.width * 2 <= s_guestWidth && !target->jet2_blurred) {',
                      function(device, 'static bool Prepare('))
        self.assertLess(device.index('/shrink_shader.h"'), device.index('jet2::device::kShrinkBlurPixel'))

    def test_the_boosts_picture_is_one_opaque_draw_in_place(self):
        device = patched('device.cpp')
        draw = function(device, 'extern "C" void HostBoostPicture(void * bump, void * ghost, void * scene, float fade, '
                                'DWORD alpha, const float * matrix, float depth, DWORD address) {')
        self.assertEqual(draw.count('g_gpu->Submit(d);'), 1)
        self.assertNotIn('NextScene', draw)
        for part in ('kBoostPictureVertex', 'kBoostPicturePixel', 'boost_constants(', 'CurrentTargets()',
                     'RS_ZBIAS', 'FixedState(', 'd.state.blendEnable = 0;',
                     'd.state.cull = gpu::CULL_NONE;', 's_scaleScene = true;'):
            self.assertIn(part, draw)
        # the depth is the second quad's: the blend is gone, but the state's depth test and write stay
        self.assertLess(draw.index('FixedState('), draw.index('d.state.blendEnable = 0;'))
        # the bump map is read with the first quad's address modes, and no state of the game's is written
        self.assertIn('d.samplers[0].address[i] =', draw)
        self.assertNotIn('D3D__TextureState', draw)
        self.assertLess(device.index('/boost_shader.h"'), device.index('kBoostPictureVertex'))
        self.assertLess(device.index('/boost_picture.h"'), device.index('boost_constants('))

    def test_a_setting_of_the_pause_screen_waits_for_the_device_thread_first(self):
        # g_options is what the device thread draws with, and it may still be playing the frame before (spec M30-D21)
        window = patched('window.cpp')
        change = function(window, 'extern "C" void HostGraphicsChange(int item, int direction) {')
        self.assertLess(change.index('jet2_calls_wait_played();'), change.index('ReadOptions();'))
        self.assertEqual(window.count('jet2_calls_wait_played();'), 1)
        self.assertLess(window.index('extern "C" void jet2_calls_wait_played(void);'), window.index(change))

    def test_the_change_tests_read_their_inputs_where_they_lie_first(self):
        prepare = function(patched('device.cpp'),
                           'static bool Prepare(uint16_t attributes, Place place, DrawRecord & r) {')
        # the three places that give a stage a scale or a blur each say so (a fourth would have to)
        self.assertEqual(prepare.count('scales[i][0] = '), 2)
        self.assertEqual(prepare.count('blur[i][0] = '), 1)
        self.assertEqual(prepare.count('jet2_scaled = 1;'), 2)
        self.assertEqual(prepare.count('jet2_scaled |= '), 1)
        # each test is asked before its inputs are built, and the test of the built inputs answers when it cannot
        self.assertLess(prepare.index('pixel_constants_unchanged(jet2_scaled != 0)'),
                        prepare.index('pixel_constants(jet2_scales, !jet2_scaled)'))
        self.assertLess(prepare.index('geometry_unchanged('),
                        prepare.index('prepared_parts.geometry(jet2_geometry)'))
        self.assertLess(prepare.index('vertex_key_unchanged(&last'), prepare.index('GxmKey key = {'))


if __name__ == '__main__':
    unittest.main()
