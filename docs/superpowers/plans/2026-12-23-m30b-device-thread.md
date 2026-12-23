# M30b: the device thread, phase 1 (implementation plan)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or
> superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Jet2's device layer (`host/device.cpp`, `host/textures.cpp`, `host/shaders.cpp`) runs on its own core: the
game thread records each hot Direct3D call into a ring and a device thread plays it, drawing exactly the same frames.

**Architecture:** The build renames the device layer's entry points (`jet2dev_<name>`) with a generated header forced
into its three files. Our code defines the real names: a recorded entry copies its arguments into a
single-producer ring, a waiting entry (generated assembly) first waits until the ring is played. The game's state
arrays stay the game's; the words that differ travel before each draw. Three modes: `inline` (no thread, the
reference), `thread`, `check`.

**Tech stack:** C++17 (portable core, PC tests with doctest in WSL, GCC and ThreadSanitizer), C++20 for the Vita
units (clang, `-mthumb -mfloat-abi=hard`), Python 3 for the build (`jet2/port/build`), ARM assembly generated at
build time.

**Spec:** `docs/superpowers/specs/2026-12-23-m30-device-thread-design.md` (D1 to D12, sections 3, 5, 6). Read it
first: this plan does not repeat its reasons. Where the two differ on a detail, this plan is the later text and says
so.

## Global constraints

- **Nothing of Jet2 is copied into this repository.** Jet2 (`C:\Users\jaylo\jsrf-ref\Jet2`,
  `/mnt/c/Users/jaylo/jsrf-ref/Jet2` in WSL, HEAD 837fa76) has no licence file. We hold only our own new files, build
  scripts that compile the user's clone, and anchored text edits (a short anchor of Jet2's text plus our inserted
  text). Never modify the clone. Never write a copy of a Jet2 file inside the repository, also not under an ignored
  folder; a test that needs a patched copy writes it under `$HOME/.cache` or `/tmp` and deletes it.
- **No game data, generated sources or build output are committed.** The generated header, assembly and name table
  are written into the build folder at build time.
- **Exactness.** `inline` mode must hand the renderer exactly the frames the build before it does, and `thread` the
  frames `inline` does. No floating-point expression of Jet2's is rewritten. A record carries bytes, never a
  recomputed value.
- **Jet2's text is changed only through an edit list** (`calls/calls_patches.py`), each entry with its reason, each
  anchor occurring exactly as often as the entry says.
- Human-readable code: descriptive names, small functions, one responsibility a file, a short comment on anything
  that is not obvious, with the spec's section (`spec M30-D4`). No clever tricks where a loop does.
- Warning-free with `-Wall -Wextra -Werror` (tests) and the port's flags.
- **Test first**: write the failing test, see it fail, implement, see it pass.
- One commit a task, on your worktree's branch, never pushed. End each message with
  `Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>`. Never `git add -A`; add files by name. Pass
  `-c diff.ignoreSubmodules=all` to git. Never `git stash`. LF line endings.
- **Do not run the whole port build** (`scripts/jet2_port_build.sh`): other work shares WSL. Compile checks of single
  files and the test scripts are fine (at most 8 jobs). No devkit, no `psp2ctrl`, no `psp2run`. Install and download
  nothing. No subagents.
