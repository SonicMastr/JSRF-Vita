# JSRF Native Port — Architecture & First Sub-Project (M0 + M1) Design

- **Date:** 2026-10-01
- **Status:** Draft for review
- **Scope:** Umbrella architecture for the whole project, plus the detailed design of the first sub-project (M0 Foundation & Ghidra prep + M1 Host boots to first trap). Every later milestone gets its own spec → plan → implementation cycle.

---

## 1. Summary

We are porting *Jet Set Radio Future* (Xbox, NTSC-U, XDK 4134) to run natively on Windows, with a path to other platforms (GLES 2.0-class devices and a native PS Vita/GXM backend later).

The approach is an **incremental hybrid**. A 32-bit Windows host loads the original XBE at its original addresses and runs the original x86 code natively. Its kernel imports and the statically linked XDK libraries (D3D8, DSOUND, XAPILIB, XGRAPHC) are redirected to our own platform-agnostic reimplementations (*amended by M2-D1:* XAPILIB outside its XPP section runs natively on our kernel instead). Game functions are then replaced one by one with decompiled, readable C++. Each replacement is verified against the original code, which is still resident in memory, through **differential testing**: per-function A/B comparison, and whole-game lockstep input replay with automatic bisection.

The end state is a clean, functionally equivalent C++ source port. It does **not** byte-match the original. Once 100% of the game code is replaced, the hybrid host is no longer needed, and the same libraries and game code build for x64 and for non-x86 platforms.

## 2. Goals and non-goals

**Goals**
- G1. The game runs natively on Windows (x86 hybrid first).
- G2. Abstraction libraries for xboxkrnl, XAPILIB, D3D8, XGRAPHC and DSOUND that are platform-agnostic and reusable, with SDL3 as the first platform backend.
- G3. A minimal render hardware interface (RHI) whose core maps onto GLES 2.0, GXM and SDL3 GPU.
- G4. Readable, functionally equivalent C++ for all game code, with each function verified against the original.
- G5. Something runs at every milestone, so progress is observable and testable.

**Non-goals**
- Byte-matching (MSVC 7.0) decompilation.
- Low-level emulation of NV2A, MCPX or the Xbox hardware. We reimplement at the API level (HLE).
- Running other Xbox titles. Library coverage is driven by what JSRF uses. Generality is welcome but never required.
- Shipping any game binaries or assets. The user supplies their own `default.xbe` and extracted disc contents.
- Online/Xbox Live features. JSRF has none.

## 3. Key decisions

| # | Decision | Rationale |
|---|---|---|
| D1 | **Clean functional port, not byte-matching** | Fastest path to native and easiest to port. Byte-matching only proves the Xbox build. Float, undefined-behavior and timing drift come back when compiling for a new platform anyway. |
| D2 | **Incremental hybrid host** (original x86 runs natively in a 32-bit Windows process) | The game runs before any game code is decompiled. Every decompiled function is tested in the real game. Same approach as re3/reVC. |
| D3 | **Differential testing** (A/B per function plus lockstep replay with auto-bisect) | Provides confidence comparable to byte-matching, but on behavior, without the matching cost. |
| D4 | **HLE at the XDK API boundary for hardware-facing libraries** | Replace D3D8, DSOUND, XGRAPHC and XAPI's XPP section (USB/input/memory units) wholesale at their public functions. The kernel internals those libraries used (IRQL, DPCs, interrupts, PCI, GPU instance memory) become unreachable. *Amended by M2-D1* (`2026-10-01-m2-kernel-xapi-boot-design.md`): the rest of XAPI runs natively on a faithful `xkrnl` and is decompiled later like game code. |
| D5 | **Minimal RHI with lowest-common-denominator features (GLES 2.0 / GXM / SDL3 GPU), extras gated by `Caps`** | The user plans a native GXM backend. An Xbox-era renderer needs nothing more than that. |
| D6 | **SDL3 first**: SDL3 GPU for the first RHI backend; SDL3 for window, input, audio out and threads | Portable from day one, and matches the user's request. |
| D7 | **Shaders translated offline into precompiled packs** (with a dev-only runtime fallback) | GXM wants precompiled shaders. JSRF's shaders are a finite set stored in the XBE and media. |
| D8 | **C++17 for libs and game code; C++20 allowed in host and tools only** | Keeps the code that will go to Vita on conservative compilers. |

## 4. Facts about the binary (verified in Ghidra, 2026-10-01)

Program `/JSRF.XBOX` → `default.xbe`. Retail XBE.

- **Image:** base `0x00010000`, headers `0x988` bytes, image size `0x278620` (ends `0x00288620`).
- **Entry point:** `0x00148023`, retail XOR key `0xA8FC57AB`. This is XAPI's startup routine.
- **Kernel thunk table:** `0x001C3F60`, retail key `0x5B6D40B6`, at the start of `.rdata`. **120** kernel imports.
- **TLS directory:** `0x001E0C2C`. Raw data is empty, zero-fill is `0x0C` bytes, TLS index is at `0x00264850`, no callbacks.
- **Stack size** from the header: `0x10000`.
- **Library versions:** every library is XDK build **4134** (`0x1026`):

| Library | Build |
|---|---|
| XAPILIB | 4134 |
| D3D8 | 4134 (QFE 2) |
| DSOUND | 4134 |
| XBOXKRNL | 4134 |
| LIBCMT | 4134 |
| LIBCPMT | 4134 (the game is C++) |
| XGRAPHC | 4134 |

- **Sections:**

| Section | Range | Contents |
|---|---|---|
| `.text` | `0x11000–0x18CB2F` | game, XAPILIB, CRT |
| `D3D` | `0x18CB40–0x19E337` | D3D8 |
| `DSOUND` | `0x19E340–0x1BA89B` | DSOUND |
| `MMATRIX` | `0x1BA8A0–0x1BBAAF` | math library (treated as game code unless identified) |
| `XGRPH` | `0x1BBAC0–0x1BC7BB` | XGRAPHC |
| `XPP` | `0x1BC7C0–0x1C3F57` | XAPI peripheral/XInput |
| `.rdata` | `0x1C3F60–` | read-only data |
| `.data` | `0x1EB760–` | data |
| `DOLBY` | `0x27E080–` | MCPX DSP image (ignored) |
| `$$XTIMAGE`, `$$XSIMAGE` | | title and save images |

- **Function count:** 5,988 functions. The XBE loader has already applied XDK symbol names for a large part of the XDK. For example:
  - about 115 `D3D*` functions (including `D3DDevice_SetRenderState_Simple`, `CDevice_KickOff`, `D3D_SetPushBufferSize`),
  - about 125 DSOUND functions (`DirectSoundCreate`, `CDirectSound*`, `IDirectSoundBuffer_*`, `CMcpx*`),
  - the XAPI and XInput entry points (`XapiInitProcess`, `XInputGetState`, `XMountUtilityDrive`, `CreateThread`, ...),
  - XGRAPHC (`XGSetVertexBufferHeader`, `XGCompressRect`, ...),
  - parts of the CRT (`___CxxFrameHandler`, `_atexit`, ...).
  - Game functions are all unnamed (`FUN_*`).
