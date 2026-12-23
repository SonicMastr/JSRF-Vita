"""The edits of Jet2's host/device.cpp that split it between the game thread and the device thread (spec M30-D4 to D6 and
D13 to D15, docs/superpowers/specs/2026-12-23-m30-device-thread-design.md). The forced header rename.h gives the device layer its
own names; these edits make the parts the game thread runs write the game's state and tell the call engine
(calls/device_side.h) about the rest.

They are anchored on short, unique pieces of Jet2's text at JET2_COMMIT, or of text the lists before this one bring in
(config.PATCH_LISTS: this list is the last); check_patches.py verifies each against a clone.

HOST_EDITS: (file of host/, text, replacement, occurrences, why), applied by jet2/port/build (edits.py) to copies of
the files."""
from pathlib import Path

JET2_COMMIT = '837fa76'

DEVICE_SIDE = (Path(__file__).resolve().parent / 'device_side.h').as_posix()

# The two texts that switch the array names (spec M30-D4). The forced header renames D3D__RenderState and
# D3D__TextureState to the device's arrays; between these two, the names are the game's arrays again.
GAME_ARRAYS = (
    '// [jet2/port/calls] from here to the matching pop the two state arrays are the game\'s own, not the device\'s\n'
    '// (spec M30-D4): the game thread writes them, and the words that differ travel with the next draw\n'
    '#pragma push_macro("D3D__RenderState")\n#pragma push_macro("D3D__TextureState")\n'
    '#undef D3D__RenderState\n#undef D3D__TextureState\n'
    'extern "C" DWORD D3D__RenderState[RS_MAX];\nextern "C" DWORD D3D__TextureState[4][32];\n')
DEVICE_ARRAYS = ('#pragma pop_macro("D3D__TextureState")\n#pragma pop_macro("D3D__RenderState")\n'
                 '// [jet2/port/calls] the state arrays are the device\'s again\n')

# The functions the split entries call (spec M30-D13 to D15), inserted after the code of Jet2's they copy.

# After CurrentLayout: D13 copies a dynamic draw's vertices only when its layout reads stream 0 alone. The handle is the
# game thread's, so nothing of the device layer's bindings or its FVF layout is touched.
SINGLE_STREAM = """\
// [jet2/port/calls] Whether a vertex shader handle's layout reads stream 0 and no other (spec M30-D13): a draw from a
// dynamic buffer is then recorded with a copy of its vertices. The game thread calls it with its own copy of the handle;
// it only reads (the handle table under its lock, or the FVF bits).
extern "C" int jet2dev_single_stream(DWORD handle) {
\tif (handle & 1) {
\t\tconst VertexShaderObject * object = (const VertexShaderObject *)HandleObject(handle - 1);
\t\treturn object && object->layout.streams == 1;
\t}
\tVertexLayout layout;
\tLayoutFromFvf(handle, layout);
\treturn layout.streams == 1;
}
"""

# After D3DDevice_SetRenderTarget, inside its extern "C" block: the replay's half of it, and what the game thread's half
# reads back (spec M30-D14, D16).
BIND_TARGETS = """\
// [jet2/port/calls] The device thread's half of SetRenderTarget (spec M30-D14): the game thread has taken and dropped
// the references; this stores the two targets and sets the viewport as Jet2's function ends.
void jet2dev_bind_targets(XPixelContainer * colour, XPixelContainer * depth) {
\ts_renderTarget = colour;
\ts_depthStencil = depth;
\tXTextureInfo info = XDecodeTexture(s_renderTarget);
\ts_viewport = { 0, 0, info.width, info.height, 0, 1 };
}

// [jet2/port/calls] The bound targets, which the game thread's copy is set from and checked against (spec M30-D14,
// D16). Called on the game thread, while the device thread has nothing to play.
void jet2dev_bound_targets(XPixelContainer ** colour, XPixelContainer ** depth) {
\t*colour = s_renderTarget;
\t*depth = s_depthStencil;
}
"""

# After HostWindowBar: D15 answers both bars from the target the game thread bound last. "Wide" is what ColourTarget
# stores in a new target; no target is made, and s_colourTargets is not looked at (the device thread changes it).
BAR_QUESTION = """\
// [jet2/port/calls] HostHudBar's (hud 1) and HostWindowBar's (hud 0) answer for the colour target the game thread
// bound last (spec M30-D15). The game thread calls it, with no wait: s_menu is written by Present on the game thread and
// the scene targets change only in creates and releases, which run on the game thread with the call ring empty.
extern "C" float jet2game_bar(const XPixelContainer * colour, int hud) {
\tif ((hud && s_menu) || s_wideScale >= 1.0f) return 0;
\tconst XTextureInfo info = XDecodeTexture(colour);
\tUINT width, height;
\tbool wide;
\tHostSizeOf(info.width, info.height, width, height, wide, s_sceneTargets.count(colour->Data) != 0);
\tif (!wide) return 0;
\treturn HudOut();
}
"""


def before(anchor, text, why, count=1):
    return ('device.cpp', anchor, text + anchor, count, why)


def after(anchor, text, why, count=1):
    return ('device.cpp', anchor, anchor + text, count, why)


def replace(anchor, text, why, count=1):
    return ('device.cpp', anchor, text, count, why)