- Vita kernel or libgxm facts come from `C:\Users\jaylo\.claude\skills\vita-sdk-reference\references\`
  (`System_Internals_Guide.md`, `Graphics_Internals_Guide.md`): grep it and cite the line; do not answer from memory.

## The two groups

Group A (C++) and Group B (Python and the build) are implemented at the same time in two worktrees and touch no file
in common. The main session merges them, builds the whole port and runs the device checks ("After the tasks").

| Group | Worktree | Files |
|---|---|---|
| A | `jet2-kept` (branch `claude/wt-jet2-kept`) | `jet2/port/calls/*.h`, `*.cpp`; `jet2/port/tests/calls/*.cpp`, `run.sh`; `jet2/port/platform/**`; `jet2/port/gxm/ring.*`, `render_platform_vita.cpp`; `jet2/port/host/platform_main.cpp`; `jet2/port/device/hooks.cpp` |
| B | `jet2-shaders` (branch `claude/wt-jet2-shaders`) | `jet2/port/calls/*.py`; `jet2/port/tests/calls/*.py`; `jet2/port/build/*.py` |

## Facts both groups use

### The entries (139 symbols; spec D1 as amended)

`nm` over the build's objects gives 139 symbols that the device layer's three files define and another object uses.
Their classes:

- **recorded** (21): `D3DDevice_Begin`, `D3DDevice_Clear`, `D3DDevice_DrawIndexedVertices`, `D3DDevice_DrawVertices`,
  `D3DDevice_DrawVerticesUP`, `D3DDevice_End`, `D3DDevice_LightEnable`, `D3DDevice_SetIndices`, `D3DDevice_SetLight`,
  `D3DDevice_SetMaterial`, `D3DDevice_SetShaderConstantMode`, `D3DDevice_SetStreamSource`, `D3DDevice_SetTexture`,
  `D3DDevice_SetTransform`, `D3DDevice_SetVertexData2f`, `D3DDevice_SetVertexData4f`, `D3DDevice_SetVertexShader`,
  `D3DDevice_SetVertexShaderConstant`, `D3DDevice_SetViewport`, `HostBackdrop`, `HostEndScene`.
- **game** (1): `D3DDevice_GetTransform`.
- **waiting**, C names (36, each gets a generated trampoline): `D3DDevice_CopyRects`, `D3DDevice_CreateImageSurface`,
  `D3DDevice_CreateIndexBuffer`, `D3DDevice_CreatePixelShader`, `D3DDevice_CreateTexture`,
  `D3DDevice_CreateVertexBuffer`, `D3DDevice_CreateVertexShader`, `D3DDevice_CreateVolumeTexture`,
  `D3DDevice_DeletePixelShader`, `D3DDevice_DeleteVertexShader`, `D3DDevice_DrawIndexedVerticesUP`,
  `D3DDevice_GetBackBuffer`, `D3DDevice_GetDepthStencilSurface`, `D3DDevice_GetTexture2`, `D3DDevice_Reset`,
  `D3DDevice_SetRenderTarget`, `D3DDevice_Swap`, `D3DResource_AddRef`, `D3DResource_Register`, `D3DResource_Release`,
  `D3DSurface_LockRect`, `D3DTexture_GetSurfaceLevel`, `D3DTexture_LockRect`, `D3DVertexBuffer_Lock`,
  `D3DVolumeTexture_LockBox`, `D3D_AllocContiguousMemory`, `D3D_FreeContiguousMemory`, `Direct3D_CreateDevice`,
  `HostGraphicsShowing`, `HostHudBar`, `HostShrinkScene`, `HostSkipDraw`, `HostWindowBar`, `XGSetIndexBufferHeader`,
  `XGSetSurfaceHeader`, `XGSetVertexBufferHeader`.
- **waiting**, C++ names (4, each a typed function in `entry_points_cxx.cpp`): `void HostSetVSync(bool)`
  (`_Z12HostSetVSyncb`), `int HostMaxSamples()` (`_Z14HostMaxSamplesv`), `void HostHdrChanged()`
  (`_Z14HostHdrChangedv`), `void HostHdrPeakChanged()` (`_Z18HostHdrPeakChangedv`).
- **direct**, C names (62): `D3DDevice_AddRef`, `D3DDevice_Release`, `D3DDevice_BlockUntilVerticalBlank`,
  `D3DDevice_GetGammaRamp`, `D3DDevice_SetGammaRamp`, `D3DDevice_GetRasterStatus`, `D3DDevice_GetTile`,
  `D3DDevice_SetTile`, `D3DDevice_SetPixelShader`, `D3DDevice_SetPixelShaderConstant`,
  `D3DDevice_SetVerticalBlankCallback`, `D3DDevice_SetRenderState_Simple`, the 29 `D3DDevice_SetRenderState_<Name>`
  (`BackFillMode`, `CullMode`, `DoNotCullUncompressed`, `Dxt1NoiseEnable`, `EdgeAntiAlias`, `FillMode`, `FogColor`,
  `FrontFace`, `LineWidth`, `LogicOp`, `MultiSampleAntiAlias`, `MultiSampleMask`, `MultiSampleMode`,
  `MultiSampleRenderTargetMode`, `NormalizeNormals`, `OcclusionCullEnable`, `PSTextureModes`, `RopZCmpAlwaysRead`,
  `RopZRead`, `ShadowFunc`, `StencilCullEnable`, `StencilEnable`, `StencilFail`, `TextureFactor`,
  `TwoSidedLighting`, `VertexBlend`, `YuvEnable`, `ZBias`, `ZEnable`), the four `D3DDevice_SetTextureState_<Name>`
  (`BorderColor`, `BumpEnv`, `ColorKeyColor`, `TexCoordIndex`), `D3DResource_GetType`, `D3DSurface_GetDesc`,
  `D3DTexture_GetLevelDesc`, `Direct3DCreate8`, `Direct3D_CheckDepthStencilMatch`, `Direct3D_CheckDeviceFormat`,
  `Direct3D_EnumAdapterModes`, `Direct3D_GetAdapterModeCount`, `Direct3D_GetDeviceCaps`,
  `Direct3D_SetPushBufferSize`, `HostApplyDisplaySettings`, `HostFast`, `HostFrameNumber`, `HostHudAway`,
  `HostModGraffiti`, `HostTitleOnlineDrawn`, `HostTraceOn`.
- **direct**, C++ names (9): `_Z11HostHdrPeakv`, `_Z12HostHdrShownv`, `_Z15HostGameSecondsv`, `_Z15HostSetTickRatei`,
  `_Z17HostRemakeTargetsv`, `_Z18HostTextureMissionv`, `_Z19HostLogAddressSpacePKc`, `_Z19HostPendingTickRatev`,
  `_Z9HostTicksv`.
- **not an entry** (6): `g_burstRequested` (data), `__clang_call_terminate`, and the four `std::basic_string`
  template members (`_ZNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEE10_M_replaceEjjPKcj`,
  `..._M_mutateEjjPKcj` for `char`, `...IwSt11char_traitsIwESaIwEE7reserveEj` and `..._M_mutateEjjPKwj` for
  `wchar_t`): shared C++ runtime code that happens to be emitted in a device-layer object.

Reasons, one for each class group, go into the table (`entries.py`); the spec's D1 has them. Three of this plan's
classes are later than the spec's first text and are in its amended D1: `HostSkipDraw` and the three
`XGSet...Header` wait (rare calls; a wait costs nothing when the ring is empty), and `HostHdrPeakChanged` waits (it
writes a 64-bit time the device layer reads while drawing).

### The renames (the forced header, device-layer files only)

- every recorded, game and waiting name `X` becomes `jet2dev_X` (`#define X jet2dev_X`), the C++ ones by their
  source names (`HostSetVSync`, `HostMaxSamples`, `HostHdrChanged`, `HostHdrPeakChanged`);
- `D3D__RenderState` becomes `jet2dev_RenderState`, `D3D__TextureState` `jet2dev_TextureState`, `D3D__IndexData`
  `jet2dev_IndexData`;
- `HostCurrentDrawAction` becomes `jet2dev_HostCurrentDrawAction`, `HostDrawActionObject`
  `jet2dev_HostDrawActionObject` (spec D6).

This plan differs from the spec's D2 in one detail: our own files are **not** compiled with the forced header. They
call the `jet2dev_` names by those names (`calls/device_layer.h`), so only Jet2's three files see the renames.

### Jet2's definitions (patched `host/device.cpp`; the prototypes our declarations must match)

```
void    D3DDevice_DrawVertices(DWORD type, UINT first, UINT count)
void    D3DDevice_DrawVerticesUP(DWORD type, UINT count, const BYTE * data, UINT stride)
void    D3DDevice_DrawIndexedVertices(DWORD type, UINT count, const WORD * indices)
void    D3DDevice_Begin(DWORD type)
void    D3DDevice_SetVertexData2f(INT index, float a, float b)
void    D3DDevice_SetVertexData4f(INT index, float a, float b, float c, float d)
void    D3DDevice_End()
void    D3DDevice_SetTransform(DWORD state, const XMatrix * matrix)          XMatrix is float m[4][4]
void    D3DDevice_GetTransform(DWORD state, XMatrix * matrix)
void    D3DDevice_SetTexture(DWORD stage, XPixelContainer * texture)
void    D3DDevice_SetStreamSource(UINT stream, XResource * buffer, UINT stride)
void    D3DDevice_SetIndices(XResource * indices, UINT base)                 XResource: Common, Data, Lock (3 DWORDs)
void    D3DDevice_SetVertexShader(DWORD handle)
void    D3DDevice_SetVertexShaderConstant(INT index, const void * data, DWORD count)   count registers of 16 bytes
void    D3DDevice_SetShaderConstantMode(DWORD mode)
LONG    D3DDevice_SetLight(DWORD index, const XLight * light)                returns 0
LONG    D3DDevice_LightEnable(DWORD index, BOOL enable)                      returns 0
void    D3DDevice_SetMaterial(const XMaterial * material)
void    D3DDevice_SetViewport(const XViewport * viewport)
void    D3DDevice_Clear(DWORD count, const XRect * rects, DWORD flags, DWORD colour, float z, DWORD stencil)
void    HostBackdrop(int on)
void    HostEndScene(void)
int     HostCurrentDrawAction(void ** vtable)     the game's: the action being drawn, -1 and a null vtable for none
void *  HostDrawActionObject(void)                the game's: that action, or null
```

All are `extern "C"`; `__stdcall` is nothing on ARM. `DWORD`, `UINT`, `INT`, `LONG`, `BOOL` are 32 bits, so our
declarations use `uint32_t`, `int32_t` and `const void *` and are the same call. `TS_MAX` is 10 (transform states
0 to 9), `RS_MAX` 146, the texture states are `[4][32]`. `SetVertexShaderConstant` stores registers
`index + 96 .. index + 96 + count - 1` of 192: a call whose first register is outside 0 to 191 does nothing, and a
count past 191 is cut.

## Group A: the C++

### Task A1: records and the state words

**Files:**
- Create: `jet2/port/calls/records.h`, `jet2/port/calls/state_words.h`, `jet2/port/calls/state_words.cpp`
- Test: `jet2/port/tests/calls/test_state_words.cpp`, `jet2/port/tests/calls/doctest_main.cpp`,
  `jet2/port/tests/calls/run.sh` (model: `jet2/port/tests/ring/run.sh`; output folder
  `$repo/build/jet2-calls-tests`; optimised with `-Wall -Wextra -Werror`, then ThreadSanitizer with
  `setarch "$(uname -m)" -R`)

**Produces:**

`records.h`, namespace `jet2::calls`: the record types of the call ring. Every record starts with
`jet2::gxm::RecordHeader` (`gxm/ring.h`: `uint16_t type, size`; type 0 is the ring's padding). Sizes are multiples
of 4. A record is copied into and out of the ring with `memcpy` (the ring's memory is 4-byte aligned and a test
host's pointers are 8 bytes): first the fixed part, then the tail.

```cpp
enum RecordType : uint16_t {
    kStateWords = 1, kContext, kDrawVertices, kDrawIndexedVertices, kDrawVerticesUP, kBegin, kVertexData2f,
    kVertexData4f, kEnd, kSetTransform, kSetTexture, kSetStreamSource, kSetIndices, kSetVertexShader,
    kSetVertexShaderConstant, kSetShaderConstantMode, kSetLight, kLightEnable, kSetMaterial, kSetViewport, kClear,
    kBackdrop, kEndScene, kPixelShader, kRecordTypes
};
```

| Record | Fixed part after the header | Tail |
|---|---|---|
| `StateWords` | `uint16_t first, count` | `count` words |
| `Context` | `int32_t action; void* vtable; void* object` | |
| `DrawVertices` | `uint32_t type, first, count; void* caller` | |
| `DrawIndexedVertices` | `uint32_t type, count; const void* indices; void* caller` | |
| `DrawVerticesUP` | `uint32_t type, count, stride; void* caller` | `count * stride` bytes of vertices |
| `Begin` | `uint32_t type` | |
| `VertexData2f` | `int32_t index; float a, b` | |
| `VertexData4f` | `int32_t index; float a, b, c, d` | |
| `End` | `void* caller` | |
| `SetTransform` | `uint32_t state` | 64 bytes |
| `SetTexture` | `uint32_t stage; void* texture` | |
| `SetStreamSource` | `uint32_t stream; void* buffer; uint32_t stride` | |
| `SetIndices` | `void* indices; uint32_t base` | |
| `SetVertexShader` | `uint32_t handle` | |
| `SetVertexShaderConstant` | `int32_t index; uint32_t count` | `count * 16` bytes |
| `SetShaderConstantMode` | `uint32_t mode` | |
| `SetLight` | `uint32_t index, bytes` | `bytes` (the light) |
| `LightEnable` | `uint32_t index, enable` | |
| `SetMaterial` | `uint32_t bytes` | `bytes` |
| `SetViewport` | `uint32_t bytes` | `bytes` |
| `Clear` | `uint32_t count, flags, colour; float z; uint32_t stencil; uint32_t rect_bytes` | `rect_bytes` (0 for no rectangles) |
| `Backdrop` | `int32_t on` | |
| `EndScene` | | |
| `PixelShader` | `const void* definition` | |

The engine does not know Jet2's structures: a light, a material, a viewport and the rectangles are bytes whose size
the entry point passes.

`state_words.h`: the 274 state words as one index space, and what differs.

```cpp
constexpr uint32_t kRenderStateWords = 146, kTextureStateWords = 128, kStateWords = 274;

// The words of the game's two arrays against a shadow of what the device's arrays hold or will hold once every
// record is played. Game thread only.
class StateShadow {
public:
    // Calls emit(first, values, count) for each run of words that differ, lowest first, and makes the shadow equal.
    // render: 146 words, texture: 128 words ([4][32] flattened; word 146 + stage * 32 + state).
    template <typename Emit> void flush(const uint32_t* render, const uint32_t* texture, Emit&& emit);
    void assume(const uint32_t* render, const uint32_t* texture);   // the shadow is these words now, nothing emitted
};
```

A run is consecutive differing words; it does not cross from the render states into the texture states. Compare
16 words at a time first (`jet2::device::words_differ`, `device/compare.h`: NEON on the Vita, portable elsewhere) and
look at single words only in a block that differs. `apply_state_words(uint32_t first, const uint32_t* values,
uint32_t count, uint32_t* render, uint32_t* texture)` stores a run into the device's arrays.

- [ ] **Step 1: tests first** (`test_state_words.cpp`), each failing before the code exists:
  1. equal arrays emit nothing;
  2. one differing render word (index 0, 57, 145 in turn) emits exactly `{index, 1, value}` and a second flush
     emits nothing;
  3. one differing texture word (stage 3, state 31) emits first 273, count 1;
  4. words 10, 11, 12 differing emit one run of 3; words 10 and 12 two runs;
  5. words 145 and 146 differing emit two runs (the arrays' boundary);
  6. a word changed and changed back between flushes emits nothing;
  7. after `assume` a flush of the same arrays emits nothing;
  8. `apply_state_words` of every emitted run onto a copy of the old arrays gives the new arrays (300 random
     changes with a fixed seed);
  9. `records.h`: `static_assert`s that every fixed part's size is a multiple of 4 and `kRecordTypes == 25`.
- [ ] **Step 2:** run `bash jet2/port/tests/calls/run.sh`; expect failures to compile. **Step 3:** implement.
  **Step 4:** run again: all pass, no warning. **Step 5:** commit (`jet2 port: the call ring's records and the
  state words that differ`).

### Task A2: the engine in `inline` mode, the entry points, the replay

**Files:**
- Create: `jet2/port/calls/device_layer.h`, `game_side.h`, `device_side.h`, `engine.h`, `engine.cpp`,
  `entry_points.cpp`, `replay.cpp`, `device_state.cpp`
- Test: `jet2/port/tests/calls/fake_device_layer.h`, `fake_device_layer.cpp`, `test_inline.cpp`

**Interfaces (exact names; Group B's edits and the build rely on them):**

`device_layer.h`: Jet2's renamed functions and the device's own arrays, all `extern "C"`. The prototypes are the
table above with `jet2dev_` before the name and plain types, plus:

```cpp
extern uint32_t jet2dev_RenderState[146];      // defined in device_state.cpp
extern uint32_t jet2dev_TextureState[4][32];
extern uint32_t* jet2dev_IndexData;
void jet2dev_set_pixel_shader(const void* definition);            // inserted into device.cpp by the edit list
void jet2_SetTransform_game(uint32_t state, const void* matrix);  // the game's half of SetTransform (edit list)
int   jet2dev_HostCurrentDrawAction(void** vtable);   // defined in replay.cpp: the last context played
void* jet2dev_HostDrawActionObject(void);
```

`game_side.h`: what the engine reads of the game, `extern "C"`: `uint32_t D3D__RenderState[146]`,
`uint32_t D3D__TextureState[4][32]`, `uint32_t* D3D__IndexData`, `int HostCurrentDrawAction(void**)`,
`void* HostDrawActionObject(void)`.

`device_side.h`: what the patched `device.cpp` and `device/hooks.cpp` call, `extern "C"`, defined in `engine.cpp`:

```cpp
void  jet2_calls_state_initialised(void);                 // the end of InitState (spec D4)
void  jet2_calls_pixel_shader(const void* definition);    // the end of D3DDevice_SetPixelShader (spec D5)
void* jet2_calls_draw_caller(void* fallback);             // DrawScope: the recorded draw's caller, else fallback
void  jet2_calls_read(const void* memory, size_t bytes);  // check mode (Task A4); nothing in the other modes
void  jet2_calls_before_announcement(void);               // jet2_memory_written / _releasing, first line (spec D8)
void  jet2_calls_enter_waiting(uint32_t index);           // the trampolines and the typed C++ stubs (spec D1)
```

`engine.h`, namespace `jet2::calls`:

```cpp
enum class Mode { Inline, Thread, Check };
struct Options { Mode mode = Mode::Inline; uint32_t ring_bytes = 128 * 1024; };
struct Platform;                      // Task A3
void start(const Options& options, Platform* platform);   // the game thread, before its first Direct3D call
void stop();                          // ends the device thread; tests and the process's end
Mode mode();
struct Counters { /* Task A5 */ };
```

**Behaviour (spec D4, D5, D6):**

- The thread that calls `start` is the game thread. An entry called on another thread, or before `start`, logs once
  (`calls: <name> called off the game thread`) and calls Jet2's function at once with no other step. Tell the game
  thread by its stack: `start` keeps the bounds of the caller's stack (`Platform`, Task A3; in this task a test seam),
  and "on the game thread" is `__builtin_frame_address(0)` inside them. No thread-local variable: the port's are
  emulated and cost a call.
- **The sync point** (one function): flush the state words (`StateShadow::flush` of `D3D__RenderState` and
  `D3D__TextureState`), then the context: call `HostCurrentDrawAction` and `HostDrawActionObject`, and when the
  triple differs from the last one sent, send a `Context`. In `inline` mode "send" is: apply to the device's arrays
  (`apply_state_words`) or store as the played context, at once.
- The sync point runs before `DrawVertices`, `DrawIndexedVertices`, `DrawVerticesUP`, `End`, `Clear`,
  `HostEndScene`, and in `jet2_calls_enter_waiting`.
- A recorded entry in `inline` mode then calls `jet2dev_<name>` with the caller's own pointers (no copy).
- The game's halves, on the game thread, in this order inside the entry point:
  - `D3DDevice_SetIndices(indices, base)`: first `D3D__IndexData = indices ? (uint32_t*)(word 1 of *indices) :
    nullptr` (an `XResource` is three 32-bit words: `Common`, `Data`, `Lock`; `Data` is the second), then the
    record or the call.
  - `D3DDevice_SetTransform(state, matrix)`: when `state < 10`, copy the 64 bytes into the game thread's own table
    of 10 matrices; the record or the call; then `jet2_SetTransform_game(state, matrix)` with the game's pointer.
  - `D3DDevice_GetTransform(state, matrix)`: when `state < 10`, copy from that table; nothing else (class game).
  - `D3DDevice_SetVertexShaderConstant(index, data, count)`: `first = index + 96`; outside 0 to 191 return; cut
    `count` to `192 - first`; then the record (with `count * 16` bytes) or the call, with the cut count.
  - `D3DDevice_SetLight` and `D3DDevice_LightEnable` return 0.
- `jet2_calls_state_initialised()`: the caller holds the device layer (it is inside `Direct3D_CreateDevice` or
  `D3DDevice_Reset`, both waiting). Apply the state words that differ to the device's arrays at once, whatever the
  mode, and set the game thread's 10 matrices to identity. (`InitState` wrote the game's arrays: the edit list
  compiles it with the renames off.)
- `jet2_calls_pixel_shader(definition)`: `inline`: `jet2dev_set_pixel_shader(definition)` at once; `thread`: a
  `PixelShader` record.
- `jet2_calls_draw_caller(fallback)`: the caller of the draw being played, when one is being played; else
  `fallback`. The draw entry points take `__builtin_return_address(0)` as the caller (mark them
  `__attribute__((noinline))`).
- `jet2dev_HostCurrentDrawAction` and `jet2dev_HostDrawActionObject` answer from the last context played (before
  any: -1, null, null).
- `device_state.cpp` defines the three device arrays, zeroed.
- `entry_points.cpp` defines the 21 recorded names and `D3DDevice_GetTransform`, each a few lines over the engine.
  The sizes of a light (`XLight`), a material, a viewport and a rectangle (`XRect`) are constants in one header
  (`calls/sizes.h`) with the value and the structure's name; **read them from Jet2's `host/xd3d.h` in the clone**
  (`sizeof` by counting its fields) and add a compile-time check file `jet2/port/calls/sizes_check.cpp` that includes
  `xd3d.h` (it is on the port's include path) and `static_assert`s each constant against `sizeof`. `sizes_check.cpp`
  is compiled by the port build only (`run.sh` compiles it too when `$JET2/host/xd3d.h` exists, with
  `-isystem "$JET2/host" -isystem "$JET2/host/posix"`).

**The fake device layer (tests):** `fake_device_layer.cpp` defines every `jet2dev_` function of `device_layer.h`,
`jet2dev_set_pixel_shader` and `jet2_SetTransform_game`, and the game's side (`D3D__RenderState`,
`D3D__TextureState`, `D3D__IndexData`, `HostCurrentDrawAction`, `HostDrawActionObject` with settable answers). Each
call appends one line to a log (`std::vector<std::string>`): the function's name, its scalar arguments, a hash (FNV-1a
64) of the bytes its pointers point at **as read at that moment**, a hash of the device's 274 state words, the played
context and `jet2_calls_draw_caller(nullptr)`. Two runs are equal when their logs are equal.

- [ ] **Step 1: tests first** (`test_inline.cpp`):
  1. every recorded entry reaches the fake once with its arguments (one case an entry; a `UP` draw of 3 vertices of
     24 bytes, a constant block of 96 registers, a `Clear` with two rectangles and one with none);
  2. a state word written between two draws is in the device's array at the second draw and not at the first; a
     texture state word likewise;
  3. `SetIndices` sets `D3D__IndexData` before it returns; `jet2dev_IndexData` is whatever the fake's
     `jet2dev_D3DDevice_SetIndices` sets;
  4. `SetTransform(1, m)` calls `jet2_SetTransform_game(1, m)` with the same pointer after the device's call;
     `GetTransform(1)` returns `m`'s bytes; `GetTransform(10)` leaves the output alone; `SetTransform(10, m)` still
     reaches the device's function (Jet2 ignores it there) and does not touch the table;
  5. `SetVertexShaderConstant(-97, ...)` and `(96, ...)` reach nothing; `(90, data, 10)` reaches the fake with
     count 6;
  6. the context: an action set before a draw is the played context at that draw; unchanged, no second context;
  7. `jet2_calls_enter_waiting` applies pending state words and the context before it returns;
  8. `jet2_calls_state_initialised` applies pending words and makes `GetTransform` return identity for all 10;
  9. `jet2_calls_pixel_shader(p)` reaches `jet2dev_set_pixel_shader(p)`;
  10. `jet2_calls_draw_caller` inside a draw is not the fallback and outside one is the fallback;
  11. an entry called from a second thread reaches the fake at once and logs the line once.
- [ ] **Steps 2-5:** fail, implement, pass, commit (`jet2 port: the Direct3D entry points over the call engine,
  inline mode`).

### Task A3: `thread` mode

**Files:**
- Modify: `jet2/port/calls/engine.cpp`, `engine.h`, `replay.cpp`; `jet2/port/gxm/ring.h`, `ring.cpp` (one addition)
- Create: `jet2/port/calls/platform.h`, `jet2/port/calls/platform_std.cpp` (tests and the PC)
- Test: `jet2/port/tests/calls/test_thread.cpp`; one case in `jet2/port/tests/ring/test_ring.cpp`

**Design (spec D3, D7):**

- `platform.h`: what the engine needs of the system, mirroring `gxm/render_platform.h`:

  ```cpp
  struct StackBounds { uintptr_t low; size_t bytes; };
  struct Platform {
      virtual ~Platform() = default;
      virtual std::unique_ptr<gxm::WakeSignal> make_wake_signal(const char* name) = 0;
      virtual bool start_thread(void (*entry)(void*), void* argument) = 0;   // the device thread
      virtual void join_thread() = 0;
      virtual StackBounds current_stack() = 0;      // of the calling thread
      virtual bool fourth_core() = 0;               // thread mode needs it (spec D9)
      virtual uint32_t float_control() = 0;         // the calling thread's FPSCR (0 on the PC)
      virtual void set_float_control(uint32_t) = 0;
      virtual uint64_t now_us() = 0;
      virtual void log(const char* line) = 0;
  };
  ```
  `platform_std.cpp`: `std::thread`, `gxm::CvWakeSignal`, `pthread_getattr_np` for the stack.
- `start` with `Mode::Thread`: without a fourth core fall back to `Inline` and log
  `calls: mode inline (thread asked: no fourth core)`. Otherwise make the ring (`gxm::Ring`, `wake_every` 4, memory
  from `aligned_alloc`), start the device thread, log `calls: mode thread, ring <n> KB`. The device thread first sets
  its float control word to the game thread's (read in `start`): Jet2's vertex math must round the same on both.
- A recorded entry: `reserve`, `memcpy` the fixed part and the tail, `commit`. A record larger than
  `ring.max_record_bytes()` (a large `UP` draw) is not recorded: wait (as a waiting entry does) and call directly.
- The device thread: `front()`; play; `pop()`. When the ring is empty it looks again for about 50 microseconds
  (a loop over `front()`, no system call) before `ring.sleep(&stop)`.
- Playing a record is `replay.cpp`: one `switch` over the type calling `jet2dev_<name>` with the record's own bytes;
  `StateWords` goes to `apply_state_words` on the device's arrays; `Context` becomes the played context; a draw sets
  the played caller for its duration; `PixelShader` calls `jet2dev_set_pixel_shader`.
- **Waiting** (`jet2_calls_enter_waiting`, a record that is too large, `jet2_calls_before_announcement`): the sync
  point (not for the announcement), then: `ring.wake()`, look up to about 50 microseconds whether everything is
  played, then `ring.drain()`. For the look add to `gxm::Ring`: `bool drained() const` (producer's thread:
  `tail_` equals the producer's own head), with a test in `tests/ring/test_ring.cpp` (true when empty, false after
  a commit, true after the consumer popped). After the wait the game thread holds the device layer until its next
  record; the device thread touches nothing but the ring.
- `jet2_calls_before_announcement` does nothing on any thread but the game thread, and nothing in `inline` mode.
- `stop()`: set the stop flag, `ring.wake_consumer()`, join.

- [ ] **Step 1: tests first** (`test_thread.cpp`; they run under ThreadSanitizer too):
  1. **the same order and bytes:** a script of 20,000 calls from a seeded generator (every recorded entry, state
     words changed between draws, contexts, a waiting entry every 300 calls, `UP` draws whose source vertices the
     script overwrites right after the call, constant blocks whose source it overwrites right after the call) run
     once in `inline` and once in `thread` with a 4 KB ring: the fake's two logs are equal;
  2. a `UP` draw larger than half the ring takes the waiting path and reaches the fake with its bytes;
  3. after `jet2_calls_enter_waiting` returns, the fake has every earlier call (count them);
  4. `jet2_calls_before_announcement` on the game thread waits likewise; from another thread it returns at once;
  5. `Mode::Thread` without a fourth core runs as `inline` (the fake platform says no);
  6. the device thread runs with the game thread's float control word (the fake platform records what was set);
  7. `stop()` returns with the ring empty, twice in a row harmless.
- [ ] **Steps 2-5:** fail, implement, pass (optimised and ThreadSanitizer, `RING_STRESS`-style count from an
  environment variable for a longer run), commit (`jet2 port: the device thread plays the call ring`).

### Task A4: `check` mode (spec D10)

**Files:**
- Create: `jet2/port/calls/read_check.h`, `read_check.cpp`
- Modify: `jet2/port/calls/engine.cpp`
- Test: `jet2/port/tests/calls/test_read_check.cpp`

`Mode::Check` is `inline` plus: `jet2_calls_read(memory, bytes)` (called by the device layer for the vertex ranges
and the indices a draw that is not kept reads) keeps `(memory, bytes, FNV-1a 64 of the bytes, the played caller)`
in a list, once for the same address and size within one draw. At every waiting point (`jet2_calls_enter_waiting`,
`jet2_calls_before_announcement`), **before** anything else, every listed range is hashed again and the list
emptied. A range whose hash changed is counted, and logged once for each caller:
`calls: check: <bytes> bytes at <address> changed after the draw called from <caller>`. In the other modes
`jet2_calls_read` returns after one test of a flag.

- [ ] **Step 1: tests first:** unchanged ranges report nothing; a changed byte reports once with the caller and
  counts 1; the same caller a second time counts 2 and logs nothing new; the list is empty after a waiting point
  (a change made after it is not reported for the old draw); the same range reported twice in one draw is hashed
  once; `inline` and `thread` modes keep no list.
- [ ] **Steps 2-5:** fail, implement, pass, commit (`jet2 port: check mode looks for memory a later replay would
  read changed`).

### Task A5: the counters and the log line (spec D12)

**Files:**
- Modify: `jet2/port/calls/engine.h`, `engine.cpp`
- Create: `jet2/port/calls/entry_points_cxx.cpp`
- Test: `jet2/port/tests/calls/test_counters.cpp`, `jet2/port/tests/calls/waiting_names.h` (the tests' stand-in)

- `jet2_calls_enter_waiting(index)` counts by index. The names come from a generated header the build writes
  (`<build>/calls/waiting_names.h`, Group B): `#define JET2_WAITING_COUNT <n>`,
  `static const char* const kJet2WaitingNames[JET2_WAITING_COUNT] = {...};` and one
  `#define JET2_WAITING_<name> <index>` for each waiting entry. The tests have their own small header of the same
  shape on their include path. `engine.cpp` includes it as `"waiting_names.h"`.