- **`fs:` segment usage:** about 1,000 `fs:`-prefixed instructions. The large majority are `fs:[0]` SEH frame setup and teardown from C++ exception handling. `ExceptionList` is at offset 0 in both the Xbox KPCR and the Windows TEB, so these run natively. A few dozen sites use other offsets, and those **must not** run natively, because their meaning differs from Windows:
  - `fs:[0x24]` (KPCR `Irql`) and `fs:[0x28]` (`Prcb.CurrentThread`).
  - `fs:[0x20]` (`Prcb`).
  - `fs:[0x04]` (`NT_TIB.StackBase`), which Xbox code uses for TLS lookup.
  - The CRT's TLS access (`0x17E3F8–0x17E42F`, `0x17E486–0x17E4BB`) reads IRQL, then `[CurrentThread+0x28]` (`TlsData`). It then reads `[fs:[0x04] + _tls_index*4] + 8`.
  - XAPI's thread-id helper at `0x147FA7` reads `[CurrentThread+0x12C]`.
  - Other sites are in XAPI (`0x1463xx–0x147Fxx`) and D3D (`0x192521`). D3D is replaced. *Amended by M2-D1:* most of XAPI now runs natively, so its sites are rewritten like the CRT's (M2 spec §3.3).
- **Entry point behavior:** the entry at `0x148023` is XAPI startup code. It computes the TLS size from the TLS directory and writes a **negative** TLS index to `0x264850`. For this XBE that's `-((align16(raw + zerofill)) + 4) / 4 = -5`. It then creates the main game thread with `CreateThread(..., 0x147FB4, ...)` and returns.
- **Certificate:** title ID `0x5345000A` ("Jet Set Radio Future"), region `1` (NA), version `1`, allowed media `2`.
- **XBE header page reads:** the reads of the header's certificate pointer (`0x10118`) all come from XAPI functions (`XapiInitProcess`, `XLaunchNewImageA`, `XMountMUA`, `XapiSelectCachePartition`, `XCalculateSignatureBegin`, `XapiBootToDash`), and all of them are replaced. *Amended by M2-D1/M2-D3:* these functions now run natively, except the XPP ones (`XMountMUA`), and read the real header at `0x10000`.

## 5. Architecture

### 5.1 Repository layout

```
jsrf/
  CMakeLists.txt, CMakePresets.json
  libs/
    xplat/        platform layer interface + SDL3 impl (Vita impl later)
    xkrnl/        xboxkrnl shim
    xapi/         XAPILIB
    xgraphics/    XGRAPHC (pure C++, no deps)
    xd3d8/        Xbox D3D8 API on top of rhi
    rhi/          minimal render interface + backends/sdlgpu (gles2, gxm later)
    xshader/      NV2A vertex-program / combiner / fixed-function → IR → GLSL ES / HLSL-Cg
    xdsound/      Xbox DSOUND API + software mixer
  host/           Windows x86 only: loader, patcher, traps, hooks, diff-test harness
  game/           decompiled JSRF C++, each function tagged with its original address
  tools/
    ghidra/       Ghidra scripts (Java GhidraScripts): audit, export
    shaderc/      offline shader pack builder (M5)
  symbols/        committed exports from Ghidra (CSV, LF, sorted by address)
  tests/          unit and integration tests (doctest)
  external/       pinned git submodules (SDL3, doctest, ...)
  docs/superpowers/specs/, docs/superpowers/plans/
```

### 5.2 Dependency rules

```
game → xd3d8, xdsound, xapi, xgraphics
xd3d8 → rhi, xgraphics, xshader
xdsound → xkrnl, xplat
xapi → xkrnl, xplat
xkrnl → xplat
rhi backends → platform graphics API (SDL3 GPU now)
host → everything above (Windows x86 only)
```

> **Amended by M3a** (`2026-10-02-m3a-frames-on-screen-design.md` §4.1). As built: `xd3d8` depends on `rhi` and `xkrnl` (not yet on `xgraphics` or `xshader`); `xdsound` and `xapi` depend on `xkrnl` (`xapi` also on `xplat`); `rhi` depends on `xplat` and SDL3 only, never on `xkrnl`. The game's `XGRAPHC` functions still run natively (M3a-D7).

- Nothing in `libs/` or `game/` may include or depend on `host/`. Hybrid-only facilities (hooks, `ORIG<>` calls into original code) sit behind a header that compiles to nothing outside the hybrid build.
- `libs/` must compile for x86 and x64 from day one. The x64 preset builds libs and tests only.

### 5.3 Toolchain and build

- CMake ≥ 3.28 + Ninja. MSVC 2022 (v143) or clang-cl.
- Presets: `win-x86-debug`, `win-x86-release` (host + libs + tests), `win-x64-debug` (libs + tests only).
- Tests: doctest. Tests that need the real XBE read its path from the `JSRF_XBE` env var and skip when it isn't set.
- Third-party code is pinned as git submodules under `external/`. SDL3 is added in M2, when `xplat` is first needed.

## 6. Host runtime (`host/`, Windows x86 only)

### 6.1 Address space

- **XBE range reservation.** The host executable is linked at `/BASE:0x10000 /FIXED /DYNAMICBASE:NO /LARGEADDRESSAWARE /SAFESEH:NO`. Its image contains a zero-filled, RWX section covering the XBE sections `0x11000–0x288620`, so the Windows loader reserves the XBE range before anything else can take it. Runtime `VirtualAlloc` of that range is unreliable, because the OS often places the environment block and process parameters there.
- **PE header page.** *Amended by M2-D3* (`2026-10-01-m2-kernel-xapi-boot-design.md` §3.2): the page at `0x10000` is a hybrid. The XBE header (`0x988` bytes) really lives there, at its original offsets, so native XAPI and the CRT read it directly. The page also carries `"MZ"`, `e_lfanew` and a copy of `jsrf.exe`'s NT headers, which Windows needs for SEH validation, thread creation and module queries. No read of the header page is patched.
- **SEH.** `/SAFESEH:NO` and an executable image section let the original code's `fs:[0]` SEH frames and `___CxxFrameHandler` work through native Windows exception dispatch.
- **Memory placement.** `xkrnl` allocations default to below `0x80000000`, so original code that relies on pointer high bits keeps working under LAA.

### 6.2 Boot sequence

1. **Parse the XBE.** Decode the entry point and thunk table with the retail keys, and fall back to the debug keys with a warning.
2. **Map sections.** Copy each section's raw data to its virtual address and zero the tails. All sections are mapped at boot, including non-preload sections, so `XeLoadSection` can become a no-op. The whole range stays RWX, since the game doesn't depend on page protections.
3. **Patch kernel thunks.** Each `0x80000000 | ordinal` entry becomes a pointer into `xkrnl`. Data exports (`KeTickCount`, `XboxHardwareInfo`, `LaunchDataPage`, `ExEventObjectType`, `PsThreadObjectType`, `XboxHDKey`, the signature keys, `HalDiskCachePartitionCount`, ...) point at host-owned variables.
4. **Redirect XDK functions.** Every function marked for redirection in `symbols/xdk.csv` gets a 5-byte `JMP` to its replacement. When the calling convention isn't standard (for example `D3DDevice_SetRenderState_Simple` with `ecx`/`edx`), the jump goes through an asm thunk. Replacements that don't exist yet jump to a **trap**. *Amended by M2-D2* (M2 spec §3.3): `redirect=yes` only means "may be redirected". A registered replacement gets the `JMP`; an unregistered XAPILIB function outside the XPP section is left alone and runs natively; an unregistered XPP, D3D8, DSOUND or XGRAPHC function gets the trap.
5. **Rewrite `fs:` accesses.** Every `fs:` instruction with a non-zero displacement (`class=kpcr` in `symbols/fs_accesses.csv`) is rewritten into `CALL stub` plus NOP padding, unless it lies inside a redirected function. The per-site stub reads or writes `[fake_kpcr + disp]`. It finds `fake_kpcr` through a Windows TLS slot (`fs:[0xE10 + 4*slot]`, with the slot index required to be < 64), and it touches only the destination register (plus one pushed scratch register for stores), never flags.
   - Supported forms: `A1`/`A3` (moffs), `8B`/`89` with a disp32 modrm, and `0F B6`/`0F B7` with a disp32 modrm.
   - Any other form, or `class=dynamic` (register-relative), makes the host refuse to start and list the offending sites.
   - `fs:[0]` (`class=tib`) is left alone.
