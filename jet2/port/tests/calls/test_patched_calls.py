#!/usr/bin/env python3
"""Jet2's host/device.cpp after every patch list and calls_patches.py (spec M30-D4, D5, D6, D13 to D15; plans M30b
task B2 and M30c task A1): calls/check_patches.py writes the patched copy into a temporary folder under $HOME/.cache,
which is deleted at once, and these tests read it. Needs a Jet2 clone (JET2). Run through jet2/port/tests/calls/run_py.sh."""
import importlib.util
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

PORT = Path(__file__).resolve().parents[2]
JET2 = Path(os.environ.get('JET2', '/mnt/c/Users/jaylo/jsrf-ref/Jet2'))
sys.path.insert(0, str(PORT / 'calls'))
import calls_patches  # noqa: E402

# Jet2's definitions of the recorded and game entries, as the entry points declare them (plan M30b): a change of these
# prototypes in Jet2 must stop the tests.
SIGNATURES = [
    'void __stdcall D3DDevice_DrawVertices(DWORD type, UINT first, UINT count) {',
    'void __stdcall D3DDevice_DrawVerticesUP(DWORD type, UINT count, const BYTE * data, UINT stride) {',
    'void __stdcall D3DDevice_DrawIndexedVertices(DWORD type, UINT count, const WORD * indices) {',
    'void __stdcall D3DDevice_Begin(DWORD type) {',
    'void __stdcall D3DDevice_SetVertexData2f(INT index, float a, float b) {',
    'void __stdcall D3DDevice_SetVertexData4f(INT index, float a, float b, float c, float d) {',
    'void __stdcall D3DDevice_End() {',
    'void __stdcall D3DDevice_SetTransform(DWORD state, const XMatrix * matrix) {',
    'void __stdcall D3DDevice_GetTransform(DWORD state, XMatrix * matrix) {',
    'void __stdcall D3DDevice_SetTexture(DWORD stage, XPixelContainer * texture) {',
    'void __stdcall D3DDevice_SetStreamSource(UINT stream, XResource * buffer, UINT stride) {',
    'void __stdcall D3DDevice_SetIndices(XResource * indices, UINT base) {',
    'void __stdcall D3DDevice_SetVertexShader(DWORD handle) {',
    'void __stdcall D3DDevice_SetVertexShaderConstant(INT index, const void * data, DWORD count) {',
    'void __stdcall D3DDevice_SetShaderConstantMode(DWORD mode) {',
    'LONG __stdcall D3DDevice_SetLight(DWORD index, const XLight * light) {',
    'LONG __stdcall D3DDevice_LightEnable(DWORD index, BOOL enable) {',
    'void __stdcall D3DDevice_SetMaterial(const XMaterial * material) {',
    'void __stdcall D3DDevice_SetViewport(const XViewport * viewport) {',
    'void __stdcall D3DDevice_Clear(DWORD count, const XRect * rects, DWORD flags, DWORD colour, float z, '
    'DWORD stencil) {',
    'extern "C" void HostBackdrop(int on) {',
    'extern "C" void HostEndScene(void) {',
    'extern "C" void HostShrinkScene(void * from, void * to) {',
    'extern "C" void HostBoostPicture(void * bump, void * ghost, void * scene, float fade, DWORD alpha, '
    'const float * matrix, float depth, DWORD address) {',
    # the split entries, and the direct one the SetRenderTarget half calls (spec M30-D13 to D15)
    'void __stdcall D3DVertexBuffer_Lock(XResource * buffer, UINT offset, UINT, BYTE ** data, DWORD) {',
    'ULONG __stdcall D3DResource_Release(XResource * r) {',
    'ULONG __stdcall D3DResource_AddRef(XResource * r) {',
    'void __stdcall D3DDevice_SetRenderTarget(XPixelContainer * colour, XPixelContainer * depth) {',
    'extern "C" float HostHudBar(void) {',
    'extern "C" float HostWindowBar(void) {',
    # the frame's split entries (spec M30 section 12)
    'void __stdcall D3DDevice_Swap(DWORD flags) {',
    'extern "C" int HostSkipDraw(void) {',
]