- `entry_points_cxx.cpp`: the four typed waiting entries, C++ linkage, exactly:
  `void HostSetVSync(bool on)`, `int HostMaxSamples()`, `void HostHdrChanged()`, `void HostHdrPeakChanged()`; each
  calls `jet2_calls_enter_waiting(JET2_WAITING_<name>)` and then `jet2dev_<name>` (declared there, C++ linkage).
- `Counters` (game thread's and device thread's parts on separate cache lines; the device thread's are atomics read
  by the game thread): records, record bytes, state words, state word records, contexts, waiting calls by index,
  microseconds waited in waiting entries, ring-full waits (`ring.stats()`), announcements that waited, the device
  thread's busy microseconds (from its wake to its sleep), `check` differences.
- `void frame_end()`: called once a frame on the game thread (Task A6 puts the call at `Present`); every two
  seconds one line through `Platform::log`:
  `calls: <mode>; a frame: <n> records, <k> KB, <w> state words in <r> runs, <c> contexts; <m> waits <t> ms (<name> <n>, <name> <n>, <name> <n>); ring full <n>; device thread <t> ms busy; check <n> changed`
  with the three most frequent waiting entries of the interval by name.

- [ ] **Step 1: tests first:** the counts after a known script; the line's text for a known interval (a fake clock in
  the fake platform); the three names in order of frequency; no line before two seconds.