6. **Per-thread fake KPCR/KTHREAD and TLS.** Every thread that runs Xbox code gets a zeroed fake KPCR and KTHREAD and a TLS area, all below 2 GB. *Amended by M2:* the exact layout (field offsets, the TLS area of `align16(raw + zero fill) + 4` bytes with `StackBase` = `TlsData` + that size, kernel-assigned thread ids) is specified in the M2 spec §4.3 (`2026-10-01-m2-kernel-xapi-boot-design.md`). M1's separate 64-entry `slots[]` array and the Windows thread id in `UniqueThread` no longer exist.
7. **Run the entry point.** Start the original entry on a new thread with the header's stack size (can be raised by configuration). The original startup and CRT run unmodified, and reach our code through the redirected functions.

### 6.3 Traps

- Each unimplemented kernel ordinal or XDK function gets a tiny stub: `push <id>; jmp trap_common`.
- `trap_common` logs `TRAP <kind> <name> (ordinal/addr) called from <caller addr> [<caller symbol>]` with the thread id. It then breaks into the debugger if one is attached, and otherwise exits with a distinct code.
- Every run is deterministic up to the first trap.

### 6.4 Game-function replacement (used from M3 onward; the mechanism is built in M7)

- **Declaring a replacement:** `JSRF_REPLACE(0x0010C2B0, Player_UpdateGrind)` registers a replacement. At boot the host patches a `JMP` over the original.
- **Calling original code:** `ORIG<void(__thiscall*)(Player*)>(0x00123456)` calls a function that hasn't been decompiled yet.
- **Toggling:** `replacements.toml` enables or disables individual replacements without rebuilding, for bisecting.

> **Amended by M7** (spec `2026-10-05-m7-diff-test-design.md`). A registration is a row `JSRF_REPLACE(address, function, bytes)` of one explicit table, `game::replacements()`; the convention comes from the function's type and the bytes are checked before the JMP is written (M7-D2). Original code is called with `game::orig<F>(address)(...)`. The toggle file is plain text (`--replacements`, M7-D6). A/B mode (`--ab`) and `tools/bisect_replacements.py` check replacements.

### 6.5 Crash handling

An unhandled-exception filter. A vectored handler is not used, because the game's own SEH and C++ exceptions are first-chance and must reach the game's handlers. The filter:
- symbolizes the faulting address and the stack walk through `symbols/functions.csv` and the replacement registry ("in original `FUN_0012ab40`" or "in replaced `Player_UpdateGrind`"),
- dumps registers,
- writes a minidump.

## 7. Platform and system libraries

**General rule: implement on demand.** Every kernel ordinal and XDK function starts as a trap. The traps hit during boot and play decide what gets implemented next. Pure XDK functions that are still in the binary (XGRAPHC helpers and the like) are A/B-tested against the original code.

### 7.1 `xplat`

A thin C API with the implementation selected at compile time (SDL3 first). It covers:
- window and video mode, plus the native handles the RHI backends need,
- event pump,
- raw gamepad and keyboard state,
- audio output (`xplat_audio_open(rate, channels, callback)`),
- threads, mutex, condition variable, TLS, sleep,
- host file I/O and directory listing,
- monotonic time in ns.

It contains no Xbox semantics.

### 7.2 `xkrnl`

- **Object manager:** handles map to typed objects (file, event, semaphore, mutant, thread, timer, symbolic link). Auto- and manual-reset events, `NtWaitForMultipleObjectsEx`, alertable waits and timeouts are all built on condition variables.
- **Filesystem path mapping:**

| Xbox path | Host path |
|---|---|
| `\Device\CdRom0` (D:) | user-supplied extracted disc dir (read-only) |
| `\Device\Harddisk0\Partition1` (E:) | `<userdata>/hdd/` |
| cache partitions (Z:) | `<userdata>/cache/` |
| title and user data (T:, U:) | `<userdata>/hdd/TDATA/<titleid>/`, `<userdata>/hdd/UDATA/<titleid>/` |
| memory units | `<userdata>/mu<N>/` |

- **Memory:** `Mm*` and `Nt*VirtualMemory` become ordinary allocations below 2 GB. Contiguous memory is just aligned memory, and `MmGetPhysicalAddress` is identity.
- **Time:** comes from `xplat`. In replay mode, all time sources are driven by the frame counter.
- **Crypto:** `XcSHA*` is SHA-1. HMAC is used for save signatures.
- **Exit paths:** `HalReturnToFirmware` and `XLaunchNewImage` either exit cleanly or relaunch.
- **Calling conventions:** kernel exports are `__stdcall`, except `KfRaiseIrql`, `KfLowerIrql`, `ObfDereferenceObject` and `IofCompleteRequest`, which are `__fastcall`.

### 7.3 `xapi`

> **Amended by M2-D1** (`2026-10-01-m2-kernel-xapi-boot-design.md`). Everything in XAPI except the XPP section (USB, input, memory units) runs **natively** on `xkrnl`:
> - the Win32 subset, process start and drives, saves, system queries, launching;
> - its behavior comes from the original code plus a faithful kernel;
> - it is decompiled later like game code, and verified with A/B and lockstep testing.
>
> `libs/xapi` only holds the XPP replacements: M2 stubs, then real input and memory units in M4. The input bullets below still apply.
>
> **Amended by M3a-D6.** `libs/xapi` also holds the one native-XAPI exception: `QueryPerformanceCounter` (`0x00145560`, raw `RDTSC` in the original) is replaced by host monotonic time scaled to the 733,333,333 Hz frequency the game expects; `QueryPerformanceFrequency` stays native. The other bullets now describe behavior that native XAPI provides through `xkrnl`, not code we write in `xapi`.

> **Amended by M4a** (`2026-10-05-m4a-input-design.md`). The input functions are replaced in `libs/xapi/src/input.cpp` over `xapi::InputSource`, which the host implements (live SDL gamepads and keyboard, input scripts, recordings); `XMountMUA` and `XUnmountMU` are stubs that report no memory unit. The keyboard puts White/Black on Left/Right Shift (M4a plan ruling R1). Replay at this boundary is input-level only; lockstep replay is M4b.

- **Win32 subset:** files and find, threads, events, critical sections, `Heap*`, `Tls*`, QPC and `GetTickCount`, `OutputDebugString`.
- **Process and drives:** `XapiInitProcess` reading the XBE header at `0x10000` (M2-D3), `XMountUtilityDrive`, `XMountMU`/`XUnmountMU`.
- **Saves:** `XCreateSaveGame`, `XFindFirstSaveGame` and the rest of the save-game family.
- **System queries:** `XGetLanguage`, `XGetVideoFlags` (exposes the widescreen flag), `XGetAVPack`.
- **Launching:** `XLaunchNewImage`, `XapiBootToDash`.
- **Input:** `XInitDevices`, `XGetDevices`, `XGetDeviceChanges`, `XInputOpen`/`Close`/`GetCapabilities`/`GetState`/`SetState`/`Poll`.
- **Pad mapping:** SDL gamepad and keyboard map to the Xbox `XINPUT_GAMEPAD`:
  - digital face buttons become 0 or 255 on the 8-bit analog fields,
  - triggers stay analog,
  - Black and White map to the shoulder buttons.
- **Replay:** input recording and playback hook in at this boundary.

### 7.4 `xgraphics`

