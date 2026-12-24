"""Every symbol Jet2's device layer (host/device.cpp, host/textures.cpp, host/shaders.cpp) defines and another object
file uses, with what the game's call of it does when the device layer has its own thread (spec M30-D1,
docs/superpowers/specs/2026-12-23-m30-device-thread-design.md). generate.py writes the renames and the trampolines from
it; check_entries.py stops the build when a symbol is used and not listed here, or a rename did not happen.

ENTRIES: (symbol, name, kind, reason): the linker's symbol, the source name (the same for a C function), the kind and
why. The kinds:
  direct        runs Jet2's function on the caller's thread
  recorded      its arguments are copied into the call ring; the device thread runs it
  game          answered on the game thread from a copy the entry points keep
  waiting       waits for the device thread, then runs Jet2's function: a generated trampoline (generate.py)
  waiting_cxx   the same for a C++ name, written out with its types (entry_points_cxx.cpp)
  split         a hand-written function of ours (entry_points_resources.cpp) that answers on the game thread and waits
                only where its decision says (spec M30 section 11)
  not_an_entry  data, or shared C++ runtime code a device-layer object happens to hold
The order of the waiting entries, then the split ones, gives their indexes in the log's counts (waiting_names.h)."""

KINDS = ('direct', 'recorded', 'game', 'waiting', 'waiting_cxx', 'split', 'not_an_entry')

# What the forced header also renames: the arrays the device layer reads become its own copies (spec M30-D4), and the
# two questions it asks the game in the middle of a draw are answered from the last recorded context (spec M30-D6).
RENAMED_DATA = [('D3D__RenderState', 'jet2dev_RenderState'), ('D3D__TextureState', 'jet2dev_TextureState'),
                ('D3D__IndexData', 'jet2dev_IndexData')]
RENAMED_GAME_FUNCTIONS = ['HostCurrentDrawAction', 'HostDrawActionObject']

# Functions calls_patches.py inserts into device.cpp for the entry points to call: the game's half of SetTransform and
# the replay's half of SetPixelShader (spec M30-D5), what the split entries need (spec M30-D13 to D15) and Present's
# two parts and the values that cross between them (spec M30-D18, D19). They are no entry of the game's.
ADDED_BY_EDITS = ['jet2_SetTransform_game', 'jet2dev_set_pixel_shader', 'jet2dev_single_stream',
                  'jet2dev_bind_targets', 'jet2dev_bound_targets', 'jet2game_bar', 'jet2dev_present',
                  'jet2dev_frame_flags', 'jet2game_frame_flags', 'jet2game_tick_rate_pending', 'jet2game_take_parent']


def _functions(kind, reason, *names):
    """Entries whose symbol is their name."""
    return [(name, name, kind, reason) for name in names]


def _mangled(kind, reason, *pairs):
    """Entries of C++ functions: (symbol, source name)."""
    return [(symbol, name, kind, reason) for symbol, name in pairs]


# ---- recorded ------------------------------------------------------------------------------------------------------

_RECORDED = _functions(
    'recorded', 'A hot call of a frame: its arguments are copied into the call ring for the device thread.',
    'D3DDevice_Begin', 'D3DDevice_Clear', 'D3DDevice_DrawIndexedVertices', 'D3DDevice_DrawVertices',
    'D3DDevice_DrawVerticesUP', 'D3DDevice_End', 'D3DDevice_LightEnable', 'D3DDevice_SetIndices', 'D3DDevice_SetLight',
    'D3DDevice_SetMaterial', 'D3DDevice_SetShaderConstantMode', 'D3DDevice_SetStreamSource', 'D3DDevice_SetTexture',
    'D3DDevice_SetTransform', 'D3DDevice_SetVertexData2f', 'D3DDevice_SetVertexData4f', 'D3DDevice_SetVertexShader',
    'D3DDevice_SetVertexShaderConstant', 'D3DDevice_SetViewport', 'HostBackdrop', 'HostEndScene',
    'HostShrinkScene', 'HostBoostPicture')

# ---- answered on the game thread -----------------------------------------------------------------------------------

_GAME = _functions(
    'game', 'Answered from the matrices the game thread gave SetTransform, which the device layer stores unchanged.',
    'D3DDevice_GetTransform')

# ---- waiting -------------------------------------------------------------------------------------------------------