- [ ] **Steps 2-5:** fail, implement, pass, commit (`jet2 port: what the call ring carried, every two seconds`).

### Task A6: placement, the Vita side, the option

**Files:**
- Modify: `jet2/port/platform/include/jet2_platform.h`, `jet2/port/platform/src/placement.cpp`, its callers
  (`platform/src/threads.cpp`, `stall.cpp`, `log_queue.cpp`), the platform tests that hold the table
  (`jet2/port/tests/platform/`), `jet2/port/gxm/render_platform_vita.cpp`, `jet2/port/host/platform_main.cpp`,
  `jet2/port/device/hooks.cpp`
- Create: `jet2/port/calls/platform_vita.cpp`

- **Placement (spec D11).** Add `Role::Device` (name `device`, CPU1, priority 96, a 512 KiB stack as the game
  thread's, fixed priority like the game's). Add `void jet2::set_device_thread(bool on)` and make
  `placement_for(role, cpu3)` answer from a second table when it is on **and** `cpu3` is true:

  | Role | Core | Priority |
  |---|---|---|
  | game | 0 | 96 |
  | device | 1 | 96 |
  | render | 2 | 96 |
  | display queue | 2 | 64 |
  | mixer 72, vblank 70, ADX vsync 81 and 82, ADX idle 85, watchdog 90, ADX safe 103, file stream 112, file io 112 | 3 | as today |
  | worker (140) | 2 or 3 | 140 |
  | graffiti, log writer, unknown | as today | as today |

  Off, or without the fourth core, the table of today is unchanged (assert that in a test: every role, both `cpu3`
  values). `gxm/render_platform_vita.cpp` takes the render thread's core and priority from
  `jet2::placement_for(jet2::Role::Render, jet2::cpu3_usable())` instead of its own constant. The display queue
  thread's core is set in `gxm/context_vita.cpp`: leave it (core 2 in both tables).