- **Functions:** `XGSwizzleRect`, `XGUnswizzleRect`, `XGSwizzleBox`, `XGIsSwizzledFormat`, `XGBytesPerPixelFromFormat`, the `XGSet*Header` family, `XGCompressRect` (only if the game needs it at runtime), plus whatever else the M0 audit finds.
- **Shape:** pure C++, shared with `xd3d8`.

> **Amended by M3b** (spec `2026-10-03-m3b-first-pixels-design.md` §4.1). As built, `libs/xgraphics` holds what the texture upload needs: the NV2A Morton swizzle offset, rectangle unswizzle, and expansion of the swizzled formats to RGBA8 (`xgraphics::swizzle_offset`, `unswizzle_rect`, `a8r8g8b8_to_rgba8`, ...). The game's own `XG*` entry points still run natively in the XBE (M3a plan ruling P3).

## 8. Audio (`xdsound`)

> **Amended by M6** (spec `2026-10-05-m6-audio-design.md`). The mixer does not run in the xplat audio callback: a 10 ms kernel timer's DPC renders the audio since its last tick (M6-D2), so deterministic runs mix on the virtual clock and their dumps are bit-identical; the device is a plain queue. Each voice is read 30 ms ahead of its play cursor (M6-D3). Mixbins, I3DL2 reverb, LFO/EG/filter, doppler and cones are not rendered (the game uses none of them in the census, and its I3DL2 rooms are off); output is stereo.

- **API:** the flat functions the binary calls:
  - `DirectSoundCreate`, `DirectSoundDoWork`,
  - `IDirectSound_*` (including 3D listener, `SetI3DL2Listener`, effects image download as a no-op),
  - `IDirectSoundBuffer_*` (play/stop/loop, volume, frequency/pitch, 3D parameters, mixbins, headroom, `SetBufferData`, lock),
  - `IDirectSoundStream_*` (`XMEDIAPACKET` submission, completion events and status). These are only implemented if the M6 audit finds the game calls them. The current symbol set shows buffers only.
- **Mixer:** float at 48 kHz.
  - Per-voice resampling (linear first) and millibel volume.
  - 3D distance attenuation, cone and pan.
  - Mixbin routing to stereo or 5.1.
  - A simple reverb parameterized from I3DL2.
- **Decoders:** PCM 8/16 and Xbox ADPCM.
- **DSP image:** the `DOLBY` section and the MCPX DSP image are ignored.
- **Threading:** the mixer runs in the `xplat` audio callback. Callbacks and events the game can see are signaled from a separate DSOUND worker thread, never from the audio callback.
- **Determinism:** in replay mode, positions and stream progress follow a virtual audio clock tied to the frame counter.

## 9. Rendering

### 9.1 `rhi`: minimal render interface

> **Amended by M3a** (`2026-10-02-m3a-frames-on-screen-design.md` §4.2, M3a-D2). As built, the API below is a *recorder*, not an immediate call interface: the game's thread records each frame into an `rhi::FrameList` (`begin_frame`, `begin_pass`, `end_pass`, `present`), and the host's main thread, which owns the window, takes frames from a bounded `rhi::FrameQueue` (the oldest pending frame is dropped when it is full) and runs them with `Backend::execute(const FrameList&, std::string& err)`. `FrameList` is a plain copyable value and `validate()` requires `BeginFrame` first, balanced passes and exactly one `Present` last. The `sdlgpu` and `null` backends exist. Textures, buffers, programs, state and draws (everything below `end_pass` in the listing) join the same command set in M3b.