_WAITING = (
    _functions('waiting', 'A create: it changes the device layer\'s tables and memory that a later draw uses.',
               'D3DDevice_CreateImageSurface', 'D3DDevice_CreateIndexBuffer', 'D3DDevice_CreatePixelShader',
               'D3DDevice_CreateTexture', 'D3DDevice_CreateVertexBuffer', 'D3DDevice_CreateVertexShader',
               'D3DDevice_CreateVolumeTexture') +
    _functions('waiting', 'It changes or frees a resource that an unplayed draw may name.',
               'D3DDevice_DeletePixelShader', 'D3DDevice_DeleteVertexShader', 'D3DResource_Register',
               'D3D_AllocContiguousMemory', 'D3D_FreeContiguousMemory') +
    _functions('waiting', 'It gives the game memory to write that an unplayed draw may still read.',
               'D3DSurface_LockRect', 'D3DTexture_LockRect', 'D3DVolumeTexture_LockBox') +
    _functions('waiting', 'It reads or changes what the device layer has bound, so every earlier call is played first.',
               'D3DDevice_CopyRects', 'D3DDevice_GetTexture2') +
    _functions('waiting', 'It runs the renderer or answers from it, so the device thread must have played everything.',
               'D3DDevice_Reset', 'Direct3D_CreateDevice', 'HostGraphicsShowing') +
    _functions('waiting', 'The game calls it nowhere: a wait is exact for it and it needs no record.',
               'D3DDevice_DrawIndexedVerticesUP') +
    _functions('waiting', 'It writes a header that an unplayed draw may name, at load time.',
               'XGSetIndexBufferHeader', 'XGSetSurfaceHeader', 'XGSetVertexBufferHeader'))

_WAITING_CXX = (
    _mangled('waiting_cxx', 'A setting that reaches the renderer, or what a draw reads.',
             ('_Z12HostSetVSyncb', 'HostSetVSync'), ('_Z14HostMaxSamplesv', 'HostMaxSamples'),
             ('_Z14HostHdrChangedv', 'HostHdrChanged')) +
    _mangled('waiting_cxx', 'It writes a 64-bit time that the device layer reads while drawing.',
             ('_Z18HostHdrPeakChangedv', 'HostHdrPeakChanged')))

# ---- split ---------------------------------------------------------------------------------------------------------

_SPLIT = (
    _functions('split', 'A buffer the game writes again is dynamic: its lock answers without a wait (spec M30-D13).',
               'D3DVertexBuffer_Lock') +
    _functions('split', 'With another reference left it only counts; the last one waits (spec M30-D14).',
               'D3DResource_Release') +
    _functions('split', 'The game thread takes and drops the references; the device thread binds (spec M30-D14).',
               'D3DDevice_SetRenderTarget') +
    _functions('split', 'It asks whether the target the game thread bound last is wide (spec M30-D15).',
               'HostHudBar', 'HostWindowBar') +
    _functions('split', 'The device thread plays the device part of Present while the game goes on (spec M30-D20).',
               'D3DDevice_Swap') +
    _functions('split', 'The pacing and ticks are the game thread\'s; a new tick rate waits (spec M30-D21).',
               'HostSkipDraw'))

# ---- direct --------------------------------------------------------------------------------------------------------