- **`platform_vita.cpp`** implements `jet2::calls::Platform`: wake signals as `gxm/wake_vita.h` makes them; the
  thread through the port's Win32 shim as `device/verify_thread.cpp` starts its thread
  (`jet2::set_next_thread_role(jet2::Role::Device); CreateThread(...)`); the stack from
  `sceKernelGetThreadInfo(sceKernelGetThreadId(), &info)` (`gxm/gpu_gxm_vita.cpp` line 32 reads the same fields;
  cite the reference guide's `SceKernelThreadInfo`); the float control word with `vmrs`/`vmsr` (`fpscr`);
  `fourth_core()` is `jet2::cpu3_usable()`; the clock and the log as `device/hooks.cpp` gets them.
- **The option.** `host/platform_main.cpp`: `--device-thread inline|thread|check` (and `JET2_DEVICE_THREAD` from
  `--env`), default `inline`; `JET2_CALL_RING_KB` (64 to 1024, default 128). After the game thread is placed
  (`jet2::place_current_thread(jet2::Role::Game)`) and before the game starts: `jet2::set_device_thread(mode is
  thread and cpu3_usable())` **before any other thread is created** if the code's order allows it (if threads exist
  already, say so in the report with their names), then `jet2::calls::start`. Add the option to the comment block
  at the file's head.