HOST_EDITS = [
    after('#include "png.h"\n',
          f'#include "{DEVICE_SIDE}"   // jet2/port/calls\n'
          'static const DWORD * jet2game_pixelShader;   // [jet2/port/calls] the pixel shader as the game thread set it '
          '(spec M30-D5)\n',
          'what the engine is told, and the game thread\'s copy of the pixel shader'),

    # InitState (inside CreateDevice, a waiting entry) sets the game's arrays; the engine then copies them over
    before('static void InitState() {\n', GAME_ARRAYS, 'the initial state is the game\'s arrays\''),
    after('\tfor (int i = 0; i < 4; i++) s_material.Diffuse[i] = 1;\n',
          '\tjet2_calls_state_initialised();   // [jet2/port/calls] the device\'s arrays and the game thread\'s '
          'matrices follow (spec M30-D4)\n', 'the device\'s arrays and the matrices are initialised too'),
    before('void * __stdcall Direct3DCreate8(UINT) {\n', DEVICE_ARRAYS, 'the end of InitState\'s region'),

    # the state setters stay direct: they store into the game's arrays on the game thread
    before('#define STATE_SETTER(name, index) \\\n', GAME_ARRAYS, 'the setters store into the game\'s arrays'),
    after('void __stdcall D3DDevice_SetTextureState_BumpEnv(DWORD stage, DWORD type, DWORD value) '
          '{ D3D__TextureState[stage][type] = value; }\n', DEVICE_ARRAYS, 'the end of the setters\' region'),

    # SetTransform: the culling planes are the game's, which reads them before the replay gets there (spec M30-D5)
    before('\t// the game culls against the 4:3 view it asked for: widen its two side planes to what the window shows\n',
           '}\n\n'
           "// [jet2/port/calls] The game's half of SetTransform (spec M30-D5): the game thread calls it with its own\n"
           '// pointer when it records the call, because its culling reads g_viewVolume before the replay.\n'
           'void jet2_SetTransform_game(DWORD state, const XMatrix * matrix) {\n',
           'the widening of the culling planes is a function of its own'),

    # the pixel shader: set on the game thread, on the game's arrays and a copy of s_pixelShader (spec M30-D5)
    after('\tif (shader && s_pixelShader == shader->definition) s_pixelShader = nullptr;\n',
          '\tif (shader && jet2game_pixelShader == shader->definition) jet2game_pixelShader = nullptr;   '
          "// [jet2/port/calls] the game thread's copy\n", 'a deleted shader is nobody\'s'),
    before('void __stdcall D3DDevice_SetPixelShader(DWORD handle) {\n',
           GAME_ARRAYS +
           '#define s_pixelShader jet2game_pixelShader   // [jet2/port/calls] and the shader is the game thread\'s copy\n',
           'the pixel shader\'s region'),
    after('\t\tD3D__RenderState[RS_PSINPUTTEXTURE] = shader->definition[56];\n\t}\n',
          '\tjet2_calls_pixel_shader(s_pixelShader);   // [jet2/port/calls] the device\'s copy follows in call order '
          '(spec M30-D5)\n', 'the device\'s copy'),
    after('\t\tif (((mappingFinal >> 4) & 15) == index) D3D__RenderState[RS_PSFINALCONSTANT1] = colour;\n\t}\n}\n',
          '#undef s_pixelShader\n' + DEVICE_ARRAYS +
          "// [jet2/port/calls] the device's own s_pixelShader, set when the record of SetPixelShader is played\n"
          'void jet2dev_set_pixel_shader(const void * definition) { s_pixelShader = (const DWORD *)definition; }\n',
          'the end of the pixel shader\'s region, and the replay\'s half'),

    # the draws are played on the device thread: their callers are the game thread's (spec M30-D6)
    replace('jet2::device::DrawScope draw_scope(__builtin_return_address(0));',
            'jet2::device::DrawScope draw_scope(jet2_calls_draw_caller(__builtin_return_address(0)));',
            'the draw\'s caller is the one recorded with it', 5),

    # check mode (spec M30-D10): what a draw that is not kept reads from the game's memory, as it reads it
    before('\t\tFetchAttribute(base + (size_t)first * stride + slot.offset, stride, slot.type, s_fetched.data() + at, '
           'width, count);\n',
           '\t\tif (!up) jet2_calls_read(base + (size_t)first * stride, (size_t)count * stride);   '
           '// [jet2/port/calls] check mode (spec M30-D10)\n', 'the vertex ranges a draw reads'),
    before('\tUINT low = 0xFFFFFFFF, high = 0;\n\tfor (UINT i = 0; i < count; i++) {\n'
           '\t\tlow = std::min<UINT>(low, indices[i]);\n',
           '\tif (!up) jet2_calls_read(indices, (size_t)count * sizeof(WORD));   '
           '// [jet2/port/calls] check mode (spec M30-D10)\n', 'the indices a draw reads'),

    # the split entries (spec M30-D13 to D15)
    after('\treturn s_fvfLayout;\n}\n', '\n' + SINGLE_STREAM, 'the game thread asks what a layout reads'),
    after('\ts_viewport = { 0, 0, info.width, info.height, 0, 1 };\n}\n', '\n' + BIND_TARGETS,
          'the replay\'s half of SetRenderTarget, and the bound targets'),
    after('\tD3DResource_AddRef((XResource *)s_depthStencil);\n',
          '\tjet2_calls_targets_bound(s_renderTarget, s_depthStencil);   // [jet2/port/calls] the game thread\'s copy '
          '(spec M30-D14)\n', 'ResetSizes binds the targets'),
    after('extern "C" float HostWindowBar(void) {\n'
          '\tif (s_wideScale >= 1.0f || !CurrentTargets().colour->wide) return 0;\n\treturn HudOut();\n}\n',
          BAR_QUESTION, 'the bars, answered from a target given'),
]


def host_edits():
    """HOST_EDITS, as a module of the build's patch lists gives them."""
    return list(HOST_EDITS)