_DIRECT = (
    _functions('direct', 'It only stores into the game\'s own state arrays, whose changed words travel with each draw.',
               *[f'D3DDevice_SetRenderState_{name}' for name in (
                   'BackFillMode', 'CullMode', 'DoNotCullUncompressed', 'Dxt1NoiseEnable', 'EdgeAntiAlias',
                   'FillMode', 'FogColor', 'FrontFace', 'LineWidth', 'LogicOp', 'MultiSampleAntiAlias',
                   'MultiSampleMask', 'MultiSampleMode', 'MultiSampleRenderTargetMode', 'NormalizeNormals',
                   'OcclusionCullEnable', 'PSTextureModes', 'RopZCmpAlwaysRead', 'RopZRead', 'ShadowFunc',
                   'StencilCullEnable', 'StencilEnable', 'StencilFail', 'TextureFactor', 'TwoSidedLighting',
                   'VertexBlend', 'YuvEnable', 'ZBias', 'ZEnable')],
               *[f'D3DDevice_SetTextureState_{name}' for name in (
                   'BorderColor', 'BumpEnv', 'ColorKeyColor', 'TexCoordIndex')]) +
    _functions('direct', 'It does nothing: the game writes the state array itself.', 'D3DDevice_SetRenderState_Simple') +
    _functions('direct', 'It runs on the game\'s array and copy of the shader, and the device\'s copy follows in order.',
               'D3DDevice_SetPixelShader', 'D3DDevice_SetPixelShaderConstant') +
    _functions('direct', 'It is arithmetic on a resource\'s header, which it only reads.',
               'D3DResource_GetType', 'D3DSurface_GetDesc', 'D3DTexture_GetLevelDesc') +
    _functions('direct', 'It counts a reference, which only the game thread changes (spec M30-D14).',
               'D3DResource_AddRef') +
    _functions('direct', 'It makes a header of its own from the texture\'s and counts a reference (spec M30-D14).',
               'D3DTexture_GetSurfaceLevel') +
    _functions('direct', 'It counts a reference to a surface that only CreateDevice and Reset set (spec M30-D14).',
               'D3DDevice_GetBackBuffer', 'D3DDevice_GetDepthStencilSurface') +
    _functions('direct', 'It answers a constant or does nothing: no state the device thread uses.',
               'D3DDevice_AddRef', 'D3DDevice_Release', 'D3DDevice_GetGammaRamp', 'D3DDevice_SetGammaRamp',
               'D3DDevice_GetTile', 'D3DDevice_SetTile', 'Direct3DCreate8', 'Direct3D_CheckDepthStencilMatch',
               'Direct3D_CheckDeviceFormat', 'Direct3D_EnumAdapterModes', 'Direct3D_GetAdapterModeCount',
               'Direct3D_GetDeviceCaps', 'Direct3D_SetPushBufferSize') +
    _functions('direct', 'The clock, or a call other threads make, and a waiting entry is for the game thread alone.',
               'D3DDevice_BlockUntilVerticalBlank', 'D3DDevice_GetRasterStatus', 'D3DDevice_SetVerticalBlankCallback',
               'HostFast', 'HostTraceOn') +
    _mangled('direct', 'The clock, or a call other threads make, and a waiting entry is for the game thread alone.',
             ('_Z15HostGameSecondsv', 'HostGameSeconds'), ('_Z19HostLogAddressSpacePKc', 'HostLogAddressSpace'),
             ('_Z9HostTicksv', 'HostTicks')) +
    _functions('direct', 'It reads the game thread\'s own state.', 'HostFrameNumber', 'HostHudAway') +
    _functions('direct', 'It reads mod files only.', 'HostModGraffiti', 'HostTitleOnlineDrawn') +
    _functions('direct', 'It only stores a setting that Present reads on the game thread.', 'HostApplyDisplaySettings') +
    _mangled('direct', 'It only stores or reads a setting that Present or HostSkipDraw use on the game thread.',
             ('_Z11HostHdrPeakv', 'HostHdrPeak'), ('_Z12HostHdrShownv', 'HostHdrShown'),
             ('_Z15HostSetTickRatei', 'HostSetTickRate'), ('_Z17HostRemakeTargetsv', 'HostRemakeTargets'),
             ('_Z19HostPendingTickRatev', 'HostPendingTickRate')) +
    _mangled('direct', 'It sets an atomic flag and atomic generation counts.',
             ('_Z18HostTextureMissionv', 'HostTextureMission')) +
    _mangled('direct', 'It writes HLSL from the words given; it reads no state of the device (M52, shaders.cpp).',
             ('_Z19ProgramVertexSourceB5cxx11PKjjt', 'ProgramVertexSource')))

# ---- not entries ---------------------------------------------------------------------------------------------------

_STRING = '_ZNSt7__cxx1112basic_stringI{}St11char_traitsI{}ESaI{}EE'
_NARROW, _WIDE = _STRING.format('c', 'c', 'c'), _STRING.format('w', 'w', 'w')

_NOT_ENTRIES = (
    _functions('not_an_entry', 'Data, not a function.', 'g_burstRequested') +
    _mangled('not_an_entry', 'Shared C++ runtime code that happens to be emitted in a device-layer object.',
             ('__clang_call_terminate', '__clang_call_terminate'),
             (_NARROW + '10_M_replaceEjjPKcj', 'std::string::_M_replace'),
             (_NARROW + '9_M_mutateEjjPKcj', 'std::string::_M_mutate'),
             (_WIDE + '7reserveEj', 'std::wstring::reserve'),
             (_WIDE + '9_M_mutateEjjPKwj', 'std::wstring::_M_mutate')))

ENTRIES = _RECORDED + _GAME + _WAITING + _WAITING_CXX + _SPLIT + _DIRECT + _NOT_ENTRIES