- **`device/hooks.cpp`**: `jet2_memory_written` and `jet2_memory_releasing` call
  `jet2_calls_before_announcement()` as their first line; `jet2::device::frame_end()` calls
  `jet2::calls::frame_end()`.
- **Compile check.** `run.sh` compiles every file of `jet2/port/calls` for the Vita as
  `jet2/port/tests/digest/run.sh` does for the digest (VitaSDK's headers, `-mcpu=cortex-a9 -mfpu=neon`,
  `-fsyntax-only` is enough), with the tests' `waiting_names.h` on the include path.

- [ ] **Step 1: tests first:** the placement table in both settings; the option's parsing if `platform_main.cpp`
  has a testable parser (if not, say so in the report).
- [ ] **Steps 2-5:** fail, implement, pass, the Vita compile check passes, commit (`jet2 port: the device thread's
  core, its Vita side and --device-thread`).

## Group B: the table, the edits, the build

### Task B1: the table, the generator, the check

**Files:**
- Create: `jet2/port/calls/entries.py`, `generate.py`, `check_entries.py`
- Test: `jet2/port/tests/calls/test_entries.py` (`python3 -m unittest`), run by a new
  `jet2/port/tests/calls/run_py.sh`

- `entries.py`: `ENTRIES`, a list of `(symbol, name, kind, reason)`: the linker's symbol, the source name (equal
  for C; `HostSetVSync` for `_Z12HostSetVSyncb`), the kind (`'direct'`, `'recorded'`, `'game'`, `'waiting'`,
  `'waiting_cxx'`, `'not_an_entry'`) and a reason of one sentence (spec D1's, by group). All 139 of "Facts both
  groups use". Also `RENAMED_DATA = [('D3D__RenderState', 'jet2dev_RenderState'), ('D3D__TextureState',
  'jet2dev_TextureState'), ('D3D__IndexData', 'jet2dev_IndexData')]` and `RENAMED_GAME_FUNCTIONS =
  ['HostCurrentDrawAction', 'HostDrawActionObject']`.
- `generate.py`: `write(folder)` writes three files, each only when its text changed:
  - `rename.h`: a comment saying it is generated and from what, then `#define <name> jet2dev_<name>` for every
    recorded, game, waiting and waiting_cxx entry, the two game functions, and the three data renames;
  - `waiting_names.h`: the shape Task A5 gives, waiting entries in table order, then the waiting_cxx ones;
  - `trampolines.S`: for each `waiting` entry (not `waiting_cxx`), by a macro:

    ```
        .syntax unified
        .arch armv7-a
        .fpu neon
        .thumb
        .text
    @ A waiting entry (spec M30-D2): keeps the argument registers, lets the device thread finish, then goes on
    @ to Jet2's function, which returns to the game. Six words on the stack keep it 8-byte aligned.
        .macro waiting name, index
        .global \name
        .type \name, %function
        .thumb_func
        .p2align 2
    \name:
        push {r0-r3, r12, lr}
        vpush {d0-d7}
        movw r0, #\index
        bl jet2_calls_enter_waiting
        vpop {d0-d7}
        pop {r0-r3, r12, lr}
        b jet2dev_\name
        .size \name, . - \name
        .endm
    ```
