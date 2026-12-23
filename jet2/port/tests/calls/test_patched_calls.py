#!/usr/bin/env python3
"""Jet2's host/device.cpp after every patch list and calls_patches.py (spec M30-D4, D5, D6; plan M30b task B2):
calls/check_patches.py writes the patched copy into a temporary folder under /tmp, which is deleted at once, and these
tests read it. Needs a Jet2 clone (JET2). Run through jet2/port/tests/calls/run_py.sh."""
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
]


def load_check():
    """calls/check_patches.py, under a name of its own (device/ and gxm/ have a check_patches.py too)."""
    spec = importlib.util.spec_from_file_location('calls_check_patches', PORT / 'calls' / 'check_patches.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def patched_device():
    with tempfile.TemporaryDirectory(prefix='jet2-calls-patched-') as out:
        result = subprocess.run([sys.executable, str(PORT / 'calls' / 'check_patches.py'), '--jet2', str(JET2),
                                 '--out', out], capture_output=True, text=True)
        if result.returncode:
            raise AssertionError(result.stdout + result.stderr)
        return (Path(out) / 'device.cpp').read_text(encoding='latin-1')


def function(text, signature):
    """One function's text, from its signature to the brace that closes it at the start of a line."""
    start = text.index(signature)
    return text[start:text.index('\n}\n', start) + 3]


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

    def test_the_entry_points_header_is_included_once(self):
        self.assertEqual(self.text.count(f'#include "{calls_patches.DEVICE_SIDE}"'), 1)


if __name__ == '__main__':
    unittest.main()