# The statements of Present (plan M30d's table; spec M30-D18), one short piece each in Jet2's order, with the parts a
# call of Present must include to run it ('' is both; the watchdog's time is the game part's by the spec).
PRESENT_STATEMENTS = [
    ('jet2_phase_present_begin();', ''),
    ('s_lastPresent = GetTickCount();', 'GAME'),
    ('double now = Seconds();', ''),
    ('if (next < now - 0.1) next = now;', 'GAME'),
    ('NextScene();', 'DEVICE'),
    ('Screenshot(', 'DEVICE'),
    ('g_gpu->EndFrame(', 'DEVICE'),
    ('ShowAtRenderScale();', 'DEVICE'),
    ('getenv("JSRF_TEST_SLOWDRAW")', 'DEVICE'),
    ('WaitUntil(next);', 'GAME'),
    ('g_gpu->Present();', 'DEVICE'),
    ('jet2_phase_present_end();', 'DEVICE'),
    ('jet2_gxm_log_stats();', 'DEVICE'),
    ('s_hdrShowing = -1;', 'DEVICE'),
    ('next += 1.0 / (REFRESH', 'GAME'),
    ('s_swapCount = s_swapCount + 1;', 'DEVICE'),
    ('s_vblankCount = s_vblankCount + 1;', 'GAME'),
    ('callback(&data);', 'GAME'),
    ('HostTextureFrame();', 'DEVICE'),
    ('HostWatchFrame();', 'DEVICE'),
    ('jet2::device::frame_end();', 'DEVICE'),
    ('GeometryFrame();', 'DEVICE'),
    ('HostSkipToMission();', 'GAME'),
    ('!HostPlaying();', 'GAME'),
    ('HostStageUp();', 'GAME'),
    ('if (!s_ticked) {', 'GAME'),
    ('TestFrame();', 'GAME'),
    ('InputLogFrame();', 'GAME'),
    ('HostLogWhere();', 'GAME'),
    ('HostDiscordFrame();', 'GAME'),
    ('HostSyncFrame();', 'GAME'),
    ('HostFrameRecord();', 'GAME'),
    ('HostPumpMessages();', 'GAME'),
    ('ApplyDisplaySettings();', 'GAME'),
    ('static double lastFrame, lastPresent;', 'DEVICE'),
    ('HostLog("hitch', 'DEVICE'),
    ('WindowTitle(', 'DEVICE'),
    ('HostLog("slow frame', 'DEVICE'),
    ('HostKeepCrashFilter();', 'DEVICE'),
]

# The two statements the edits add to Present (spec M30-D19): the game's count and the device's copies of the flags.
ADDED_TO_PRESENT = [
    ('jet2game_swapCount = jet2game_swapCount + 1;', 'GAME'),
    ('s_menu = jet2game_menu; s_stage = jet2game_stage;', 'GAME DEVICE'),
]


def load_check():
    """calls/check_patches.py, under a name of its own (device/ and gxm/ have a check_patches.py too)."""
    spec = importlib.util.spec_from_file_location('calls_check_patches', PORT / 'calls' / 'check_patches.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def patched_device():
    cache = Path.home() / '.cache'
    cache.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='jet2-calls-patched-', dir=cache) as out:
        result = subprocess.run([sys.executable, str(PORT / 'calls' / 'check_patches.py'), '--jet2', str(JET2),
                                 '--out', out], capture_output=True, text=True)
        if result.returncode:
            raise AssertionError(result.stdout + result.stderr)
        return (Path(out) / 'device.cpp').read_text(encoding='latin-1')


def function(text, signature):
    """One function's text, from its signature to the brace that closes it at the start of a line."""
    start = text.index(signature)
    return text[start:text.index('\n}\n', start) + 3]


def unedited_device():
    """host/device.cpp after every patch list before calls_patches.py, read into memory only."""
    check = load_check()
    lists = (('build', check.device_check.build_host_edits()), ('gxm', check.device_check.load_gxm_patches()),
             ('device', check.device_check.device_patches.HOST_EDITS))
    files, errors = {'device.cpp': check.device_check.read(JET2 / 'host', 'device.cpp')}, []
    for label, edits in lists:
        check.device_check.apply(files, [e for e in edits if e[0] == 'device.cpp'], label, errors)
    if errors:
        raise AssertionError('\n'.join(errors))
    return files['device.cpp']


def gated_lines(body):
    """(line, parts) for every line of Present's body: the parts that a call of Present must include to run it, from the
    braces around it that open on a test of jet2_parts and from a test of its own."""
    open_blocks, found = [], []
    for line in body.split('\n'):
        code = line.split('//')[0]
        own = frozenset(re.findall(r'jet2_parts & JET2_PRESENT_(\w+)', code))
        found.append((line, own.union(*open_blocks)))
        for character in code:
            if character == '{':
                open_blocks.append(own)
            elif character == '}':
                open_blocks.pop()
    return found