- `check_entries.py`: given the device layer's defined global symbols and, for every other object, its undefined
  symbols (two functions taking sets, and a `main` that reads them with `nm` from a build folder as
  `jet2/port/build/link.py`'s `symbols()` does), it fails with one line a problem when: a device-layer symbol used
  elsewhere is `jet2dev_<x>` or plain and not in the table; a recorded, game or waiting name is still defined by
  the device layer under its real name (the forced header was not applied); a `jet2dev_` name the generated files
  need is not defined by the device layer (Jet2 removed or renamed the function); a table entry is no longer used
  by anyone (a warning line, not a failure).
- [ ] **Step 1: tests first:** 139 entries, no symbol twice, every kind known, every reason non-empty; the counts by
  kind (direct 71, recorded 21, game 1, waiting 36, waiting_cxx 4, not_an_entry 6); `rename.h` has exactly
  21 + 1 + 36 + 4 + 2 + 3 defines and none for a direct entry; `trampolines.S` has 36 `waiting` lines with indexes
  0 to 35 and `waiting_names.h` 40 names; writing twice leaves the files' times unchanged; `check_entries` passes on
  a listing made from the table and fails on each of the three failures (made-up listings). If
  `arm-vita-eabi-gcc` is at `/usr/local/vitasdk/bin`, assemble the generated file
  (`-c -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard`) into a temporary folder and check with `nm` that it defines the
  36 names and needs the 36 `jet2dev_` names and `jet2_calls_enter_waiting`.
- [ ] **Steps 2-5:** fail, implement, pass, commit (`jet2 port: the table of the device layer's entries, and what
  the build generates from it`).

### Task B2: the edit list

**Files:**
- Create: `jet2/port/calls/calls_patches.py`, `jet2/port/calls/check_patches.py`
- Test: `jet2/port/tests/calls/test_patched_calls.py`

`calls_patches.py` follows `jet2/port/device/device_patches.py` (read it: `before`, `after`, the five-field entries,
`host_edits()`, `JET2_COMMIT = '837fa76'`). Its edits apply **after** the build's, the GXM list's and the device
list's (`config.PATCH_LISTS` order, Task B3), so anchors may be text those lists inserted. All in `device.cpp`.
`DEVICE_SIDE` is the path of `calls/device_side.h` as `device_patches.py` builds `HOOKS`.

The two texts that switch the array names (spec D4):

```python
GAME_ARRAYS = (
    '// [jet2/port/calls] from here to the matching pop the two state arrays are the game\'s own, not the device\'s\n'
    '// (spec M30-D4): the game thread writes them, and the words that differ travel with the next draw\n'
    '#pragma push_macro("D3D__RenderState")\n#pragma push_macro("D3D__TextureState")\n'
    '#undef D3D__RenderState\n#undef D3D__TextureState\n'
    'extern "C" DWORD D3D__RenderState[RS_MAX];\nextern "C" DWORD D3D__TextureState[4][32];\n')
DEVICE_ARRAYS = ('#pragma pop_macro("D3D__TextureState")\n#pragma pop_macro("D3D__RenderState")\n'
                 '// [jet2/port/calls] the state arrays are the device\'s again\n')
```

| # | Edit | Anchor (Jet2's or an earlier list's text) | Inserted |
|---|---|---|---|
| 1 | after | `#include "png.h"\n` | the include of `device_side.h`, then `static const DWORD * jet2game_pixelShader;   // [jet2/port/calls] the pixel shader as the game thread set it (spec M30-D5)\n` |
| 2 | before | `static void InitState() {\n` | `GAME_ARRAYS` |
| 3 | after | `\tfor (int i = 0; i < 4; i++) s_material.Diffuse[i] = 1;\n` | `\tjet2_calls_state_initialised();   // [jet2/port/calls] the device's arrays and the game thread's matrices follow (spec M30-D4)\n` |
| 4 | before | `void * __stdcall Direct3DCreate8(UINT) {\n` | `DEVICE_ARRAYS` |
| 5 | before | `#define STATE_SETTER(name, index) \\\n` | `GAME_ARRAYS` |
| 6 | after | the whole line of `D3DDevice_SetTextureState_BumpEnv` (`void __stdcall D3DDevice_SetTextureState_BumpEnv(DWORD stage, DWORD type, DWORD value) { D3D__TextureState[stage][type] = value; }\n`) | `DEVICE_ARRAYS` |
| 7 | before | `\t// the game culls against the 4:3 view it asked for: widen its two side planes to what the window shows\n` | `}\n\n// [jet2/port/calls] The game's half of SetTransform (spec M30-D5): the game thread calls it with its own\n// pointer when it records the call, because its culling reads g_viewVolume before the replay.\nvoid jet2_SetTransform_game(DWORD state, const XMatrix * matrix) {\n` |
| 8 | after | `\tif (shader && s_pixelShader == shader->definition) s_pixelShader = nullptr;\n` | `\tif (shader && jet2game_pixelShader == shader->definition) jet2game_pixelShader = nullptr;   // [jet2/port/calls] the game thread's copy\n` |
| 9 | before | `void __stdcall D3DDevice_SetPixelShader(DWORD handle) {\n` | `GAME_ARRAYS` + `#define s_pixelShader jet2game_pixelShader   // [jet2/port/calls] and the shader is the game thread's copy\n` |
| 10 | after | `\t\tD3D__RenderState[RS_PSINPUTTEXTURE] = shader->definition[56];\n\t}\n` | `\tjet2_calls_pixel_shader(s_pixelShader);   // [jet2/port/calls] the device's copy follows in call order (spec M30-D5)\n` |
| 11 | after | `\t\tif (((mappingFinal >> 4) & 15) == index) D3D__RenderState[RS_PSFINALCONSTANT1] = colour;\n\t}\n}\n` | `#undef s_pixelShader\n` + `DEVICE_ARRAYS` + `// [jet2/port/calls] the device's own s_pixelShader, set when the record of SetPixelShader is played\nvoid jet2dev_set_pixel_shader(const void * definition) { s_pixelShader = (const DWORD *)definition; }\n` |
| 12 | replace, 5 times | `jet2::device::DrawScope draw_scope(__builtin_return_address(0));` | `jet2::device::DrawScope draw_scope(jet2_calls_draw_caller(__builtin_return_address(0)));` |
| 13 | before | `\t\tFetchAttribute(base + (size_t)first * stride + slot.offset, stride, slot.type, s_fetched.data() + at, width, count);\n` | `\t\tif (!up) jet2_calls_read(base + (size_t)first * stride, (size_t)count * stride);   // [jet2/port/calls] check mode (spec M30-D10)\n` |
| 14 | before | `\tUINT low = 0xFFFFFFFF, high = 0;\n\tfor (UINT i = 0; i < count; i++) {\n\t\tlow = std::min<UINT>(low, indices[i]);\n` | `\tif (!up) jet2_calls_read(indices, (size_t)count * sizeof(WORD));   // [jet2/port/calls] check mode (spec M30-D10)\n` |

Each anchor is expected once (12: five times). If `check_patches.py` finds another count, read the text around it
in the patched copy and lengthen the anchor until it is unique; say which in the report. Edit 4's pop lands inside
the `extern "C" {` that follows `InitState`, which is fine for a pragma. After edit 7, `D3DDevice_SetTransform`
ends after `if (state == TS_PROJECTION) s_projectionWrites++;` and the widening block is the body of
`jet2_SetTransform_game` (its own `if` already tests `state == TS_PROJECTION`).

`check_patches.py --jet2 <clone> [--out <folder outside the repository>]`: as `device/check_patches.py`, one order:
the build's own edits, the GXM list, the device list, then this list; every anchor's count must match; `--out`
writes the patched `device.cpp` for the text tests. The clone's HEAD must be `JET2_COMMIT`.

- [ ] **Step 1: tests first** (`test_patched_calls.py`, over a patched copy written to a temporary folder under
  `/tmp`, deleted afterwards; skipped with a message when the clone is absent):
  1. `InitState`'s whole body lies between a `GAME_ARRAYS` and the next `DEVICE_ARRAYS`, and calls
     `jet2_calls_state_initialised()` once;
  2. every `STATE_SETTER(` line and the four `D3DDevice_SetTextureState_` definitions lie in one such region;
  3. `D3DDevice_SetPixelShader` and `D3DDevice_SetPixelShaderConstant` lie in one such region, with
     `#define s_pixelShader jet2game_pixelShader` before and `#undef s_pixelShader` after, and
     `D3DDevice_DeletePixelShader` lies in none;
  4. pushes and pops are balanced, never nested, and the file's other writes of the arrays (`RS_FOGENABLE` in
     `DrawPlaced`, twice set to 0 and twice restored) lie in no region;
  5. the body of `D3DDevice_SetTransform` no longer mentions `g_viewVolume`; `jet2_SetTransform_game`'s does, and
     tests `state == TS_PROJECTION`;
  6. no `draw_scope(__builtin_return_address(0))` is left; five `jet2_calls_draw_caller(` are there;
  7. the signature lines of the 21 recorded functions and `D3DDevice_GetTransform` are in the file exactly as
     "Jet2's definitions" above gives them (so a change of Jet2's prototypes stops the tests);
  8. `jet2_calls_read(` occurs twice, once in `Fetch` and once in `DrawIndices`, each behind `if (!up)`.
- [ ] **Steps 2-5:** fail, implement, pass (`bash jet2/port/tests/calls/run_py.sh`), commit (`jet2 port: the edits
  that split Jet2's device layer between the game thread and the device thread`).

### Task B3: the build

**Files:**
- Modify: `jet2/port/build/config.py`, `compiler.py`, `flags.py`, `units.py`, `vita_build.py`, `link.py`
- Create: `jet2/port/build/calls_step.py`
- Test: `jet2/port/tests/calls/test_build_step.py`

- `config.PATCH_LISTS`: append `PORT / 'calls' / 'calls_patches.py'` **last**.
- `calls_step.py`: `prepare(paths)` runs `generate.write(paths.out / 'calls')` and returns that folder;
  `forced_header(paths, source)` returns `['-include', '<folder>/rename.h']` for a host unit named `device.cpp`,
  `textures.cpp` or `shaders.cpp` (the patched copy or the original), else `[]`; `key_bytes(paths, source)` the
  bytes to add to a unit's key: `rename.h`'s for those three, and for every unit of kind `host` and `port` the
  bytes of every `*.h` in `config.PORT / 'calls'` and of `waiting_names.h` (a game unit's key does not change);
  `trampolines(paths)` assembles `trampolines.S` with `paths.tool('gcc')` (`-c -mcpu=cortex-a9 -mfpu=neon
  -mfloat-abi=hard`) into `<folder>/trampolines.o` and returns it; `check(paths, objects)` runs
  `check_entries` over the objects that will be linked and stops the build on a failure.
- `flags.host(paths)`: add `-I<paths.out>/calls` (for `waiting_names.h`).
- `compiler.compile_all`: for kinds other than `game`, the command and the key of a unit include
  `forced_header` and `key_bytes`.
- `units.port_units()`: add the folder `calls`.
- `vita_build.py`: `calls_step.prepare(paths)` before the first `compile_all`; after the host, platform and port
  units are compiled, `host_objects.append(calls_step.trampolines(paths))`; `calls_step.check` before the link, on
  the objects the link gets (the game's native objects exist then: `thinlto.native`).
- Read `link.py` for `--allow-multiple-definition`: host objects come first and the first definition wins. With the
  renames the real names are defined once (by our files), so nothing relies on that order; the check above is what
  catches a missed rename.

- [ ] **Step 1: tests first** (`test_build_step.py`, with a fake `paths` object and temporary folders):
  `forced_header` for the three names in a patched folder and in the clone's, and for another host file and a port
  file; `key_bytes` changes when `rename.h` changes (for the three only) and when a `calls/*.h` changes (host and
  port units, not game); `prepare` writes the three files; the patch list order ends with the calls list.
- [ ] **Step 2:** `python3 jet2/port/calls/check_patches.py --jet2 /mnt/c/Users/jaylo/jsrf-ref/Jet2` passes;
  `python3 jet2/port/device/check_patches.py --jet2 ...` and `python3 jet2/port/gxm/check_patches.py` (read its
  usage) still pass.
- [ ] **Steps 3-5:** implement, pass, commit (`jet2 port: the build renames the device layer's entries and links
  the generated trampolines`). Do not run the whole build; the main session does after merging both groups.

## After the tasks (main session)

1. Review both diffs against this plan and the spec; merge both branches into `claude/wt-jet2-port`.
2. Build the whole port. Expect first-build problems at the seams between the groups (the generated
   `waiting_names.h` against `engine.cpp`, prototypes, linkage of the inserted functions); fix them in small
   commits. `check_entries` must pass.
3. Freeze the eboot on Windows. Device checks in the spec's order (section 8): the digest control exists from M30a;
   `inline` against the build before (equal digest lines); `thread` against `inline`; `check` mode 0 changes; then
   timing with a Razor CPU capture (the device thread on core 1, the render thread on core 2) and a GPU capture.
4. Record the numbers in `jet2.out/opt/device-results-2026-12-22.md` and the ledger; delete each run's files.
5. Phase 2's plan from the log line's waiting entries.

## Self-review notes

- Spec coverage: D1 (B1, A2, A5), D2 (B1, B3; our files call the `jet2dev_` names directly), D3 (A1, A3), D4 (A1,
  A2, B2), D5 (A2, B2), D6 (A2, A3, B2 edit 12), D7 (A3), D8 (A3, A6), D9 (A3, A6), D10 (A4, B2 edits 13 and 14),
  D11 (A6), D12 (A5). Section 5's tests: A1 to A5, B1, B2; the digest's are M30a's.
- Names used across tasks: `jet2_calls_enter_waiting`, `jet2_calls_state_initialised`, `jet2_calls_pixel_shader`,
  `jet2_calls_draw_caller`, `jet2_calls_read`, `jet2_calls_before_announcement`, `jet2dev_set_pixel_shader`,
  `jet2_SetTransform_game`, `jet2dev_RenderState`, `jet2dev_TextureState`, `jet2dev_IndexData`,
  `jet2dev_HostCurrentDrawAction`, `jet2dev_HostDrawActionObject`, `waiting_names.h` (`JET2_WAITING_COUNT`,
  `kJet2WaitingNames`, `JET2_WAITING_<name>`), `rename.h`, `trampolines.S`.