> **Amended by M3b** (§4.2; plan rulings R1–R6). The recorder gains textures (`create_texture`, `update_texture`, `destroy_texture`: RGBA8, BC1 and BC2 with mips, ids allocated by the recorder and stable across frames), `clear` inside a pass, and `draw`. A draw is recorded as **one self-contained `rhi::DrawCall` value**: pipeline state, `ProgramKey`, vertex layout, viewport, two texture bindings with samplers, vertex and pixel uniforms by value, and arena ranges for its vertices and 16-bit indices. That replaces the stateful `set_*` calls listed below: there are no ordering rules between set-commands to validate, and every draw in a recorded frame describes itself (§10's trace). Vertex, index and texture bytes live in a per-frame arena owned by the `FrameList`; there are no `Buffer`, `Target` or `Program` objects yet, and a dropped frame hands its texture commands to the next one. The `sdlgpu` backend renders into an offscreen 640×480 RGBA8 colour texture with a D24S8 depth-stencil texture (D32F-S8 where the device lacks D24S8), blits it to the swapchain, and can read frames back (the frame probe). Its programs are one fixed, uniform-driven HLSL family compiled to DXBC by `fxc` at build time, so the device takes DXBC only and runs on Direct3D 12; there is no shader pack and no runtime compiler. `Caps`, scissor, separate alpha blending, depth bias and markers are not built yet.

**Rule:** every core feature must map cleanly onto GLES 2.0, GXM and SDL3 GPU. Anything beyond that is gated by `Caps`. The API is immediate-style, and each backend caches its own pipeline objects (SDL GPU pipelines, GXM patched programs).

```cpp
namespace rhi {
struct Caps { bool tex_dxt, tex_depth, rt_readback; int max_tex_size, max_vs_vec4, max_tex_units; };
Texture create_texture(const TextureDesc&);  // 2D | cube, mips. RGBA8, RGB565, RGBA5551, RGBA4444,
                                             // L8, A8, LA8; DXT1/3/5 and D16/D24S8 via Caps
void    update_texture(Texture, int face, int mip, Rect, const void* pixels, int pitch);
Buffer  create_buffer(BufferKind /*vertex | index16*/, size_t, Usage /*static | dynamic*/);
void    update_buffer(Buffer, size_t offset, size_t size, const void*);
Target  create_target(Texture color, Texture depth);   // null target = backbuffer
Program load_program(const ProgramKey&);              // from the precompiled shader pack
void begin_frame(); void begin_pass(Target, const ClearOp&);
void set_viewport(const Viewport&); void set_scissor(const Rect&);
void set_state(const RenderState&);  // blend (separate alpha), color mask, depth, stencil, cull, depth bias
void set_program(Program);
void set_uniforms(Stage, int first_vec4, int count, const float*);
void set_texture(int unit, Texture, const Sampler&);
void set_vertex_buffer(Buffer, const VertexLayout&, size_t offset); // ≤ 8 attribs: f32, u8n, s16, s16n
void set_index_buffer(Buffer);                                       // 16-bit only
void draw(Prim /*tri list|strip, line list|strip, points*/, int first, int count);
void draw_indexed(Prim, int first, int count);                        // no base vertex
void end_pass(); void present();
void push_marker(const char*); void pop_marker();
}
```

These are left out on purpose and handled in `xd3d8`:

- **Primitives:**
  - fans, quads, quad strips, polygons and line loops become indexed lists (SDL GPU has no fans),
  - point sprites become CPU-expanded quads.
- **Fixed-function state:** alpha test and fog go into the shader key.
- **Formats:** BGRA and exotic vertex formats are converted on upload.
- **Base vertex:** dropped, because GLES2 lacks it. The vertex buffer offset is used instead.
- **32-bit indices:** not needed, since Xbox D3D only has 16-bit indices.

### 9.2 `xd3d8`

**API surface**
- We implement the flat functions the binary calls (`D3DDevice_*`, `D3DResource_*`, `D3DTexture_*`, `D3DSurface_*`, `D3DVertexBuffer_*`, `D3D_*`).
- XDK C++ methods are inline wrappers that are already compiled into the game.

**Resource layout**
- `D3DResource {Common, Data, Lock}` and `D3DPixelContainer {Format, Size}` keep their exact Xbox layout, because game code and XGRAPHC read and write those fields directly.
- Backend objects live in a side table keyed by resource pointer.
- `Data` points at CPU memory we own.

**Dirty tracking**
- **Explicit:** `Lock`/`Unlock`.
- **Direct writes:** Xbox memory is unified, so games also write without locking. The Windows host catches those with `MEM_WRITE_WATCH`. Portable builds hash the resource when it's bound, within a per-frame budget.

**Texture upload**
- **Swizzled formats:** unswizzled via `xgraphics`.
- **P8:** expanded to RGBA8 using the palette, and uploaded again whenever the palette changes.
- **BGRA:** converted to RGBA.
- **DXT:** passed through when supported, otherwise decoded on the CPU.
- **Linear formats (`D3DFMT_LIN_*`):** NV2A addresses these with **unnormalized texel coordinates**. That becomes a per-stage shader-key flag that rescales the coordinates. These textures are clamp-only with no mips.

**Framebuffer aliasing**
- Games often make textures whose `Data` points into render-target memory.
- A range table of render-target memory redirects such a bind to the target's color texture.

**Vertex formats**
- `D3DCOLOR` is fixed with a shader swizzle.
- `NORMPACKED3` (11:11:10), `FLOAT2H` and `PBYTE*` are converted on the CPU at upload, cached per (buffer, declaration).
- `*UP` draws and `Begin`/`SetVertexData*`/`End` go through a dynamic ring buffer.

**Push buffer and inlined state**
- Device state is mirrored in Xbox-layout globals, kept at their original addresses wherever inlined game code accesses them.
- NV2A methods that inlined code writes into the push buffer are drained at the next `xd3d8` entry point by a small method decoder. It handles only the subset the game emits, and logs unknown methods once.
- The exact subset is found by a Ghidra investigation in M3.

> **Amended by M3a** (§4.3, M3a-D5; survey in `docs/superpowers/notes/2026-10-02-m3a-surface.md` §2). The investigation found **no direct push-buffer access from game code**: the only NV2A-method-shaped traffic is the arguments of `SetRenderState_Simple` (ECX = method, EDX = value), so M3a needs no method decoder; it records each (method, value) pair for M3b. The Xbox-layout globals are the D3D shadow globals `0x0019DCE0`-`0x0019E340`, written only through `xd3d8::detail::shadows()` with the slot and dirty bits the original writes. Resource `Data` holds the address of memory from `MmAllocateContiguousMemory` (our kernel maps physical addresses one-to-one), and no side table is needed until M3b creates backend objects.

**Present and timing**
- `Swap`/`Present` maps to `rhi::present`.
- A host timer emulates the 60 Hz vblank, driving `BlockUntilVerticalBlank` and `SetVerticalBlankCallback`.

> **Amended by M3a** (§4.3, §4.6). `Swap` closes the frame's `FrameList` (ending in `present`), pushes it to the `FrameQueue`, and with `PresentationInterval` ONE waits for the next field; that wait is the game's only frame limiter. The vblank source is a kernel `KTIMER` and `KDPC` (run by the kernel's timer/DPC thread) on a 59.94 Hz clock (`libs/xd3d8/src/vblank.cpp`), not a separate host timer; it runs the game's vblank callback. The DPC does not wake `BlockUntilVerticalBlank`: each wait sleeps (`KeDelayExecutionThread`) until the next field start of the same 59.94 Hz clock, so any number of threads can wait.

> **Amended by M16** (M16-D11). The original Swap (0x00198F10) does not wait for the next field: its two-entry fence ring makes Swap n wait only for flip n-2. In normal mode `Swap` with interval ONE now models that ring on the field clock, so a frame longer than a field is not rounded up to whole fields. Deterministic mode keeps the wait for the next field, so its hash logs are unchanged.

> **Amended by M3b** (§4.3, M3b-D5–D9). Textures: a side table keyed by the resource header (`xd3d8::detail::TextureCache`) creates the backend texture on first bind and uploads again after `LockRect`/`LockBox`; DXT1 and DXT2/3 go up unchanged as BC1/BC2, swizzled A8R8G8B8 and X1R5G5B5 are unswizzled and expanded by `xgraphics`, and any other format binds opaque magenta. No write-watch or hash fallback is built: no texture is written without a Lock up to frame 12300 (facts note §8). Vertex and index data are copied per draw into the frame arena, with base vertex applied during the copy, instead of cached per buffer; `Begin`/`End` collects its vertices on the device. XYZRHW vertices and vertex-program outputs are converted to clip space on the CPU. The default render and texture state are loaded at `CreateDevice` from the XDK's own tables in the mapped XBE (`Reset` keeps the state, as 0x0018D040 does). Framebuffer aliasing, P8, linear formats and resolution scaling are not built: nothing before the title uses them.

**Resolution and aspect**
- Internal resolution scale is a config option: viewport, scissor and XYZRHW vertices are scaled.
- 16:9 output follows `XGetVideoFlags`.

### 9.3 `xshader`

**Front ends** (all lower into one small IR):
1. **NV2A vertex program microcode.** Includes MAC+ILU dual issue, `c[-96..95]` and `a0` relative addressing, and the position fix-up that undoes the screen-space viewport transform NV2A expects.
2. **Fixed-function vertex keys:** transforms, up to 8 lights, texgen, fog, vertex blending.
3. **Register combiners** (`D3DPIXELSHADERDEF`): 8 general stages plus the final combiner, the per-stage texture modes, and NV2A input mappings and signed clamping emulated in float.
4. **Fixed-function texture stage states, lowered to combiner definitions** (as Xbox D3D itself does), so there is a single pixel front end.

**Back ends:**
- **GLSL ES 1.00** for GLES2.
- **A shared HLSL/Cg subset:** goes to SDL_shadercross for SPIR-V/DXIL/MSL on SDL GPU, and to `psp2cgc` for GXM.

**Keys and packs**
- `ProgramKey` = (vertex microcode hash or FF vertex key, pixel key covering combiner def + texture modes + alpha-test func + fog + linear-texture flags).
- `shaders.pak` is built offline per backend from two sources:
  - shaders extracted statically from the XBE and media,
  - `shaders/observed.json`, where dev runs log every key they see.
- **Runtime misses:**
  - Dev builds on SDL GPU translate and compile unknown keys at runtime, then append them to `observed.json`.
  - Release and GXM builds use a magenta fallback shader and log the miss.

**Uniform limits:** the translator only declares the constant range a shader actually uses. GLES2 only guarantees 128 vertex vec4, against NV2A's 192. Shaders that still exceed that are deferred to the GLES2 backend work. The reference interpreter (§10) is the candidate fallback.

> **Amended by M3b** (§4.4, §4.5, M3b-D2, M3b-D8). The first `xshader` piece is the NV2A vertex-program decoder and **CPU interpreter** (`xshader::decode`, `xshader::run`), built before any translator. It is the reference interpreter §10 asks for, and xd3d8 runs it for every vertex-program draw (about 25k vertices a frame at the title), through a batch interpreter spread over a small worker pool. Fixed-function vertex processing runs on the GPU through `rhi`'s fixed programs, and fixed-function texture stages map to a two-stage pixel key rather than to combiner definitions; pixel shaders are approximated as texture × diffuse. The SDL GPU device takes **DXBC only**. The translator front ends, the combiner front end, `shaders.pak` and SPIR-V (Vulkan) arrive with M5.

> **Amended by M5** (M5-D1, M5-D7). Pixel shaders are not translated: one precompiled pixel program interprets each shader's register-combiner configuration from a uniform block, and `xshader::combiner` is the CPU reference it is tested against. There is still no `shaders.pak` and no SPIR-V; per-shader translation (and a pack) is left to the backend that needs it (GXM).

## 10. Verification strategy

| Layer | Method |
|---|---|
| Library units (swizzle, ADPCM, path mapping, object waits, XBE parsing, patching) | doctest unit tests |
| Pure XDK functions still in the binary (XGRAPHC, XAPI helpers) | A/B against the original code through the host harness |
| Game functions, no external side effects | **A/B mode.** Snapshot `.data`/`.bss` plus the regions the args point to. Run the original, capture, restore, run the replacement, diff. Report the first mismatch (function, offset, bytes). Sampled every Nth call. |
| Game functions, everything else | **Lockstep replay.** Record input per frame. Time and the audio clock are deterministic. A pristine run (no replacements) produces per-frame hashes of game-logic state. Runs with replacements are compared against it, and divergence triggers **auto-bisection** over `replacements.toml`. |
| Renderer | **D3D trace capture and replay.** A frame's `xd3d8` call stream plus resource contents is replayed through `rhi` without the game, giving golden-image tests per backend. |
| Shader translator | A reference CPU interpreter for NV2A vertex programs and combiners, checked against the translated shaders on sample inputs. |
| Fidelity | At milestones, compare by eye against xemu or hardware, then keep the result as a golden image. RenderDoc markers wrap every Xbox draw. |

## 11. Milestones

Each milestone gets its own spec → plan → implementation cycle (M0 and M1 share this one).

| # | Milestone | Exit criteria |
|---|---|---|
| M0 | Foundation & Ghidra prep | Repo builds (x86 + x64 presets). The XDK naming audit is complete, with a per-library coverage report. `symbols/*.csv` is exported, and exports are identical across reruns. |
| M1 | Host boots to first trap | `jsrf.exe` maps the XBE, patches thunks, redirects all XDK entry points to traps, rewrites KPCR `fs:` sites, runs the entry point, and produces the **same first-trap log line on every run**. |
| M2 | Kernel + XAPI boot path | The game reaches `Direct3D_CreateDevice` on native XAPI over our kernel, with a real `--data` folder behind `D:` (the game creates the device before its first `D:\Media` read, so that read is M3's; M2 spec §1 criterion 2). |
| M3 | First pixels | Boot logos and title screen render (shading may be wrong). Split in two (M3a-D1): **M3a** (done) runs the game to its title screen with the draws accepted as logged no-ops and the window showing the game's clear colour; **M3b** (done) makes the draws real, so the logos, the warning and the title are visible. |
| M4 | Input, saves, replay | Menus can be navigated and a stage entered. A recorded session replays identically with no replacements active. Split in two (M4-D1): **M4a** (implemented; the Enter/Z keyboard path verified by injected key presses, a human visual and gamepad look pending, see `docs/superpowers/notes/2026-10-05-m4a-hand-check.md`) brings real input in, live or from a script, with recording and input-level replay, and enters the GG's Garage; **M4b** (implemented, spec `2026-10-05-m4b-lockstep-design.md`) adds deterministic runs and lockstep replay with per-frame state hashes; the save round trip moved to M4c (M4b-D1) and then into **M8**: the first save comes after the opening tutorial, which needs a gameplay script (`docs/superpowers/notes/2026-10-05-m4c-save-exploration.md`). |
| M5 | Shaders | A Tokyo-to stage renders correctly (cel shading, outlines). Golden-image tests exist. **M5** (implemented, spec `2026-10-05-m5-shaders-design.md`): the game's pixel shaders run as emulated register combiners in one uniform-driven GPU program, checked against a CPU reference; the golden frames are dHashes of the title, the attract demo, the GG's Garage and the first gameplay frame (`integration_render`). A Tokyo-to stage after the tutorial needs a gameplay script and is checked with M8; the attract demo draws the city with the same shaders. |
| M6 | Audio | Music and SFX play correctly, and lockstep still holds. **M6** (implemented, spec `2026-10-05-m6-audio-design.md`): `xdsound` mixes PCM and Xbox ADPCM buffers with volume, pitch, loops and 3D attenuation and balance into 48 kHz stereo on a 10 ms kernel-timer mix clock, for the default device and a WAV dump; deterministic runs give bit-identical dumps, checked against a golden loudness envelope (`integration_audio`). Reverb, voice effects and a live listen by a person are still open. |
| M7 | Diff-test harness | A planted bad replacement is caught and auto-bisected. **M7** (implemented, spec `2026-10-05-m7-diff-test-design.md`): `game/` holds decompiled functions behind byte-checked JMPs, starting with the game's RNG; A/B mode runs the original and the replacement on the same state and stops at the first difference (exit code 5); `tools/bisect_replacements.py` bisects the enabled set over `--hash-compare` runs. `integration_diff` checks both against a planted bad `rng_next_unit`. |
| M8 | Playable on Windows | The game can be finished start to end on the hybrid host, and a save written by one run loads in another (the round trip moved here from M4c). **M8** (implemented, spec `2026-10-06-m8-playable-design.md`): a save written through the game's pause map loads from the title in another run (`integration_save`, with saving unlocked by a pointer `--poke`); off-screen render targets are rhi target passes sampled through their memory (the character select); a normal-mode stall watchdog writes minidumps. Finishing the game is a person's check, pending (`docs/superpowers/notes/2026-10-06-m8-hand-check.md`). |
| M9 | Portable game code | Decompiled functions are ISA-agnostic C++ verified against the original, building for x86-64 and ARM; the first subsystem is decompiled that way. **M9** (implemented, spec `2026-10-06-m9-portable-game-code-design.md`): `game/` splits into a portable core (built for every target) and an x86-only hybrid layer (the table, convention bindings, A/B entries and footprints); `libs/xmem` translates the Xbox's 32-bit guest addresses through one base; `Float4` gives packed floats SSE, NEON and scalar backends that agree bit for bit; floating-point rules (no contraction, the x87's 53-bit precision as `double`) keep the code exact; `scripts/portable_check.sh` builds and runs the core with GCC and Clang on Linux and compiles it for ARMv7; MMATRIX, the game's SSE matrix stack, is decompiled (36 of 41 functions), A/B-checked in the game. |
| M10 | Math library | The game's math library is portable C++, with every hardware-specific step behind a seam that is exact on the hybrid host. **M10** (implemented, spec `2026-10-06-m10-math-library-design.md`): `Float4` and scalar reciprocal and reciprocal-square-root estimates (RCPSS/RSQRTSS on SSE, a refined estimate elsewhere); `game::x87::atan2_to_angle`, which runs the original's FPATAN sequence on the hybrid host; conversions to integers with x86's results (`game/convert.h`); a mapping of COMISS branches onto C++ comparisons; 57 functions of the math library (vectors, scalars, binary angles, geometry tests) and MMATRIX's look-at, inverse and Euler angles. Every one the game reaches was A/B-checked on every call; the 15 it never reaches (`game/src/math/README.md`) rely on their unit tests and the lockstep comparison. MMATRIX is at 39 of 41; its other two need the XAPI allocator. |
| M11 | The heap | The memory allocator the game calls is portable C++, so game code that allocates can be decompiled. **M11** (implemented, spec `2026-10-06-m11-heap-design.md`): XAPILIB's NT 5.1 heap (`RtlCreateHeap`, `RtlAllocateHeap`, `RtlFreeHeap`, `RtlReAllocateHeap`, `RtlSizeHeap` and their helpers), XAPI's wrappers and `VirtualAlloc`/`VirtualFree`, and the CRT's `malloc` family, decompiled bit for bit into `game/src/xapi/` and `game/src/crt/`; the kernel reached through one table of services (`game::kernel`), with a fake kernel for unit tests; dead paths stopped by `game::unreachable` (exit code 6); the allocator's rows lockstep-only, checked by the hash compare of the whole heap, with the guest stack scrubbed below every row's call in both runs (`--stack-scrub`); FSINCOS as the second x87 seam; the angle table and MMATRIX's create and destroy (MMATRIX is complete); `functions.csv`'s origins corrected by `symbols/library_overrides.csv`; a portable form for each CRT helper the game calls (AGENTS). |
| M12 | The progress file | Game code is decompiled a whole source file at a time, in parallel batches, with the tools that need. **M12** (implemented, spec `2026-10-06-m12-progress-design.md`): the committed call graph (`symbols/calls.csv`) and the functions Ghidra never defined, found read-only (`symbols/discovered_functions.csv`, 1,713); `tools/decomp_frontier.py`, the bottom-up frontier and its layers; the thiscall binding; rows through a short function's padding; footprint templates; per-area row tables; C++ exception frames dropped; every row's entry giving the caller back ECX and EDX (the game's whole-program optimization keeps values there across calls); `_atol`. The progress file S1 (0x00038000-0x00040540) is closed: every function the frontier allows in it is decompiled (the game-progress object, the media loader's handlers, the graffiti-spot registry and the spot task, the text printer, the checkpoints and the light), with the task system and the helpers they call (179 rows in all: 281 of the game's 6,334 functions are decompiled). |
| M13 | The recompiler | Every game function is translated to portable C++ by a static recompiler and runs on the hybrid host exactly as the original does. **M13** (implemented, spec `2026-10-07-m13-vita-port-design.md`, which supersedes M9-D1's "no static recompilation" as the route to other platforms): `tools/recomp/` (Python over capstone) translates all 7,642 functions of the user's XBE, the CRT's and the XDK's included (none refused, 7 with a dynamic x87 stack) into C++ over `game/recomp/` that compiles for MSVC x86 and x64, GCC, Clang and ARMv7; `--recompiled all` runs it on the hybrid host with the decompiled rows on, and deterministic runs of the three scripts match pristine hash logs for 120 virtual seconds; `--ab recompiled` compares each translation with its original on the game's own state. M14 (the native runtime), M15 (the Vita platform) and M16 (the Cortex-A9 hot paths) follow. |
| Ongoing | Game decomp | Hand-written overrides of the recompiled baseline (spec M13): the decompiled functions, and the hot paths for the Cortex-A9. Before M13: all original game code replaced as portable C++ (spec M9-D1: no static recompilation, no translation layer), in milestones of whole subsystems, bottom-up (M9-D4), each verified by A/B, lockstep and unit tests on every target. That unlocks the native runtime (x64 first, the hybrid host's libraries running without the XBE's code), and then the GLES2 and GXM backends. |

- M3a, M3b, M4a, M4b, M5, M6, M7, M8, M9, M10, M11, M12 and M13 are implemented (specs `2026-10-02-m3a-frames-on-screen-design.md`, `2026-10-03-m3b-first-pixels-design.md`, `2026-10-05-m4a-input-design.md`, `2026-10-05-m4b-lockstep-design.md`, `2026-10-05-m5-shaders-design.md`, `2026-10-05-m6-audio-design.md`, `2026-10-05-m7-diff-test-design.md`, `2026-10-06-m8-playable-design.md` , `2026-10-06-m9-portable-game-code-design.md`, `2026-10-06-m10-math-library-design.md`, `2026-10-06-m11-heap-design.md`, `2026-10-06-m12-progress-design.md` and `2026-10-07-m13-vita-port-design.md`; records in `docs/superpowers/notes/`). The person's checks (M4a's look and gamepad, M6's listen, M8's playthrough) are pending. The ongoing decompilation continues from M12.
- Decomp work may start alongside M3, but verified decomp depends on M7.
- The Vita port runs the recompiled game (spec M13, the user's direction of 2026-10-07): the translation is portable C++, so it is no longer gated on 100% decomp; the hot paths are hand-written overrides for the Cortex-A9 (M16). Before M13 it was gated on 100% decomp (M9-D1).

## 12. First sub-project: M0 + M1 (detailed)

### 12.1 M0: Foundation & Ghidra prep

**Deliverables**

1. **Repository skeleton:**
   - git repo, `.gitignore`, CMake + presets as in §5.3,
   - doctest submodule,
   - library targets are created only when first needed. M0 creates `host/` (a placeholder executable) and `tests/`. `libs/xkrnl` (export table only) arrives in M1. Until then the x64 preset builds the tests only.
2. **Ghidra scripts** (`tools/ghidra/`, Java `GhidraScript`s). They can run from the Script Manager, headless (`analyzeHeadless … -process default.xbe -noanalysis -postScript`), or through the MCP `run_ghidra_script` once `GHIDRA_MCP_ALLOW_SCRIPTS=1` is set.
   - `AuditXdkCoverage.java` produces `symbols/xdk_coverage.md`. For each library it counts named versus unnamed functions:
     - D3D8, DSOUND, XGRAPHC and XPP are counted by section membership.
     - XAPILIB and the CRT inside `.text` are counted by name prefix plus heuristics.
     - It also lists **suspect gaps**: unnamed functions that call kernel imports, unnamed functions that are only called from XDK functions, and unnamed functions inside XDK sections.
     - It also lists unnamed `.text` functions sitting between two named functions of the same library (within `0x2000` bytes).
   - `ExportFunctions.java` produces `symbols/functions.csv`.
   - `ExportKernelImports.java` produces `symbols/kernel_imports.csv`, the decoded thunk table.
   - `ExportXdk.java` produces `symbols/xdk.csv`. It merges the hand-maintained `symbols/redirect_overrides.csv` (`address,redirect,reason`).
   - `ExportFsAccesses.java` produces `symbols/fs_accesses.csv`.
   - `ExportHeaderRefs.java` produces `symbols/header_refs.csv`: references into `0x10000–0x10FFF` from functions that are not XDK.
3. **Gap filling.** Name the remaining XDK functions the audit flags, by hand in Ghidra (or through the Ghidra MCP), using xrefs, strings and the XDK 4134 API shape.
   - Use the real XDK name only when it is certain.
   - Otherwise use a library prefix plus the Ghidra name: `xapi__FUN_00148023`, `d3d__…`, `dsound__…`, `xgraph__…`, `crt__…`. This records the library without guessing.
   - Optionally run XbSymbolDatabase directly for a second opinion.
4. **Committed exports** in `symbols/`.

**Formats**
- All files are CSV, LF line endings, sorted by address, with a header row and `0x%08X` addresses.

| File | Columns |
|---|---|
| `functions.csv` | `address,size,name,section,origin`. `origin` is one of `xdk`, `crt`, `game`, `unknown`. |
| `xdk.csv` | `address,name,library,callconv,redirect,prologue`. See the column notes below. |
| `kernel_imports.csv` | `slot,thunk_address,ordinal,name`. |
| `fs_accesses.csv` | `address,length,bytes,disasm,fs_offset,function_address,function,class`. `class` is `tib` (displacement `0`, left alone), `kpcr` (non-zero disp32, rewritten) or `dynamic` (register-relative, unsupported). |
| `header_refs.csv` | `address,function,target,ref_type`. |

Column notes for `xdk.csv`:
- **`library`:** `D3D8`, `DSOUND`, `XAPILIB`, `XGRAPHC` or `CRT`.
  - It's decided by section first (`D3D` → D3D8, `DSOUND` → DSOUND, `XGRPH` → XGRAPHC, `XPP` → XAPILIB).
  - Otherwise by name prefix: `D3D`/`CDevice`/`CMiniport`/`d3d__` → D3D8; `DirectSound`/`CDirectSound`/`IDirectSound`/`CMcpx`/`DSound`/`XAudio`/`dsound__` → DSOUND; `XG` (but not `XGet`)/`xgraph__` → XGRAPHC; `_`/`?`/`crt__` → CRT; anything else named → XAPILIB.
  - Before these prefix rules, a leading `FID_conflict:` is stripped. Ghidra-generated names count as **unnamed** (game): `FUN_`, `thunk_FUN_`, `caseD_`, `switchD_`, `LAB_`, and exactly `default`.
  - Known limit: once decompiled game functions are renamed in Ghidra, the "anything else named → XAPILIB" fallback will misfile them. That has to be revisited before game renaming starts, for example with a `game__` prefix or by keying on the symbol source type. *M7:* decompiled functions keep their Ghidra names (`FUN_...`), and their readable names live in `game/`, so the fallback is not reached yet.
- **`callconv`:** `stdcall`, `cdecl`, `thiscall`, `fastcall` or `unknown`, taken from Ghidra. `unknown` is allowed in M0, because traps don't depend on it. It gets resolved when each replacement is written.
- **`redirect`:** `yes` if the function is referenced (call or data) from a non-XDK function, or from data outside the XDK sections. Otherwise `no`. Exceptions:
  - CRT is always `no`, because the original CRT runs.
  - Functions shorter than 5 bytes are `no`, and run natively.
  - `redirect_overrides.csv` wins over all of the above.
- **`prologue`:** the hex of the first instruction-aligned bytes covering at least 5 bytes. The patcher verifies them before overwriting.

**Acceptance**
- `cmake --preset win-x86-debug && cmake --build --preset win-x86-debug && ctest` passes. The same holds for `win-x64-debug`.
- Running the export scripts twice produces byte-identical `symbols/*.csv`.
- `xdk_coverage.md` shows every function in the `D3D`, `DSOUND`, `XGRPH` and `XPP` sections either named, or listed with a justification (for example "internal helper, unreachable once its callers are redirected").
- Every game-reachable XDK entry point is present in `xdk.csv` with `redirect=yes`, and with a calling convention or `unknown`.
- `fs_accesses.csv` contains no `dynamic` rows outside redirected functions. Any that exist are listed in `xdk_coverage.md` with an investigation note.
- `kernel_imports.csv` has 120 rows matching §4. Slot 0 is ordinal 187 `NtClose`, at thunk address `0x001C3F60`.

### 12.2 M1: Host boots to first trap

**Deliverables**

1. **`host/xbe`:** XBE parser with header, certificate, sections, library versions, TLS and thunk decoding (retail keys, debug fallback). Unit-tested on a synthetic XBE built inside the test, and on the real XBE when `JSRF_XBE` is set.
2. **Address-space layout:**
   - `jsrf.exe` linked per §6.1. The reservation is a `0x278000`-byte array in section group `.text$00xbe`, which sorts before compiler code (`.text$mn`), so it starts at RVA `0x1000` (VA `0x11000`).
     - The array is emitted from MASM (`host/reserve.asm`) as a `'CODE'` segment with `ALIAS(".text$00xbe")`.
     - It can't come from C++: `#pragma section(..., read, execute)` produces initialized *data* (not `CNT_CODE`), and the linker only `$`-sorts contributions whose attributes match `.text$mn`. The data-flagged version landed in its own section at `0x193000` (spike result, M1). `.text` is made RWX with `/SECTION:.text,ERW`, and `/INCREMENTAL:NO` is set.
   - `jsrf.exe --check-layout` verifies at runtime that the array address is `0x11000` and, via `VirtualQuery`, that it covers `0x11000–0x288620`. It runs as a ctest.
   - **Spike first:** prove the linker layout. If one exe can't guarantee it, the fallback is a tiny `jsrf.exe` whose image is only the reservation plus a stub entry, with all host code in `jsrf_host.dll`.
3. **`host/loader`:** maps all sections (left RWX) and keeps the XBE header copy.
4. **`libs/xkrnl` export table:** ordinal → name, kind (function/data) and calling convention for every xboxkrnl export used by this XBE (all 120). In M1 every function entry is a trap. Data exports point at zero-initialized host variables of the correct size.
5. **`host/patch`:**
   - a JMP patcher with an original-bytes backup, verified against the expected prologue bytes from `xdk.csv`,
   - the trap stub generator,
   - the `fs:` rewriter for `class=kpcr` rows, verified against the recorded `bytes` before patching.
6. **`host/thread`:** per-thread fake KPCR/KTHREAD and TLS block setup for the Xbox entry thread.
7. **`host/crash`:** unhandled-exception filter (§6.5) that symbolizes through `functions.csv`, walks the EBP chain and writes a minidump.
8. **CLI:** `jsrf.exe --xbe <path> [--data <dir>] [--userdata <dir>] [--log <file>] [--symbols <dir>] [--check-layout]`.
   - `--data` defaults to the XBE's directory and is unused in M1.
   - `--symbols` defaults to `<exe dir>/symbols`, which is copied there after the build.
   - Logging goes to stderr plus a file, as `[ms][tid] LEVEL: msg`.
   - A trap exits with code `0x7A`.

**Acceptance**
- Unit tests pass: XBE parse and decode, thunk decode, patcher, trap stub, `fs:` rewriter on synthetic code buffers.
- With `JSRF_XBE` set, an integration test runs `jsrf.exe` and asserts the first `TRAP` line matches `tests/golden/m1_first_trap.txt`. It passes on 5 consecutive runs.
- No access violation or unhandled exception happens before the first trap.
- If a patch site's bytes don't match `symbols/*.csv` (wrong XBE or a regional variant), the host refuses to run and prints a clear error that includes the XBE's certificate title ID and version.

### 12.3 Out of scope for M0 + M1

- Any real kernel or XAPI behavior (M2).
- SDL3, windows, rendering, audio, input.
- `JSRF_REPLACE`/`ORIG<>`, A/B mode and replay (M7, with the replay plumbing in M4).

## 13. Risks and open questions

| # | Risk / question | Mitigation / when resolved |
|---|---|---|
| R1 | The linker can't put the reservation section at RVA `0x1000` | M1 spike, with the exe-stub + DLL fallback (§12.2). |
| R2 | Inlined D3D in game code writes push-buffer methods and device globals directly | M3 Ghidra investigation sizes the method decoder. Device globals stay at their original addresses. |
| R3 | Threads (loader, audio) make lockstep replay noisy | Hash game-logic state only. Virtual audio clock. Deterministic time in replay. |
| R4 | GLES2 vertex uniform limit (128 vec4) against NV2A's 192 | Only declare the used range. Deferred to the GLES2 backend spec. The reference interpreter is the fallback candidate. |
| R5 | Some XDK internals were inlined or LTCG'd into game code, so they're invisible to signatures | The M0 gap audit, plus traps catching any unknown reach-ins at runtime. |
| R6 | Game code relies on the Xbox memory map (64 MB, pointer high bits) | Allocate below 2 GB. Investigate if crashes point there. |
| R7 | x87 precision differences once code is decompiled | Keep x87 semantics (`/arch:IA32`, or explicit `long double` where needed) in physics/collision until verified. Lockstep catches drift. |
| R8 | Regional or revision variants of the XBE | Target this exact XBE (NTSC-U, cert title/version recorded at M1). The patch-site byte verification refuses anything else. |

## 14. Legal and asset handling

- The repository never contains the XBE, ISO, extracted media or any copyrighted game data. `.gitignore` excludes `*.xbe`, `*.iso`, `*.xiso`, media directories and user data.
- `symbols/` contains only addresses, names, sizes and instruction bytes needed for patch verification (a few bytes per site). No code or data is copied out of the binary.
- At runtime the user points the host at their own `default.xbe` and extracted disc contents.