def regions(text):
    """The spans where the two state arrays are the game's: from each GAME_ARRAYS to the next DEVICE_ARRAYS."""
    found, at = [], 0
    while (start := text.find(calls_patches.GAME_ARRAYS, at)) >= 0:
        at = text.index(calls_patches.DEVICE_ARRAYS, start) + len(calls_patches.DEVICE_ARRAYS)
        found.append((start, at))
    return found


class Guard(unittest.TestCase):
    def test_a_patched_copy_cannot_be_written_into_the_repository(self):
        check = load_check()
        self.assertTrue(check.inside_repository(check.REPO / 'build' / 'patched'))
        self.assertTrue(check.inside_repository(check.REPO))
        self.assertFalse(check.inside_repository(Path('/tmp/somewhere')))


@unittest.skipUnless((JET2 / 'host' / 'device.cpp').is_file(), 'no Jet2 clone')
class PatchedCalls(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = patched_device()
        cls.regions = regions(cls.text)

    def region_of(self, position):
        for start, end in self.regions:
            if start <= position < end:
                return start, end
        return None

    def test_init_state_writes_the_games_arrays_and_tells_the_engine(self):
        start = self.text.index('static void InitState() {\n')
        end = self.text.index('\n}\n', start)
        self.assertIsNotNone(self.region_of(start))
        self.assertEqual(self.region_of(end), self.region_of(start))
        self.assertEqual(function(self.text, 'static void InitState() {').count('jet2_calls_state_initialised();'), 1)
        self.assertEqual(self.text.count('jet2_calls_state_initialised()'), 1)

    def test_the_setters_store_into_the_games_arrays(self):
        setters = [m.start() for m in re.finditer(r'STATE_SETTER\(', self.text)]
        self.assertEqual(len(setters), 30)   # the macro and its 29 uses
        states = [self.text.index(f'void __stdcall D3DDevice_SetTextureState_{name}(')
                  for name in ('TexCoordIndex', 'BorderColor', 'ColorKeyColor', 'BumpEnv')]
        found = {self.region_of(position) for position in setters + states}
        self.assertEqual(len(found), 1)
        self.assertNotIn(None, found)

    def test_the_pixel_shader_functions_run_on_the_games_arrays_and_copy(self):
        set_shader = self.text.index('void __stdcall D3DDevice_SetPixelShader(')
        constant = self.text.index('void __stdcall D3DDevice_SetPixelShaderConstant(')
        region = self.region_of(set_shader)
        self.assertIsNotNone(region)
        self.assertEqual(self.region_of(constant), region)
        define = self.text.index('#define s_pixelShader jet2game_pixelShader')
        undef = self.text.index('#undef s_pixelShader')
        self.assertTrue(region[0] < define < set_shader < constant < undef < region[1])
        self.assertIsNone(self.region_of(self.text.index('void __stdcall D3DDevice_DeletePixelShader(')))
        deleted = function(self.text, 'void __stdcall D3DDevice_DeletePixelShader(')
        self.assertIn('shader && s_pixelShader == shader->definition', deleted)
        self.assertIn('shader && jet2game_pixelShader == shader->definition) jet2game_pixelShader = nullptr;', deleted)
        self.assertIn('jet2_calls_pixel_shader(s_pixelShader);',
                      function(self.text, 'void __stdcall D3DDevice_SetPixelShader('))
        replayed = self.text.index('void jet2dev_set_pixel_shader(const void * definition) { '
                                   's_pixelShader = (const DWORD *)definition; }')
        self.assertGreater(replayed, region[1])
        self.assertEqual(self.text.count('static const DWORD * jet2game_pixelShader;'), 1)

    def test_the_switches_are_balanced_and_only_no_fog_writes_the_devices_arrays(self):
        for array in ('D3D__RenderState', 'D3D__TextureState'):
            switches = re.findall(rf'#pragma (push|pop)_macro\("{array}"\)', self.text)
            self.assertEqual(switches, ['push', 'pop'] * 3, array)   # InitState, the setters, the pixel shader
        self.assertEqual(len(self.regions), 3)
        writes = re.finditer(r'D3D__(?:RenderState|TextureState)(?:\[[^\]]*\])+\s*=[^=]|'
                             r'memcpy\(&?D3D__(?:RenderState|TextureState)', self.text)
        outside = [self.text[m.start():self.text.index('\n', m.start())] for m in writes
                   if not self.region_of(m.start())]
        self.assertEqual(sorted(outside), ['D3D__RenderState[RS_FOGENABLE] = 0;'] * 2 +
                         ['D3D__RenderState[RS_FOGENABLE] = fog;'] * 2)

    def test_set_transforms_game_half_is_a_function_of_its_own(self):
        replayed = function(self.text, 'void __stdcall D3DDevice_SetTransform(DWORD state, const XMatrix * matrix) {')
        self.assertNotIn('g_viewVolume', replayed)
        self.assertIn('GxmSet(&s_transforms[state], matrix, sizeof(XMatrix));', replayed)
        self.assertIn('s_projectionWrites++;', replayed)
        game = function(self.text, 'void jet2_SetTransform_game(DWORD state, const XMatrix * matrix) {')
        self.assertIn('g_viewVolume[2][1] = tangent;', game)
        self.assertIn('state == TS_PROJECTION', game)

    def test_the_five_draws_hand_the_recorded_caller_to_their_scope(self):
        self.assertNotIn('draw_scope(__builtin_return_address(0))', self.text)
        self.assertEqual(self.text.count('jet2_calls_draw_caller('), 5)
        self.assertEqual(self.text.count('draw_scope(jet2_calls_draw_caller(__builtin_return_address(0)));'), 5)

    def test_the_recorded_functions_keep_their_prototypes(self):
        for signature in SIGNATURES:
            self.assertEqual(len(re.findall('^' + re.escape(signature), self.text, re.M)), 1, signature)

    def test_a_draw_that_is_not_kept_reports_what_it_reads(self):
        self.assertEqual(self.text.count('jet2_calls_read('), 2)
        fetch = function(self.text, 'static uint16_t Fetch(')
        self.assertIn('if (!up) jet2_calls_read(base + (size_t)first * stride, (size_t)count * stride);', fetch)
        self.assertLess(fetch.index('jet2_calls_read('), fetch.index('FetchAttribute('))
        indexed = function(self.text, 'static void DrawIndices(')
        self.assertIn('if (!up) jet2_calls_read(indices, (size_t)count * sizeof(WORD));', indexed)
        self.assertTrue(indexed.index('DrawKept(') < indexed.index('jet2_calls_read(') < indexed.index('UINT low = '))

    def body(self, signature):
        """A function's lines after its signature, without the closing brace."""
        return function(self.text, signature).split('\n', 1)[1].rsplit('\n}', 1)[0]

    def test_jet2s_functions_are_what_the_halves_answer(self):
        """What the game thread's halves copy of Jet2's functions (spec M30-D13 to D15); a change in Jet2 stops here."""
        lock = self.body('void __stdcall D3DVertexBuffer_Lock(')
        self.assertIn('*data = (BYTE *)buffer->Data + offset;', lock)
        release = self.body('ULONG __stdcall D3DResource_Release(')
        for line in ('if (!r) return 0;', 'DWORD count = r->Common & XCOMMON_REFCOUNT;', 'if (!count) return 0;',
                     'r->Common--;', 'count--;', 'if (!count && (r->Common & XCOMMON_CREATED)) {', 'return count;'):
            self.assertIn(line, release)
        self.assertEqual(self.body('ULONG __stdcall D3DResource_AddRef('),
                         '\tr->Common++;\n\treturn r->Common & XCOMMON_REFCOUNT;')
        target = self.body('void __stdcall D3DDevice_SetRenderTarget(')
        for line in ('if (colour && colour != s_renderTarget) {', 'if (depth != s_depthStencil) {',
                     'if (depth) D3DResource_AddRef((XResource *)depth);'):
            self.assertIn(line, target)
        self.assertEqual(target.count('if (old) D3DResource_Release((XResource *)old);'), 2)
        self.assertEqual(self.body('extern "C" float HostHudBar('),
                         '\tif (s_menu || s_wideScale >= 1.0f || !CurrentTargets().colour->wide) return 0;\n'
                         '\treturn HudOut();')
        self.assertEqual(self.body('extern "C" float HostWindowBar('),
                         '\tif (s_wideScale >= 1.0f || !CurrentTargets().colour->wide) return 0;\n'
                         '\treturn HudOut();')
        self.assertIn('HostSizeOf(info.width, info.height, t->hostWidth, t->hostHeight, t->wide, '
                      's_sceneTargets.count(surface->Data) != 0);', self.body('static Target * ColourTarget('))
        # the game thread's copy of the vertex shader handle starts where Jet2's does
        self.assertIn('static DWORD s_vertexHandle = 2;\n', self.text)
        self.assertIn('if (stream < 16) s_streams[stream] = { buffer, stride };', self.body(
            'void __stdcall D3DDevice_SetStreamSource('))
        self.assertIn('s_baseVertex = base;', self.body('void __stdcall D3DDevice_SetIndices('))

    def test_the_single_stream_question_reads_only(self):
        answer = self.body('extern "C" int jet2dev_single_stream(DWORD handle) {')
        self.assertIn('HandleObject(handle - 1)', answer)
        self.assertIn('LayoutFromFvf(handle, layout);', answer)
        self.assertIn('VertexLayout layout;', answer)
        self.assertIn('layout.streams == 1', answer)
        for touched in ('s_fvfLayout', 's_fvfOfLayout', 's_vertexHandle', 'CurrentProgramObject', 'CurrentLayout'):
            self.assertNotIn(touched, answer)
        self.assertGreater(self.text.index('extern "C" int jet2dev_single_stream('),
                           self.text.index('static const VertexLayout & CurrentLayout() {'))

    def test_the_targets_are_bound_and_answered_by_functions_of_their_own(self):
        bind = self.body('void jet2dev_bind_targets(XPixelContainer * colour, XPixelContainer * depth) {')
        lines = self.body('void __stdcall D3DDevice_SetRenderTarget(').split('\n')
        # the viewport as Jet2's function ends: its last two lines, verbatim
        self.assertEqual(bind, '\ts_renderTarget = colour;\n\ts_depthStencil = depth;\n' + '\n'.join(lines[-2:]))
        bound = self.body('void jet2dev_bound_targets(XPixelContainer ** colour, XPixelContainer ** depth) {')
        self.assertEqual(bound, '\t*colour = s_renderTarget;\n\t*depth = s_depthStencil;')
        # in the same extern "C" block as Jet2's function: after it, before the block's next function
        start = self.text.index('void __stdcall D3DDevice_SetRenderTarget(')
        self.assertTrue(start < self.text.index('void jet2dev_bind_targets(') <
                        self.text.index('void __stdcall D3DDevice_SetViewport('))

    def test_a_levels_texture_is_taken_only_when_the_header_is_all_there_is_to_delete(self):
        take = self.body('void * jet2game_take_parent(void * surface) {')
        # the type first: a header the game made itself has no fields of the host's
        self.assertLess(take.index('XCOMMON_CREATED'), take.index('host->magic'))
        self.assertIn('if (host->magic != XHOST_MAGIC || host->memory || !host->parent) return nullptr;', take)
        self.assertIn('if ((host->parent->Common & XCOMMON_REFCOUNT) < 2) return nullptr;', take)
        # Jet2's release of a surface with neither memory nor parent touches the textures bound and the header
        release = self.body('ULONG __stdcall D3DResource_Release(XResource * r) {')
        self.assertIn('if (host->memory) {', release)
        self.assertIn('if (parent) D3DResource_Release(parent);', release)
        # in the extern "C" block of Release
        self.assertTrue(self.text.index('ULONG __stdcall D3DResource_Release(') <
                        self.text.index('void * jet2game_take_parent(') <
                        self.text.index('DWORD __stdcall D3DResource_GetType('))

    def test_reset_sizes_tells_the_engine_the_bound_targets(self):
        reset = self.body('static void ResetSizes(')
        self.assertIn('D3DResource_AddRef((XResource *)s_depthStencil);\n'
                      '\tjet2_calls_targets_bound(s_renderTarget, s_depthStencil);', reset)
        self.assertEqual(self.text.count('jet2_calls_targets_bound('), 1)

    def test_the_bars_question_is_answered_from_a_given_target(self):
        answer = self.body('extern "C" float jet2game_bar(const XPixelContainer * colour, int hud) {')
        self.assertIn('if ((hud && jet2game_menu) || s_wideScale >= 1.0f) return 0;', answer)
        self.assertIn('XDecodeTexture(colour)', answer)
        self.assertIn('HostSizeOf(info.width, info.height, width, height, wide, s_sceneTargets.count(colour->Data) '
                      '!= 0);', answer)
        self.assertIn('return HudOut();', answer)
        for touched in ('CurrentTargets', 'ColourTarget', 's_colourTargets', 's_renderTarget'):
            self.assertNotIn(touched, answer)

    def test_the_entry_points_header_is_included_once(self):
        self.assertEqual(self.text.count(f'#include "{calls_patches.DEVICE_SIDE}"'), 1)

    # ---- Present in two parts (spec M30-D18 to D21) -----------------------------------------------------------------

    PRESENT = 'static void Present(int jet2_parts = JET2_PRESENT_BOTH) {'

    def test_present_takes_the_parts_to_run_and_runs_both_by_default(self):
        self.assertEqual(self.text.count(self.PRESENT), 1)
        self.assertEqual(self.text.count('static void Present('), 1)
        self.assertIn('if (flags != 2) Present();', self.body('void __stdcall D3DDevice_Swap(DWORD flags) {'))

    def test_every_statement_of_present_is_there_once_and_in_the_same_order(self):
        for name, body in (('before', function(unedited_device(), 'static void Present() {')),
                           ('after', function(self.text, self.PRESENT))):
            positions = []
            for statement, _ in PRESENT_STATEMENTS:
                self.assertEqual(body.count(statement), 1, f'{name}: {statement}')
                positions.append(body.index(statement))
            self.assertEqual(positions, sorted(positions), name)

    def test_present_is_bracketed_into_its_two_parts(self):
        lines = gated_lines(function(self.text, self.PRESENT))
        for statement, parts in PRESENT_STATEMENTS + ADDED_TO_PRESENT:
            found = [gate for line, gate in lines if statement in line]
            self.assertEqual(found, [frozenset(parts.split())], statement)

    def test_the_game_sides_readers_name_the_games_copies(self):
        self.assertEqual(self.text.count('static bool jet2game_menu, jet2game_stage;'), 1)
        self.assertEqual(self.text.count('static volatile DWORD jet2game_swapCount;'), 1)
        self.assertIn('if (s_playStart < 0 && !jet2game_menu) {', function(self.text, 'static void TestFrame() {'))
        self.assertIn('extern "C" float HostHudAway(void) { return !jet2game_menu && HostHudHidden() ', self.text)
        self.assertIn('extern "C" unsigned long HostFrameNumber(void) { return (unsigned long)jet2game_swapCount; }',
                      self.text)
        self.assertEqual(self.text.count('XVBlankData data = { s_vblankCount, jet2game_swapCount, 0 };'), 2)
        self.assertNotIn('s_vblankCount, s_swapCount, 0', self.text)

    def test_the_device_sides_readers_keep_their_names(self):
        for signature, name in (('static void ReportFrameEnd(', 's_swapCount'), ('static void ReportFrameEnd(', 's_menu'),
                                ('static bool DumpingThisFrame() {', 's_swapCount'),
                                ('static Place PlaceQuick(', 's_menu'), ('static bool StateMayStretch(', 's_menu')):
            body = function(self.text, signature)
            self.assertIn(name, body, signature)
            self.assertNotIn('jet2game_', body, signature)

    def test_the_game_part_waits_before_the_display_settings_change(self):
        # s_display is declared after Present, so the wait stands at the start of the function that changes the targets
        apply_settings = self.body('static void ApplyDisplaySettings() {')
        self.assertIn('\tif (!s_display.pending || !g_gpu) return;\n\tjet2_calls_wait_played();', apply_settings)
        self.assertEqual(self.text.count('jet2_calls_wait_played();'), 1)

    def test_the_functions_after_present_answer_for_both_sides(self):
        after = self.text[self.text.index(self.PRESENT):self.text.index('namespace gpu {')]
        self.assertIn('extern "C" {\n', after)
        for line in ('void jet2dev_present(int parts) { Present(parts); }',
                     'void jet2dev_frame_flags(int menu, int stage) { s_menu = menu != 0; s_stage = stage != 0; }',
                     'void jet2game_frame_flags(int * menu, int * stage) { *menu = jet2game_menu; '
                     '*stage = jet2game_stage; }',
                     'int jet2game_tick_rate_pending(void) { return s_newTickRate != 0; }'):
            self.assertEqual(self.text.count(line), 1, line)
            self.assertIn(line, after, line)


if __name__ == '__main__':
    unittest.main()
