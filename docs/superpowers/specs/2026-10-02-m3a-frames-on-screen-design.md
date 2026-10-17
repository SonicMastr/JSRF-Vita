# M3a: Frames on Screen — Design

- **Date:** 2026-10-02
- **Status:** Implemented (plan docs/superpowers/plans/2026-10-02-m3a-frames-on-screen.md; trap loop record docs/superpowers/notes/2026-10-02-m3a-trap-loop.md)
- **Parent spec:** `docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md` (the umbrella design). This document details the first half of milestone M3 (§11, "First pixels"), which is split in two:
  - **M3a** (this spec): the game runs to its title screen;
  - **M3b** (a later spec): the logos and the title screen are visible.
- **Starting point:** M2 is merged (PR #2, merge commit `6ad98f8`). `jsrf.exe` runs native XAPI on our kernel up to `TRAP xdk Direct3D_CreateDevice (0x0018E460) called from 0x00156D19 [FUN_00156ab0+0x269]`. M2's trap-loop record is `docs/superpowers/notes/2026-10-01-m2-trap-loop.md`.
- **Evidence:** every binary fact below was found in Ghidra (program `default.xbe`) during the M3a design survey. Addresses are Ghidra virtual addresses. The plan's first task re-checks the facts marked *(verify)*.

---

## 1. Goal and exit criteria

**Goal:** the game runs from `Direct3D_CreateDevice` through its boot logos to the title screen. That needs:
- a real D3D device and resources, with memory the game can lock and write;
- render state that is recorded but not executed;
- draw calls accepted as logged no-ops;
- frames presented to a real SDL3 window at the NTSC vblank rate;
- DirectSound that is silent but keeps time correctly.

Nothing the game draws is visible yet: the window shows the game's clear colour. Making the draws real is M3b.

**Exit criteria** (all must hold):
1. **Title screen reached.** `jsrf.exe --xbe <default.xbe> --hidden-window` with a fresh `--userdata` logs the namespace's `NtCreateFile` open line for `\??\D:\Media\Title\Title*.dat`, the title loader's file. The open goes through the game's `A:\` alias, which the loader at `0x00025DD0` rewrites to `D:`, so the line shows the path as the game opens it (`\??\D:\...`); the resolved `\Device\CdRom0\...` path appears only on the first-read line. On 5 consecutive runs the same ordered list of `\Media\Title\` opens comes before it. The list counts the successful `\??\D:\Media\Title\<file>` opens only (not opens on the cache drive `Z:`, and not failed opens), as `tests/integration/test_boot.cpp` does; it is `tests/golden/title_path.txt`.
2. **No trap, no crash.** No `TRAP` and no `CRASH` until 20 s after criterion 1's log line, and at least 1,000 frames presented by then. The run ends through `--run-for` (§5.2).
3. **Pacing.**
   - The presented-frame rate over any 10 s window after the title is reached is 59.94 Hz ± 5%.
   - The game's `QueryPerformanceCounter` time stays within 1% of host time over the same window.
   - Both are measured from the log lines in §5.4.
4. **A real window.** Without `--hidden-window`, a 640×480 window shows the back buffer's clear colour, and its title shows the frame count. This is checked once by hand and recorded with a screenshot in the M3a notes.
5. **Unit tests.** Every new replacement and every new kernel function has a unit test on Xbox-layout structures. `rhi` is tested through its `null` backend.
6. **Builds and docs.** All presets build warning-free and all tests pass. `README.md` describes the window, `--hidden-window`, `--run-for` (§5.2) and the new log lines (AGENTS.md rule 6).

**Out of scope** (M3b and later):
- texture upload and unswizzling;
- vertex and index data, real draws;
- shader translation;
- depth buffers and rendering to textures;
- audio output (M6), input (M4) and saves (M4);
- non-Windows `xplat` window backends.

## 2. Decisions

| # | Decision | Rationale |
|---|---|---|
| M3a-D1 | **Split M3 into M3a (run to the title, draws are no-ops) and M3b (real draws).** | The umbrella M3 spans `rhi`, an SDL GPU backend, `xd3d8`, `xgraphics`, `xshader` and DSOUND: too much for one reviewable plan. M3a builds everything the draws need except the drawing. M3b can then see every draw the logos and title issue. User decision. |
| M3a-D2 | **Recorded frames on a render thread.** `xd3d8` runs on the game's thread and records each frame into an `rhi::FrameList`. `Swap` hands the list to the host's main thread, which owns the SDL window, pumps its events, and executes lists on the backend. | SDL requires the swapchain to be acquired on the thread that created the window. The window keeps answering while the game loads. The recorded stream is exactly the "D3D trace capture and replay" that umbrella §10 asks for, for golden images. User decision; it costs one frame of latency. |
| M3a-D3 | **SDL3 GPU is the first `rhi` backend**, with a `null` backend for tests. | Umbrella D6. The `null` backend lets every `rhi`/`xd3d8` test run without a GPU. |
| M3a-D4 | **HLE at the D3D8 and DSOUND entry points the game calls**, registered like M2's XPP stubs. The six hardware-free D3D8 functions M2 runs natively stay native, and D3D8-internal functions keep trapping. | Umbrella D4. The game calls 103 distinct D3D8 functions and never calls the other 160 (§3.1). A trap in an internal function is then a loud bug. |
| M3a-D5 | **Keep the XDK's D3D shadow globals at their original addresses and coherent.** | Game code reads and writes the render-state arrays inside the D3D data section directly. That is the XDK's inline fast path compiled into the game (§3.3). |
| M3a-D6 | **Replace XAPI's `QueryPerformanceCounter` only.** It returns host time in units of the 733,333,333 Hz frequency the game expects. `QueryPerformanceFrequency` stays native. | The original counter is raw `RDTSC` (`0x00145560`); run natively, game time would run 3–5× too fast on a modern CPU. The frequency (`0x00145571`) has no `xdk.csv` row and already returns the constant 733,333,333 (`0x2BB5C755`), which is the rate the replacement counter uses, so it needs no replacement (corrected in plan Task 4). |
| M3a-D7 | **XGRAPHC's four game-called functions run natively** through `symbols/redirect_overrides.csv`: `XGSetSurfaceHeader`, `XGSetVertexBufferHeader`, `XGSetIndexBufferHeader` and `XGCompressRect`. | They are pure CPU code: header fills and DXT compression, whose callees are only CRT and allocator code (§3.6). This uses the same override rule as M2's D3D8 overrides, with Ghidra evidence in each row's `reason`. |
| M3a-D8 | **Unsupported arguments inside implemented replacements follow M2-D7:** one warning per (function, value), plus the Xbox error result. Unimplemented functions still trap. | Same rule as the kernel. |

## 3. What the binary does (survey facts)

### 3.1 The game's wrappers

The game never calls D3D8, DSOUND or XInput from scattered places. It goes through its own COM-style wrappers:
- **D3D:** an `IDirect3DDevice8`-like object with a 121-slot vtable at `0x001E0F00`, constructor `0x0014CDB0` and device pointer in `DAT_00251D6C`. 392 of the 396 D3D8 call sites are in its methods (`0x0014D000`–`0x0015A0xx`).
- **DirectSound:** a wrapper at `0x00168050`–`0x00172700`, plus the CRI ADX output driver at `0x00141300`–`0x00141C00`.
- **Input:** a DirectInput-shaped layer at `0x00166800`–`0x00167E00`.

Ghidra has made functions out of few of these methods, because they are reachable only through vtables. Cross-references still work, and the plan creates functions where a decompile is needed.

### 3.2 D3D8 surface (103 functions, about 395 call sites)

| Group | Functions (address: call sites) |
|---|---|
| Device | `Direct3D_CreateDevice` 0x0018E460, `D3DDevice_Reset` 0x0018D040 (not reached: the boot caller pushes 1 at 0x0015546A), `AddRef` 0x0018CDD0, `Release` 0x0018CDF0, `SetGammaRamp` 0x0018CB60, `GetGammaRamp` 0x0018CBC0, `D3D_AllocContiguousMemory` 0x00199B40, the D3D free wrapper 0x00199B60 |
| Resources | `CreateTexture` 0x0018CBF0, `CreateVolumeTexture` 0x0018CC20, `CreateImageSurface` 0x0018CC50, `CreateVertexBuffer` 0x00199760, `CreateIndexBuffer` 0x00199720, `D3DResource_Register` 0x001929E0, `D3DResource_AddRef` 0x00192950, `D3DResource_Release` 0x00192990, `D3DResource_GetType` 0x00192790, `GetBackBuffer` 0x0018D620, `GetDepthStencilSurface` 0x0018DA70, `SetRenderTarget` 0x0018D0F0, `CopyRects` 0x0018D7C0, `D3DTexture_GetSurfaceLevel` 0x0018E5E0, `D3DSurface_GetDesc` 0x0018E730, `Get2DSurfaceDesc` 0x0018E5D0, `GetTexture2` 0x0018DED0, `GetTile` 0x0018CE80, `SetTile` 0x0018E160, `D3DTexture_LockRect` 0x0018E630, `D3DSurface_LockRect` 0x0018E750, `D3DVolumeTexture_LockBox` 0x0018E660, `D3DVertexBuffer_Lock` 0x001997C0. There is no Unlock: the Xbox has none. |
| Render and texture state | `SetRenderState_Simple` 0x0018E930 (61 sites; `__fastcall`-shaped: ECX = NV2A method offset, EDX = value; 17 distinct methods 0x40300–0x4037C), about 30 specific `SetRenderState_*` setters (CullMode 0x0018EBD0, StencilEnable 0x0018F760, FillMode 0x0018EEF0, ZEnable 0x0018F6C0, …), `SetTextureState_BumpEnv` 0x0018F180, `TexCoordIndex` 0x0018F060, `ColorKeyColor` 0x0018F230, `BorderColor` 0x0018F1F0, `SetTexture` 0x0018DF10 |
| Transforms | `SetTransform` 0x0018CC60, `GetTransform` 0x0018CD70, `SetLight` 0x0018DC00, `LightEnable` 0x0018DDE0, `SetMaterial` 0x0018CDA0, `SetViewport` 0x0018DAA0 |
| Shaders and streams | `CreateVertexShader` 0x0018FF90, `DeleteVertexShader` 0x00190380, `SetVertexShader` 0x00190490, `SetVertexShaderConstant` 0x001905F0, `SetShaderConstantMode` 0x00190240, `CreatePixelShader` 0x00199B70, `DeletePixelShader` 0x00199BC0, `SetPixelShader` 0x00199BE0, `SetPixelShaderConstant` 0x00199DB0, `SetStreamSource` 0x001900D0, `SetIndices` 0x0018E090 |
| Draws | `DrawVertices` 0x00199300, `DrawIndexedVertices` 0x001993A0, `DrawVerticesUP` 0x00199060, `DrawIndexedVerticesUP` 0x001991C0, `Begin` 0x001996A0, `End` 0x001996E0, `SetVertexData4f` 0x00199640, `SetVertexData2f` 0x00199600, `Clear` 0x00193830 (flags 0xF1/0xF3, Z = 1.0, stencil 0) |
| Present and vblank | `Swap` 0x00198F10 (flags 0, 2, 4), `SetVerticalBlankCallback` 0x0018CE30, `BlockUntilVerticalBlank` 0x0018CE50, and the unnamed raster-status function `FUN_0018D660`, which returns {InVBlank, ScanLine} |

The exact list, with each function's calling convention from its `RET n` or register use, is the plan's first task. The table above is the survey's grouping.

### 3.3 Shadow globals the game touches directly

The game writes and reads these XDK `.data` globals itself, in wrapper methods `0x0014FD54`–`0x00151703` and `0x001564E3`–`0x0015692E`:

| Address | Use by game code |
|---|---|
| `0x0019DED8` | dirty flags, ORed by the game |
| `0x0019DED4` | read after each `SetIndices` |
| `0x0019DEE0`–`0x0019DF34` | `D3D_g_DeferredTextureState`, read and written |
| `0x0019E090`–`0x0019E0AC` | a 4-stage copy built from deferred texture state |
| `0x0019E0E0` | `D3D_g_RenderState`, read back for any index (`0x001507C4`, `0x001504ED`, `0x00150511`) |
| `0x0019E228`–`0x0019E2A4` | `D3D_g_DeferredRenderState`, written |

`D3D_g_pDevice` (`0x0019DCE0`) is never touched by game code. The device pointer the game holds (`DAT_002650D4`) is only passed to `AddRef`/`Release` and returned as an opaque value. So our device object's layout is ours.

### 3.4 Pacing

- **Main loop:** `FUN_00013F80` calls the frame function `FUN_00013A80` (input → tick → draw → `Swap(0)` at `0x0014D0AF`).
- **The spin:** in state 1, the frame function busy-waits on the vblank counter `DAT_00265174` (`0x00013F36`). The default vblank callback `0x0015F9D0` increments that counter, and `FUN_0015F9E0(0)` installs it from the App constructor at `0x00012319`.
- **Consequence:** without a vblank callback at about 60 Hz the game hangs.
- **The only frame limiter:** `Swap(0)` with `PresentationInterval` ONE, which `FUN_00156AB0` builds from the init struct.
- **CRI threads:** `FUN_0013B330` creates four CRI threads.
  - `0x0013B1C0` and `0x0013B230` each call `BlockUntilVerticalBlank` once per frame, then resume the server thread `0x0013B2A0`.
  - The server thread suspends itself (`0x0013B30D`), so ADX streaming advances once per vblank.
  - `0x0013B180` is a busy counter loop at THREAD_PRIORITY_HIGHEST that CRI's lock hooks resume and suspend.

### 3.5 DSOUND

- **No streams or notifications:** no `XMEDIAPACKET`s, notification positions or `DirectSoundCreateStream`. Every sound is an `IDirectSoundBuffer`.
- **CRI ADX output:** a looping 44.1 kHz 16-bit PCM ring buffer of `channels × 0x8000` bytes (`0x00141434`).
  - `Play(looping)` at `0x001415A6`.
  - It polls `GetCurrentPosition` (`0x001417E5`) to decide how much to refill, and refills through `Lock`/`Unlock` (`0x00141A82`).
  - `Stop` (`0x0014166D`) is followed by a `GetStatus` poll until the status is 0.
- **The game's wrapper:**
  - `DirectSoundCreate`, `GetCaps`, `GetSpeakerConfig` and `DownloadEffectsImage` (`0x001681D9`, fed `D:\Media\Sounds\dsstdfx.bin`);
  - every frame, `CommitDeferredSettings` and `DirectSoundDoWork`;
  - buffers through `CreateSoundBuffer`, `SetBufferData`, `Play`, `Stop`, `Set`/`GetCurrentPosition`, `GetStatus`, `SetLoopRegion`, `Lock`/`Unlock`, and the volume, frequency, mix-bin, LFO, EG, filter and headroom setters;
  - 3D source and listener setters;
  - `SetEffectData` (30 sites) and `GetEffectData` (20 sites).
- **End of a sound:** the wrapper detects it through `GetStatus` (`0x00170AD2`, `0x00171B89`).

### 3.6 Other facts

- **XGRAPHC:** the game calls `XGSetSurfaceHeader` 0x001BBCA5, `XGSetVertexBufferHeader` 0x001BBCE8, `XGSetIndexBufferHeader` 0x001BBD00 and `XGCompressRect` 0x001BBE7C.
  - The headers go to `D3DResource_Register` with memory from `D3D_AllocContiguousMemory` (`0x0014F43E`, `0x0014F453`).
  - The game has its own swizzler (`0x0014EAC0` and others) and uses no XPR bundles.
- **Async file reads:** CRI reads with XAPI `ReadFileEx`, which passes the `NtUserIoApcDispatcher` thunk (ordinal 232) as the APC routine (`0x00146397`). Its completion routine runs during alertable waits (`0x00140567`, `0x00140BF4`).
- **Input:** polled only, never blocking (`FUN_0005F590`). With no pads connected, boot proceeds.
- **Boot order after `CreateDevice`:**
  1. `TNRoman.bin` (`0x0005F426`);
  2. 153 vertex shaders and 11 `PSB0` pixel shaders (`FUN_000696B0`);
  3. the DirectSound wrapper and the four CRI threads;
  4. the vblank callback;
  5. scene construction: `dsstdfx.bin` (`0x00118C77`) and about 20 `CreateDirectory("Z:\Media\…")` calls;
  6. the main loop.
- **Logo and title loaders:** the logo loader `0x00039850` reads `A:\Media\Title\Logo?.dat`. The title loader `0x00039410` reads `Title*.dat`, `Title*.bin` and `playdemo00.dat`, in that order. The logo loader opens `LogoE.dat` before the title loader opens `TitleE.dat` (verified on 5 runs in the M3a trap loop).

## 4. Architecture

### 4.1 Libraries and dependencies

```
host (jsrf.exe) ──► xd3d8, xdsound, xapi ──► rhi, xkrnl ──► xplat (SDL3)
```

| Library | New or changed | Responsibility |
|---|---|---|
| `libs/xplat` | changed | Window and event pump (§4.5) over SDL3 video. |
| `libs/rhi` | new | The M3a subset of the umbrella §9.1 interface (§4.2), the `FrameList` recorder and executor, and the `sdlgpu` and `null` backends. |
| `libs/xd3d8` | new | The D3D8 replacements (§4.3). |
| `libs/xdsound` | new | Silent DirectSound (§4.4). |
| `libs/xapi` | changed | The `QueryPerformanceCounter` replacement (M3a-D6); `QueryPerformanceFrequency` stays native. |
| `libs/xkrnl` | changed | `NtUserIoApcDispatcher`, a public `xkrnl/log.h` (`log`, `warn_once`) for the new libraries, `Kernel::wait_for_exit_for`, and kernel functions the trap loop needs. |
| `host` | changed | Registers the new replacements, runs the render loop on the main thread, and adds `--hidden-window`. |

All libraries are C++17. `xd3d8` and `xdsound` must not include `<windows.h>`.

### 4.2 `rhi` (M3a subset)

```cpp
namespace rhi {
struct ClearOp { bool color; float rgba[4]; bool depth; float z; bool stencil; uint8_t s; };
enum class Target : uint8_t { Backbuffer };
enum class Command : uint8_t { BeginFrame, BeginPass, EndPass, Present };
class FrameList;   // an ordered list of commands with their arguments; a plain copyable value
std::string validate(const FrameList&);   // "" when valid, else the first broken rule
class Backend {    // sdlgpu or null
public:
    virtual ~Backend() = default;
    // Validates the list, then runs it. False: invalid list or device lost; `err` says why (the host logs it).
    virtual bool execute(const FrameList&, std::string& err) = 0;
    virtual const char* name() const = 0;   // "null", or the GPU driver ("direct3d12", "vulkan")
};
class NullBackend : public Backend { /* counts frames and passes, keeps the last clear and command list */ };
class FrameQueue;   // the bounded hand-off from the game thread to the render thread (§4.3 Swap)
std::unique_ptr<Backend> create_sdlgpu_backend(xplat_window*, std::string& err);
std::unique_ptr<NullBackend> create_null_backend();   // validates and counts commands, for tests
}
```

- **Recorder:** builds a `FrameList` (`begin_frame`, `begin_pass(backbuffer, ClearOp)`, `end_pass`, `present`). A `FrameList` is copyable (it is only vectors and a frame number), not move-only.
- **Validation:** `execute` validates the list first: `BeginFrame` exactly once and first, passes balanced and not nested, and exactly one `Present`, which comes last.
- **Growth:** M3b adds textures, buffers, programs, state and draws to the same command set. The executor and the recorder keep their shape.

### 4.3 `xd3d8`

- **Entry points:** one replacement per §3.2 function, registered through the `xd3d8::replacements()` table like `xapi::xpp_replacements()`.
  - Each function's convention is set in Ghidra and re-exported, so the registry's check against `xdk.csv` holds.
  - `SetRenderState_Simple` takes its two arguments in ECX and EDX, which is exactly `__fastcall` (`CallConv::Fastcall`). A function whose register use fits none of stdcall, fastcall or cdecl gets a naked x86 thunk in a `src/x86/` file, the only place that may use inline assembly (risk M3a-R6).
- **Device:** created by `Direct3D_CreateDevice` from `D3DPRESENT_PARAMETERS`: 640×480, 2 back buffers, `PresentationInterval` ONE. It writes the out pointer the game passes (`DAT_002650D4`). The device is our own object behind that opaque pointer.
- **Resources:** keep their Xbox layout (`D3DResource {Common, Data, Lock}`, `D3DPixelContainer {Format, Size}`, `D3DVertexBuffer`, `D3DIndexBuffer`, `D3DSurface` with its `Parent`), with `static_assert`s on every offset.
  - Our kernel maps physical addresses one-to-one (`MmGetPhysicalAddress`, M2 §4.4), so `Data` holds the memory's address.
  - `Create*` allocates that memory from `MmAllocateContiguousMemory`. `D3DResource_Register(resource, base)` adds `base` to the header's `Data` offset, as the XDK does.
  - `Lock*` returns `Data` plus the offset for the level, face or box, and a pitch computed the way the game expects. The game derives sizes itself (`2*w*h` at `0x0014F433`).
  - Reference counts live in `Common`, and the last `Release` frees memory we allocated.
  - No game code does its own `Data | 0x80000000` arithmetic (surface notes §A, risk R1: no `0x80000000` or `0x3FFFFFF` arithmetic on `Data` anywhere in game code).
- **Back buffer and depth surface:** real surfaces with memory, returned by `GetBackBuffer` and `GetDepthStencilSurface`. M3a never reads their contents.
- **State:**
  - Each setter writes the XDK shadow slot the original writes: `D3D_g_RenderState[index]`, the deferred arrays and the dirty flags. The plan's first task records the slot for each setter from the original code.
  - It also records the value into the device's state block, which M3b turns into `rhi` state.
  - `SetRenderState_Simple` records the NV2A method offset and its value (`StateBlock::simple`, notes §2.1: the original only appends the pair to the push buffer, and the game writes the matching `D3D_g_RenderState` mirror itself). Mapping each of the 17 method offsets to its render state is M3b work.
- **Shaders:**
  - `CreateVertexShader` copies the declaration and microcode.
  - `CreatePixelShader` copies the `D3DPIXELSHADERDEF`.
  - Handles are returned in the XDK's format: vertex-shader handles have bit 0 set to tell them apart from FVF codes. `Delete*` frees them. `Set*Constant` stores into the device's constant arrays.
- **Draws:** check their arguments, count them per draw kind (`DrawVertices`, `DrawIndexedVertices`, `DrawVerticesUP`, `DrawIndexedVerticesUP`, `Begin/End`: `Device::draws.by_kind`, plus a vertex total), and log the first call of each kind once (§5.4). They record nothing into the `FrameList` in M3a.
- **`Clear`:** sets the frame's `ClearOp` when the current render target is the back buffer. Clears of other targets are counted.
- **`Swap`/`Present`:**
  1. close the frame (`begin_frame`, `begin_pass(backbuffer, last ClearOp)`, `end_pass`, `present`);
  2. hand it to the render thread through a 2-deep queue;
  3. with interval ONE, block until the next vblank. With `D3DSWAP_FINISH` (4) or `BYPASSCOPY` (2), the frame is handled the same way.

  If the queue is full, the older pending frame is dropped and counted. The game is never blocked on the GPU.
- **Vblank:**
  - `SetVerticalBlankCallback` stores the guest callback (cdecl `void(D3DVBLANKDATA*)`).
  - `BlockUntilVerticalBlank` waits until the next field time (§4.6).
  - `FUN_0018D660` is the raster-status function (`GetRasterStatus`-shaped, notes §1). It returns InVBlank and ScanLine from the vblank clock: a field is 525 lines, line 0 and lines 480 to 524 are vblank (InVBlank 1, ScanLine 0) and lines 1 to 479 are active (`libs/xd3d8/src/vblank.cpp`, `raster_status_at`). The NV2A raises its vblank interrupt at the start of vblank, so real hardware reports vblank from line 480 onwards while the timer fires at line 0; the phase difference is not observable on the boot path (the only spin on this function, wrapper slot 12 at `0x00154BB0`, has no known boot caller).
- **Gamma ramp, transforms, lights, material and viewport:** stored and returned by their getters.
- **Tiles:** `SetTile`/`GetTile` store the `D3DTILE` per slot.

### 4.4 `xdsound` (silent)

- **Objects:** our own objects behind the pointers the game holds. Each entry point is a registered replacement for its §3.5 function, with its convention checked like `xd3d8`'s.
- **Buffers:**
  - Fields: format (`WAVEFORMATEX`), size, flags, a memory block (`CreateSoundBuffer`, or the caller's memory with `SetBufferData`), play state, looping flag, loop region, and the start time and cursor.
  - **Play cursor:** a function of kernel interrupt time since `Play` and the buffer's byte rate (`nAvgBytesPerSec`).
    - Looping buffers wrap within the loop region, or the whole buffer when none is set.
    - One-shot buffers clear PLAYING once the cursor reaches the end.
  - **Stop:** clears PLAYING at once and freezes the cursor.
  - **`SetCurrentPosition`:** moves the cursor.
  - **`Lock`:** returns one or two real segments, and `Unlock` is a no-op.
- **Effects:** `DownloadEffectsImage` copies the image. `SetEffectData` and `GetEffectData` read and write byte ranges of a per-effect parameter block; the first call of each effect index creates its block.
- **Everything else:** volume, frequency, pan, mix bins, headroom, LFO, EG, filter, 3D source and listener setters, `CommitDeferredSettings` and `DirectSoundDoWork` store their values or do nothing. Getters return stored values. Nothing is mixed or played.

### 4.5 Window and render loop (host and `xplat`)

- **`xplat` window API:**

  ```c
  xplat_window* xplat_window_create(const char* title, int w, int h, int hidden);
  void xplat_window_set_title(xplat_window*, const char*);
  void xplat_window_destroy(xplat_window*);
  void* xplat_window_native(xplat_window*);   // the SDL_Window*, for rhi's backend only
  int  xplat_pump_events(void);   // 1 while running, 0 once the user closed the window
  const char* xplat_last_error(void);   // the backend's last error on this thread, "" when none
  void xplat_request_precise_timers(void);   // keep timed waits at 1 ms (notes section I)
  ```

  `rhi`'s SDL GPU backend gets the `SDL_Window*` through `xplat_window_native`, which only `rhi` uses. `xplat_request_precise_timers` is called once at the start of `boot()`: Windows 11 ignores a process's 1 ms timer request while all its windows are hidden or occluded, which would make the vblank source drop fields (`docs/superpowers/notes/2026-10-02-m3a-surface.md` section I, "Timer resolution").
- **Render loop:** after starting the guest, `boot()` runs this on the main thread:
  1. pump events;
  2. take the next `FrameList` from the queue, or wait at most 16 ms for one;
  3. execute it;
  4. update the window title every 60 frames;
  5. repeat until the guest's exit signal or a closed window.
- **Exit:**
  - A closed window logs `window closed` and ends the process with `ExitProcess(0)`, the same path as a guest stop (M2 §3.1).
  - An SDL GPU initialisation failure is a startup refusal (exit 1) that logs SDL's error.
  - `--hidden-window` creates the window hidden, so tests run without a visible window but still use the real backend.

### 4.6 Vblank source and timing (`xd3d8`, `xkrnl`, `xapi`)

- **Vblank source** (`libs/xd3d8/src/vblank.cpp`, built on the kernel functions the guest also calls; no new kernel interface):
  - **Clock:** field `n` starts at `T0 + n × 10,010,000 / 60` × 100 ns, where `T0` is the kernel interrupt time at `Direct3D_CreateDevice`. That is 59.94 Hz. The time is computed as `T0 + (n × 10,010,000) / 60` in 64-bit integers, so rounding never accumulates.
  - **Timer:** a `KTIMER` and a `KDPC` (`KeInitializeTimerEx`, `KeInitializeDpc`). The DPC re-arms the timer with `KeSetTimer` at the next field's start, so it runs on M2's timer/DPC thread. Each DPC:
    1. increments the field count;
    2. if a guest callback is set, calls it with a `D3DVBLANKDATA {VBlank, Swap, Flags}`.

    The callback runs at DISPATCH_LEVEL on a thread with a full guest context, like the Xbox's vblank DPC.
  - **Waiting:** `BlockUntilVerticalBlank` and `Swap` (interval ONE) call `KeDelayExecutionThread` until the next field's start time. Any number of threads can wait this way. A thread can suspend itself through the kernel (CRI's server thread does, §3.4); suspending another running thread is not implemented in M3a (R4).

    **Amended by M16-D11:** in normal mode `Swap` (interval ONE) no longer waits for the next field. Like the original's two-entry fence ring (0x00198F10), Swap n waits only until flip n-2, where each flip happens at the first field start after its Swap and after the previous flip, and it makes no kernel call when that flip is already past. Deterministic mode keeps the wait for the next field.
- **`QueryPerformanceFrequency`:** not replaced. It has no `xdk.csv` row and the original (`0x00145571`) already returns the constant 733,333,333 (`0x2BB5C755`), the rate the counter below uses.
- **`QueryPerformanceCounter`:** returns `performance_ticks_from_ns(xplat_monotonic_ns())` (`libs/xapi/src/time.cpp`): the host's monotonic nanoseconds scaled to 733,333,333 Hz. The conversion is split so it cannot overflow, and the clock is monotonic.
- **`NtUserIoApcDispatcher(ApcContext, IoStatusBlock, Reserved)`:** calls the completion routine `ApcContext` with `(error, Information, IoStatusBlock)`, where `error` is `RtlNtStatusToDosError(Status)` for an NT_ERROR status (severity bits `11`) and 0 otherwise, as XAPI's `ReadFileEx` expects (`0x00146375`–`0x001463C5`). The argument order was checked in Ghidra (plan Task 4): `ApcContext` is the caller's completion routine and `IoStatusBlock` is its `OVERLAPPED`.

## 5. Verification

### 5.1 Unit tests

- **`rhi`:** recording and validation (balanced passes, a single present, its order), and executing on the `null` backend, which reports the command sequence.
- **`xd3d8`:**
  - resource header round-trips, built with the real XGRAPHC layout (`XGSetSurfaceHeader` + `Register` + `LockRect` pointer and pitch);
  - reference counting and release;
  - the shadow slot of every setter, against the offsets the plan records from the original code;
  - the `SetRenderState_Simple` method map;
  - shader handle tables;
  - the vblank field arithmetic as pure functions (field start times, the next field after a time), and `Swap` blocking to the next field (since M16-D11, in normal mode: to flip n-2 of the fence ring) and dropping the oldest frame when the queue is full;
  - draw counting;
  - `Clear` → `ClearOp`.
- **`xdsound`:** with a controllable clock, the cursor advances, wraps in the loop region, stops one-shots at their end, and `Stop` clears PLAYING at once. Also `Lock` segments and effect-data round-trips.
- **Timing:** the vblank DPC rate over about 0.5 s of real time and the callback arguments; the QPC scale and monotonicity; `NtUserIoApcDispatcher` arguments.
- **Registry:** every new entry's convention matches `xdk.csv`. The table-exactness pattern of `test_xpp.cpp` (name → function → convention) applies to `xd3d8` and `xdsound` too.

### 5.2 Integration test

`tests/integration/test_boot.cpp` runs `jsrf.exe --hidden-window --run-for <seconds>` with a fresh `--userdata` 5 times.
- `--run-for` counts from the start of the guest's entry thread (`host/boot.cpp`, after the window and GPU device exist), not from process start. When it elapses, the host logs `run-for elapsed` and ends the process with `ExitProcess(0)`.
- Each run checks criteria 1–3 from the log, using the log's millisecond timestamps for the 20 s window.

The golden file `tests/golden/boot_frontier.txt` gives way to `tests/golden/title_path.txt`, the ordered list of `\Media\Title\` opens.

### 5.3 Trap loop

The same procedure as M2-D6, on the way from `CreateDevice` to the title screen, capped at 25 iterations. Each iteration is one TDD cycle and one commit, recorded in `docs/superpowers/notes/2026-10-02-m3a-trap-loop.md`. A `TRAP` in a D3D8- or DSOUND-internal function means a replacement is missing from §3.2 or §3.5: add it, don't run it natively.

### 5.4 Log lines (user-visible; README)

- `rhi: SDL GPU device <driver>`: once, at startup.
- `d3d: CreateDevice 640x480, 2 back buffers, interval ONE`.
- `d3d: first <DrawVertices|DrawIndexedVertices|…> (prim <n>, <count>)`: once per kind.
- `frame <n>: <fps> fps, game QPC drift <x>%`: every 600 frames, the measurement for criterion 3. The drift samples the game's own `QueryPerformanceCounter` entry (XAPI `0x00145560`, which the patch step redirects to our replacement) at the start and end of the interval, and compares the ticks it returns, divided by 733,333,333, with the host's elapsed time. It is about 0% with the replacement in place and clearly wrong if the original RDTSC ran.
- The namespace's existing open lines (`NtCreateFile "<object path>" -> "<host path>": <status>`) are criterion 1's marker (the open of `\??\D:\Media\Title\Title*.dat`, the path as the game opens it through its alias), so no new line is needed.
- `run-for elapsed` (§5.2).

## 6. Risks

| # | Risk | Mitigation |
|---|---|---|
| M3a-R1 | Game code does its own physical-address arithmetic on `Data`. | The plan's first task checks every reader of a resource's `Data` field in Ghidra. If there is any, `Data` and `Lock` follow the XDK's split between physical and write-combined addresses. |
| M3a-R2 | The logo and title order, and so the criterion-1 marker, is not yet traced. | The first trap-loop run records the actual `Media\Title` open order, and criterion 1 uses it. |
| M3a-R3 | SDL GPU needs Direct3D 12 or Vulkan. | A clear startup refusal. The `null` backend keeps unit tests independent of the GPU. |
| M3a-R4 | The CRI threads depend on vblank timing and thread priorities. The busy thread `0x0013B180` runs at HIGHEST; the server thread runs at IDLE and is only resumed by the vsync threads. If audio threads starve or spin, the game hits CRI's `adxm_goto_mwidle_border` timeout (`0x0013B110`). | Guest thread priorities map to host priorities (M2's `host_priority`: HIGHEST maps to host HIGH, IDLE to host LOW). `BlockUntilVerticalBlank` really blocks. **Implemented:** the timer/DPC thread runs at host priority HIGH (M2's deferred finding 9), and `NtSuspendThread` lets a thread suspend itself, so the server thread sleeps between vsync wake-ups instead of looping hot. **Not implemented:** suspending another running thread (CRI's lock hooks suspend the busy thread `0x0013B180` this way and it keeps running; a safe version needs an in-kernel handshake, so it is deferred). Measured effect: with 4 and with 2 logical CPUs the 10 s pacing windows still read 59.94 Hz within 0.3% (trap-loop note, "Unexplained vblank lateness"). |
| M3a-R5 | More kernel, XAPI or XPP gaps lie on the path. The survey found only `NtUserIoApcDispatcher`. | The trap loop (§5.3). |
| M3a-R6 | Some of the 103 functions need a convention the registry does not support yet. (`SetRenderState_Simple`'s ECX/EDX is plain fastcall.) | The plan's first task classifies every function. Any that fits no supported convention gets a naked thunk (§4.3), and the registry learns `CallConv::Custom`, which matches only functions listed in `symbols/custom_conventions.csv` with their register evidence. |

## 7. Execution order (for the plan)

1. **Survey re-check and conventions:**
   - verify the *(verify)* facts in Ghidra;
   - set each §3.2 and §3.5 function's convention, and create functions in the wrapper regions where a decompile is needed;
   - re-export the symbols;
   - add the XGRAPHC overrides (M3a-D7).
2. **`xplat` window and event pump, plus `--hidden-window`.**
3. **`rhi`:** `FrameList`, the executor, the `null` backend, then the `sdlgpu` backend (clear and present). The host render loop, with a test-only frame source.
4. **Kernel and XAPI:** `xkrnl/log.h`, `Kernel::wait_for_exit_for`, `NtUserIoApcDispatcher`, and the QPC replacement.
5. **`xd3d8` device and present:** the vblank source, `CreateDevice`, back buffer and depth surface, `Clear`, `Swap`, vblank callback, raster status. The frontier moves past `CreateDevice`.
6. **`xd3d8` resources:** create, register, lock, reference counts, tiles and surfaces.
7. **`xd3d8` state and shaders:** setters with their shadow slots, `SetRenderState_Simple`, transforms, lights, shaders and constants.
8. **`xd3d8` draws:** no-op draws with counting, and immediate mode.
9. **`xdsound`.**
10. **The trap loop** to the title screen (§5.3). Then the integration test for criteria 1–3, `--run-for`, and the golden title path.
11. **Docs:** README, AGENTS.md, the spec status and the M3a notes with the window screenshot.

Each item that can move the frontier ends by booting 5 times with a fresh `--userdata` and recording the result.
