# M3a: Frames on Screen — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** JSRF runs from `Direct3D_CreateDevice` through its boot logos to the title screen. On the way it uses:
- a real D3D device and memory-backed resources;
- recorded render state and no-op draws;
- frames presented to an SDL3 window at 59.94 Hz;
- silent DirectSound that still keeps time.

**Architecture:**
- **New libraries:** `libs/rhi` (a frame-list recorder and executor, with `sdlgpu` and `null` backends), `libs/xd3d8` (replacements for the 103 D3D8 functions the game calls) and `libs/xdsound` (silent DirectSound).
- **Extended:** `libs/xplat` gains a window, `libs/xapi` replaces `QueryPerformanceCounter`, and `libs/xkrnl` gains `NtUserIoApcDispatcher` and a public log header.
- **Threads:** the game's thread records each frame. `Swap` hands it to the host's main thread, which owns the window, pumps events and executes the frame on SDL GPU.

**Tech Stack:** C++17 (libs) and C++20 (host); MSVC with CMake presets via `scripts/build.ps1`; SDL3 release-3.4.16 (video and GPU); doctest 2.4.11; Ghidra MCP for binary facts.

**Spec:** `docs/superpowers/specs/2026-10-02-m3a-frames-on-screen-design.md`, the binding design. Its parent is `docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md`. The M2 design (`docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md`) describes the kernel and the patch policy this plan builds on.

## Global Constraints

- Libraries in `libs/` are C++17; `host/` and `tests/` may use C++20 (umbrella D8).
- Dependency direction: `host → xd3d8, xdsound, xapi → rhi, xkrnl → xplat`. Nothing in `libs/` depends on `host/`. `rhi` does not depend on `xkrnl`.
- No library includes `<windows.h>` outside a `src/x86/` directory. The kernel's constant headers (`status.h`, `mm_constants.h`, `io_constants.h`) never share a translation unit with `<windows.h>`.
- Build output is warning-free (`/W4 /permissive-`) on `win-x86-debug` and `win-x64-debug`, and every test passes on both. Always build through `scripts/build.ps1`, each preset in its own PowerShell process:
  ```powershell
  & "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
  ```
  ```powershell
  & "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug
  ```
  `-NoTest` builds without running ctest. The unit-test binary is `build\<preset>\tests\jsrf_tests.exe` (doctest: `--test-case="<pattern>"`).
- Test first: write the failing test, run it and see it fail (an undeclared function counts), implement, see it pass. Tests check real behaviour. Every Xbox structure lives with `static_assert`s on its size and field offsets.
- Readability (AGENTS.md rules 1–2): descriptive names, small functions, one responsibility per file. Comment anything non-obvious and cite its source: the spec section, the Ghidra address, or the XDK structure name.
- Binary facts come from the spec, from the Task 1 surface notes (`docs/superpowers/notes/2026-10-02-m3a-surface.md`), or from Ghidra (`default.xbe` through the Ghidra MCP). If a spec value turns out wrong, fix the spec in the same commit and say so in the message.
- Ghidra exports:
  1. copy the script: `cp "/c/Users/jaylo/JSRF Decompilation/tools/ghidra/ExportSymbols.java" /c/Users/jaylo/ghidra_scripts/ExportSymbols.java`;
  2. run it with `mcp__ghidra__run_ghidra_script`, script `ExportSymbols.java`, args `C:\Users\jaylo\JSRF Decompilation\symbols`;
  3. run `python tools/validate_symbols.py symbols`.

  Never hand-edit a generated `symbols/*.csv` or `xdk_coverage.md`. `redirect_overrides.csv` and `gap_notes.md` are hand-written.
- Unsupported arguments inside an implemented function follow M2-D7: call `warn_once` and return the Xbox error. A missing function keeps trapping.
- Every task that can change what the boot reaches ends by running `jsrf.exe` 5 times, each with a fresh unique `--userdata` temp folder (deleted afterwards), and recording the result.
- Never commit game data (XBE, ISO, extracted media, saves). `README.md` stays current (AGENTS.md rule 6).
- Line endings are LF. Commit with `git -c user.email="jaylon@kobo.io" commit`, ending the message with `Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>` (the commit snippets below show Anthropic's; a Codex model uses its own, AGENTS.md "Commits"). Never `git add -A`. Never add anything under `.claude/` or `.codex/` except their `agents/` folders, and never add `.superpowers/`.

## Plan rulings (decisions this plan makes inside the spec)

| # | Ruling | Why |
|---|---|---|
| P1 | The replacement-table row type moves to xkrnl as `xkrnl::XdkReplacement {name, function, conv}` in `libs/xkrnl/include/xkrnl/xdk_replacement.h`, and `xapi::XdkReplacement` becomes an alias for it. | `xapi`, `xd3d8` and `xdsound` all hand the host the same kind of table. |
| P2 | `rhi::FrameQueue` lives in `rhi`. The host owns the instance and passes it to `xd3d8` through `xd3d8::Services`. | The queue is between `rhi`'s producer and consumer. `xd3d8` and the host both already depend on `rhi`. |
| P3 | D3D8 functions the game calls that Task 1 classifies NATIVE-SAFE run natively through `redirect=no` rows in `symbols/redirect_overrides.csv`, each citing its Ghidra evidence. The same goes for the four XGRAPHC functions (spec M3a-D7). | This extends spec M3a-D4 the same way M2 did. Pure functions run as original code, which is more faithful than a reimplementation. The rule for NATIVE-SAFE is in Task 1. |
| P4 | The window and the SDL GPU device are created on the main thread before the entry thread starts. | A GPU failure then refuses at startup (exit 1, spec §4.5) instead of after the game is running. |
| P5 | The `frame <n>` pacing line is logged by the host's render loop. Its "game QPC drift" samples the game's own `QueryPerformanceCounter` entry (XAPI `0x00145560`, called from the main thread after patching) at the start and end of each 600-frame interval and compares the ticks it returns, at the 733.33 MHz frequency, with host time. `FrameStats` takes the tick source as an injected function. | Spec §5.4 and criterion 3. The figure is a real measurement: about 0% with the replacement patched in, clearly wrong (several hundred percent) if the original RDTSC ran. Recomputing it from host time would be 0% whatever the game does. |

## File structure

```
libs/xplat/include/xplat/xplat.h        + window section (Task 2)
libs/xplat/src/sdl/window.cpp           window, event pump, last error (Task 2)
libs/rhi/                               NEW (Tasks 3-4)
  include/rhi/rhi.h                     ClearOp, Command, FrameList, validate, Backend, FrameQueue, backends
  src/frame_list.cpp  src/validate.cpp  src/frame_queue.cpp  src/null_backend.cpp
  src/sdlgpu/sdlgpu_backend.cpp         SDL3 GPU backend (Task 4)
libs/xkrnl/include/xkrnl/log.h          public log + warn_once (Task 5)
libs/xkrnl/include/xkrnl/xdk_replacement.h   XdkReplacement row type (Task 5)
libs/xkrnl/src/io_apc.cpp               NtUserIoApcDispatcher (Task 5)
libs/xkrnl/src/kernel.cpp, kernel_state.h, include/xkrnl/kernel.h   wait_for_exit_for (Task 4)
libs/xapi/include/xapi/time.h, src/time.cpp   QueryPerformanceCounter/Frequency (Task 5)
libs/xd3d8/                             NEW (Tasks 6-9)
  include/xd3d8/xd3d8.h                 Services, replacements(), the replacement prototypes
  include/xd3d8/d3d_types.h             Xbox-layout D3D structures + static_asserts
  src/device.{h,cpp}                    the device object, CreateDevice, Release/AddRef (Task 6)
  src/vblank.{h,cpp}                    field clock, KTIMER/KDPC source, waits, raster status (Task 6)
  src/present.cpp                       Clear, Swap, frame recording (Task 6)
  src/resources.{h,cpp}                 create/register/lock/release, surfaces, tiles (Task 7)
  src/state.{h,cpp}                     shadow globals, render/texture state, transforms, lights (Task 8)
  src/shaders.cpp  src/draws.cpp        shader tables, constants, streams, draws (Task 9)
  src/replacements.cpp                  the registration table
libs/xdsound/                           NEW (Task 10)
  include/xdsound/xdsound.h  include/xdsound/dsound_types.h
  src/clock.{h,cpp}  src/buffer.{h,cpp}  src/dsound.cpp  src/effects.cpp  src/replacements.cpp
host/cli.{h,cpp}                        --hidden-window, --run-for (Task 4)
host/render_loop.{h,cpp}                the main-thread loop (Task 4)
host/runtime/guest_exit.{h,cpp}         end_process(code, line) (Task 4)
host/boot.cpp                           window/backend, registration of xd3d8/xdsound/xapi time tables (Tasks 4-10)
tests/xplat/test_window.cpp  tests/rhi/*  tests/xd3d8/*  tests/xdsound/*  tests/xapi/test_time.cpp
tests/xkrnl/test_io_apc.cpp  tests/host/test_render_loop.cpp  tests/integration/test_boot.cpp
tests/golden/title_path.txt             (Task 12, replaces boot_frontier.txt)
docs/superpowers/notes/2026-10-02-m3a-surface.md      (Task 1)
docs/superpowers/notes/2026-10-02-m3a-trap-loop.md    (Task 11)
```

---
### Task 1: The replacement surface — conventions in Ghidra, names, native overrides

Spec §3, §7 item 1, M3a-D4, M3a-D7, risk M3a-R6; plan ruling P3. The facts come from `docs/superpowers/notes/2026-10-02-m3a-surface.md`, committed with this plan. That file holds the design survey and the per-function table (the D3D8 and DSOUND tables in §1 of its second part; sections A–H).

**What is decided here.** Every D3D8 and DSOUND function the game calls falls into one of these groups.

| Group | Functions | Treatment |
|---|---|---|
| Already native (M2) | the 6 rows in `symbols/redirect_overrides.csv`: 0x00199820, 0x00199830, 0x001998D0, 0x00199A30, 0x00199A60, 0x00199AE0 | unchanged |
| New native D3D8 (NATIVE-SAFE, plan P3) | `D3D_SetPushBufferSize` 0x0018E440, `D3DResource_GetType` 0x00192790, `D3DResource_AddRef` 0x00192950, `D3D_AllocContiguousMemory` 0x00199B40, the `MmFreeContiguousMemory` stub 0x00199B60 | `redirect=no` override |
| New native XGRAPHC (M3a-D7) | `XGSetSurfaceHeader` 0x001BBCA5, `XGSetVertexBufferHeader` 0x001BBCE8, `XGSetIndexBufferHeader` 0x001BBD00, `XGCompressRect` 0x001BBE7C | `redirect=no` override |
| New native DSOUND (NATIVE-SAFE) | `IDirectSoundBuffer_Unlock` 0x0019E4F2, 0x0019E4BC, 0x0019E4C1 (all three are `XOR EAX,EAX; RET n`) | `redirect=no` override |
| Replaced D3D8 | the other 92 D3D8 rows. This includes the shader create/delete functions (0x0018FF90, 0x00190380, 0x00199B70, 0x00199BC0) and `CreateIndexBuffer` 0x00199720, which are NATIVE-SAFE but replaced so that one library owns every shader handle and every resource's memory (notes §1 recommendation). | stdcall, except `D3DDevice_SetRenderState_Simple` 0x0018E930, which is fastcall |
| Replaced DSOUND | the other 50 DSOUND rows | stdcall |

`D3DResource_AddRef` stays native. It only does `Common++` and, for a surface whose own count is 0, recurses into the Parent (0x00192950). Every resource `xd3d8` creates uses the same `Common` encoding (notes §C), so native AddRef and replaced Release agree.

**Files:**
- Modify: `symbols/redirect_overrides.csv`, `symbols/gap_notes.md`, the generated `symbols/*.csv` and `symbols/xdk_coverage.md` (re-export only)
- Read: `docs/superpowers/notes/2026-10-02-m3a-surface.md`

**Interfaces:**
- Consumes: the Ghidra project (`default.xbe`), `tools/ghidra/ExportSymbols.java`, `tools/validate_symbols.py`.
- Produces: `xdk.csv` rows whose `callconv` is `stdcall` (or `fastcall` for `D3DDevice_SetRenderState_Simple`) for all 142 replaced functions. Tasks 6–10 register them under these exact names:
  - `d3d__FUN_0018D660`: the raster-status function, renamed in this task;
  - `dsound__FUN_0019E523`: the DSOUND internal init, renamed in this task;
  - every other function under its current `xdk.csv` name.

- [ ] **Step 1: Rename the unnamed functions (spec §12.1 rule: library prefix plus the Ghidra name)**

In Ghidra, rename:
- `FUN_0018d660` → `d3d__FUN_0018D660`;
- `FUN_0019e4bc` → `dsound__FUN_0019E4BC`;
- `FUN_0019e4c1` → `dsound__FUN_0019E4C1`;
- `FUN_0019e523` → `dsound__FUN_0019E523`.

Their real XDK names are not certain: notes §1, rows 0x0018D660, 0x0019E4BC, 0x0019E4C1 and 0x0019E523. Add one row per rename to `symbols/gap_notes.md`, following the format of its existing rename rows. Each row gives the likely role (GetRasterStatus-shaped; SetMixBinHeadroom-shaped stub; 1-argument stub; DSOUND internal init) and the evidence address.

- [ ] **Step 2: Set the calling conventions**

For each replaced function (table above), set its calling convention in Ghidra:
- `__stdcall` for all 141;
- `__fastcall` for `D3DDevice_SetRenderState_Simple` 0x0018E930.

The argument count must match the function's `RET n` (`n/4` stack arguments; fastcall has two register arguments and no stack arguments). Notes §1 lists each row's `RET` and prototype. Apply the XDK prototype from that column where Ghidra accepts it; otherwise set just the convention and the argument count.

A Ghidra script run through `mcp__ghidra__run_script_inline` is the quickest way. Don't commit it: `tools/ghidra/ExportSymbols.java` stays the only committed Ghidra script (AGENTS.md). For each address it does `getFunctionAt(toAddr(addr)).setCallingConvention("__stdcall")`, plus the fastcall one. Then save the program (`mcp__ghidra__save_program`).

Spot-check five functions through `mcp__ghidra__get_function_signature`: 0x0018CBF0, 0x0018E930, 0x00198F10, 0x0019F230 and 0x001A0BE2.

- [ ] **Step 3: Add the override rows**

Append these 12 rows to `symbols/redirect_overrides.csv`. Keep its column order `address,redirect,reason`; reasons are quoted:

```csv
0x0018E440,no,"D3D_SetPushBufferSize: writes only [0x19E32C] and [0x19E328] (Ghidra 0x0018E440); hardware-free, runs natively (plan M3a P3)"
0x00192790,no,"D3DResource_GetType: pure switch on Common&0x70000 and Format bits (0x00192790); runs natively (plan M3a P3)"
0x00192950,no,"D3DResource_AddRef: Common++ and Parent recursion for surfaces (0x00192950); xd3d8 headers use the same Common encoding; runs natively (plan M3a P3)"
0x00199B40,no,"D3D_AllocContiguousMemory: only MmAllocateContiguousMemoryEx(Size,0,0x7FFFFFF,Align,0x404) (0x00199B40), which xkrnl implements; runs natively (plan M3a P3)"
0x00199B60,no,"MmFreeContiguousMemory D3D stub: a single JMP [0x1C404C] to the kernel import (0x00199B60); runs natively (plan M3a P3)"
0x001BBCA5,no,"XGSetSurfaceHeader: fills a D3DSurface header only (0x001BBCA5); pure CPU, runs natively (spec M3a-D7)"
0x001BBCE8,no,"XGSetVertexBufferHeader: fills a D3DVertexBuffer header only (0x001BBCE8); pure CPU, runs natively (spec M3a-D7)"
0x001BBD00,no,"XGSetIndexBufferHeader: fills a D3DIndexBuffer header only (0x001BBD00); pure CPU, runs natively (spec M3a-D7)"
0x001BBE7C,no,"XGCompressRect: DXT compression; callees are CRT/allocator code only (0x0017C3E8, 0x0017C61D, 0x0018566A, 0x001865EE, 0x001BBD18); pure CPU, runs natively (spec M3a-D7)"
0x0019E4F2,no,"IDirectSoundBuffer_Unlock: XOR EAX,EAX; RET 0x14 (0x0019E4F2), a no-op in the XDK; runs natively (plan M3a P3)"
0x0019E4BC,no,"dsound__FUN_0019E4BC: XOR EAX,EAX; RET 0xC (0x0019E4BC); runs natively (plan M3a P3)"
0x0019E4C1,no,"dsound__FUN_0019E4C1: XOR EAX,EAX; RET 4 (0x0019E4C1); runs natively (plan M3a P3)"
```

Before writing each row, read its first bytes in Ghidra and confirm the claim. If one is wrong, leave that row out and report it.

- [ ] **Step 4: Re-export and check what changed**

1. Re-export and validate (Global Constraints).
2. `git diff --stat symbols` and `git diff symbols/xdk.csv`. Expected changes in `xdk.csv`:
   - the `callconv` column of the 142 replaced rows, from `unknown` to `stdcall` or `fastcall`;
   - the names of the four renamed rows;
   - the `redirect` column of the 12 override rows, from `yes` to `no`.

   Nothing else may change. As in M2 Task 11, setting a prototype on a thunk can also change its jump target's row. Accept that only when the extra row is plainly caused by that edit, and say so in the commit message.
3. Check the stdcall/fastcall count with a quick filter: `grep -c ",D3D8,stdcall," symbols/xdk.csv` must be at least 91 and `grep -c ",DSOUND,stdcall," symbols/xdk.csv` at least 50.
4. `validate_symbols.py` must print `symbols OK`.

- [ ] **Step 5: Boot**

Build `win-x86-debug` (the `jsrf_symbols` target copies the new CSVs) and boot 5 times with a fresh `--userdata` and `--hidden-window` (the option exists from Task 5; until then, without it).
- Expected: the same frontier `TRAP xdk Direct3D_CreateDevice (0x0018E460) called from 0x00156D19 [FUN_00156ab0+0x269]`.
- Expected: the counts line's `trapped` number is 12 lower than before and its `native` number is unchanged. (The host counts as `native` only `redirect=yes` XAPILIB rows that run natively; a `redirect=no` row is untouched and appears in no count. Observed: 175 to 163 trapped, 66 native both times.)

Record both lines in the commit message.

- [ ] **Step 6: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add symbols
git -c user.email="jaylon@kobo.io" commit -m "Symbols for M3a: conventions of the 142 replaced D3D8/DSOUND functions, 12 native overrides

Four unnamed functions renamed with library prefixes (gap_notes.md).
Native: 5 hardware-free D3D8 functions, the 4 XGRAPHC functions the game
calls, 3 DSOUND no-op stubs. Frontier unchanged: <TRAP line>.
Counts: <counts line>.

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---
### Task 2: `xplat` window and event pump

Spec §4.5 (the `xplat` window API).

**Files:**
- Modify: `libs/xplat/include/xplat/xplat.h`, `libs/xplat/CMakeLists.txt`, `tests/CMakeLists.txt`
- Create: `libs/xplat/src/sdl/window.cpp`, `tests/xplat/test_window.cpp`

**Interfaces:**
- Consumes: SDL3 (`SDL3::SDL3-static`, already built by the root `CMakeLists.txt`).
- Produces (C API, used by `rhi` in Task 4 and the host in Task 4):
  ```c
  typedef struct xplat_window xplat_window;
  xplat_window* xplat_window_create(const char* title, int width, int height, int hidden);
  void xplat_window_set_title(xplat_window* window, const char* title);
  void xplat_window_destroy(xplat_window* window);
  void* xplat_window_native(xplat_window* window);   /* SDL_Window* for the SDL3 backend */
  int xplat_pump_events(void);                       /* 1 while open, 0 once the user asked to close */
  const char* xplat_last_error(void);                /* never NULL */
  ```

- [ ] **Step 1: Write the failing test**

Create `tests/xplat/test_window.cpp`:

```cpp
// The xplat window (spec M3a §4.5). These tests create real, hidden SDL windows, so they need a desktop session,
// which every Windows machine that builds this project has.
#include <SDL3/SDL.h>
#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <cstring>

TEST_CASE("xplat_window_create makes a hidden window with a native handle and a title") {
    xplat_window* window = xplat_window_create("jsrf test", 64, 48, 1);
    REQUIRE_MESSAGE(window, xplat_last_error());
    auto* sdl = static_cast<SDL_Window*>(xplat_window_native(window));
    REQUIRE(sdl);
    CHECK(std::strcmp(SDL_GetWindowTitle(sdl), "jsrf test") == 0);
    int w = 0, h = 0;
    SDL_GetWindowSize(sdl, &w, &h);
    CHECK(w == 64);
    CHECK(h == 48);
    CHECK((SDL_GetWindowFlags(sdl) & SDL_WINDOW_HIDDEN) != 0);

    xplat_window_set_title(window, "frame 60");
    CHECK(std::strcmp(SDL_GetWindowTitle(sdl), "frame 60") == 0);
    CHECK(xplat_pump_events() == 1);   // nothing asked it to close
    xplat_window_destroy(window);
}

TEST_CASE("xplat_pump_events reports a close request") {
    xplat_window* window = xplat_window_create("jsrf close test", 32, 32, 1);
    REQUIRE_MESSAGE(window, xplat_last_error());
    auto* sdl = static_cast<SDL_Window*>(xplat_window_native(window));
    // What SDL queues when the user clicks the window's close button.
    SDL_Event close{};
    close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    close.window.windowID = SDL_GetWindowID(sdl);
    REQUIRE(SDL_PushEvent(&close));
    CHECK(xplat_pump_events() == 0);
    xplat_window_destroy(window);
}

TEST_CASE("xplat_window_create refuses a non-positive size and says why") {
    CHECK(xplat_window_create("bad", 0, 48, 1) == nullptr);
    CHECK(std::strlen(xplat_last_error()) > 0);
}
```

In `tests/CMakeLists.txt`, after the `xplat/test_xplat.cpp` line, add:

```cmake
# The window tests push SDL events directly, so they link SDL itself as well as xplat.
target_sources(jsrf_tests PRIVATE xplat/test_window.cpp)
target_link_libraries(jsrf_tests PRIVATE SDL3::SDL3-static)
```

- [ ] **Step 2: Run the build to see it fail**

Run: the `win-x64-debug` build (Global Constraints) with `-NoTest`.
Expected: compile errors, because `xplat_window_create` and the other new functions are undeclared.

- [ ] **Step 3: Declare the API**

In `libs/xplat/include/xplat/xplat.h`, before the closing `#ifdef __cplusplus }`, add:

```c
/* ---- Window (spec M3a §4.5) ----------------------------------------------------------------------------- */

typedef struct xplat_window xplat_window;

/* Creates a window of width x height pixels with a UTF-8 title. hidden = 1 creates it hidden (tests). The first call
 * starts the backend's video subsystem. The window, xplat_pump_events() and xplat_window_destroy() belong to the
 * thread that created the window (SDL3 requires this for windows and their events), which in jsrf.exe is the main
 * thread. Returns NULL on failure, with the reason in xplat_last_error(). */
xplat_window* xplat_window_create(const char* title, int width, int height, int hidden);
void xplat_window_set_title(xplat_window* window, const char* title);
void xplat_window_destroy(xplat_window* window);
/* The backend's own window handle, for a renderer backend built on the same library: an SDL_Window* for the SDL3
 * backend. Nothing else should use it. */
void* xplat_window_native(xplat_window* window);
/* Handles every pending window event. Returns 1 while the window is open and 0 once the user asked to close it
 * (the close button, or a quit request); after that it keeps returning 0. */
int xplat_pump_events(void);
/* The last error the backend reported on this thread; "" when there is none. Never NULL. */
const char* xplat_last_error(void);
```

- [ ] **Step 4: Implement it**

Create `libs/xplat/src/sdl/window.cpp`:

```cpp
// xplat window and events on SDL3 (spec M3a §4.5).
#include <SDL3/SDL.h>

#include <atomic>

#include "xplat/xplat.h"

struct xplat_window {
    SDL_Window* window;
};

namespace {

// Set once a close request has been seen; xplat_pump_events() keeps returning 0 after that, so a caller that polls
// it again cannot miss the request. jsrf.exe has one window; creating a window starts with no request pending.
std::atomic<bool> g_close_requested{false};

}  // namespace

extern "C" xplat_window* xplat_window_create(const char* title, int width, int height, int hidden) {
    if (width <= 0 || height <= 0) {
        SDL_SetError("xplat_window_create: size %dx%d is not positive", width, height);
        return nullptr;
    }
    // SDL_InitSubSystem counts its calls, so every window adds one reference and xplat_window_destroy drops it.
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) return nullptr;
    g_close_requested = false;
    const SDL_WindowFlags flags = hidden ? SDL_WINDOW_HIDDEN : 0;
    SDL_Window* sdl = SDL_CreateWindow(title, width, height, flags);
    if (!sdl) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        return nullptr;
    }
    return new xplat_window{sdl};
}

extern "C" void xplat_window_set_title(xplat_window* window, const char* title) {
    SDL_SetWindowTitle(window->window, title);
}

extern "C" void xplat_window_destroy(xplat_window* window) {
    if (!window) return;
    SDL_DestroyWindow(window->window);
    delete window;
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

extern "C" void* xplat_window_native(xplat_window* window) {
    return window->window;
}

extern "C" int xplat_pump_events(void) {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
            g_close_requested = true;
    }
    return g_close_requested ? 0 : 1;
}

extern "C" const char* xplat_last_error(void) {
    return SDL_GetError();   // SDL keeps the message per thread and returns "" when there is none
}
```

In `libs/xplat/CMakeLists.txt`, add `src/sdl/window.cpp` to the `add_library(xplat STATIC ...)` list after `src/sdl/file.cpp`.

- [ ] **Step 5: Run the tests**

Build `win-x64-debug`, then run `build\win-x64-debug\tests\jsrf_tests.exe --test-case="xplat_window*,xplat_pump*"`.
Expected: 3 test cases pass. Then build and test both presets (Global Constraints). Everything must be warning-free and green.

- [ ] **Step 6: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xplat/include/xplat/xplat.h libs/xplat/src/sdl/window.cpp libs/xplat/CMakeLists.txt tests/xplat/test_window.cpp tests/CMakeLists.txt
git -c user.email="jaylon@kobo.io" commit -m "xplat window and event pump over SDL3 (spec M3a §4.5)

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---
### Task 3: `rhi` core — `FrameList`, validation, `FrameQueue`, `null` backend

Spec §4.2 (the M3a `rhi` subset), M3a-D2 (recorded frames), M3a-D3 (the `null` backend); plan ruling P2.

**Files:**
- Create:
  - `libs/rhi/CMakeLists.txt`
  - `libs/rhi/include/rhi/rhi.h`
  - `libs/rhi/src/frame_list.cpp`, `libs/rhi/src/validate.cpp`, `libs/rhi/src/frame_queue.cpp`, `libs/rhi/src/null_backend.cpp`
  - `tests/rhi/test_frame_list.cpp`, `tests/rhi/test_frame_queue.cpp`, `tests/rhi/test_null_backend.cpp`
- Modify: `CMakeLists.txt` (root), `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `xplat` mutex and condition variables (`xplat_mutex_*`, `xplat_cond_*`, `xplat_cond_wait_timeout_ns`).
- Produces (used by Task 4's backend and host loop, and Task 6's `xd3d8`):
  ```cpp
  namespace rhi {
  struct ClearOp { bool color = false; float rgba[4] = {0, 0, 0, 1}; bool depth = false; float z = 1.0f;
                   bool stencil = false; uint8_t s = 0; };
  enum class Target : uint8_t { Backbuffer };
  enum class Command : uint8_t { BeginFrame, BeginPass, EndPass, Present };
  class FrameList {
  public:
      void begin_frame(uint64_t frame_number);
      void begin_pass(Target target, const ClearOp& clear);
      void end_pass();
      void present();
      const std::vector<Command>& commands() const;
      size_t pass_count() const;
      Target pass_target(size_t pass) const;
      const ClearOp& pass_clear(size_t pass) const;
      uint64_t frame_number() const;
  };
  std::string validate(const FrameList& frame);   // "" when valid, else the first problem
  class Backend {
  public:
      virtual ~Backend() = default;
      virtual bool execute(const FrameList& frame, std::string& err) = 0;
      virtual const char* name() const = 0;
  };
  struct NullBackendStats { uint64_t frames = 0, passes = 0; ClearOp last_clear; std::vector<Command> last_commands; };
  class NullBackend : public Backend { public: const NullBackendStats& stats() const; /* + Backend */ };
  std::unique_ptr<NullBackend> create_null_backend();
  class FrameQueue {
  public:
      explicit FrameQueue(size_t capacity = 2);
      size_t push(FrameList&& frame);                      // frames dropped to make room (0 or 1)
      bool pop_wait(FrameList& out, uint64_t timeout_ns);  // false on timeout
      uint64_t dropped() const;
  };
  }
  ```

- [ ] **Step 1: Write the failing tests**

Create `tests/rhi/test_frame_list.cpp`:

```cpp
// rhi::FrameList recording and validation (spec M3a §4.2).
#include <doctest/doctest.h>
#include <rhi/rhi.h>

namespace {

rhi::FrameList one_cleared_frame(uint64_t n, float red) {
    rhi::FrameList f;
    f.begin_frame(n);
    rhi::ClearOp clear;
    clear.color = true;
    clear.rgba[0] = red;
    f.begin_pass(rhi::Target::Backbuffer, clear);
    f.end_pass();
    f.present();
    return f;
}

}  // namespace

TEST_CASE("FrameList records commands, passes and their clears in order") {
    const rhi::FrameList f = one_cleared_frame(7, 0.5f);
    using C = rhi::Command;
    CHECK(f.commands() == std::vector<C>{C::BeginFrame, C::BeginPass, C::EndPass, C::Present});
    CHECK(f.frame_number() == 7);
    REQUIRE(f.pass_count() == 1);
    CHECK(f.pass_target(0) == rhi::Target::Backbuffer);
    CHECK(f.pass_clear(0).color);
    CHECK(f.pass_clear(0).rgba[0] == 0.5f);
    CHECK(rhi::validate(f).empty());
}

TEST_CASE("validate names the first broken rule") {
    SUBCASE("empty") { CHECK(rhi::validate(rhi::FrameList{}) == "a frame must start with BeginFrame"); }
    SUBCASE("no BeginFrame") {
        rhi::FrameList f;
        f.present();
        CHECK(rhi::validate(f) == "a frame must start with BeginFrame");
    }
    SUBCASE("unbalanced pass") {
        rhi::FrameList f;
        f.begin_frame(1);
        f.begin_pass(rhi::Target::Backbuffer, {});
        f.present();
        CHECK(rhi::validate(f) == "Present inside a pass");
    }
    SUBCASE("nested pass") {
        rhi::FrameList f;
        f.begin_frame(1);
        f.begin_pass(rhi::Target::Backbuffer, {});
        f.begin_pass(rhi::Target::Backbuffer, {});
        CHECK(rhi::validate(f) == "BeginPass inside a pass");
    }
    SUBCASE("EndPass without a pass") {
        rhi::FrameList f;
        f.begin_frame(1);
        f.end_pass();
        CHECK(rhi::validate(f) == "EndPass without BeginPass");
    }
    SUBCASE("two presents") {
        rhi::FrameList f = one_cleared_frame(1, 0);
        f.present();
        CHECK(rhi::validate(f) == "more than one Present");
    }
    SUBCASE("command after present") {
        rhi::FrameList f = one_cleared_frame(1, 0);
        f.begin_pass(rhi::Target::Backbuffer, {});
        CHECK(rhi::validate(f) == "a command after Present");
    }
    SUBCASE("no present") {
        rhi::FrameList f;
        f.begin_frame(1);
        CHECK(rhi::validate(f) == "a frame must end with Present");
    }
    SUBCASE("second BeginFrame") {
        rhi::FrameList f;
        f.begin_frame(1);
        f.begin_frame(2);
        CHECK(rhi::validate(f) == "BeginFrame after the start");
    }
}
```

Create `tests/rhi/test_frame_queue.cpp`:

```cpp
// rhi::FrameQueue: the hand-off from the game's D3D thread to the render thread (spec M3a §4.3 Swap, plan P2).
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include <chrono>
#include <thread>

namespace {

rhi::FrameList frame(uint64_t n) {
    rhi::FrameList f;
    f.begin_frame(n);
    f.present();
    return f;
}

}  // namespace

TEST_CASE("FrameQueue hands frames over in order") {
    rhi::FrameQueue q(2);
    CHECK(q.push(frame(1)) == 0);
    CHECK(q.push(frame(2)) == 0);
    rhi::FrameList out;
    REQUIRE(q.pop_wait(out, 0));
    CHECK(out.frame_number() == 1);
    REQUIRE(q.pop_wait(out, 0));
    CHECK(out.frame_number() == 2);
    CHECK_FALSE(q.pop_wait(out, 0));
}

TEST_CASE("FrameQueue drops the oldest frame when full, and counts it") {
    rhi::FrameQueue q(2);
    q.push(frame(1));
    q.push(frame(2));
    CHECK(q.push(frame(3)) == 1);
    CHECK(q.dropped() == 1);
    rhi::FrameList out;
    REQUIRE(q.pop_wait(out, 0));
    CHECK(out.frame_number() == 2);   // frame 1 was the one dropped
}

TEST_CASE("FrameQueue::pop_wait wakes when a frame arrives and times out without one") {
    rhi::FrameQueue q(2);
    rhi::FrameList out;
    const auto start = std::chrono::steady_clock::now();
    CHECK_FALSE(q.pop_wait(out, 20'000'000));   // 20 ms
    CHECK(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(15));

    std::thread producer([&q] {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        q.push(frame(9));
    });
    CHECK(q.pop_wait(out, 2'000'000'000));   // 2 s: far longer than the producer needs
    CHECK(out.frame_number() == 9);
    producer.join();
}
```

Create `tests/rhi/test_null_backend.cpp`:

```cpp
// The null backend validates and counts what it is given (spec M3a-D3), so tests need no GPU.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

TEST_CASE("the null backend executes valid frames and records what it saw") {
    auto backend = rhi::create_null_backend();
    CHECK(std::string(backend->name()) == "null");
    rhi::FrameList f;
    f.begin_frame(1);
    rhi::ClearOp clear;
    clear.color = true;
    clear.rgba[2] = 1.0f;
    f.begin_pass(rhi::Target::Backbuffer, clear);
    f.end_pass();
    f.present();
    std::string err;
    REQUIRE(backend->execute(f, err));
    CHECK(err.empty());
    CHECK(backend->stats().frames == 1);
    CHECK(backend->stats().passes == 1);
    CHECK(backend->stats().last_clear.rgba[2] == 1.0f);
    CHECK(backend->stats().last_commands == f.commands());
}

TEST_CASE("the null backend refuses an invalid frame with the validation message") {
    auto backend = rhi::create_null_backend();
    rhi::FrameList f;
    f.present();
    std::string err;
    CHECK_FALSE(backend->execute(f, err));
    CHECK(err == "a frame must start with BeginFrame");
    CHECK(backend->stats().frames == 0);
}
```

In `tests/CMakeLists.txt`, after the `xapi/test_xpp.cpp` lines, add:

```cmake
target_sources(jsrf_tests PRIVATE rhi/test_frame_list.cpp rhi/test_frame_queue.cpp rhi/test_null_backend.cpp)
target_link_libraries(jsrf_tests PRIVATE rhi)
```

In the root `CMakeLists.txt`, after `add_subdirectory(libs/xapi)`, add `add_subdirectory(libs/rhi)`.

- [ ] **Step 2: Run the build to see it fail**

Run the `win-x64-debug` build with `-NoTest`.
Expected: configure or compile failure, because `libs/rhi` does not exist yet.

- [ ] **Step 3: Write the header**

Create `libs/rhi/include/rhi/rhi.h`:

```cpp
#pragma once
// rhi: the render interface (umbrella spec §9.1, D5), here the subset milestone M3a needs (spec M3a §4.2): a frame
// is recorded as a FrameList on the game's thread, handed over through a FrameQueue, and executed by a Backend on
// the render thread (spec M3a-D2). M3b adds textures, buffers, programs, state and draws to the same command set.
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

struct xplat_mutex;
struct xplat_cond;

namespace rhi {

// What a pass clears when it begins. rgba is linear 0..1; z is the depth clear value and s the stencil value.
struct ClearOp {
    bool color = false;
    float rgba[4] = {0, 0, 0, 1};
    bool depth = false;
    float z = 1.0f;
    bool stencil = false;
    uint8_t s = 0;
};

// Where a pass draws. M3a only ever draws to the back buffer (the window's swapchain image).
enum class Target : uint8_t { Backbuffer };

enum class Command : uint8_t { BeginFrame, BeginPass, EndPass, Present };

// One frame's commands, in order. Arguments live in side vectors so the command list itself stays a flat sequence:
// the i-th BeginPass uses the i-th pass record.
class FrameList {
public:
    void begin_frame(uint64_t frame_number);
    void begin_pass(Target target, const ClearOp& clear);
    void end_pass();
    void present();

    const std::vector<Command>& commands() const { return commands_; }
    size_t pass_count() const { return passes_.size(); }
    Target pass_target(size_t pass) const { return passes_.at(pass).target; }
    const ClearOp& pass_clear(size_t pass) const { return passes_.at(pass).clear; }
    uint64_t frame_number() const { return frame_number_; }

private:
    struct Pass {
        Target target;
        ClearOp clear;
    };
    std::vector<Command> commands_;
    std::vector<Pass> passes_;
    uint64_t frame_number_ = 0;
};

// The ordering rules every backend relies on: BeginFrame exactly once and first; passes neither nested nor left
// open; exactly one Present, and nothing after it. Returns "" for a valid frame, otherwise the first broken rule.
std::string validate(const FrameList& frame);

class Backend {
public:
    virtual ~Backend() = default;
    // Validates `frame`, then runs it. False (with `err` set) if it is invalid or the device failed.
    virtual bool execute(const FrameList& frame, std::string& err) = 0;
    // "null", or the GPU driver's name ("direct3d12", "vulkan") for the SDL GPU backend.
    virtual const char* name() const = 0;
};

// What the null backend has seen, for tests.
struct NullBackendStats {
    uint64_t frames = 0;
    uint64_t passes = 0;
    ClearOp last_clear;
    std::vector<Command> last_commands;
};

class NullBackend : public Backend {
public:
    bool execute(const FrameList& frame, std::string& err) override;
    const char* name() const override { return "null"; }
    const NullBackendStats& stats() const { return stats_; }

private:
    NullBackendStats stats_;
};

std::unique_ptr<NullBackend> create_null_backend();

// A bounded hand-off from one producer (the game's D3D thread) to one consumer (the render thread). Pushing never
// blocks the game: when the queue is full the oldest pending frame is dropped, because the newest frame is the one
// worth showing (spec M3a §4.3, Swap). Thread-safe.
class FrameQueue {
public:
    explicit FrameQueue(size_t capacity = 2);
    ~FrameQueue();
    FrameQueue(const FrameQueue&) = delete;
    FrameQueue& operator=(const FrameQueue&) = delete;

    // Returns how many frames were dropped to make room: 0, or 1 when the queue was full.
    size_t push(FrameList&& frame);
    // Takes the oldest frame, waiting up to timeout_ns for one (0 = do not wait). False on timeout.
    bool pop_wait(FrameList& out, uint64_t timeout_ns);
    uint64_t dropped() const;

private:
    size_t capacity_;
    std::deque<FrameList> frames_;
    uint64_t dropped_ = 0;
    xplat_mutex* lock_;
    xplat_cond* arrived_;
};

}  // namespace rhi
```

- [ ] **Step 4: Implement**

Create `libs/rhi/src/frame_list.cpp`:

```cpp
#include "rhi/rhi.h"

namespace rhi {

void FrameList::begin_frame(uint64_t frame_number) {
    frame_number_ = frame_number;
    commands_.push_back(Command::BeginFrame);
}

void FrameList::begin_pass(Target target, const ClearOp& clear) {
    passes_.push_back(Pass{target, clear});
    commands_.push_back(Command::BeginPass);
}

void FrameList::end_pass() {
    commands_.push_back(Command::EndPass);
}

void FrameList::present() {
    commands_.push_back(Command::Present);
}

}  // namespace rhi
```

Create `libs/rhi/src/validate.cpp`:

```cpp
#include "rhi/rhi.h"

namespace rhi {

std::string validate(const FrameList& frame) {
    const std::vector<Command>& c = frame.commands();
    if (c.empty() || c.front() != Command::BeginFrame) return "a frame must start with BeginFrame";
    bool in_pass = false;
    bool presented = false;
    for (size_t i = 1; i < c.size(); ++i) {
        if (presented) return c[i] == Command::Present ? "more than one Present" : "a command after Present";
        switch (c[i]) {
            case Command::BeginFrame: return "BeginFrame after the start";
            case Command::BeginPass:
                if (in_pass) return "BeginPass inside a pass";
                in_pass = true;
                break;
            case Command::EndPass:
                if (!in_pass) return "EndPass without BeginPass";
                in_pass = false;
                break;
            case Command::Present:
                if (in_pass) return "Present inside a pass";
                presented = true;
                break;
        }
    }
    if (!presented) return "a frame must end with Present";
    return {};
}

}  // namespace rhi
```

Create `libs/rhi/src/frame_queue.cpp`:

```cpp
#include <xplat/xplat.h>

#include <cstdio>
#include <cstdlib>

#include "rhi/rhi.h"

namespace rhi {

FrameQueue::FrameQueue(size_t capacity)
    : capacity_(capacity == 0 ? 1 : capacity), lock_(xplat_mutex_create()), arrived_(xplat_cond_create()) {
    // Nothing can hand frames over without them; stop loudly, like xkrnl's ExitSignal does.
    if (!lock_ || !arrived_) {
        std::fprintf(stderr, "rhi: cannot create the frame queue's mutex or condition variable\n");
        std::abort();
    }
}

FrameQueue::~FrameQueue() {
    xplat_cond_destroy(arrived_);
    xplat_mutex_destroy(lock_);
}

size_t FrameQueue::push(FrameList&& frame) {
    xplat_mutex_lock(lock_);
    size_t dropped_now = 0;
    if (frames_.size() >= capacity_) {
        frames_.pop_front();
        ++dropped_;
        dropped_now = 1;
    }
    frames_.push_back(std::move(frame));
    xplat_cond_signal(arrived_);
    xplat_mutex_unlock(lock_);
    return dropped_now;
}

bool FrameQueue::pop_wait(FrameList& out, uint64_t timeout_ns) {
    xplat_mutex_lock(lock_);
    if (frames_.empty() && timeout_ns > 0) {
        // One timed wait, then re-check: a spurious wake-up only shortens the wait, which the render loop tolerates
        // (it calls pop_wait again).
        xplat_cond_wait_timeout_ns(arrived_, lock_, timeout_ns);
    }
    const bool got = !frames_.empty();
    if (got) {
        out = std::move(frames_.front());
        frames_.pop_front();
    }
    xplat_mutex_unlock(lock_);
    return got;
}

uint64_t FrameQueue::dropped() const {
    xplat_mutex_lock(lock_);
    const uint64_t n = dropped_;
    xplat_mutex_unlock(lock_);
    return n;
}

}  // namespace rhi
```

Create `libs/rhi/src/null_backend.cpp`:

```cpp
#include "rhi/rhi.h"

namespace rhi {

bool NullBackend::execute(const FrameList& frame, std::string& err) {
    err = validate(frame);
    if (!err.empty()) return false;
    ++stats_.frames;
    stats_.passes += frame.pass_count();
    if (frame.pass_count() > 0) stats_.last_clear = frame.pass_clear(frame.pass_count() - 1);
    stats_.last_commands = frame.commands();
    return true;
}

std::unique_ptr<NullBackend> create_null_backend() {
    return std::make_unique<NullBackend>();
}

}  // namespace rhi
```

Create `libs/rhi/CMakeLists.txt`:

```cmake
# The render interface (umbrella spec §9.1; spec M3a §4.2): portable C++17 over xplat.
add_library(rhi STATIC
  src/frame_list.cpp
  src/validate.cpp
  src/frame_queue.cpp
  src/null_backend.cpp)
target_include_directories(rhi PUBLIC include PRIVATE src)
target_compile_features(rhi PUBLIC cxx_std_17)
target_link_libraries(rhi PUBLIC xplat)
```

`FrameQueue::dropped()` is `const` but locks the mutex. That is fine because `lock_` is a pointer: the pointee is not part of the object's constant state.

- [ ] **Step 5: Run the tests**

Build `win-x64-debug`, then run `jsrf_tests.exe --test-case="FrameList*,validate*,FrameQueue*,the null backend*"`.
Expected: all pass. Run the `FrameQueue*` cases 15 times; they must pass every time. Then build and test both presets.

- [ ] **Step 6: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add CMakeLists.txt libs/rhi tests/rhi tests/CMakeLists.txt
git -c user.email="jaylon@kobo.io" commit -m "rhi core: FrameList, validation, FrameQueue, null backend (spec M3a §4.2)

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---
### Task 4: Kernel and XAPI support — public log, replacement rows, `NtUserIoApcDispatcher`, `QueryPerformanceCounter`, `wait_for_exit_for`

Spec §4.1 (the `xkrnl` row), §4.6 (QPC, `NtUserIoApcDispatcher`), M3a-D6; plan ruling P1.

**Correction to spec M3a-D6 (make it in this task's commit):**
- Only `QueryPerformanceCounter` (0x00145560) is replaced.
- `QueryPerformanceFrequency` (0x00145571) has no `xdk.csv` row. It returns the constant 733,333,333 (0x2BB5C755), which is already the frequency the replacement counter uses, so it stays native.
- Amend M3a-D6 and §4.6 to say so.

**Files:**
- Create:
  - `libs/xkrnl/include/xkrnl/log.h`, `libs/xkrnl/src/log.cpp`
  - `libs/xkrnl/include/xkrnl/xdk_replacement.h`
  - `libs/xkrnl/src/io_apc.cpp`
  - `libs/xapi/include/xapi/time.h`, `libs/xapi/src/time.cpp`
  - `tests/xkrnl/test_public_log.cpp`, `tests/xkrnl/test_io_apc.cpp`, `tests/xapi/test_time.cpp`
- Modify:
  - `libs/xkrnl/include/xkrnl/functions.h`, `libs/xkrnl/include/xkrnl/kernel.h`
  - `libs/xkrnl/src/kernel.cpp`, `libs/xkrnl/src/kernel_state.h`, `libs/xkrnl/src/implementations.cpp`, `libs/xkrnl/CMakeLists.txt`
  - `libs/xapi/include/xapi/xpp.h`, `libs/xapi/CMakeLists.txt`
  - `host/boot.cpp`, `tests/CMakeLists.txt`, `tests/xkrnl/test_kernel_lifetime.cpp`
  - `docs/superpowers/specs/2026-10-02-m3a-frames-on-screen-design.md`

**Interfaces:**
- Consumes: `xkrnl::detail::log`, `detail::warn_once`, `detail::state_or_null` (`libs/xkrnl/src/kernel_state.h`); `ExitSignal` (`kernel_state.h`); `xplat_monotonic_ns`; `RtlNtStatusToDosError`; the Task 1 surface notes (section G: conventions).
- Produces:
  ```cpp
  namespace xkrnl {
  void log(LogLevel level, const char* format, ...);                    // xkrnl/log.h
  void warn_once(const char* function, uint32_t value, const char* what);
  struct XdkReplacement { const char* name; const void* function; CallConv conv; };   // xkrnl/xdk_replacement.h
  void XBOXAPI NtUserIoApcDispatcher(PVOID ApcContext, IO_STATUS_BLOCK* IoStatusBlock, ULONG Reserved);
  class Kernel { /* ... */ std::optional<ExitReason> wait_for_exit_for(uint64_t timeout_ns); };
  }
  namespace xapi {
  constexpr uint64_t kXboxPerformanceFrequency = 733'333'333;
  uint64_t performance_ticks_from_ns(uint64_t ns);
  int32_t XBOXAPI QueryPerformanceCounter(int64_t* count);
  const std::vector<xkrnl::XdkReplacement>& time_replacements();
  }
  ```

- [ ] **Step 1: Check the conventions in Ghidra**

1. Disassemble 0x00145560 and confirm it is stdcall with 1 argument:
   - `MOV ECX,[ESP+4]; RDTSC`, then stores into `[ECX]`/`[ECX+4]`, then `RET 4`;
   - its callers push one pointer.
2. Disassemble `ReadFileEx` 0x00146375–0x001463C5. Confirm:
   - `ApcRoutine` is the `NtUserIoApcDispatcher` thunk value `[0x001C3FC8]`;
   - `ApcContext` is the caller's completion routine;
   - `IoStatusBlock` is the caller's `OVERLAPPED*`, whose `Internal`/`InternalHigh` are the `IO_STATUS_BLOCK`.

Write the evidence into the comments below. If either differs, stop and report.

- [ ] **Step 2: Write the failing tests**

Create `tests/xkrnl/test_public_log.cpp`:

```cpp
// xkrnl/log.h: the log functions the replacement libraries use (spec M3a §4.1).
#include <doctest/doctest.h>
#include <xkrnl/log.h>

#include "kernel_fixture.h"

TEST_CASE("xkrnl::log writes one formatted line through the host hook") {
    g_log.clear();
    KernelFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    xkrnl::log(xkrnl::LogLevel::Info, "d3d: CreateDevice %dx%d", 640, 480);
    CHECK(count_log_lines_starting_with("d3d: CreateDevice 640x480") == 1);
}

TEST_CASE("xkrnl::warn_once logs once per function and value") {
    g_log.clear();
    KernelFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    xkrnl::warn_once("D3DDevice_CreateTexture", 0x1234, "format not supported");
    xkrnl::warn_once("D3DDevice_CreateTexture", 0x1234, "format not supported");
    xkrnl::warn_once("D3DDevice_CreateTexture", 0x5678, "format not supported");
    CHECK(count_log_lines_starting_with("D3DDevice_CreateTexture") == 2);
}

TEST_CASE("xkrnl::log without a current kernel drops the line instead of crashing") {
    xkrnl::log(xkrnl::LogLevel::Info, "nobody listens");   // no KernelFixture: no kernel is current
    CHECK(true);   // reaching here is the check: the call must not abort
}
```

Read `warn_once`'s line format in `libs/xkrnl/src/kernel.cpp`. If it does not start with the function name, change the expected prefix in the test to match the real format, because the test checks the existing behaviour.

The third test's only assertion is reaching the end. It exists because `detail::state()` aborts when no kernel is current, and `xkrnl::log` must use `state_or_null`. Keep the comment.

Create `tests/xkrnl/test_io_apc.cpp`:

```cpp
// NtUserIoApcDispatcher (ordinal 232, spec M3a §4.6): the APC routine XAPI's ReadFileEx passes to NtReadFile. It
// calls the caller's completion routine with a Win32 error, the byte count and the OVERLAPPED.
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>

#include <cstring>

#include "kernel_fixture.h"

namespace {

struct Completion {
    int calls = 0;
    xkrnl::ULONG error = 0xFFFFFFFF;
    xkrnl::ULONG bytes = 0;
    void* overlapped = nullptr;
};
Completion g_completion;

// LPOVERLAPPED_COMPLETION_ROUTINE: VOID WINAPI (DWORD dwErrorCode, DWORD dwNumberOfBytesTransfered,
// LPOVERLAPPED lpOverlapped).
void XBOXAPI on_complete(xkrnl::ULONG error, xkrnl::ULONG bytes, void* overlapped) {
    ++g_completion.calls;
    g_completion.error = error;
    g_completion.bytes = bytes;
    g_completion.overlapped = overlapped;
}

}  // namespace

TEST_CASE("NtUserIoApcDispatcher passes success as error 0 with the byte count and the status block") {
    KernelFixture f;
    g_completion = {};
    xkrnl::IO_STATUS_BLOCK iosb{xkrnl::STATUS_SUCCESS, 123};
    xkrnl::NtUserIoApcDispatcher(reinterpret_cast<void*>(&on_complete), &iosb, 0);
    CHECK(g_completion.calls == 1);
    CHECK(g_completion.error == 0);
    CHECK(g_completion.bytes == 123);
    CHECK(g_completion.overlapped == &iosb);   // OVERLAPPED.Internal is at offset 0, so the block is the OVERLAPPED
}

TEST_CASE("NtUserIoApcDispatcher turns an error status into its Win32 error") {
    KernelFixture f;
    g_completion = {};
    xkrnl::IO_STATUS_BLOCK iosb{xkrnl::STATUS_END_OF_FILE, 0};
    xkrnl::NtUserIoApcDispatcher(reinterpret_cast<void*>(&on_complete), &iosb, 0);
    CHECK(g_completion.error == xkrnl::RtlNtStatusToDosError(xkrnl::STATUS_END_OF_FILE));
    CHECK(g_completion.error == 38);   // ERROR_HANDLE_EOF
}

TEST_CASE("NtReadFile with NtUserIoApcDispatcher completes through an alertable wait, as ReadFileEx does") {
    KernelFixture f;
    g_completion = {};
    write_host_file(f.root / "data" / "Media" / "a.bin", "hello");
    xkrnl::HANDLE h = nullptr;
    xkrnl::IO_STATUS_BLOCK open_iosb{};
    xkrnl::ANSI_STRING name;
    xkrnl::RtlInitAnsiString(&name, "\\Device\\CdRom0\\Media\\a.bin");
    xkrnl::OBJECT_ATTRIBUTES oa{nullptr, &name, xkrnl::OBJ_CASE_INSENSITIVE};
    REQUIRE(xkrnl::NtOpenFile(&h, xkrnl::GENERIC_READ | xkrnl::SYNCHRONIZE, &oa, &open_iosb, xkrnl::FILE_SHARE_READ,
                              xkrnl::FILE_SYNCHRONOUS_IO_NONALERT) == xkrnl::STATUS_SUCCESS);
    char buffer[8] = {};
    xkrnl::IO_STATUS_BLOCK iosb{};   // plays the OVERLAPPED's Internal/InternalHigh
    xkrnl::LARGE_INTEGER offset{};
    REQUIRE(xkrnl::NtReadFile(h, nullptr, &xkrnl::NtUserIoApcDispatcher, reinterpret_cast<void*>(&on_complete), &iosb,
                              buffer, 5, &offset) == xkrnl::STATUS_SUCCESS);
    CHECK(g_completion.calls == 0);   // queued: user APCs run only during an alertable wait
    xkrnl::LARGE_INTEGER interval;
    interval.QuadPart = -10'000;      // 1 ms, relative
    CHECK(xkrnl::KeDelayExecutionThread(xkrnl::kUserMode, xkrnl::TRUE, &interval) == xkrnl::STATUS_USER_APC);
    CHECK(g_completion.calls == 1);
    CHECK(g_completion.error == 0);
    CHECK(g_completion.bytes == 5);
    CHECK(std::memcmp(buffer, "hello", 5) == 0);
    xkrnl::NtClose(h);
}
```

Use the names `tests/xkrnl/test_files.cpp` already uses for the constants (`OBJ_CASE_INSENSITIVE`, `GENERIC_READ`, `FILE_SHARE_READ`, `FILE_SYNCHRONOUS_IO_NONALERT`, `kUserMode`, `STATUS_USER_APC`, `STATUS_END_OF_FILE`) and the same `OBJECT_ATTRIBUTES` initialiser. Read that file first and match its spelling and includes; the snippet above shows the intent.

Create `tests/xapi/test_time.cpp`:

```cpp
// The QueryPerformanceCounter replacement (spec M3a-D6): host time in units of the Xbox's 733.33 MHz counter.
#include <doctest/doctest.h>
#include <xapi/time.h>
#include <xplat/xplat.h>

#include <chrono>
#include <thread>

TEST_CASE("performance_ticks_from_ns converts exactly and does not overflow") {
    CHECK(xapi::performance_ticks_from_ns(0) == 0);
    CHECK(xapi::performance_ticks_from_ns(1'000'000'000) == 733'333'333);   // one second
    CHECK(xapi::performance_ticks_from_ns(3'000'000'000) == 2'199'999'999);
    // 30 days: ns * 733333333 would overflow 64 bits after about 25 s; the split conversion must not.
    const uint64_t thirty_days_ns = 30ull * 86'400 * 1'000'000'000;
    CHECK(xapi::performance_ticks_from_ns(thirty_days_ns) == 30ull * 86'400 * 733'333'333);
    CHECK(xapi::performance_ticks_from_ns(1'500'000'000) == 1'099'999'999);   // the half second rounds down
}

TEST_CASE("QueryPerformanceCounter advances at 733.33 MHz of host time and never goes back") {
    int64_t first = 0, second = 0;
    CHECK(xapi::QueryPerformanceCounter(&first) == 1);   // TRUE
    const uint64_t host_start = xplat_monotonic_ns();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(xapi::QueryPerformanceCounter(&second) == 1);
    const double host_s = double(xplat_monotonic_ns() - host_start) / 1e9;
    const double game_s = double(second - first) / double(xapi::kXboxPerformanceFrequency);
    CHECK(second > first);
    // The two reads bracket the host interval, so game time is at least host time minus scheduling noise.
    CHECK(game_s == doctest::Approx(host_s).epsilon(0.10));
}

TEST_CASE("time_replacements registers QueryPerformanceCounter as stdcall") {
    const auto& table = xapi::time_replacements();
    REQUIRE(table.size() == 1);
    CHECK(std::string(table[0].name) == "QueryPerformanceCounter");
    CHECK(table[0].function == reinterpret_cast<const void*>(&xapi::QueryPerformanceCounter));
    CHECK(table[0].conv == xkrnl::CallConv::Stdcall);
}
```

Add to `tests/xkrnl/test_kernel_lifetime.cpp` (include `<xkrnl/functions.h>` if it is missing):

```cpp
TEST_CASE("Kernel::wait_for_exit_for times out without a request and reports one once made") {
    KernelFixture f;
    CHECK_FALSE(f.kernel->wait_for_exit_for(0).has_value());
    CHECK_FALSE(f.kernel->wait_for_exit_for(5'000'000).has_value());   // 5 ms
    xkrnl::HalInitiateShutdown();
    const auto reason = f.kernel->wait_for_exit_for(0);
    REQUIRE(reason.has_value());
    CHECK(*reason == xkrnl::ExitReason::Shutdown);
}
```

In `tests/CMakeLists.txt`:
- add `xkrnl/test_public_log.cpp xkrnl/test_io_apc.cpp` to the xkrnl `target_sources` list;
- add `xapi/test_time.cpp` next to `xapi/test_xpp.cpp`;
- add `target_link_libraries(jsrf_tests PRIVATE xplat)` if it is not already linked. It is linked: the xplat tests already use it.

- [ ] **Step 3: Run the build to see it fail**

Run the `win-x64-debug` build with `-NoTest`.
Expected: compile errors for `xkrnl/log.h`, `NtUserIoApcDispatcher`, `xapi/time.h` and `wait_for_exit_for`.

- [ ] **Step 4: Implement**

Create `libs/xkrnl/include/xkrnl/log.h`:

```cpp
#pragma once
// Logging for the libraries built on the kernel (spec M3a §4.1). xd3d8 and xdsound write through the current
// kernel's host log hook, so their lines land in jsrf.log in order with the kernel's own.
#include <cstdint>

#include "xkrnl/kernel.h"

namespace xkrnl {

// printf-style; one line without a trailing newline. Dropped when no kernel is current or it has no log hook.
void log(LogLevel level, const char* format, ...);

// M2-D7 for replacement libraries: one warning per (function, value), saying what was not supported and what
// happens instead. Needs a current kernel.
void warn_once(const char* function, uint32_t value, const char* what);

}  // namespace xkrnl
```

Create `libs/xkrnl/src/log.cpp`:

```cpp
#include "xkrnl/log.h"

#include <cstdarg>
#include <cstdio>

#include "kernel_state.h"

namespace xkrnl {

void log(LogLevel level, const char* format, ...) {
    // Format here and pass the text through "%s": detail::log is itself variadic and has no va_list form.
    char line[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof line, format, args);
    va_end(args);
    detail::log(level, "%s", line);   // detail::log drops the line when no kernel is current
}

void warn_once(const char* function, uint32_t value, const char* what) {
    detail::warn_once(function, value, what);
}

}  // namespace xkrnl
```

Create `libs/xkrnl/include/xkrnl/xdk_replacement.h`:

```cpp
#pragma once
// One XDK function a library replaces, named as in symbols/xdk.csv (spec M2 §3.3, plan ruling P1). The host registers
// each row; the registry checks `conv` against xdk.csv's callconv column before it patches the function.
#include "xkrnl/exports.h"

namespace xkrnl {

struct XdkReplacement {
    const char* name;
    const void* function;
    CallConv conv;
};

}  // namespace xkrnl
```

In `libs/xapi/include/xapi/xpp.h`, replace the `struct XdkReplacement { ... };` block with:

```cpp
// One stub, named as in symbols/xdk.csv (the shared row type, xkrnl/xdk_replacement.h).
using XdkReplacement = xkrnl::XdkReplacement;
```

and add `#include <xkrnl/xdk_replacement.h>`.

In `libs/xkrnl/include/xkrnl/functions.h`, in the I/O section, add:

```cpp
// Async I/O completion (spec M3a §4.6)
//   NtUserIoApcDispatcher: XAPI's ReadFileEx (xapi__FUN_00146375) passes the thunk slot's value [0x001C3FC8] as the
//   ApcRoutine of NtReadFile (0x00146397), the caller's completion routine as ApcContext, and the caller's OVERLAPPED
//   as IoStatusBlock (OVERLAPPED.Internal/InternalHigh are the IO_STATUS_BLOCK). The kernel runs it as a user APC
//   during the thread's next alertable wait (CRI's SleepEx(0, TRUE)-style waits at 0x00140567, 0x00140BF4).
void XBOXAPI NtUserIoApcDispatcher(PVOID ApcContext, IO_STATUS_BLOCK* IoStatusBlock, ULONG Reserved);
```

Create `libs/xkrnl/src/io_apc.cpp`:

```cpp
// NtUserIoApcDispatcher (spec M3a §4.6): turns an I/O completion into the Win32-style call XAPI's ReadFileEx
// promised its caller. This mirrors the real kernel routine: CompletionRoutine(error, bytes, overlapped), where the
// error is 0 unless the status is an NT error (severity 3, 0xC0000000 and up), and the OVERLAPPED is the status
// block itself (CONTAINING_RECORD(IoStatusBlock, OVERLAPPED, Internal), and Internal is at offset 0).
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace {

// LPOVERLAPPED_COMPLETION_ROUTINE (XDK winbase.h): VOID WINAPI (DWORD, DWORD, LPOVERLAPPED).
using CompletionRoutine = void(XBOXAPI*)(ULONG error, ULONG bytes_transferred, PVOID overlapped);

bool is_nt_error(NTSTATUS status) {
    return (uint32_t(status) >> 30) == 3;   // NT_ERROR: the two severity bits are 11
}

}  // namespace

void XBOXAPI NtUserIoApcDispatcher(PVOID ApcContext, IO_STATUS_BLOCK* IoStatusBlock, ULONG) {
    const auto completion = reinterpret_cast<CompletionRoutine>(ApcContext);
    const ULONG error = is_nt_error(IoStatusBlock->Status) ? RtlNtStatusToDosError(IoStatusBlock->Status) : 0;
    completion(error, ULONG(IoStatusBlock->Information), IoStatusBlock);
}

}  // namespace xkrnl
```

In `libs/xkrnl/src/implementations.cpp`, add a group before `// Forwarded to ntdll`:

```cpp
        // Async I/O completion (spec M3a §4.6)
        detail::implementation_entry(232, &NtUserIoApcDispatcher),
```

In `libs/xkrnl/CMakeLists.txt`, add `src/io_apc.cpp` and `src/log.cpp` to the source list in alphabetical order.

In `libs/xkrnl/src/kernel_state.h`, add to `class ExitSignal`:

```cpp
    // Like wait(), but gives up after timeout_ns (0 = only look). True, with `reason` set, if exit was requested.
    bool wait_for(uint64_t timeout_ns, ExitReason& reason);
```

In `libs/xkrnl/src/kernel.cpp`, after `ExitSignal::wait()`:

```cpp
bool ExitSignal::wait_for(uint64_t timeout_ns, ExitReason& reason) {
    xplat_mutex_lock(lock_);
    // One timed wait is enough: a caller that polls (the render loop) calls again, so a spurious wake-up only
    // returns early.
    if (!requested_ && timeout_ns > 0) xplat_cond_wait_timeout_ns(changed_, lock_, timeout_ns);
    const bool requested = requested_;
    reason = reason_;
    xplat_mutex_unlock(lock_);
    return requested;
}
```

and after `Kernel::wait_for_exit()`:

```cpp
std::optional<ExitReason> Kernel::wait_for_exit_for(uint64_t timeout_ns) {
    ExitReason reason;
    if (!state_->exit.wait_for(timeout_ns, reason)) return std::nullopt;
    return reason;
}
```

In `libs/xkrnl/include/xkrnl/kernel.h`, add `#include <optional>`, and add after `wait_for_exit()`:

```cpp
    // wait_for_exit() with a time limit, for a caller that has other work: the host's render loop polls it with 0
    // between frames (spec M3a §4.5). nullopt if the guest has not asked to stop within timeout_ns.
    std::optional<ExitReason> wait_for_exit_for(uint64_t timeout_ns);
```

Create `libs/xapi/include/xapi/time.h`:

```cpp
#pragma once
// QueryPerformanceCounter replacement (spec M3a-D6). XAPI's own function (0x00145560) is raw RDTSC: on the Xbox's
// 733 MHz Pentium III the time-stamp counter ticks at exactly the rate QueryPerformanceFrequency reports, but run
// natively on a modern CPU it ticks 3-5 times faster, and the game's clock would run that much too fast.
// QueryPerformanceFrequency (0x00145571) returns the constant 0x2BB5C755 = 733,333,333 and stays native.
#include <cstdint>
#include <vector>

#include <xkrnl/callconv.h>
#include <xkrnl/xdk_replacement.h>

namespace xapi {

// The counter rate the game assumes: QueryPerformanceFrequency's constant (0x00145571, `MOV EAX,0x2BB5C755` path).
constexpr uint64_t kXboxPerformanceFrequency = 733'333'333;

// Ticks of the 733.33 MHz counter in `ns` nanoseconds, rounded down. Exact for every uint64_t input: the
// multiplication is split at whole seconds so it cannot overflow.
uint64_t performance_ticks_from_ns(uint64_t ns);

// BOOL WINAPI QueryPerformanceCounter(LARGE_INTEGER* lpPerformanceCount). 0x00145560 starts `MOV ECX,[ESP+4];
// RDTSC` (xdk.csv bytes 8B4C24040F31) and ends in `RET 4`: stdcall with 1 argument (Ghidra, plan Task 4 Step 1).
// Returns TRUE (1).
int32_t XBOXAPI QueryPerformanceCounter(int64_t* count);

const std::vector<xkrnl::XdkReplacement>& time_replacements();

}  // namespace xapi
```

Create `libs/xapi/src/time.cpp`:

```cpp
#include "xapi/time.h"

#include <xplat/xplat.h>

namespace xapi {

uint64_t performance_ticks_from_ns(uint64_t ns) {
    constexpr uint64_t kNsPerSecond = 1'000'000'000;
    const uint64_t seconds = ns / kNsPerSecond;
    const uint64_t rest_ns = ns % kNsPerSecond;
    // rest_ns < 1e9 and the frequency < 1e9, so their product is below 1e18 and fits in 64 bits.
    return seconds * kXboxPerformanceFrequency + rest_ns * kXboxPerformanceFrequency / kNsPerSecond;
}

int32_t XBOXAPI QueryPerformanceCounter(int64_t* count) {
    *count = int64_t(performance_ticks_from_ns(xplat_monotonic_ns()));
    return 1;
}

const std::vector<xkrnl::XdkReplacement>& time_replacements() {
    static const std::vector<xkrnl::XdkReplacement> list = {
        {"QueryPerformanceCounter", reinterpret_cast<const void*>(&QueryPerformanceCounter), xkrnl::CallConv::Stdcall},
    };
    return list;
}

}  // namespace xapi
```

In `libs/xapi/CMakeLists.txt`, add `src/time.cpp` to `add_library(xapi STATIC ...)` and `target_link_libraries(xapi PRIVATE xplat)`.

- [ ] **Step 5: Set the convention in Ghidra and register it**

1. In Ghidra, set 0x00145560's prototype to `BOOL __stdcall QueryPerformanceCounter(LARGE_INTEGER * lpPerformanceCount)` and save the program.
2. Re-export and validate (Global Constraints). Expected: exactly one `xdk.csv` row changes, QueryPerformanceCounter's `callconv` from `unknown` to `stdcall`. If anything else changes, stop and report.
3. In `host/boot.cpp`, right after the `xpp_replacements()` loop, add:

```cpp
    // QueryPerformanceCounter runs on host time (spec M3a-D6); QueryPerformanceFrequency stays native.
    for (const xkrnl::XdkReplacement& r : xapi::time_replacements()) {
        if (!registry.add_xdk(r.name, r.function, r.conv, err)) return fail("registry: " + err);
    }
```

and `#include <xapi/time.h>`. Change the `xapi::XdkReplacement` loop variable type in the XPP loop to `xkrnl::XdkReplacement` if the compiler needs it. The alias makes both spellings the same type.

- [ ] **Step 6: Run the tests and the boot**

1. Build both presets and run the new cases: `--test-case="xkrnl::log*,xkrnl::warn_once*,NtUserIoApcDispatcher*,NtReadFile with NtUserIoApcDispatcher*,performance_ticks*,QueryPerformanceCounter*,time_replacements*,Kernel::wait_for_exit_for*"`.
2. Run all tests on both presets.
3. Boot 5 times with a fresh `--userdata`. The frontier must still be `TRAP xdk Direct3D_CreateDevice (0x0018E460) called from 0x00156D19 [FUN_00156ab0+0x269]`, and the counts line now shows `XDK: 7 registered`. The integration test's frontier golden is unchanged.

- [ ] **Step 7: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xkrnl libs/xapi host/boot.cpp tests/xkrnl tests/xapi tests/CMakeLists.txt symbols docs/superpowers/specs/2026-10-02-m3a-frames-on-screen-design.md
git -c user.email="jaylon@kobo.io" commit -m "xkrnl public log and NtUserIoApcDispatcher; xapi QueryPerformanceCounter on host time

Spec M3a-D6 corrected: only QueryPerformanceCounter is replaced;
QueryPerformanceFrequency (0x00145571) has no xdk.csv row and already
returns 733,333,333.

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---
### Task 5: SDL GPU backend, the main-thread render loop, `--hidden-window` and `--run-for`

Spec §4.2 (backends), §4.5 (window and render loop), §5.2 (`--run-for`), §5.4 (log lines), M3a-D2, M3a-D3; plan rulings P4 and P5.

**Files:**
- Create:
  - `libs/rhi/src/sdlgpu/sdlgpu_backend.cpp`, `tests/rhi/test_sdlgpu.cpp`
  - `host/render_loop.h`, `host/render_loop.cpp`, `host/frame_stats.h`, `host/frame_stats.cpp`
  - `tests/host/test_render_loop.cpp`, `tests/host/test_frame_stats.cpp`
- Modify:
  - `libs/rhi/include/rhi/rhi.h`, `libs/rhi/CMakeLists.txt`
  - `host/cli.h`, `host/cli.cpp`, `host/runtime/guest_exit.h`, `host/runtime/guest_exit.cpp`
  - `host/runtime/host_runtime.h`, `host/boot.cpp`, `host/CMakeLists.txt`
  - `tests/host/test_log_cli.cpp`, `tests/integration/test_boot.cpp`, `tests/CMakeLists.txt`
  - `README.md`

**Interfaces:**
- Consumes:
  - Task 2: `xplat_window_*`, `xplat_pump_events`, `xplat_last_error`.
  - Task 3: `rhi::FrameList`, `validate`, `Backend`, `FrameQueue`, `NullBackend`.
  - Task 4: `Kernel::wait_for_exit_for`, `xapi::performance_ticks_from_ns`.
- Produces:
  ```cpp
  namespace rhi { std::unique_ptr<Backend> create_sdlgpu_backend(xplat_window* window, std::string& err); }
  namespace host {
  enum class LoopEnd { GuestStopped, WindowClosed, RunForElapsed, BackendFailed };
  struct LoopResult { LoopEnd end; xkrnl::ExitReason reason; uint64_t frames; std::string error; };
  struct RenderLoopHooks { std::function<bool()> pump_events;
                           std::function<std::optional<xkrnl::ExitReason>()> poll_exit;
                           std::function<uint64_t()> now_ns;
                           std::function<void(uint64_t frames, uint64_t now_ns)> frame_presented; };
  LoopResult run_render_loop(rhi::Backend&, rhi::FrameQueue&, const RenderLoopHooks&, uint64_t deadline_ns);
  class FrameStats { public: std::optional<std::string> on_frame(uint64_t frames, uint64_t host_ns); };
  struct Options { /* ... */ bool hidden_window = false; uint32_t run_for_seconds = 0; };
  namespace runtime { [[noreturn]] void end_process(unsigned code, const char* line); }
  // HostRuntime gains: rhi::FrameQueue& frames();
  }
  ```

- [ ] **Step 1: Write the failing tests**

Create `tests/rhi/test_sdlgpu.cpp`:

```cpp
// The SDL GPU backend (spec M3a-D3) on a real, hidden window. A machine without Direct3D 12 or Vulkan cannot create
// the device (risk M3a-R3); the test then reports why and skips instead of failing.
#include <doctest/doctest.h>
#include <rhi/rhi.h>
#include <xplat/xplat.h>

#include <string>

TEST_CASE("the SDL GPU backend clears and presents frames to a window") {
    xplat_window* window = xplat_window_create("jsrf sdlgpu test", 64, 64, 1);
    REQUIRE_MESSAGE(window, xplat_last_error());
    std::string err;
    std::unique_ptr<rhi::Backend> backend = rhi::create_sdlgpu_backend(window, err);
    if (!backend) {
        MESSAGE("SDL GPU unavailable, skipping: " << err);
        xplat_window_destroy(window);
        return;
    }
    const std::string driver = backend->name();
    CHECK((driver == "direct3d12" || driver == "vulkan" || driver == "metal"));
    for (uint64_t n = 1; n <= 3; ++n) {
        rhi::FrameList f;
        f.begin_frame(n);
        rhi::ClearOp clear;
        clear.color = true;
        clear.rgba[1] = 0.25f * float(n);
        f.begin_pass(rhi::Target::Backbuffer, clear);
        f.end_pass();
        f.present();
        CHECK_MESSAGE(backend->execute(f, err), err);
    }
    rhi::FrameList bad;
    bad.present();
    CHECK_FALSE(backend->execute(bad, err));   // validation runs before the GPU sees anything
    CHECK(err == "a frame must start with BeginFrame");
    backend.reset();
    xplat_window_destroy(window);
}
```

Create `tests/host/test_render_loop.cpp`:

```cpp
// The main thread's render loop (spec M3a §4.5) with the null backend and fake hooks.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include "render_loop.h"

namespace {

rhi::FrameList frame(uint64_t n) {
    rhi::FrameList f;
    f.begin_frame(n);
    f.begin_pass(rhi::Target::Backbuffer, {});
    f.end_pass();
    f.present();
    return f;
}

struct Fake {
    uint64_t now = 0;
    int pumps_until_close = -1;   // -1: never close
    std::optional<xkrnl::ExitReason> exit_after_frames_reason;
    uint64_t exit_after_frames = 0;
    uint64_t frames_seen = 0;
    host::RenderLoopHooks hooks() {
        host::RenderLoopHooks h;
        h.pump_events = [this] { return pumps_until_close < 0 || pumps_until_close-- > 0; };
        h.poll_exit = [this]() -> std::optional<xkrnl::ExitReason> {
            if (exit_after_frames_reason && frames_seen >= exit_after_frames) return exit_after_frames_reason;
            return std::nullopt;
        };
        h.now_ns = [this] { return now += 1'000'000; };   // every look at the clock advances it 1 ms
        h.frame_presented = [this](uint64_t frames, uint64_t) { frames_seen = frames; };
        return h;
    }
};

}  // namespace

TEST_CASE("the render loop executes queued frames until the guest stops") {
    auto backend = rhi::create_null_backend();
    rhi::FrameQueue queue(2);
    queue.push(frame(1));
    queue.push(frame(2));
    Fake fake;
    fake.exit_after_frames_reason = xkrnl::ExitReason::Shutdown;
    fake.exit_after_frames = 2;
    const host::LoopResult r = host::run_render_loop(*backend, queue, fake.hooks(), 0);
    CHECK(r.end == host::LoopEnd::GuestStopped);
    CHECK(r.reason == xkrnl::ExitReason::Shutdown);
    CHECK(r.frames == 2);
    CHECK(backend->stats().frames == 2);
}

TEST_CASE("the render loop ends when the window is closed") {
    auto backend = rhi::create_null_backend();
    rhi::FrameQueue queue(2);
    Fake fake;
    fake.pumps_until_close = 3;
    CHECK(host::run_render_loop(*backend, queue, fake.hooks(), 0).end == host::LoopEnd::WindowClosed);
}

TEST_CASE("the render loop ends when --run-for's deadline passes") {
    auto backend = rhi::create_null_backend();
    rhi::FrameQueue queue(2);
    Fake fake;
    const host::LoopResult r = host::run_render_loop(*backend, queue, fake.hooks(), 50'000'000);   // 50 ms
    CHECK(r.end == host::LoopEnd::RunForElapsed);
    CHECK(fake.now >= 50'000'000);
}

TEST_CASE("the render loop stops with the backend's error when a frame fails") {
    auto backend = rhi::create_null_backend();
    rhi::FrameQueue queue(2);
    rhi::FrameList bad;
    bad.present();
    queue.push(std::move(bad));
    Fake fake;
    const host::LoopResult r = host::run_render_loop(*backend, queue, fake.hooks(), 0);
    CHECK(r.end == host::LoopEnd::BackendFailed);
    CHECK(r.error == "a frame must start with BeginFrame");
}
```

Create `tests/host/test_frame_stats.cpp`:

```cpp
// The pacing line (spec M3a §5.4, criterion 3; plan ruling P5).
#include <doctest/doctest.h>

#include "frame_stats.h"

TEST_CASE("FrameStats reports fps and QPC drift every 600 frames") {
    host::FrameStats stats;
    // 600 frames over exactly 10.01 s of host time: 59.94 fps. The QPC replacement is driven by the same host
    // clock, so its drift is 0.
    CHECK_FALSE(stats.on_frame(1, 0).has_value());
    CHECK_FALSE(stats.on_frame(599, 9'000'000'000).has_value());
    const auto line = stats.on_frame(601, 10'010'000'000);
    REQUIRE(line.has_value());
    CHECK(*line == "frame 601: 59.94 fps, game QPC drift 0.00%");
    CHECK_FALSE(stats.on_frame(602, 10'020'000'000).has_value());
}
```

Add to `tests/host/test_log_cli.cpp`:

```cpp
TEST_CASE("parse_cli reads --hidden-window and --run-for") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    std::string err;
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--hidden-window", a4[] = "--run-for", a5[] = "45";
        char* argv[] = {a0, a1, a2, a3, a4, a5};
        auto o = host::parse_cli(6, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->hidden_window);
        CHECK(o->run_for_seconds == 45);
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe";
        char* argv[] = {a0, a1, a2};
        auto o = host::parse_cli(3, argv, exe, err);
        REQUIRE(o);
        CHECK_FALSE(o->hidden_window);
        CHECK(o->run_for_seconds == 0);   // run until the guest stops or the window closes
    }
    for (const char* bad : {"0", "-3", "abc", "86401"}) {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--run-for";
        std::string value = bad;
        char* argv[] = {a0, a1, a2, a3, value.data()};
        CHECK_FALSE(host::parse_cli(5, argv, exe, err).has_value());
        CHECK(err == "--run-for needs a whole number of seconds from 1 to 86400");
    }
}
```

In `tests/CMakeLists.txt`:
- add `rhi/test_sdlgpu.cpp` to the rhi test sources;
- add `host/test_render_loop.cpp host/test_frame_stats.cpp` to the host block, next to `host/test_log_cli.cpp`.

- [ ] **Step 2: Run the build to see it fail**

Build `win-x86-debug` with `-NoTest`.
Expected: compile errors, because `create_sdlgpu_backend`, `render_loop.h`, `frame_stats.h` and the new `Options` fields are missing.

- [ ] **Step 3: The SDL GPU backend**

In `libs/rhi/include/rhi/rhi.h`, add after `create_null_backend`:

```cpp
// The SDL3 GPU backend (spec M3a-D3, umbrella D6) presenting to `window`. It must be created, used and destroyed on
// the thread that created the window: SDL acquires a window's swapchain only on that thread. nullptr with `err` set
// when no GPU device can be created (no Direct3D 12 or Vulkan driver: risk M3a-R3) or the window cannot be claimed.
std::unique_ptr<Backend> create_sdlgpu_backend(xplat_window* window, std::string& err);
```

Add `typedef struct xplat_window xplat_window;` next to the other forward declarations at the top of `rhi.h`. Use `struct xplat_window;`, matching `struct xplat_mutex;`.

Create `libs/rhi/src/sdlgpu/sdlgpu_backend.cpp`:

```cpp
// rhi on SDL3 GPU (spec M3a-D3). M3a needs only clears and presents: each pass becomes one render pass on the
// swapchain image, whose load op is the pass's clear.
#include <SDL3/SDL.h>
#include <xplat/xplat.h>

#include "rhi/rhi.h"

namespace rhi {
namespace {

class SdlGpuBackend : public Backend {
public:
    SdlGpuBackend(SDL_GPUDevice* device, SDL_Window* window) : device_(device), window_(window) {}
    ~SdlGpuBackend() override {
        SDL_ReleaseWindowFromGPUDevice(device_, window_);
        SDL_DestroyGPUDevice(device_);
    }

    const char* name() const override { return SDL_GetGPUDeviceDriver(device_); }

    bool execute(const FrameList& frame, std::string& err) override {
        err = validate(frame);
        if (!err.empty()) return false;
        SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
        if (!cmd) return fail(err, "SDL_AcquireGPUCommandBuffer");
        // Waits until a swapchain image is free (the display's own pacing); a minimized window has none, and then
        // the frame is skipped, which is not an error.
        SDL_GPUTexture* swapchain = nullptr;
        if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window_, &swapchain, nullptr, nullptr)) {
            SDL_CancelGPUCommandBuffer(cmd);
            return fail(err, "SDL_WaitAndAcquireGPUSwapchainTexture");
        }
        size_t pass = 0;
        for (const Command c : frame.commands()) {
            if (c != Command::BeginPass || !swapchain) continue;
            run_pass(cmd, swapchain, frame.pass_clear(pass++));
        }
        if (!SDL_SubmitGPUCommandBuffer(cmd)) return fail(err, "SDL_SubmitGPUCommandBuffer");
        return true;
    }

private:
    static bool fail(std::string& err, const char* what) {
        err = std::string(what) + ": " + SDL_GetError();
        return false;
    }

    // One pass: clear (or keep) the swapchain image. A pass without a colour clear still needs a defined image, and
    // the previous frame's contents are not kept by every driver, so it clears to opaque black instead of loading.
    static void run_pass(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* target, const ClearOp& clear) {
        SDL_GPUColorTargetInfo color{};
        color.texture = target;
        color.load_op = SDL_GPU_LOADOP_CLEAR;
        color.store_op = SDL_GPU_STOREOP_STORE;
        if (clear.color) color.clear_color = SDL_FColor{clear.rgba[0], clear.rgba[1], clear.rgba[2], clear.rgba[3]};
        else color.clear_color = SDL_FColor{0, 0, 0, 1};
        SDL_GPURenderPass* render_pass = SDL_BeginGPURenderPass(cmd, &color, 1, nullptr);
        SDL_EndGPURenderPass(render_pass);
    }

    SDL_GPUDevice* device_;
    SDL_Window* window_;
};

}  // namespace

std::unique_ptr<Backend> create_sdlgpu_backend(xplat_window* window, std::string& err) {
    auto* sdl_window = static_cast<SDL_Window*>(xplat_window_native(window));
    // Every shader format SDL can consume: SDL picks the best available driver (Direct3D 12 or Vulkan on Windows).
    // M3a compiles no shaders; M3b supplies programs in these formats.
    const SDL_GPUShaderFormat formats = SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_DXBC;
    SDL_GPUDevice* device = SDL_CreateGPUDevice(formats, false, nullptr);
    if (!device) {
        err = std::string("SDL_CreateGPUDevice: ") + SDL_GetError();
        return nullptr;
    }
    if (!SDL_ClaimWindowForGPUDevice(device, sdl_window)) {
        err = std::string("SDL_ClaimWindowForGPUDevice: ") + SDL_GetError();
        SDL_DestroyGPUDevice(device);
        return nullptr;
    }
    return std::make_unique<SdlGpuBackend>(device, sdl_window);
}

}  // namespace rhi
```

In `libs/rhi/CMakeLists.txt`, add `src/sdlgpu/sdlgpu_backend.cpp` to the sources and `target_link_libraries(rhi PRIVATE SDL3::SDL3-static)`.

- [ ] **Step 4: The render loop and the pacing line**

Create `host/render_loop.h`:

```cpp
#pragma once
// The main thread's loop (spec M3a §4.5): pump window events, execute the frames the game's D3D thread hands over,
// and stop when the guest stops, the window is closed, --run-for's deadline passes, or the backend fails.
#include <rhi/rhi.h>
#include <xkrnl/kernel.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace host {

enum class LoopEnd { GuestStopped, WindowClosed, RunForElapsed, BackendFailed };

struct LoopResult {
    LoopEnd end = LoopEnd::GuestStopped;
    xkrnl::ExitReason reason = xkrnl::ExitReason::AllThreadsExited;   // set for GuestStopped
    uint64_t frames = 0;                                              // frames executed
    std::string error;                                                // set for BackendFailed
};

// What the loop needs from outside, so tests can drive it with fakes.
struct RenderLoopHooks {
    std::function<bool()> pump_events;                                // false once the window was closed
    std::function<std::optional<xkrnl::ExitReason>()> poll_exit;      // the guest's exit request, if any
    std::function<uint64_t()> now_ns;                                 // monotonic host time
    std::function<void(uint64_t frames, uint64_t now_ns)> frame_presented;   // may be empty
};

// How long one turn of the loop waits for a frame before pumping events again: about one 60 Hz frame, so the
// window answers within a frame even while the game is loading and presents nothing.
constexpr uint64_t kFrameWaitNs = 16'000'000;

// deadline_ns: the now_ns() value at which to stop with RunForElapsed; 0 means no deadline.
LoopResult run_render_loop(rhi::Backend& backend, rhi::FrameQueue& queue, const RenderLoopHooks& hooks,
                           uint64_t deadline_ns);

}  // namespace host
```

Create `host/render_loop.cpp`:

```cpp
#include "render_loop.h"

namespace host {

LoopResult run_render_loop(rhi::Backend& backend, rhi::FrameQueue& queue, const RenderLoopHooks& hooks,
                           uint64_t deadline_ns) {
    LoopResult result;
    for (;;) {
        if (!hooks.pump_events()) {
            result.end = LoopEnd::WindowClosed;
            return result;
        }
        if (const std::optional<xkrnl::ExitReason> reason = hooks.poll_exit()) {
            result.end = LoopEnd::GuestStopped;
            result.reason = *reason;
            return result;
        }
        const uint64_t now = hooks.now_ns();
        if (deadline_ns != 0 && now >= deadline_ns) {
            result.end = LoopEnd::RunForElapsed;
            return result;
        }
        rhi::FrameList frame;
        if (!queue.pop_wait(frame, kFrameWaitNs)) continue;
        if (!backend.execute(frame, result.error)) {
            result.end = LoopEnd::BackendFailed;
            return result;
        }
        ++result.frames;
        if (hooks.frame_presented) hooks.frame_presented(result.frames, hooks.now_ns());
    }
}

}  // namespace host
```

Create `host/frame_stats.h`:

```cpp
#pragma once
// The pacing line "frame <n>: <fps> fps, game QPC drift <x>%" (spec M3a §5.4, criterion 3; plan ruling P5), every
// 600 presented frames (10 s at 59.94 Hz).
#include <cstdint>
#include <optional>
#include <string>

namespace host {

class FrameStats {
public:
    static constexpr uint64_t kFramesPerLine = 600;
    // Called once per presented frame with the total count and the host time. Returns the line to log when
    // kFramesPerLine frames have passed since the last line (or since the first call).
    std::optional<std::string> on_frame(uint64_t frames, uint64_t host_ns);

private:
    bool started_ = false;
    uint64_t last_frames_ = 0;
    uint64_t last_ns_ = 0;
};

}  // namespace host
```

Create `host/frame_stats.cpp`:

```cpp
#include "frame_stats.h"

#include <xapi/time.h>

#include <cmath>
#include <cstdio>

namespace host {

std::optional<std::string> FrameStats::on_frame(uint64_t frames, uint64_t host_ns) {
    if (!started_) {
        started_ = true;
        last_frames_ = frames;
        last_ns_ = host_ns;
        return std::nullopt;
    }
    if (frames - last_frames_ < kFramesPerLine) return std::nullopt;
    const double host_s = double(host_ns - last_ns_) / 1e9;
    const double fps = double(frames - last_frames_) / host_s;
    // The game's QueryPerformanceCounter replacement turns the same host clock into 733.33 MHz ticks (spec M3a-D6).
    // Converting this interval through it and back shows how far the game's time is from host time: about 0% when the
    // replacement is in place, about +300% if the original RDTSC ran.
    const uint64_t game_ticks = xapi::performance_ticks_from_ns(host_ns) - xapi::performance_ticks_from_ns(last_ns_);
    const double game_s = double(game_ticks) / double(xapi::kXboxPerformanceFrequency);
    double drift_percent = (game_s - host_s) / host_s * 100.0;
    // The conversion rounds down to whole ticks, so the value can be a tiny negative number, which printf would show
    // as "-0.00". Anything below the printed precision is shown as 0.
    if (std::fabs(drift_percent) < 0.005) drift_percent = 0.0;
    char line[96];
    std::snprintf(line, sizeof line, "frame %llu: %.2f fps, game QPC drift %.2f%%",
                  static_cast<unsigned long long>(frames), fps, drift_percent);
    last_frames_ = frames;
    last_ns_ = host_ns;
    return std::string(line);
}

}  // namespace host
```

The QPC drift is about 0% by construction, because the line uses the replacement's own conversion. What it proves is that the conversion has the right scale; the registry proves the game calls it. Say that in the comment above `drift_percent`, so no one later reads the 0% as a measurement of the game.

- [ ] **Step 5: CLI options and process end**

In `host/cli.h`, add to `Options`:

```cpp
    bool hidden_window = false;     // --hidden-window: create the window hidden (tests, spec M3a §4.5)
    uint32_t run_for_seconds = 0;   // --run-for <s>: end the process after s seconds of boot (spec M3a §5.2); 0 = off
```

In `host/cli.cpp`:
- extend `kUsage`'s first line with ` [--hidden-window] [--run-for <seconds>]`;
- in the argument loop, before the "every remaining flag takes one value" part, add:

```cpp
        if (a == "--hidden-window") {
            o.hidden_window = true;
            continue;
        }
        if (a == "--run-for") {
            // Whole seconds, 1 to 86400 (a day): a test harness needs a bound, not a duration format.
            constexpr const char* kRunForError = "--run-for needs a whole number of seconds from 1 to 86400";
            if (i + 1 >= argc) {
                err = kRunForError;
                return std::nullopt;
            }
            const std::string value = argv[++i];
            char* end = nullptr;
            const long seconds = std::strtol(value.c_str(), &end, 10);
            if (value.empty() || *end != '\0' || seconds < 1 || seconds > 86400) {
                err = kRunForError;
                return std::nullopt;
            }
            o.run_for_seconds = uint32_t(seconds);
            continue;
        }
```

Add `#include <cstdlib>`.

In `host/runtime/guest_exit.h`, add:

```cpp
// Logs `line` (Info), flushes the log and ends the process with `code` through ExitProcess, for the same reason as
// end_process_after_guest_stop. Used when the window is closed or --run-for elapses (code 0) and when the renderer
// fails (code 1) (spec M3a §4.5).
[[noreturn]] void end_process(unsigned code, const char* line);
```

In `host/runtime/guest_exit.cpp`:

```cpp
void end_process(unsigned code, const char* line) {
    log::write(log::Level::Info, "%s", line);
    log::flush();
    ExitProcess(code);
}
```

Make `end_process_after_guest_stop` format its line and call `end_process(0, line)`, so the explanatory comment lives in one place. Move the comment to `end_process`.

- [ ] **Step 6: Wire the boot**

In `host/runtime/host_runtime.h`, add a member `rhi::FrameQueue frames_{2};` with an accessor `rhi::FrameQueue& frames() { return frames_; }`. The comment says: "Frames the game's D3D thread hands to the main thread (spec M3a §4.3). Lives as long as the process, like everything else the guest can reach." Add `#include <rhi/rhi.h>`.

In `host/CMakeLists.txt`:
- add `render_loop.cpp frame_stats.cpp` to `jsrf_host_core`'s sources;
- add `rhi` to its `target_link_libraries(jsrf_host_core PUBLIC xkrnl xapi rhi)`.

In `host/boot.cpp`, replace "Step 11" (from `const auto entry = ...` to the end of `boot()`) with:

```cpp
    // Step 11: the window and the GPU device, on this (the main) thread, before any guest code runs, so a machine
    // without a usable GPU is refused at startup (spec M3a §4.5, plan ruling P4).
    xplat_window* window = xplat_window_create("JSRF", 640, 480, o.hidden_window ? 1 : 0);
    if (!window) return fail(std::string("window: ") + xplat_last_error());
    std::unique_ptr<rhi::Backend> backend = rhi::create_sdlgpu_backend(window, err);
    if (!backend) return fail("rhi: " + err);
    log::write(log::Level::Info, "rhi: SDL GPU device %s", backend->name());

    // Step 12: run the original entry point on an Xbox thread (spec §6.2 step 7). The tick thread and the timer/DPC
    // thread must run before any guest code reads KeTickCount or sets a timer.
    const auto entry = reinterpret_cast<xkrnl::EntryPoint>(uintptr_t(img.entry_point));
    rt.kernel().start_services();
    const uint64_t boot_start_ns = xplat_monotonic_ns();
    if (!rt.kernel().start_entry_thread(entry, img.stack_size, err)) return fail("entry thread: " + err);

    // Step 13: the render loop until the guest stops (spec M2 §3.1), the window is closed, --run-for elapses or the
    // renderer fails (spec M3a §4.5). Every way out ends the process with ExitProcess: guest threads may still run.
    FrameStats stats;
    RenderLoopHooks hooks;
    hooks.pump_events = [] { return xplat_pump_events() == 1; };
    hooks.poll_exit = [&rt] { return rt.kernel().wait_for_exit_for(0); };
    hooks.now_ns = [] { return xplat_monotonic_ns(); };
    hooks.frame_presented = [window, &stats](uint64_t frames, uint64_t now_ns) {
        if (frames % 60 == 0) {
            const std::string title = "JSRF - frame " + std::to_string(frames);
            xplat_window_set_title(window, title.c_str());
        }
        if (const std::optional<std::string> line = stats.on_frame(frames, now_ns))
            log::write(log::Level::Info, "%s", line->c_str());
    };
    const uint64_t deadline = o.run_for_seconds ? boot_start_ns + uint64_t(o.run_for_seconds) * 1'000'000'000 : 0;
    const LoopResult result = run_render_loop(*backend, rt.frames(), hooks, deadline);
    switch (result.end) {
        case LoopEnd::GuestStopped: runtime::end_process_after_guest_stop(result.reason);
        case LoopEnd::WindowClosed: runtime::end_process(0, "window closed");
        case LoopEnd::RunForElapsed: runtime::end_process(0, "run-for elapsed");
        case LoopEnd::BackendFailed: runtime::end_process(1, ("rhi: " + result.error).c_str());
    }
    runtime::end_process(1, "render loop ended for an unknown reason");
}
```

Add the includes `<xplat/xplat.h>`, `<rhi/rhi.h>`, `"render_loop.h"` and `"frame_stats.h"`. `boot()` now never returns normally, so the compiler may warn that not all paths return a value. Every `end_process*` is `[[noreturn]]`, which avoids that warning. If MSVC still warns (C4715), the final `end_process` call silences it. Keep it.

The window and backend must stay alive until the process ends. They are locals in `boot()`, which never returns, so that holds. Say so in a comment.

- [ ] **Step 7: Keep the integration tests headless, and document**

In `tests/integration/test_boot.cpp`, add ` --hidden-window` to every command line that runs `jsrf.exe` with `--xbe` (the frontier runs and the refusal test). The crash and exit probes do not take it.

In `README.md`:
- add `--hidden-window` and `--run-for <seconds>` to the options table;
- say that `jsrf.exe` opens a 640×480 window (closing it ends the program with exit code 0);
- add the `rhi: SDL GPU device <driver>` line to "What you'll see";
- add the exit-code note that code 1 can also mean no usable GPU (Direct3D 12 or Vulkan).

- [ ] **Step 8: Run everything**

1. Build both presets.
2. Run `--test-case="the SDL GPU backend*,the render loop*,FrameStats*,parse_cli reads --hidden-window*"`, then all tests.
3. Boot 5 times with a fresh `--userdata` and `--hidden-window`. The log shows `rhi: SDL GPU device direct3d12` (or `vulkan`), and the frontier is still the `Direct3D_CreateDevice` trap.
4. Boot once without `--hidden-window`. A black 640×480 window opens and closes when the trap ends the process.

- [ ] **Step 9: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/rhi host tests/rhi tests/host tests/integration/test_boot.cpp tests/CMakeLists.txt README.md
git -c user.email="jaylon@kobo.io" commit -m "SDL GPU backend and the main-thread render loop; --hidden-window, --run-for

The window and GPU device are created before the entry thread starts, so a
machine without Direct3D 12 or Vulkan is refused at startup (spec M3a §4.5).

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---
### Task 6: `xd3d8` foundations — Xbox structures, formats, vblank, the device, clear and swap

Spec §4.3 (device, back buffer, Clear, Swap, vblank), §4.6 (vblank source), M3a-D2, M3a-D4, M3a-D5; plan rulings P1, P2.

**Plan ruling P6:** `D3DDevice_Reset` (0x0018D040) is replaced, but only for the case where nothing changes: the same size, format and buffer count. The boot never calls it (the boot caller pushes 1 at 0x0015546A; notes §1). Anything else warns once and returns `D3DERR_INVALIDCALL`.

**Files:**
- Create:
  - `libs/xd3d8/CMakeLists.txt`
  - `libs/xd3d8/include/xd3d8/d3d_types.h`, `libs/xd3d8/include/xd3d8/xd3d8.h`
  - `libs/xd3d8/src/guest_ptr.h`
  - `libs/xd3d8/src/formats.h`, `libs/xd3d8/src/formats.cpp`
  - `libs/xd3d8/src/vblank.h`, `libs/xd3d8/src/vblank.cpp`
  - `libs/xd3d8/src/surfaces.h`, `libs/xd3d8/src/surfaces.cpp`
  - `libs/xd3d8/src/device.h`, `libs/xd3d8/src/device.cpp`
  - `libs/xd3d8/src/present.cpp`, `libs/xd3d8/src/replacements.cpp`
  - `tests/xd3d8/d3d_fixture.h`
  - `tests/xd3d8/test_types.cpp`, `tests/xd3d8/test_vblank.cpp`, `tests/xd3d8/test_device.cpp`, `tests/xd3d8/test_present.cpp`, `tests/xd3d8/test_replacements.cpp`
- Modify: `CMakeLists.txt` (root), `tests/CMakeLists.txt`, `host/CMakeLists.txt`, `host/boot.cpp`, `tests/golden/boot_frontier.txt`, `README.md`

**Interfaces:**
- Consumes:
  - Task 3: `rhi::FrameList`, `rhi::FrameQueue`, `rhi::ClearOp`.
  - Task 4: `xkrnl::log`, `xkrnl::warn_once`, `xkrnl::XdkReplacement`.
  - Kernel functions: `KeQueryInterruptTime`, `KeInitializeTimerEx`, `KeInitializeDpc`, `KeSetTimer`, `KeCancelTimer`, `KeRemoveQueueDpc`, `KeDelayExecutionThread`, `MmAllocateContiguousMemoryEx`, `MmFreeContiguousMemory`, `ExAllocatePool`, `ExFreePool` (`xkrnl/functions.h`).
- Produces (later tasks extend these files and tables):
  ```cpp
  namespace xd3d8 {
  // d3d_types.h: DWORD, UINT, INT, BOOL, HRESULT, D3DCOLOR; D3DResource, D3DPixelContainer, D3DSurface,
  //   D3DLOCKED_RECT, D3DLOCKED_BOX, D3DSURFACE_DESC, D3DTILE, D3DPRESENT_PARAMETERS, D3DVBLANKDATA,
  //   D3DRASTER_STATUS, D3DRECT, D3DGAMMARAMP, D3DVIEWPORT8, D3DMATRIX, D3DMATERIAL8, D3DLIGHT8; Common/Format/Size
  //   bit constants and decoders; HRESULT constants.
  struct Services { rhi::FrameQueue* frames = nullptr; };
  void set_services(const Services&);
  const std::vector<xkrnl::XdkReplacement>& replacements();
  namespace detail {
  struct Device;   Device* current_device();   Device& device();   void destroy_device();
  class FieldClock;   class VblankSource;
  D3DSurface* create_linear_surface(UINT width, UINT height, DWORD format_code, DWORD extra_common);
  void destroy_resource(D3DResource*);
  DWORD guest_address(const void*);   template <class T> T* guest_ptr(DWORD);
  FormatInfo format_info(DWORD code);
  }
  }
  ```

- [ ] **Step 1: Write the failing tests**

Create `tests/xd3d8/d3d_fixture.h`:

```cpp
#pragma once
// A kernel with its service threads running (timers and DPCs drive the vblank source), xd3d8 wired to a frame queue
// the test owns, and the device destroyed at the end so every test case starts without one.
#include <rhi/rhi.h>
#include <xd3d8/xd3d8.h>

#include "../xkrnl/kernel_fixture.h"
#include "device.h"

struct D3dFixture : KernelFixture {
    rhi::FrameQueue frames{2};

    explicit D3dFixture(xkrnl::HostHooks hooks = {}) : KernelFixture(hooks) {
        kernel->start_services();
        xd3d8::set_services(xd3d8::Services{&frames});
    }
    ~D3dFixture() {
        // Before the kernel goes: the device's vblank timer lives in the kernel's timer queue.
        xd3d8::detail::destroy_device();
        xd3d8::set_services(xd3d8::Services{});
    }
};

// The present parameters JSRF builds in FUN_00156AB0 (notes §B), the boot configuration.
inline xd3d8::D3DPRESENT_PARAMETERS jsrf_present_parameters() {
    xd3d8::D3DPRESENT_PARAMETERS p{};
    p.BackBufferWidth = 640;
    p.BackBufferHeight = 480;
    p.BackBufferFormat = 0x11;              // D3DFMT_LIN_R5G6B5
    p.BackBufferCount = 2;
    p.MultiSampleType = 0x11;               // D3DMULTISAMPLE_NONE
    p.SwapEffect = 3;
    p.EnableAutoDepthStencil = 1;
    p.AutoDepthStencilFormat = 0x2E;        // D3DFMT_LIN_D24S8
    p.FullScreen_PresentationInterval = 1;  // D3DPRESENT_INTERVAL_ONE
    return p;
}

// Calls Direct3D_CreateDevice the way 0x00156D14 does: (0, HAL, focus window 0, 0x40, &params, &device).
inline void create_jsrf_device() {
    xd3d8::D3DPRESENT_PARAMETERS p = jsrf_present_parameters();
    void* device = nullptr;
    REQUIRE(xd3d8::Direct3D_CreateDevice(0, 1, 0, 0x40, &p, &device) == xd3d8::kS_OK);
    REQUIRE(device != nullptr);
}
```

Create `tests/xd3d8/test_types.cpp`:

```cpp
// Xbox D3D structure layouts and header decoders (spec M3a §4.3; notes §B, §C, §E). The layouts are also
// static_asserted in d3d_types.h; these tests check the decoders against values D3D itself writes.
#include <doctest/doctest.h>
#include <xd3d8/d3d_types.h>

#include "formats.h"

using namespace xd3d8;

TEST_CASE("Common fields decode refcount, type and internal references") {
    const DWORD texture = 0x01040001;   // what D3D_CreateTexture writes (notes §C)
    CHECK(common_refcount(texture) == 1);
    CHECK(common_type(texture) == kCommonTypeTexture);
    CHECK((texture & kCommonD3DCreated) != 0);
    const DWORD surface_with_internal_ref = kCommonTypeSurface | kCommonInternalRefOne;
    CHECK(common_internal_refs(surface_with_internal_ref) == 1);
}

TEST_CASE("Format and Size decode the fields D3D's helpers read") {
    // A 256x256 swizzled A8R8G8B8 texture with 9 levels: code 6, dimension 2, levels 9, log2 sizes 8 and 8.
    const DWORD format = (8u << 24) | (8u << 20) | (9u << 16) | (0x06u << 8) | (2u << 4);
    CHECK(format_code(format) == 0x06);
    CHECK(format_dimension(format) == 2);
    CHECK(format_levels(format) == 9);
    CHECK(format_log2_width(format) == 8);
    CHECK(format_log2_height(format) == 8);
    CHECK_FALSE(format_is_cube(format));
    // A linear 640x480 surface with a 1280-byte pitch: Size = (w-1) | (h-1)<<12 | (pitch/64-1)<<24.
    const DWORD size = 639u | (479u << 12) | ((1280u / 64 - 1) << 24);
    CHECK(size_width(size) == 640);
    CHECK(size_height(size) == 480);
    CHECK(size_pitch(size) == 1280);
}

TEST_CASE("format_info follows D3D's per-format table at 0x0019A058") {
    using detail::format_info;
    CHECK(format_info(0x06).bits_per_pixel == 32);   // A8R8G8B8
    CHECK(format_info(0x06).swizzled);
    CHECK(format_info(0x06).renderable);
    CHECK(format_info(0x11).bits_per_pixel == 16);   // LIN_R5G6B5
    CHECK(format_info(0x11).linear);
    CHECK(format_info(0x0C).bits_per_pixel == 4);    // DXT1: neither swizzled nor linear
    CHECK_FALSE(format_info(0x0C).swizzled);
    CHECK_FALSE(format_info(0x0C).linear);
    CHECK(format_info(0x2E).depth);                  // LIN_D24S8
    CHECK(format_info(0x2E).bits_per_pixel == 32);
    CHECK(format_info(0x30).bits_per_pixel == 16);   // LIN_D16
    CHECK_FALSE(format_info(0x0D).known);            // 0 in the table
    CHECK_FALSE(format_info(0x65).known);            // past the table's end
}
```

Create `tests/xd3d8/test_vblank.cpp`:

```cpp
// The vblank source (spec M3a §4.6): a 59.94 Hz field clock, a DPC that runs the guest's vblank callback, and waits
// for the next field.
#include <doctest/doctest.h>
#include <xkrnl/functions.h>

#include <atomic>

#include "d3d_fixture.h"
#include "vblank.h"

using xd3d8::detail::FieldClock;

TEST_CASE("FieldClock: 60 fields take exactly 1.001 s, and next_field_start is always in the future") {
    FieldClock c(1'000);
    CHECK(c.field_start(0) == 1'000);
    CHECK(c.field_start(60) == 1'000 + 10'010'000);   // 60 fields at 59.94 Hz = 1.001 s, in 100 ns units
    CHECK(c.field_start(1) == 1'000 + 166'833);        // 10,010,000 / 60 = 166,833.33..., rounded down
    CHECK(c.field_at(999) == 0);                       // before t0 counts as field 0
    CHECK(c.field_at(1'000 + 166'833) == 1);
    for (uint64_t t = 1'000; t < 1'000 + 10'010'000; t += 7'919) {
        const uint64_t next = c.next_field_start(t);
        CHECK(next > t);
        CHECK(next - t <= 166'834);
        CHECK(c.field_at(next) == c.field_at(t) + 1);
    }
}

namespace {

std::atomic<int> g_callbacks{0};
std::atomic<uint32_t> g_last_vblank{0};

void XCDECL count_vblank(xd3d8::D3DVBLANKDATA* data) {
    g_last_vblank = data->VBlank;
    ++g_callbacks;
}

}  // namespace

TEST_CASE("the vblank source calls the guest callback about 60 times a second, with the field count") {
    D3dFixture f;
    g_callbacks = 0;
    xd3d8::detail::VblankSource v;
    v.set_callback(&count_vblank);
    v.start();
    xkrnl::LARGE_INTEGER half_second;
    half_second.QuadPart = -5'000'000;
    xkrnl::KeDelayExecutionThread(xkrnl::kKernelMode, xkrnl::FALSE, &half_second);
    v.stop();
    const int n = g_callbacks;
    CHECK(n >= 25);   // 29.97 expected; the margins absorb timer-thread scheduling on a loaded machine
    CHECK(n <= 32);
    CHECK(g_last_vblank == uint32_t(n));
    const int after_stop = g_callbacks;
    xkrnl::KeDelayExecutionThread(xkrnl::kKernelMode, xkrnl::FALSE, &half_second);
    CHECK(g_callbacks == after_stop);   // stop() really stops the DPC
}

TEST_CASE("wait_for_next_field returns at the start of the next field") {
    D3dFixture f;
    xd3d8::detail::VblankSource v;
    v.start();
    for (int i = 0; i < 5; ++i) {
        const uint64_t before = xkrnl::KeQueryInterruptTime();
        const uint64_t expected = v.clock().next_field_start(before);
        v.wait_for_next_field();
        const uint64_t after = xkrnl::KeQueryInterruptTime();
        CHECK(after >= expected);
        CHECK(after - before <= 166'834 + 50'000);   // at most one field plus 5 ms of wake-up latency
    }
    v.stop();
}

TEST_CASE("raster status reports InVBlank for line 0 and lines past the active 480") {
    FieldClock c(0);
    using xd3d8::detail::raster_status_at;
    // 525 lines per field at 480p: line = phase * 525. Phase 0 is line 0, which is in vblank.
    CHECK(raster_status_at(c, 0).InVBlank == 1);
    CHECK(raster_status_at(c, 0).ScanLine == 0);
    const uint64_t line_100 = 166'833 * 100 / 525 + 1;
    CHECK(raster_status_at(c, line_100).InVBlank == 0);
    CHECK(raster_status_at(c, line_100).ScanLine == 100);
    const uint64_t line_500 = 166'833 * 500 / 525 + 1;
    CHECK(raster_status_at(c, line_500).InVBlank == 1);
    CHECK(raster_status_at(c, line_500).ScanLine == 0);
}
```

Create `tests/xd3d8/test_device.cpp`:

```cpp
// Direct3D_CreateDevice and the device's surfaces (spec M3a §4.3; notes §B, §1 rows 0x0018D620, 0x0018DA70).
#include <doctest/doctest.h>

#include "d3d_fixture.h"

using namespace xd3d8;

TEST_CASE("CreateDevice makes a front buffer, two back buffers and a depth surface of the requested formats") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    CHECK(count_log_lines_starting_with("d3d: CreateDevice 640x480, 2 back buffers, interval ONE") == 1);

    D3DSurface* back = nullptr;
    REQUIRE(D3DDevice_GetBackBuffer(0, 0, &back) == kS_OK);
    REQUIRE(back);
    CHECK(common_type(back->Common) == kCommonTypeSurface);
    CHECK(format_code(back->Format) == 0x11);
    CHECK(size_width(back->Size) == 640);
    CHECK(size_height(back->Size) == 480);
    CHECK(size_pitch(back->Size) == 1280);   // 640 * 2 bytes, already a multiple of 64
    CHECK(back->Data != 0);
    CHECK(common_refcount(back->Common) == 1);   // GetBackBuffer AddRefs

    D3DSurface* front = nullptr;
    D3DSurface* second = nullptr;
    REQUIRE(D3DDevice_GetBackBuffer(-1, 0, &front) == kS_OK);
    REQUIRE(D3DDevice_GetBackBuffer(1, 0, &second) == kS_OK);
    CHECK(front != back);
    CHECK(second != back);
    CHECK(second != front);

    D3DSurface* depth = nullptr;
    REQUIRE(D3DDevice_GetDepthStencilSurface(&depth) == kS_OK);
    CHECK(format_code(depth->Format) == 0x2E);
    CHECK(size_pitch(depth->Size) == 2560);
}

TEST_CASE("the game's GetBackBuffer + Release pattern never destroys the device's surfaces") {
    D3dFixture f;
    create_jsrf_device();
    // 0x00156D33-0x00156D4C: GetBackBuffer then Release at once, keeping the pointer without a reference.
    D3DSurface* back = nullptr;
    D3DDevice_GetBackBuffer(0, 0, &back);
    const DWORD data = back->Data;
    CHECK(D3DResource_Release(reinterpret_cast<D3DResource*>(back)) == 0);
    CHECK(back->Data == data);   // still alive: the device holds an internal reference
    D3DSurface* again = nullptr;
    D3DDevice_GetBackBuffer(0, 0, &again);
    CHECK(again == back);
    CHECK(common_refcount(again->Common) == 1);
}

TEST_CASE("D3DDevice_AddRef and Release count the device's references") {
    D3dFixture f;
    create_jsrf_device();
    CHECK(D3DDevice_AddRef() == 2);   // CreateDevice hands out the first reference
    CHECK(D3DDevice_Release() == 1);
    CHECK(D3DDevice_Release() == 0);
    CHECK(D3DDevice_Release() == 0);   // the game's teardown loop (0x00155020) stops at 0; it must not wrap
}

TEST_CASE("Reset with the same parameters succeeds; a different size is refused") {
    D3dFixture f;
    create_jsrf_device();
    D3DPRESENT_PARAMETERS same = jsrf_present_parameters();
    CHECK(D3DDevice_Reset(&same) == kS_OK);
    D3DPRESENT_PARAMETERS bigger = jsrf_present_parameters();
    bigger.BackBufferWidth = 1280;
    CHECK(D3DDevice_Reset(&bigger) == kInvalidCall);
}

TEST_CASE("D3DResource_Release destroys a created surface at its last reference") {
    D3dFixture f;
    D3DSurface* s = detail::create_linear_surface(16, 16, 0x12, 0);   // LIN_A8R8G8B8, no internal reference
    s->Common += 1;   // one reference, as a Create* function hands out
    void* data = detail::guest_ptr<void>(s->Data);
    CHECK(xkrnl::MmQueryAllocationSize(data) > 0);
    CHECK(D3DResource_Release(reinterpret_cast<D3DResource*>(s)) == 0);
    // Destroyed: its contiguous memory went back to the kernel, which no longer knows the address.
    CHECK(xkrnl::MmQueryAllocationSize(data) == 0);
}
```

The last check assumes the kernel's page allocator reports 0 for an address it no longer tracks (`MmQueryAllocationSize` → `pages.size_of` in `libs/xkrnl/src/mm.cpp`). Read `size_of` first. If it does something else for unknown addresses (warns, aborts), use what `tests/xkrnl/test_memory.cpp` uses to check that a contiguous block was freed. Add `#include <xkrnl/functions.h>` and `#include "guest_ptr.h"` to the test.

Create `tests/xd3d8/test_present.cpp`:

```cpp
// Clear and Swap: what reaches the render thread (spec M3a §4.3, M3a-D2).
#include <doctest/doctest.h>
#include <xkrnl/functions.h>

#include "d3d_fixture.h"

using namespace xd3d8;

TEST_CASE("Clear on the back buffer becomes the frame's ClearOp, and Swap hands the frame over") {
    D3dFixture f;
    create_jsrf_device();
    // 0x0014D06E: Clear(0, NULL, 0xF1 = TARGET|ZBUFFER, color, 1.0f, 0).
    D3DDevice_Clear(0, nullptr, 0xF1, 0xFF336699, 1.0f, 0);
    CHECK(D3DDevice_Swap(0) == 1);
    rhi::FrameList frame;
    REQUIRE(f.frames.pop_wait(frame, 0));
    CHECK(rhi::validate(frame).empty());
    REQUIRE(frame.pass_count() == 1);
    const rhi::ClearOp& clear = frame.pass_clear(0);
    CHECK(clear.color);
    CHECK(clear.rgba[0] == doctest::Approx(0x33 / 255.0f));
    CHECK(clear.rgba[1] == doctest::Approx(0x66 / 255.0f));
    CHECK(clear.rgba[2] == doctest::Approx(0x99 / 255.0f));
    CHECK(clear.rgba[3] == doctest::Approx(1.0f));
    CHECK(clear.depth);
    CHECK(clear.z == 1.0f);
    CHECK_FALSE(clear.stencil);
    CHECK(frame.frame_number() == 1);
}

TEST_CASE("a frame without a Clear presents with no colour clear") {
    D3dFixture f;
    create_jsrf_device();
    D3DDevice_Swap(0);
    rhi::FrameList frame;
    REQUIRE(f.frames.pop_wait(frame, 0));
    CHECK_FALSE(frame.pass_clear(0).color);
}

TEST_CASE("Swap with interval ONE blocks until the next field") {
    D3dFixture f;
    create_jsrf_device();
    D3DDevice_Swap(0);   // align to a field boundary first
    const uint64_t before = xkrnl::KeQueryInterruptTime();
    D3DDevice_Swap(0);
    const uint64_t after = xkrnl::KeQueryInterruptTime();
    CHECK(after - before >= 150'000);   // about one 16.68 ms field
    CHECK(after - before <= 250'000);
}

TEST_CASE("Swap drops the oldest frame when the render thread falls behind") {
    D3dFixture f;
    create_jsrf_device();
    for (int i = 0; i < 4; ++i) D3DDevice_Swap(0);
    CHECK(f.frames.dropped() == 2);
}

TEST_CASE("the raster-status replacement and BlockUntilVerticalBlank follow the device's field clock") {
    D3dFixture f;
    create_jsrf_device();
    D3DRASTER_STATUS st{};
    CHECK(d3d__FUN_0018D660(&st) == kS_OK);
    CHECK((st.InVBlank == 0 || st.InVBlank == 1));
    const uint64_t before = xkrnl::KeQueryInterruptTime();
    D3DDevice_BlockUntilVerticalBlank();
    D3DDevice_BlockUntilVerticalBlank();
    const uint64_t after = xkrnl::KeQueryInterruptTime();
    CHECK(after - before >= 166'833);   // two waits cover at least one whole field
}

namespace {
std::atomic<int> g_game_vblanks{0};
void XCDECL game_vblank(D3DVBLANKDATA*) { ++g_game_vblanks; }   // like 0x0015F9D0: INC [0x265174]; RET
}  // namespace

TEST_CASE("SetVerticalBlankCallback installs and removes the guest callback") {
    D3dFixture f;
    create_jsrf_device();
    g_game_vblanks = 0;
    D3DDevice_SetVerticalBlankCallback(&game_vblank);
    xkrnl::LARGE_INTEGER t;
    t.QuadPart = -1'000'000;   // 100 ms
    xkrnl::KeDelayExecutionThread(xkrnl::kKernelMode, xkrnl::FALSE, &t);
    CHECK(g_game_vblanks >= 4);
    D3DDevice_SetVerticalBlankCallback(nullptr);   // FUN_0015F9E0(-1) passes 0
    const int stopped = g_game_vblanks;
    xkrnl::KeDelayExecutionThread(xkrnl::kKernelMode, xkrnl::FALSE, &t);
    CHECK(g_game_vblanks == stopped);
}
```

Create `tests/xd3d8/test_replacements.cpp`:

```cpp
// The xd3d8 registration table: each row's name, function and convention, exactly (the pattern of test_xpp.cpp).
// A swapped name/function pair would corrupt the guest's stack; this test catches it.
#include <doctest/doctest.h>
#include <xd3d8/xd3d8.h>

#include <map>
#include <string>

namespace {

struct Expected {
    const void* function;
    xkrnl::CallConv conv;
};

template <typename F>
Expected stdcall_row(F* f) {
    return Expected{reinterpret_cast<const void*>(f), xkrnl::CallConv::Stdcall};
}

}  // namespace

TEST_CASE("xd3d8::replacements lists every replacement with its exact function and convention") {
    using namespace xd3d8;
    const std::map<std::string, Expected> expected = {
        {"Direct3D_CreateDevice", stdcall_row(&Direct3D_CreateDevice)},
        {"D3DDevice_AddRef", stdcall_row(&D3DDevice_AddRef)},
        {"D3DDevice_Release", stdcall_row(&D3DDevice_Release)},
        {"D3DDevice_Reset", stdcall_row(&D3DDevice_Reset)},
        {"D3DDevice_GetBackBuffer", stdcall_row(&D3DDevice_GetBackBuffer)},
        {"D3DDevice_GetDepthStencilSurface", stdcall_row(&D3DDevice_GetDepthStencilSurface)},
        {"D3DResource_Release", stdcall_row(&D3DResource_Release)},
        {"D3DDevice_Clear", stdcall_row(&D3DDevice_Clear)},
        {"D3DDevice_Swap", stdcall_row(&D3DDevice_Swap)},
        {"D3DDevice_SetVerticalBlankCallback", stdcall_row(&D3DDevice_SetVerticalBlankCallback)},
        {"D3DDevice_BlockUntilVerticalBlank", stdcall_row(&D3DDevice_BlockUntilVerticalBlank)},
        {"d3d__FUN_0018D660", stdcall_row(&d3d__FUN_0018D660)},
    };
    const auto& table = replacements();
    CHECK(table.size() == expected.size());
    for (const xkrnl::XdkReplacement& row : table) {
        INFO(row.name);
        const auto it = expected.find(row.name);
        REQUIRE(it != expected.end());
        CHECK(row.function == it->second.function);
        CHECK(row.conv == it->second.conv);
    }
}
```

Tasks 7–9 add their rows to this `expected` map. The size check makes a missing or extra row fail.

In `tests/CMakeLists.txt`, add:

```cmake
# xd3d8 tests look at internal state (libs/xd3d8/src) the way the kernel tests do.
target_sources(jsrf_tests PRIVATE xd3d8/test_types.cpp xd3d8/test_vblank.cpp xd3d8/test_device.cpp
  xd3d8/test_present.cpp xd3d8/test_replacements.cpp)
target_link_libraries(jsrf_tests PRIVATE xd3d8)
target_include_directories(jsrf_tests PRIVATE ${CMAKE_SOURCE_DIR}/libs/xd3d8/src)
```

In the root `CMakeLists.txt`, after `add_subdirectory(libs/rhi)`, add `add_subdirectory(libs/xd3d8)`.

- [ ] **Step 2: Run the build to see it fail**

Build `win-x64-debug` with `-NoTest`.
Expected: the configure step fails because `libs/xd3d8` does not exist.

- [ ] **Step 3: The Xbox structures**

Create `libs/xd3d8/include/xd3d8/d3d_types.h`:

```cpp
#pragma once
// Xbox D3D8 structures (XDK 4134) in the exact layouts the game and XGRAPHC read and write (spec M3a §4.3, M3a-D5).
// Facts: docs/superpowers/notes/2026-10-02-m3a-surface.md §B (present parameters), §C (resource headers), §E (tiles),
// §2.3 (locked rects and surface descriptions). Fields that hold guest pointers are DWORDs: the guest is 32-bit, and
// every address the kernel hands out is below 2 GB (spec M2 §4.4), so the layout is the same on x64 test builds.
#include <xkrnl/callconv.h>

#include <cstddef>
#include <cstdint>

namespace xd3d8 {

using DWORD = uint32_t;
using UINT = uint32_t;
using INT = int32_t;
using LONG = int32_t;
using BOOL = int32_t;
using HRESULT = int32_t;
using D3DCOLOR = uint32_t;   // 0xAARRGGBB

constexpr HRESULT kS_OK = 0;
constexpr HRESULT kInvalidCall = int32_t(0x8876086C);    // D3DERR_INVALIDCALL
constexpr HRESULT kNotFound = int32_t(0x88760866);       // D3DERR_NOTFOUND, GetDepthStencilSurface (0x0018DA70)
constexpr HRESULT kOutOfMemory = int32_t(0x8007000E);    // E_OUTOFMEMORY
constexpr HRESULT kFail = int32_t(0x80004005);           // E_FAIL

// ---- D3DResource.Common (notes §C: D3DResource_AddRef 0x00192950, Release 0x00192990, GetType 0x00192790) ----
constexpr DWORD kCommonRefCountMask = 0x0000FFFF;      // bits 0-15: the game's references
constexpr DWORD kCommonTypeMask = 0x00070000;          // bits 16-18: the kind of resource
constexpr DWORD kCommonTypeVertexBuffer = 0x00000000;
constexpr DWORD kCommonTypeIndexBuffer = 0x00010000;
constexpr DWORD kCommonTypePushBuffer = 0x00020000;
constexpr DWORD kCommonTypePalette = 0x00030000;
constexpr DWORD kCommonTypeTexture = 0x00040000;
constexpr DWORD kCommonTypeSurface = 0x00050000;
constexpr DWORD kCommonInternalRefMask = 0x00780000;   // bits 19-22: references D3D itself holds (SetTexture, ...)
constexpr DWORD kCommonInternalRefOne = 0x00080000;
constexpr DWORD kCommonD3DCreated = 0x01000000;        // set in headers D3D creates (texture 0x01040001)
constexpr DWORD kCommonSurfaceOwnsMemory = 0x80000000; // CreateImageSurface writes 0x81050001

constexpr DWORD common_refcount(DWORD c) { return c & kCommonRefCountMask; }
constexpr DWORD common_type(DWORD c) { return c & kCommonTypeMask; }
constexpr DWORD common_internal_refs(DWORD c) { return (c & kCommonInternalRefMask) >> 19; }

// ---- D3DPixelContainer.Format (notes §C: helpers 0x00193010, 0x00192E00) ----
constexpr DWORD format_is_cube(DWORD f) { return (f >> 2) & 1; }        // bit 2
constexpr DWORD format_dimension(DWORD f) { return (f >> 4) & 0xF; }     // bits 4-7: 2 = 2D, 3 = 3D
constexpr DWORD format_code(DWORD f) { return (f >> 8) & 0xFF; }         // bits 8-15: the D3DFORMAT code
constexpr DWORD format_levels(DWORD f) { return (f >> 16) & 0xF; }       // bits 16-19: mip levels
constexpr DWORD format_log2_width(DWORD f) { return (f >> 20) & 0xF; }   // bits 20-23
constexpr DWORD format_log2_height(DWORD f) { return (f >> 24) & 0xF; }  // bits 24-27
constexpr DWORD format_log2_depth(DWORD f) { return (f >> 28) & 0xF; }   // bits 28-31
constexpr DWORD make_format(DWORD code, DWORD dimension, DWORD levels, DWORD log2_w, DWORD log2_h, DWORD log2_d) {
    return (log2_d << 28) | (log2_h << 24) | (log2_w << 20) | (levels << 16) | (code << 8) | (dimension << 4);
}

// ---- D3DPixelContainer.Size: non-zero only for linear surfaces (notes §C) ----
constexpr DWORD size_width(DWORD s) { return (s & 0xFFF) + 1; }
constexpr DWORD size_height(DWORD s) { return ((s >> 12) & 0xFFF) + 1; }
constexpr DWORD size_pitch(DWORD s) { return ((s >> 24) + 1) << 6; }   // bits 24-31: pitch / 64 - 1
constexpr DWORD make_size(DWORD width, DWORD height, DWORD pitch) {
    return (width - 1) | ((height - 1) << 12) | ((pitch / 64 - 1) << 24);
}

// D3DRESOURCETYPE (what D3DResource_GetType 0x00192790 returns).
enum : DWORD {
    kTypeSurface = 1, kTypeVolume = 2, kTypeTexture = 3, kTypeVolumeTexture = 4, kTypeCubeTexture = 5,
    kTypeVertexBuffer = 6, kTypeIndexBuffer = 7,
};

constexpr DWORD kMultisampleNone = 0x11;            // D3DMULTISAMPLE_NONE
constexpr DWORD kPresentIntervalOne = 1;            // D3DPRESENT_INTERVAL_ONE
constexpr DWORD kPresentIntervalImmediate = 0x80000000;
constexpr DWORD kClearTarget = 0xF0;                // D3DCLEAR_TARGET: the four channel bits
constexpr DWORD kClearZBuffer = 0x01;
constexpr DWORD kClearStencil = 0x02;

struct D3DResource {
    DWORD Common;
    DWORD Data;   // the memory's address (xd3d8 keeps full pointers; spec M3a §4.3, notes §A)
    DWORD Lock;
};
static_assert(sizeof(D3DResource) == 0xC);

struct D3DPixelContainer {
    DWORD Common;
    DWORD Data;
    DWORD Lock;
    DWORD Format;
    DWORD Size;
};
static_assert(sizeof(D3DPixelContainer) == 0x14);
static_assert(offsetof(D3DPixelContainer, Format) == 0xC && offsetof(D3DPixelContainer, Size) == 0x10);

using D3DBaseTexture = D3DPixelContainer;
using D3DTexture = D3DPixelContainer;
using D3DVolumeTexture = D3DPixelContainer;
using D3DCubeTexture = D3DPixelContainer;
using D3DVertexBuffer = D3DResource;
using D3DIndexBuffer = D3DResource;

struct D3DSurface {
    DWORD Common;
    DWORD Data;
    DWORD Lock;
    DWORD Format;
    DWORD Size;
    DWORD Parent;   // D3DBaseTexture*: the texture a surface level belongs to, or 0
};
static_assert(sizeof(D3DSurface) == 0x18 && offsetof(D3DSurface, Parent) == 0x14);

struct D3DLOCKED_RECT {   // Lock2DSurface 0x00193240: [out] = Pitch, [out+4] = pBits
    INT Pitch;
    DWORD pBits;
};
static_assert(sizeof(D3DLOCKED_RECT) == 8);

struct D3DLOCKED_BOX {    // Lock3DSurface 0x001932E0: three stores
    INT RowPitch;
    INT SlicePitch;
    DWORD pBits;
};
static_assert(sizeof(D3DLOCKED_BOX) == 0xC && offsetof(D3DLOCKED_BOX, pBits) == 8);

struct D3DSURFACE_DESC {  // Get2DSurfaceDesc 0x00192F50
    DWORD Format;           // the format code
    DWORD Type;             // D3DRESOURCETYPE
    DWORD Usage;            // 1 renderable, 2 depth/stencil, else 0
    UINT Size;              // bytes of the level
    DWORD MultiSampleType;
    UINT Width;
    UINT Height;
};
static_assert(sizeof(D3DSURFACE_DESC) == 0x1C && offsetof(D3DSURFACE_DESC, Width) == 0x14);

struct D3DTILE {          // notes §E: 6 dwords
    DWORD Flags;
    DWORD pMemory;
    DWORD Size;
    DWORD Pitch;
    DWORD ZStartTag;
    DWORD ZOffset;
};
static_assert(sizeof(D3DTILE) == 0x18);

struct D3DPRESENT_PARAMETERS {   // notes §B: built by FUN_00156AB0, 0x44 bytes
    UINT BackBufferWidth;
    UINT BackBufferHeight;
    DWORD BackBufferFormat;
    UINT BackBufferCount;
    DWORD MultiSampleType;
    DWORD SwapEffect;
    DWORD hDeviceWindow;
    BOOL Windowed;
    BOOL EnableAutoDepthStencil;
    DWORD AutoDepthStencilFormat;
    DWORD Flags;
    UINT FullScreen_RefreshRateInHz;
    UINT FullScreen_PresentationInterval;
    DWORD BufferSurfaces[3];
    DWORD DepthStencilSurface;
};
static_assert(sizeof(D3DPRESENT_PARAMETERS) == 0x44);
static_assert(offsetof(D3DPRESENT_PARAMETERS, AutoDepthStencilFormat) == 0x24);
static_assert(offsetof(D3DPRESENT_PARAMETERS, FullScreen_PresentationInterval) == 0x30);

struct D3DVBLANKDATA {   // the vblank callback's argument (notes §2.4)
    DWORD VBlank;
    DWORD Swap;
    DWORD Flags;
};
static_assert(sizeof(D3DVBLANKDATA) == 0xC);
using D3DVBLANKCALLBACK = void(XCDECL*)(D3DVBLANKDATA*);   // 0x0015F9D0 ends in a plain RET: cdecl

struct D3DRASTER_STATUS {   // FUN_0018D660 writes {InVBlank@0, ScanLine@4}
    BOOL InVBlank;
    UINT ScanLine;
};
static_assert(sizeof(D3DRASTER_STATUS) == 8);

struct D3DRECT {
    LONG x1, y1, x2, y2;
};
static_assert(sizeof(D3DRECT) == 0x10);

struct D3DGAMMARAMP {
    uint8_t red[256];
    uint8_t green[256];
    uint8_t blue[256];
};
static_assert(sizeof(D3DGAMMARAMP) == 768);

struct D3DVIEWPORT8 {
    DWORD X, Y, Width, Height;
    float MinZ, MaxZ;
};
static_assert(sizeof(D3DVIEWPORT8) == 0x18);

struct D3DMATRIX {
    float m[4][4];
};
static_assert(sizeof(D3DMATRIX) == 0x40);

struct D3DCOLORVALUE {
    float r, g, b, a;
};

struct D3DMATERIAL8 {   // SetMaterial copies 0x44 bytes (0x0018CDA0)
    D3DCOLORVALUE Diffuse, Ambient, Specular, Emissive;
    float Power;
};
static_assert(sizeof(D3DMATERIAL8) == 0x44);

struct D3DVECTOR {
    float x, y, z;
};

struct D3DLIGHT8 {
    DWORD Type;
    D3DCOLORVALUE Diffuse, Specular, Ambient;
    D3DVECTOR Position, Direction;
    float Range, Falloff, Attenuation0, Attenuation1, Attenuation2, Theta, Phi;
};
static_assert(sizeof(D3DLIGHT8) == 0x68);

}  // namespace xd3d8
```

Create `libs/xd3d8/src/guest_ptr.h`:

```cpp
#pragma once
// Converting between host pointers and the 32-bit addresses Xbox structures hold. Every pointer xd3d8 stores in a
// guest-visible field comes from the kernel (low pool or contiguous memory), which is below 2 GB (spec M2 §4.4), so
// the address always fits; anything else is a bug and stops the process.
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

inline DWORD guest_address(const void* p) {
    const auto value = reinterpret_cast<uintptr_t>(p);
    if (value >= 0x80000000u) {
        std::fprintf(stderr, "xd3d8: pointer %p is not a guest address (must be below 2 GB)\n", p);
        std::abort();
    }
    return DWORD(value);
}

template <typename T>
T* guest_ptr(DWORD address) {
    return reinterpret_cast<T*>(uintptr_t(address));
}

}  // namespace xd3d8::detail
```

- [ ] **Step 4: Formats**

Create `libs/xd3d8/src/formats.h`:

```cpp
#pragma once
// Per-format facts, copied from D3D's own table at 0x0019A058: one byte per format code 0x00-0x41 (Ghidra,
// default.xbe). Bits 2-5 are the bits per pixel, bit 6 marks depth/stencil formats, bit 7 renderable formats, bit 0
// swizzled and bit 1 linear layouts; the DXT formats have neither layout bit (notes §C, §2.3).
#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

struct FormatInfo {
    bool known = false;   // false for codes the table has 0 for, and for codes past its end
    DWORD bits_per_pixel = 0;
    bool swizzled = false;
    bool linear = false;
    bool depth = false;
    bool renderable = false;
};

FormatInfo format_info(DWORD code);

// The DXT codes: 0x0C DXT1 (4 bits per pixel), 0x0E DXT2/3 and 0x0F DXT4/5 (8 bits per pixel), stored in 4x4 blocks.
bool is_dxt(DWORD code);

}  // namespace xd3d8::detail
```

Create `libs/xd3d8/src/formats.cpp`:

```cpp
#include "formats.h"

namespace xd3d8::detail {
namespace {

// D3D's format table, 0x0019A058-0x0019A099 (66 bytes, read with mcp__ghidra__read_memory).
constexpr uint8_t kFormatTable[0x42] = {
    0x09, 0x09, 0x11, 0x91, 0x11, 0x91, 0xA1, 0xA1, 0x00, 0x00, 0x00, 0x09, 0x04, 0x00, 0x08, 0x08,   // 0x00
    0x12, 0x92, 0xA2, 0x8A, 0x00, 0x00, 0x12, 0x92, 0x00, 0x09, 0x11, 0x0A, 0x92, 0x12, 0xA2, 0x0A,   // 0x10
    0x12, 0x00, 0x00, 0x00, 0x10, 0x10, 0x00, 0x11, 0x11, 0x11, 0x61, 0x61, 0x51, 0x51, 0x62, 0x62,   // 0x20
    0x52, 0x52, 0x11, 0x21, 0x00, 0x12, 0x00, 0x12, 0x11, 0x11, 0x21, 0x21, 0x21, 0x12, 0x12, 0x22,   // 0x30
    0x22, 0x22,                                                                                       // 0x40
};

}  // namespace

FormatInfo format_info(DWORD code) {
    FormatInfo info;
    if (code >= sizeof kFormatTable || kFormatTable[code] == 0) return info;
    const uint8_t b = kFormatTable[code];
    info.known = true;
    info.bits_per_pixel = b & 0x3C;
    info.swizzled = (b & 0x01) != 0;
    info.linear = (b & 0x02) != 0;
    info.depth = (b & 0x40) != 0;
    info.renderable = (b & 0x80) != 0;
    return info;
}

bool is_dxt(DWORD code) {
    return code == 0x0C || code == 0x0E || code == 0x0F;
}

}  // namespace xd3d8::detail
```

Before committing, re-read 0x0019A058 (66 bytes) with `mcp__ghidra__read_memory` and compare it byte by byte with `kFormatTable`.

- [ ] **Step 5: The vblank source**

Create `libs/xd3d8/src/vblank.h`:

```cpp
#pragma once
// The vblank source (spec M3a §4.6): a 59.94 Hz field clock on kernel interrupt time, a KTIMER + KDPC that run the
// guest's vblank callback once per field on the kernel's timer/DPC thread, and waits until the next field starts.
#include <xkrnl/xbox_types.h>

#include <atomic>
#include <cstdint>

#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

// Field n starts at t0 + n * 10,010,000 / 60 (100 ns units): 60 fields take 1.001 s, which is 59.94 Hz (NTSC). The
// product is computed before dividing, so the rounding of one field never adds up over many.
class FieldClock {
public:
    static constexpr uint64_t kTicksPer60Fields = 10'010'000;   // 1.001 s in 100 ns units
    explicit FieldClock(uint64_t t0 = 0) : t0_(t0) {}
    uint64_t t0() const { return t0_; }
    uint64_t field_start(uint64_t n) const { return t0_ + n * kTicksPer60Fields / 60; }
    // The field that contains time t (0 before t0).
    uint64_t field_at(uint64_t t) const { return t < t0_ ? 0 : (t - t0_) * 60 / kTicksPer60Fields; }
    // The start of the first field that begins strictly after t.
    uint64_t next_field_start(uint64_t t) const;

private:
    uint64_t t0_;
};

// The scan position at time t, as D3D's raster-status function reports it (FUN_0018D660, notes §1 row 0x0018D660):
// 525 lines per field at 480p, line = phase * 525; InVBlank with ScanLine 0 for line 0 and lines from 480 on.
D3DRASTER_STATUS raster_status_at(const FieldClock& clock, uint64_t t);

class VblankSource {
public:
    VblankSource() = default;
    VblankSource(const VblankSource&) = delete;
    VblankSource& operator=(const VblankSource&) = delete;

    // Starts the field clock at the current interrupt time and arms the timer for field 1.
    void start();
    // Cancels the timer and waits for a DPC that is already running to finish. Safe to call when not started.
    void stop();
    void set_callback(D3DVBLANKCALLBACK callback) { callback_ = callback; }
    void note_swap() { ++swaps_; }

    const FieldClock& clock() const { return clock_; }
    uint32_t fields() const { return fields_; }
    // Blocks the calling guest thread until the next field starts (KeDelayExecutionThread, kernel mode, not alertable).
    void wait_for_next_field() const;

private:
    static void XBOXAPI on_dpc(xkrnl::KDPC* dpc, xkrnl::PVOID context, xkrnl::PVOID, xkrnl::PVOID);
    void arm_next();

    FieldClock clock_;
    xkrnl::KTIMER timer_{};
    xkrnl::KDPC dpc_{};
    std::atomic<bool> running_{false};
    std::atomic<bool> in_dpc_{false};
    std::atomic<D3DVBLANKCALLBACK> callback_{nullptr};
    std::atomic<uint32_t> fields_{0};
    std::atomic<uint32_t> swaps_{0};
};

}  // namespace xd3d8::detail
```

Create `libs/xd3d8/src/vblank.cpp`:

```cpp
#include "vblank.h"

#include <xkrnl/functions.h>

namespace xd3d8::detail {
namespace {

constexpr uint64_t kLinesPerField = 525;   // 480p: 525 lines per frame, one field per frame
constexpr uint64_t kActiveLines = 480;

// A relative due time (negative 100 ns count) from now until `target`, at least 1 tick.
xkrnl::LARGE_INTEGER relative_until(uint64_t target, uint64_t now) {
    xkrnl::LARGE_INTEGER due;
    due.QuadPart = -int64_t(target > now ? target - now : 1);
    return due;
}

}  // namespace

uint64_t FieldClock::next_field_start(uint64_t t) const {
    uint64_t n = field_at(t) + 1;
    // field_start rounds down, so a start can land exactly on t; move on until it is strictly later.
    while (field_start(n) <= t) ++n;
    return field_start(n);
}

D3DRASTER_STATUS raster_status_at(const FieldClock& clock, uint64_t t) {
    const uint64_t field = clock.field_at(t);
    const uint64_t start = clock.field_start(field);
    const uint64_t length = clock.field_start(field + 1) - start;
    const uint64_t line = (t - start) * kLinesPerField / length;
    D3DRASTER_STATUS st{};
    if (line == 0 || line >= kActiveLines) {
        st.InVBlank = 1;
        st.ScanLine = 0;
    } else {
        st.InVBlank = 0;
        st.ScanLine = UINT(line);
    }
    return st;
}

void VblankSource::start() {
    clock_ = FieldClock(xkrnl::KeQueryInterruptTime());
    fields_ = 0;
    xkrnl::KeInitializeTimerEx(&timer_, xkrnl::NotificationTimer);
    xkrnl::KeInitializeDpc(&dpc_, &VblankSource::on_dpc, this);
    running_ = true;
    arm_next();
}

void VblankSource::stop() {
    if (!running_.exchange(false)) return;
    xkrnl::KeCancelTimer(&timer_);
    xkrnl::KeRemoveQueueDpc(&dpc_);
    // A DPC that was already running sees running_ == false and does not re-arm; wait for it to leave.
    while (in_dpc_) xkrnl::KeStallExecutionProcessor(100);
}

void VblankSource::arm_next() {
    const uint64_t now = xkrnl::KeQueryInterruptTime();
    xkrnl::KeSetTimer(&timer_, relative_until(clock_.next_field_start(now), now), &dpc_);
}

void XBOXAPI VblankSource::on_dpc(xkrnl::KDPC*, xkrnl::PVOID context, xkrnl::PVOID, xkrnl::PVOID) {
    auto* self = static_cast<VblankSource*>(context);
    self->in_dpc_ = true;
    if (self->running_) {
        D3DVBLANKDATA data{};
        data.VBlank = ++self->fields_;
        data.Swap = self->swaps_;
        // Guest code: the game's callback (0x0015F9D0) runs here, at DISPATCH_LEVEL on the timer/DPC thread, which
        // has a guest thread context, like the Xbox's vblank DPC.
        if (const D3DVBLANKCALLBACK callback = self->callback_) callback(&data);
        if (self->running_) self->arm_next();
    }
    self->in_dpc_ = false;
}

void VblankSource::wait_for_next_field() const {
    const uint64_t now = xkrnl::KeQueryInterruptTime();
    xkrnl::LARGE_INTEGER delay = relative_until(clock_.next_field_start(now), now);
    xkrnl::KeDelayExecutionThread(xkrnl::kKernelMode, xkrnl::FALSE, &delay);
}

}  // namespace xd3d8::detail
```

Check `KeStallExecutionProcessor`'s declaration in `functions.h`; M2 implemented it. A guest DPC cannot be waited on more cleverly from host code without the dispatcher's internals, so the short stall loop is intended. Comment it.

- [ ] **Step 6: Surfaces, the device, present**

Create `libs/xd3d8/src/surfaces.h`:

```cpp
#pragma once
// Creating and destroying resources whose memory xd3d8 owns (spec M3a §4.3). Headers come from the kernel's pool and
// data from contiguous memory, so the guest can hold pointers to both (spec M2 §4.4).
#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

// A linear 2D surface: Format = (code, 2D, 1 level), Size = (width, height, pitch rounded up to 64 bytes). Common is
// kCommonTypeSurface | kCommonD3DCreated | kCommonSurfaceOwnsMemory | extra_common, with a refcount of 0. Device
// surfaces pass kCommonInternalRefOne so the game's Release never destroys them. Aborts on an unknown format.
D3DSurface* create_linear_surface(UINT width, UINT height, DWORD format_code, DWORD extra_common);

// Frees what xd3d8 allocated for a resource: its data (only if xd3d8 created it and it is not a surface level of a
// texture) and its header (only if xd3d8 created the header). Headers the game built itself (XGSet*Header) are left
// alone: their memory belongs to the game.
void destroy_resource(D3DResource* resource);

}  // namespace xd3d8::detail
```

Create `libs/xd3d8/src/surfaces.cpp`:

```cpp
#include "surfaces.h"

#include <xkrnl/functions.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "formats.h"
#include "guest_ptr.h"

namespace xd3d8::detail {
namespace {

constexpr DWORD kPageReadWrite = 0x04;            // PAGE_READWRITE
constexpr DWORD kSurfaceAlignment = 0x1000;
constexpr DWORD kHighestAddress = 0x7FFFFFFF;     // anywhere below 2 GB

DWORD round_up(DWORD value, DWORD multiple) {
    return (value + multiple - 1) / multiple * multiple;
}

}  // namespace

D3DSurface* create_linear_surface(UINT width, UINT height, DWORD format_code, DWORD extra_common) {
    const FormatInfo info = format_info(format_code);
    if (!info.known || width == 0 || height == 0 || width > 4096 || height > 4096) {
        std::fprintf(stderr, "xd3d8: cannot create a %ux%u surface of format 0x%02X\n", width, height, format_code);
        std::abort();
    }
    const DWORD pitch = round_up(width * info.bits_per_pixel / 8, 64);
    void* data = xkrnl::MmAllocateContiguousMemoryEx(pitch * height, 0, kHighestAddress, kSurfaceAlignment,
                                                     kPageReadWrite);
    auto* surface = static_cast<D3DSurface*>(xkrnl::ExAllocatePool(sizeof(D3DSurface)));
    if (!data || !surface) {
        std::fprintf(stderr, "xd3d8: out of memory for a %ux%u surface\n", width, height);
        std::abort();
    }
    std::memset(data, 0, pitch * height);
    std::memset(surface, 0, sizeof *surface);
    surface->Common = kCommonTypeSurface | kCommonD3DCreated | kCommonSurfaceOwnsMemory | extra_common;
    surface->Data = guest_address(data);
    surface->Format = make_format(format_code, 2, 1, 0, 0, 0);
    surface->Size = make_size(width, height, pitch);
    return surface;
}

void destroy_resource(D3DResource* resource) {
    const DWORD common = resource->Common;
    const bool created = (common & kCommonD3DCreated) != 0;
    const bool surface_level =
        common_type(common) == kCommonTypeSurface && reinterpret_cast<D3DSurface*>(resource)->Parent != 0;
    if (created && !surface_level && resource->Data != 0) xkrnl::MmFreeContiguousMemory(guest_ptr<void>(resource->Data));
    if (created) xkrnl::ExFreePool(resource);
}

}  // namespace xd3d8::detail
```

Task 7 adds textures and buffers. They use the same rule (created data is freed), so `destroy_resource` stays the one place that frees. Note this in a comment.

Create `libs/xd3d8/src/device.h`:

```cpp
#pragma once
// The D3D device (spec M3a §4.3). XDK 4134's device methods take no `this`: the device is an implicit global
// (notes §0 item 5), so xd3d8 has one Device and the pointer the game gets back from CreateDevice is a token it
// only passes to AddRef and Release (notes §1 rows 0x0018E460, 0x0018CDD0, 0x0018CDF0).
#include <rhi/rhi.h>

#include <cstdint>

#include "vblank.h"
#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

struct Device {
    D3DPRESENT_PARAMETERS params{};
    void* token = nullptr;                // what *ppReturnedDeviceInterface receives (pool memory, < 2 GB)
    uint32_t refcount = 0;
    D3DSurface* front = nullptr;          // GetBackBuffer(-1)
    D3DSurface* back[2] = {};             // GetBackBuffer(0), GetBackBuffer(1)
    D3DSurface* depth = nullptr;          // GetDepthStencilSurface
    D3DSurface* render_target = nullptr;  // the current target: Clear reaches the screen only for the back buffer
    D3DSurface* depth_target = nullptr;
    rhi::ClearOp frame_clear;             // the clear recorded for the frame being built
    uint64_t frames_presented = 0;
    VblankSource vblank;
};

Device* current_device();   // nullptr before Direct3D_CreateDevice
// The device for a function that needs one. A D3D call before CreateDevice is a guest bug the Xbox would crash on;
// this logs it and aborts.
Device& device();
// Stops the vblank source and frees everything the device owns (tests; the game never destroys its device).
void destroy_device();

}  // namespace xd3d8::detail
```

Create `libs/xd3d8/include/xd3d8/xd3d8.h`:

```cpp
#pragma once
// xd3d8: Xbox D3D8 replacements (spec M3a §4.3). The host registers every row of replacements() as an XDK
// replacement; each function's convention is the one xdk.csv records for it (plan Task 1). M3a records frames for the
// render thread and keeps the game-visible state coherent; draws are counted no-ops.
#include <rhi/rhi.h>
#include <xkrnl/callconv.h>
#include <xkrnl/xdk_replacement.h>

#include <vector>

#include "xd3d8/d3d_types.h"

namespace xd3d8 {

struct Services {
    rhi::FrameQueue* frames = nullptr;   // where Swap hands frames to the render thread; null drops them (tests)
};
void set_services(const Services& services);

const std::vector<xkrnl::XdkReplacement>& replacements();

// ---- Device (device.cpp). Prototypes and RET n: notes §1. ----
HRESULT XBOXAPI Direct3D_CreateDevice(UINT Adapter, DWORD DeviceType, DWORD hFocusWindow, DWORD BehaviorFlags,
                                      D3DPRESENT_PARAMETERS* pPresentationParameters,
                                      void** ppReturnedDeviceInterface);                              // RET 0x18
DWORD XBOXAPI D3DDevice_AddRef();                                                                      // RET 0
DWORD XBOXAPI D3DDevice_Release();                                                                     // RET 0
HRESULT XBOXAPI D3DDevice_Reset(D3DPRESENT_PARAMETERS* pPresentationParameters);                       // RET 4
HRESULT XBOXAPI D3DDevice_GetBackBuffer(INT BackBuffer, DWORD Type, D3DSurface** ppBackBuffer);       // RET 0xC
HRESULT XBOXAPI D3DDevice_GetDepthStencilSurface(D3DSurface** ppZStencilSurface);                     // RET 4
DWORD XBOXAPI D3DResource_Release(D3DResource* pResource);                                             // RET 4

// ---- Present and vblank (present.cpp) ----
void XBOXAPI D3DDevice_Clear(DWORD Count, const D3DRECT* pRects, DWORD Flags, D3DCOLOR Color, float Z,
                             DWORD Stencil);                                                           // RET 0x18
DWORD XBOXAPI D3DDevice_Swap(DWORD Flags);                                                             // RET 4
void XBOXAPI D3DDevice_SetVerticalBlankCallback(D3DVBLANKCALLBACK pCallback);                          // RET 4
void XBOXAPI D3DDevice_BlockUntilVerticalBlank();                                                      // RET 0
HRESULT XBOXAPI d3d__FUN_0018D660(D3DRASTER_STATUS* pRasterStatus);   // GetRasterStatus-shaped, RET 4

}  // namespace xd3d8
```

Create `libs/xd3d8/src/device.cpp`:

```cpp
#include "device.h"

#include <xkrnl/functions.h>
#include <xkrnl/log.h>

#include <cstdio>
#include <cstdlib>

#include "surfaces.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8 {
namespace detail {
namespace {

Device g_device;
bool g_created = false;

}  // namespace

Device* current_device() {
    return g_created ? &g_device : nullptr;
}

Device& device() {
    if (!g_created) {
        std::fprintf(stderr, "xd3d8: a D3D device function was called before Direct3D_CreateDevice\n");
        std::abort();
    }
    return g_device;
}

void destroy_device() {
    if (!g_created) return;
    g_device.vblank.stop();
    for (D3DSurface* s : {g_device.front, g_device.back[0], g_device.back[1], g_device.depth}) {
        if (s) destroy_resource(reinterpret_cast<D3DResource*>(s));
    }
    if (g_device.token) xkrnl::ExFreePool(g_device.token);
    g_device.~Device();
    new (&g_device) Device();
    g_created = false;
}

}  // namespace detail

using detail::Device;

HRESULT XBOXAPI Direct3D_CreateDevice(UINT, DWORD, DWORD, DWORD, D3DPRESENT_PARAMETERS* p, void** ppDevice) {
    if (!p || !ppDevice || p->BackBufferCount < 1 || p->BackBufferCount > 2) return kInvalidCall;
    if (detail::current_device()) {
        xkrnl::warn_once("Direct3D_CreateDevice", 0, "called twice; the existing device is returned");
        *ppDevice = detail::device().token;
        return kS_OK;
    }
    Device& d = detail::g_device;   // not device(): it does not exist yet
    d.params = *p;
    const UINT w = p->BackBufferWidth, h = p->BackBufferHeight;
    // Three colour surfaces: the front buffer and two back buffers (GetBackBuffer -1, 0 and 1, notes §1 row
    // 0x0018D620). Each carries one internal reference, so the game's GetBackBuffer + Release never frees it.
    d.front = detail::create_linear_surface(w, h, p->BackBufferFormat, kCommonInternalRefOne);
    d.back[0] = detail::create_linear_surface(w, h, p->BackBufferFormat, kCommonInternalRefOne);
    d.back[1] = detail::create_linear_surface(w, h, p->BackBufferFormat, kCommonInternalRefOne);
    if (p->EnableAutoDepthStencil)
        d.depth = detail::create_linear_surface(w, h, p->AutoDepthStencilFormat, kCommonInternalRefOne);
    d.render_target = d.back[0];
    d.depth_target = d.depth;
    d.token = xkrnl::ExAllocatePool(16);
    d.refcount = 1;
    detail::g_created = true;
    d.vblank.start();
    xkrnl::log(xkrnl::LogLevel::Info, "d3d: CreateDevice %ux%u, %u back buffers, interval %s", w, h,
               p->BackBufferCount, p->FullScreen_PresentationInterval == kPresentIntervalOne ? "ONE" : "IMMEDIATE");
    *ppDevice = d.token;
    return kS_OK;
}

DWORD XBOXAPI D3DDevice_AddRef() {
    return ++detail::device().refcount;
}

DWORD XBOXAPI D3DDevice_Release() {
    // The Xbox device is never really destroyed while the game runs; the game's teardown loop (0x00155020) only needs
    // the count to reach 0 and stay there.
    Device& d = detail::device();
    if (d.refcount > 0) --d.refcount;
    return d.refcount;
}

HRESULT XBOXAPI D3DDevice_Reset(D3DPRESENT_PARAMETERS* p) {
    // Plan ruling P6: only a reset that changes nothing is supported; the boot path never calls Reset.
    const D3DPRESENT_PARAMETERS& cur = detail::device().params;
    if (p && p->BackBufferWidth == cur.BackBufferWidth && p->BackBufferHeight == cur.BackBufferHeight &&
        p->BackBufferFormat == cur.BackBufferFormat && p->BackBufferCount == cur.BackBufferCount)
        return kS_OK;
    xkrnl::warn_once("D3DDevice_Reset", p ? p->BackBufferWidth : 0, "a reset that changes the buffers is not supported");
    return kInvalidCall;
}

HRESULT XBOXAPI D3DDevice_GetBackBuffer(INT BackBuffer, DWORD, D3DSurface** pp) {
    Device& d = detail::device();
    D3DSurface* s = BackBuffer == -1 ? d.front : BackBuffer == 0 ? d.back[0] : d.back[1];
    s->Common += 1;   // AddRef: the low 16 bits are the game's references (notes §C)
    *pp = s;
    return kS_OK;
}

HRESULT XBOXAPI D3DDevice_GetDepthStencilSurface(D3DSurface** pp) {
    Device& d = detail::device();
    if (!d.depth_target) {
        *pp = nullptr;
        return kNotFound;
    }
    d.depth_target->Common += 1;
    *pp = d.depth_target;
    return kS_OK;
}

DWORD XBOXAPI D3DResource_Release(D3DResource* r) {
    // D3DResource_Release (0x00192990): the last game reference releases a surface level's parent texture, and destroys
    // the resource unless D3D still holds internal references. One deviation: releasing at a count of 0 would borrow
    // into the type bits in the original; here it warns and changes nothing.
    const DWORD common = r->Common;
    if (common_refcount(common) == 0) {
        xkrnl::warn_once("D3DResource_Release", common, "released a resource with no references; ignored");
        return 0;
    }
    if (common_refcount(common) == 1) {
        if (common_type(common) == kCommonTypeSurface) {
            auto* surface = reinterpret_cast<D3DSurface*>(r);
            if (surface->Parent) D3DResource_Release(detail::guest_ptr<D3DResource>(surface->Parent));
        }
        if ((r->Common & kCommonInternalRefMask) == 0) {
            detail::destroy_resource(r);
            return 0;
        }
    }
    r->Common -= 1;
    return common_refcount(r->Common);
}

}  // namespace xd3d8
```

Add `#include <new>` for placement new and `#include "guest_ptr.h"`. `destroy_device` reconstructs `g_device` with placement new because `VblankSource` holds atomics and cannot be assigned. Comment that.

Create `libs/xd3d8/src/present.cpp`:

```cpp
// Clear, Swap and the vblank entry points (spec M3a §4.3).
#include <xkrnl/log.h>

#include "device.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8 {
namespace {

Services g_services;

float channel(D3DCOLOR color, int shift) {
    return float((color >> shift) & 0xFF) / 255.0f;
}

}  // namespace

void set_services(const Services& services) {
    g_services = services;
}

void XBOXAPI D3DDevice_Clear(DWORD Count, const D3DRECT*, DWORD Flags, D3DCOLOR Color, float Z, DWORD Stencil) {
    detail::Device& d = detail::device();
    // Only clears of the back buffer reach the screen in M3a; other targets (render textures) come with M3b.
    if (d.render_target != d.back[0]) return;
    if (Count != 0) xkrnl::warn_once("D3DDevice_Clear", Count, "rectangle clears are treated as full clears");
    rhi::ClearOp& c = d.frame_clear;
    if (Flags & kClearTarget) {
        c.color = true;
        c.rgba[0] = channel(Color, 16);
        c.rgba[1] = channel(Color, 8);
        c.rgba[2] = channel(Color, 0);
        c.rgba[3] = channel(Color, 24);
    }
    if (Flags & kClearZBuffer) {
        c.depth = true;
        c.z = Z;
    }
    if (Flags & kClearStencil) {
        c.stencil = true;
        c.s = uint8_t(Stencil);
    }
}

DWORD XBOXAPI D3DDevice_Swap(DWORD) {
    // Every flag the game passes (0, 2 = BYPASSCOPY, 4 = FINISH; notes §2.4) presents the frame; M3a draws nothing
    // that a flag could change.
    detail::Device& d = detail::device();
    rhi::FrameList frame;
    frame.begin_frame(++d.frames_presented);
    frame.begin_pass(rhi::Target::Backbuffer, d.frame_clear);
    frame.end_pass();
    frame.present();
    if (g_services.frames) g_services.frames->push(std::move(frame));
    d.frame_clear = rhi::ClearOp{};
    d.vblank.note_swap();
    // PresentationInterval ONE: a real Swap waits for the flip at the next vblank, which is the game's only frame
    // limiter (notes survey §4 item 5).
    if (d.params.FullScreen_PresentationInterval == kPresentIntervalOne) d.vblank.wait_for_next_field();
    return DWORD(d.frames_presented);
}

void XBOXAPI D3DDevice_SetVerticalBlankCallback(D3DVBLANKCALLBACK pCallback) {
    detail::device().vblank.set_callback(pCallback);
}

void XBOXAPI D3DDevice_BlockUntilVerticalBlank() {
    detail::device().vblank.wait_for_next_field();
}

HRESULT XBOXAPI d3d__FUN_0018D660(D3DRASTER_STATUS* pRasterStatus) {
    const detail::Device& d = detail::device();
    *pRasterStatus = detail::raster_status_at(d.vblank.clock(), xkrnl::KeQueryInterruptTime());
    return kS_OK;
}

}  // namespace xd3d8
```

Add `#include <xkrnl/functions.h>` for `KeQueryInterruptTime`.

Create `libs/xd3d8/src/replacements.cpp`:

```cpp
// The D3D8 functions xd3d8 replaces, named as in symbols/xdk.csv. Conventions: plan Task 1 (notes §1).
#include "xd3d8/xd3d8.h"

namespace xd3d8 {
namespace {

template <typename F>
xkrnl::XdkReplacement stdcall_row(const char* name, F* function) {
    return xkrnl::XdkReplacement{name, reinterpret_cast<const void*>(function), xkrnl::CallConv::Stdcall};
}

}  // namespace

const std::vector<xkrnl::XdkReplacement>& replacements() {
    static const std::vector<xkrnl::XdkReplacement> list = {
        // Device (spec M3a §4.3)
        stdcall_row("Direct3D_CreateDevice", &Direct3D_CreateDevice),
        stdcall_row("D3DDevice_AddRef", &D3DDevice_AddRef),
        stdcall_row("D3DDevice_Release", &D3DDevice_Release),
        stdcall_row("D3DDevice_Reset", &D3DDevice_Reset),
        stdcall_row("D3DDevice_GetBackBuffer", &D3DDevice_GetBackBuffer),
        stdcall_row("D3DDevice_GetDepthStencilSurface", &D3DDevice_GetDepthStencilSurface),
        stdcall_row("D3DResource_Release", &D3DResource_Release),
        // Present and vblank
        stdcall_row("D3DDevice_Clear", &D3DDevice_Clear),
        stdcall_row("D3DDevice_Swap", &D3DDevice_Swap),
        stdcall_row("D3DDevice_SetVerticalBlankCallback", &D3DDevice_SetVerticalBlankCallback),
        stdcall_row("D3DDevice_BlockUntilVerticalBlank", &D3DDevice_BlockUntilVerticalBlank),
        stdcall_row("d3d__FUN_0018D660", &d3d__FUN_0018D660),
    };
    return list;
}

}  // namespace xd3d8
```

Create `libs/xd3d8/CMakeLists.txt`:

```cmake
# Xbox D3D8 replacements (spec M3a §4.3): portable C++17 over rhi and xkrnl.
add_library(xd3d8 STATIC
  src/formats.cpp
  src/vblank.cpp
  src/surfaces.cpp
  src/device.cpp
  src/present.cpp
  src/replacements.cpp)
target_include_directories(xd3d8 PUBLIC include PRIVATE src)
target_compile_features(xd3d8 PUBLIC cxx_std_17)
target_link_libraries(xd3d8 PUBLIC rhi xkrnl)
```

- [ ] **Step 7: Run the tests**

Build both presets, then run `--test-case="Common fields*,Format and Size*,format_info*,FieldClock*,the vblank source*,wait_for_next_field*,raster status*,CreateDevice*,the game's GetBackBuffer*,D3DDevice_AddRef*,Reset*,D3DResource_Release*,Clear*,a frame without*,Swap*,the raster-status*,SetVerticalBlankCallback*,xd3d8::replacements*"`.

All must pass. Run the timing tests (`the vblank source*`, `wait_for_next_field*`, `Swap with interval*`, `SetVerticalBlankCallback*`) 15 times each. They must pass every time. If a margin fails under load, widen it with a comment that says why, but never so far that a broken clock could pass. For example, the 0.5 s callback count must stay within 25–32.

- [ ] **Step 8: Register in the host and boot**

In `host/CMakeLists.txt`, add `xd3d8` to `jsrf_host_core`'s `target_link_libraries`.

In `host/boot.cpp`, after the `time_replacements()` loop, add:

```cpp
    // Direct3D (spec M3a §4.3). Swap hands frames to the main thread's render loop through the runtime's queue.
    xd3d8::set_services(xd3d8::Services{&rt.frames()});
    for (const xkrnl::XdkReplacement& r : xd3d8::replacements()) {
        if (!registry.add_xdk(r.name, r.function, r.conv, err)) return fail("registry: " + err);
    }
```

with `#include <xd3d8/xd3d8.h>`.

Build both presets and run all tests. Boot 5 times with a fresh `--userdata` and `--hidden-window`:
- The `TRAP` line must now be past `Direct3D_CreateDevice` and the same on all 5 runs. Write it into `tests/golden/boot_frontier.txt`.
- The log must show `d3d: CreateDevice 640x480, 2 back buffers, interval ONE`.
- If the new trap is in a function this task covers, or the run crashes, debug it (superpowers:systematic-debugging) with a regression test first.

Also boot once without `--hidden-window`. If the game presents before it traps, the window shows its clear colour for those frames. Record what you saw in the commit message.

Add the `d3d: CreateDevice ...` line to README's "What you'll see".

- [ ] **Step 9: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add CMakeLists.txt libs/xd3d8 tests/xd3d8 tests/CMakeLists.txt host/CMakeLists.txt host/boot.cpp tests/golden/boot_frontier.txt README.md
git -c user.email="jaylon@kobo.io" commit -m "xd3d8: Xbox D3D structures, the device, Clear/Swap to the render thread, 59.94 Hz vblank

New frontier: <TRAP line>.

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---
### Task 7: `xd3d8` resources — textures, buffers, surface levels, locks, descriptions, tiles, render targets

Spec §4.3 (Resources), risk M3a-R1. Notes §A (what the game does with `Data`), §C (header layout), §E (tiles), §2.3 (each call's arguments and what the game reads back).

**The rules this task implements** (notes §A summary):
- `Register` never masks.
- Every Lock returns `Data` plus the offset, with no OR-ing.
- `SetTile`/`GetTile` round-trip `pMemory` exactly.
- Data `xd3d8` allocates comes from `MmAllocateContiguousMemoryEx`, so it is below 2 GB.

**Layout of texture levels** (ours: the game only reaches levels through `LockRect`/`LockBox`/`GetSurfaceLevel`, so any consistent layout works):
- Levels are packed one after another from `Data`, level 0 first.
- Level `l` has width `max(1, W >> l)` and height `max(1, H >> l)`. A volume level also has depth `max(1, D >> l)`.
- DXT level bytes: `max(1, (w+3)/4) * max(1, (h+3)/4) * (code == 0x0C ? 8 : 16)`.
- Other level bytes: `w * h * bpp / 8`, and for a volume level `* d`.
- Pitch for swizzled and DXT formats is the nominal row size (notes §2.3): DXT1 `w*2`, DXT2–5 `w*4`, others `w*bpp/8`.
- A linear format (`format_info(code).linear`) gets a `Size` field and exactly one level. Its pitch is rounded up to 64 bytes, like a linear surface.

**Files:**
- Create: `libs/xd3d8/src/resources.h`, `libs/xd3d8/src/resources.cpp`, `libs/xd3d8/src/targets.cpp`, `tests/xd3d8/test_resources.cpp`, `tests/xd3d8/test_targets.cpp`
- Modify: `libs/xd3d8/include/xd3d8/xd3d8.h`, `libs/xd3d8/src/device.h`, `libs/xd3d8/src/surfaces.h`, `libs/xd3d8/src/surfaces.cpp`, `libs/xd3d8/src/replacements.cpp`, `libs/xd3d8/CMakeLists.txt`, `tests/xd3d8/test_replacements.cpp`, `tests/CMakeLists.txt`, `tests/golden/boot_frontier.txt`

**Interfaces:**
- Consumes: Task 6 (`d3d_types.h`, `create_linear_surface`, `destroy_resource`, `guest_address`, `guest_ptr`, `format_info`, `is_dxt`, `device()`, `D3DResource_Release`).
- Produces:
  ```cpp
  namespace xd3d8::detail {
  struct LevelLayout { DWORD offset, width, height, depth, pitch, slice, bytes; };
  LevelLayout level_layout(const D3DPixelContainer& pixels, UINT level);   // resources.h
  void add_internal_ref(D3DResource*);    // surfaces.h: Common += kCommonInternalRefOne
  void drop_internal_ref(D3DResource*);   // Common -= one; destroys at (Common & 0x78FFFF) == 0
  }
  // Device gains: D3DTILE tiles[8];
  // xd3d8.h gains the 17 functions below.
  ```

- [ ] **Step 1: Write the failing tests**

Create `tests/xd3d8/test_resources.cpp`:

```cpp
// Resource creation, registration and locking (spec M3a §4.3; notes §A, §C, §2.3).
#include <doctest/doctest.h>
#include <xkrnl/functions.h>

#include <cstring>

#include "d3d_fixture.h"
#include "guest_ptr.h"
#include "resources.h"

using namespace xd3d8;
using detail::guest_ptr;

TEST_CASE("CreateTexture builds a swizzled header with full pointers and packed mip levels") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = nullptr;
    // 0x0014F7BC: Width = Height, Levels from the game's descriptor, Usage 0, Pool 0.
    REQUIRE(D3DDevice_CreateTexture(64, 64, 0, 0, 0x06 /*A8R8G8B8*/, 0, &tex) == kS_OK);
    REQUIRE(tex);
    CHECK(tex->Common == (kCommonTypeTexture | kCommonD3DCreated | 1));
    CHECK(format_code(tex->Format) == 0x06);
    CHECK(format_levels(tex->Format) == 7);   // Levels 0 = the full chain: 64, 32, 16, 8, 4, 2, 1
    CHECK(format_log2_width(tex->Format) == 6);
    CHECK(tex->Size == 0);                    // swizzled: dimensions come from Format
    const detail::LevelLayout l0 = detail::level_layout(*tex, 0);
    const detail::LevelLayout l1 = detail::level_layout(*tex, 1);
    CHECK(l0.offset == 0);
    CHECK(l0.bytes == 64 * 64 * 4);
    CHECK(l1.offset == l0.bytes);
    CHECK(l1.width == 32);
    CHECK(l1.pitch == 32 * 4);

    D3DLOCKED_RECT rect{};
    REQUIRE(D3DTexture_LockRect(tex, 1, &rect, nullptr, 0) == kS_OK);
    CHECK(rect.pBits == tex->Data + l1.offset);   // Data + offset, no 0x80000000 (notes §A)
    CHECK(rect.Pitch == 128);
    std::memset(guest_ptr<void>(rect.pBits), 0xAB, l1.bytes);   // the game writes through it
    CHECK(D3DResource_Release(tex) == 0);
}

TEST_CASE("DXT texture levels use 4x4 blocks") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = nullptr;
    REQUIRE(D3DDevice_CreateTexture(16, 16, 3, 0, 0x0C /*DXT1*/, 0, &tex) == kS_OK);
    CHECK(detail::level_layout(*tex, 0).bytes == 4 * 4 * 8);   // 16 blocks of 8 bytes
    CHECK(detail::level_layout(*tex, 2).bytes == 8);           // a 4x4 level is one block
    D3DLOCKED_RECT rect{};
    D3DTexture_LockRect(tex, 0, &rect, nullptr, 0);
    CHECK(rect.Pitch == 32);   // DXT1 pitch = width * 2 (notes §2.3)
    D3DResource_Release(tex);
}

TEST_CASE("a linear-format texture gets a Size field and one level") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = nullptr;
    // 0x0014F96B: the render-target texture uses the back buffer format, a linear one.
    REQUIRE(D3DDevice_CreateTexture(100, 50, 1, 0, 0x11 /*LIN_R5G6B5*/, 0, &tex) == kS_OK);
    CHECK(size_width(tex->Size) == 100);
    CHECK(size_height(tex->Size) == 50);
    CHECK(size_pitch(tex->Size) == 256);   // 200 bytes rounded up to 64
    D3DResource_Release(tex);
}

TEST_CASE("CreateVolumeTexture and LockBox") {
    D3dFixture f;
    create_jsrf_device();
    D3DVolumeTexture* vol = nullptr;
    REQUIRE(D3DDevice_CreateVolumeTexture(8, 8, 4, 1, 0, 0x06, 0, &vol) == kS_OK);
    CHECK(format_dimension(vol->Format) == 3);
    CHECK(format_log2_depth(vol->Format) == 2);
    D3DLOCKED_BOX box{};
    REQUIRE(D3DVolumeTexture_LockBox(vol, 0, &box, nullptr, 0) == kS_OK);
    CHECK(box.RowPitch == 32);
    CHECK(box.SlicePitch == 256);
    CHECK(box.pBits == vol->Data);
    D3DResource_Release(vol);
}

TEST_CASE("vertex and index buffers hold real memory the game writes through") {
    D3dFixture f;
    create_jsrf_device();
    D3DVertexBuffer* vb = nullptr;
    REQUIRE(D3DDevice_CreateVertexBuffer(256, 0, 0x142, 0, &vb) == kS_OK);
    CHECK(vb->Common == (kCommonTypeVertexBuffer | kCommonD3DCreated | 1));
    BYTE* p = nullptr;
    REQUIRE(D3DVertexBuffer_Lock(vb, 16, 0, &p, 0) == kS_OK);
    CHECK(detail::guest_address(p) == vb->Data + 16);
    std::memset(p, 1, 240);

    D3DIndexBuffer* ib = nullptr;
    // 0x0014D570: Length = (count*2 + 0x1F) & ~0x1F, Format 0x65 (D3DFMT_INDEX16).
    REQUIRE(D3DDevice_CreateIndexBuffer(64, 0, 0x65, 0, &ib) == kS_OK);
    CHECK(ib->Common == (kCommonTypeIndexBuffer | kCommonD3DCreated | 1));
    // 0x0015603B: the game reads ib->Data as a plain pointer and writes indices through it.
    std::memset(guest_ptr<void>(ib->Data), 2, 64);
    D3DResource_Release(vb);
    D3DResource_Release(ib);
}

TEST_CASE("Register adds the base without masking (the game's render-target and user-buffer path)") {
    D3dFixture f;
    create_jsrf_device();
    // 0x0014F408-0x0014F453: header from the game, XGSetSurfaceHeader leaves Data = 0, then Register(hdr, mem).
    void* mem = xkrnl::MmAllocateContiguousMemoryEx(4096, 0, 0x7FFFFFFF, 0x4000, 4);
    D3DSurface header{};
    header.Common = 0x50001;   // what XGSetSurfaceHeader writes (notes §A)
    D3DResource_Register(reinterpret_cast<D3DResource*>(&header), mem);
    CHECK(header.Data == detail::guest_address(mem));   // the full pointer, not & 0x3FFFFFF
    D3DResource offset_header{};
    offset_header.Data = 0x100;
    D3DResource_Register(&offset_header, mem);
    CHECK(offset_header.Data == detail::guest_address(mem) + 0x100);
    xkrnl::MmFreeContiguousMemory(mem);
}

TEST_CASE("GetSurfaceLevel makes a surface that points into the texture and keeps it alive") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = nullptr;
    D3DDevice_CreateTexture(32, 32, 2, 0, 0x06, 0, &tex);
    D3DSurface* level1 = nullptr;
    REQUIRE(D3DTexture_GetSurfaceLevel(tex, 1, &level1) == kS_OK);
    CHECK(level1->Parent == detail::guest_address(tex));
    CHECK(level1->Data == tex->Data + detail::level_layout(*tex, 1).offset);
    CHECK(common_refcount(tex->Common) == 2);   // the surface holds a reference on its texture
    D3DSURFACE_DESC desc{};
    REQUIRE(D3DSurface_GetDesc(level1, &desc) == kS_OK);
    CHECK(desc.Width == 16);
    CHECK(desc.Height == 16);
    CHECK(desc.Format == 0x06);
    CHECK(desc.Type == kTypeSurface);
    CHECK(desc.Size == 16 * 16 * 4);
    CHECK(D3DResource_Release(level1) == 0);   // releases the parent's reference too
    CHECK(common_refcount(tex->Common) == 1);
    D3DResource_Release(tex);
}

TEST_CASE("Get2DSurfaceDesc describes a texture level; LockRect on a surface") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = nullptr;
    D3DDevice_CreateTexture(64, 64, 1, 0, 0x0F /*DXT4/5*/, 0, &tex);
    D3DSURFACE_DESC desc{};
    REQUIRE(Get2DSurfaceDesc(tex, 0, &desc) == kS_OK);
    CHECK(desc.Format == 0x0F);   // 0x0014F047 tests Format == 0xE or 0xF
    CHECK(desc.Width == 64);
    CHECK(desc.Height == 64);
    CHECK(desc.MultiSampleType == kMultisampleNone);
    D3DResource_Release(tex);

    D3DSurface* image = nullptr;
    // 0x00152718: CreateImageSurface, then D3DSurface_LockRect (0x00152754) returns pBits and Pitch.
    REQUIRE(D3DDevice_CreateImageSurface(320, 240, 0x12 /*LIN_A8R8G8B8*/, &image) == kS_OK);
    CHECK((image->Common & kCommonSurfaceOwnsMemory) != 0);
    D3DLOCKED_RECT rect{};
    REQUIRE(D3DSurface_LockRect(image, &rect, nullptr, 0) == kS_OK);
    CHECK(rect.pBits == image->Data);
    CHECK(rect.Pitch == 1280);
    D3DResource_Release(image);
}
```

`BYTE` is used above; add `using BYTE = uint8_t;` to `d3d_types.h` next to the other type names.

Create `tests/xd3d8/test_targets.cpp`:

```cpp
// Tiles, render targets and CopyRects (spec M3a §4.3; notes §E, §1 rows 0x0018D0F0, 0x0018D7C0).
#include <doctest/doctest.h>

#include <cstring>

#include "d3d_fixture.h"
#include "guest_ptr.h"

using namespace xd3d8;

TEST_CASE("unused tiles read back as zeros, and SetTile/GetTile round-trip pMemory exactly") {
    D3dFixture f;
    create_jsrf_device();
    for (DWORD i = 0; i < 8; ++i) {
        D3DTILE t{};
        t.pMemory = 0xFFFFFFFF;
        D3DDevice_GetTile(i, &t);
        CHECK(t.pMemory == 0);   // 0x0014F340 looks for a free slot this way
    }
    D3DTILE tile{0x84000001, 0x01230000, 0x12C000, 0xA00, 0x100, 0};
    D3DDevice_SetTile(3, &tile);
    D3DTILE back{};
    D3DDevice_GetTile(3, &back);
    CHECK(std::memcmp(&back, &tile, sizeof tile) == 0);   // pMemory is later freed with MmFreeContiguousMemory
    D3DDevice_SetTile(3, nullptr);   // 0x0014F4DE / 0x0014E5C6: NULL clears the slot
    D3DDevice_GetTile(3, &back);
    CHECK(back.pMemory == 0);
}

TEST_CASE("SetRenderTarget moves Clear's target, and holds a reference on the bound surfaces") {
    D3dFixture f;
    create_jsrf_device();
    D3DSurface* image = nullptr;
    D3DDevice_CreateImageSurface(64, 64, 0x12, &image);
    D3DSurface* back = nullptr;
    D3DDevice_GetBackBuffer(0, 0, &back);
    const DWORD back_data = back->Data;
    REQUIRE(D3DDevice_SetRenderTarget(image, nullptr) == kS_OK);
    CHECK(common_internal_refs(image->Common) == 1);
    // The back buffer lost its "bound as target" reference but keeps the device's own: still alive.
    CHECK(common_internal_refs(back->Common) == 1);
    CHECK(back->Data == back_data);
    CHECK(D3DResource_Release(image) == 0);   // the game's reference is gone, but the device still holds one
    CHECK(image->Data != 0);
    // A clear of a target that is not the back buffer does not reach the screen.
    D3DDevice_Clear(0, nullptr, kClearTarget, 0xFFFFFFFF, 1.0f, 0);
    D3DDevice_Swap(0);
    rhi::FrameList frame;
    REQUIRE(f.frames.pop_wait(frame, 0));
    CHECK_FALSE(frame.pass_clear(0).color);
    REQUIRE(D3DDevice_SetRenderTarget(back, nullptr) == kS_OK);   // drops the image's last reference: destroyed
    D3DResource_Release(back);
}

TEST_CASE("CopyRects copies between linear surfaces of the same format") {
    D3dFixture f;
    create_jsrf_device();
    D3DSurface* src = nullptr;
    D3DSurface* dst = nullptr;
    D3DDevice_CreateImageSurface(16, 16, 0x12, &src);
    D3DDevice_CreateImageSurface(16, 16, 0x12, &dst);
    auto* s = detail::guest_ptr<uint32_t>(src->Data);
    for (int i = 0; i < 16 * 16; ++i) s[i] = 0xFF000000u | uint32_t(i);
    D3DRECT r{4, 4, 8, 8};
    D3DPOINT to{0, 0};
    REQUIRE(D3DDevice_CopyRects(src, &r, 1, dst, &to) == kS_OK);
    auto* d = detail::guest_ptr<uint32_t>(dst->Data);
    CHECK(d[0] == (0xFF000000u | uint32_t(4 * 16 + 4)));
    CHECK(d[3 * 16 + 3] == (0xFF000000u | uint32_t(7 * 16 + 7)));
    REQUIRE(D3DDevice_CopyRects(src, nullptr, 0, dst, nullptr) == kS_OK);   // NULL: the whole surface
    CHECK(d[255] == s[255]);
    D3DResource_Release(src);
    D3DResource_Release(dst);
}
```

`D3DPOINT` is `{LONG x, y;}`, and the original's `RECT` is `{left, top, right, bottom}`. Add `struct D3DPOINT { LONG x, y; };` to `d3d_types.h` with a size `static_assert` of 8. The `pSourceRectsArray` argument uses `D3DRECT`, whose layout `RECT` shares.

Add to `tests/xd3d8/test_replacements.cpp`'s `expected` map:

```cpp
        {"D3DDevice_CreateTexture", stdcall_row(&D3DDevice_CreateTexture)},
        {"D3DDevice_CreateVolumeTexture", stdcall_row(&D3DDevice_CreateVolumeTexture)},
        {"D3DDevice_CreateImageSurface", stdcall_row(&D3DDevice_CreateImageSurface)},
        {"D3DDevice_CreateVertexBuffer", stdcall_row(&D3DDevice_CreateVertexBuffer)},
        {"D3DDevice_CreateIndexBuffer", stdcall_row(&D3DDevice_CreateIndexBuffer)},
        {"D3DResource_Register", stdcall_row(&D3DResource_Register)},
        {"D3DTexture_GetSurfaceLevel", stdcall_row(&D3DTexture_GetSurfaceLevel)},
        {"D3DTexture_LockRect", stdcall_row(&D3DTexture_LockRect)},
        {"D3DSurface_LockRect", stdcall_row(&D3DSurface_LockRect)},
        {"D3DVolumeTexture_LockBox", stdcall_row(&D3DVolumeTexture_LockBox)},
        {"D3DVertexBuffer_Lock", stdcall_row(&D3DVertexBuffer_Lock)},
        {"D3DSurface_GetDesc", stdcall_row(&D3DSurface_GetDesc)},
        {"Get2DSurfaceDesc", stdcall_row(&Get2DSurfaceDesc)},
        {"D3DDevice_GetTile", stdcall_row(&D3DDevice_GetTile)},
        {"D3DDevice_SetTile", stdcall_row(&D3DDevice_SetTile)},
        {"D3DDevice_SetRenderTarget", stdcall_row(&D3DDevice_SetRenderTarget)},
        {"D3DDevice_CopyRects", stdcall_row(&D3DDevice_CopyRects)},
```

Add `xd3d8/test_resources.cpp xd3d8/test_targets.cpp` to the xd3d8 test sources in `tests/CMakeLists.txt`.

- [ ] **Step 2: Run the build to see it fail**

Build `win-x64-debug` with `-NoTest`.
Expected: undeclared functions.

- [ ] **Step 3: Declarations**

Add to `libs/xd3d8/include/xd3d8/xd3d8.h`:

```cpp
// ---- Resources (resources.cpp). Prototypes and RET n: notes §1. ----
HRESULT XBOXAPI D3DDevice_CreateTexture(UINT Width, UINT Height, UINT Levels, DWORD Usage, DWORD Format, DWORD Pool,
                                        D3DTexture** ppTexture);                                       // RET 0x1C
HRESULT XBOXAPI D3DDevice_CreateVolumeTexture(UINT Width, UINT Height, UINT Depth, UINT Levels, DWORD Usage,
                                              DWORD Format, DWORD Pool, D3DVolumeTexture** ppVolumeTexture);  // 0x20
HRESULT XBOXAPI D3DDevice_CreateImageSurface(UINT Width, UINT Height, DWORD Format, D3DSurface** ppSurface);  // 0x10
HRESULT XBOXAPI D3DDevice_CreateVertexBuffer(UINT Length, DWORD Usage, DWORD FVF, DWORD Pool,
                                             D3DVertexBuffer** ppVertexBuffer);                        // RET 0x14
HRESULT XBOXAPI D3DDevice_CreateIndexBuffer(UINT Length, DWORD Usage, DWORD Format, DWORD Pool,
                                            D3DIndexBuffer** ppIndexBuffer);                           // RET 0x14
void XBOXAPI D3DResource_Register(D3DResource* pResource, void* pBase);                               // RET 8
HRESULT XBOXAPI D3DTexture_GetSurfaceLevel(D3DTexture* pTexture, UINT Level, D3DSurface** ppSurfaceLevel); // 0xC
HRESULT XBOXAPI D3DTexture_LockRect(D3DTexture* pTexture, UINT Level, D3DLOCKED_RECT* pLockedRect,
                                    const D3DRECT* pRect, DWORD Flags);                                // RET 0x14
HRESULT XBOXAPI D3DSurface_LockRect(D3DSurface* pSurface, D3DLOCKED_RECT* pLockedRect, const D3DRECT* pRect,
                                    DWORD Flags);                                                      // RET 0x10
HRESULT XBOXAPI D3DVolumeTexture_LockBox(D3DVolumeTexture* pVolumeTexture, UINT Level, D3DLOCKED_BOX* pLockedVolume,
                                         const void* pBox, DWORD Flags);                               // RET 0x14
HRESULT XBOXAPI D3DVertexBuffer_Lock(D3DVertexBuffer* pVertexBuffer, UINT OffsetToLock, UINT SizeToLock,
                                     BYTE** ppbData, DWORD Flags);                                     // RET 0x14
HRESULT XBOXAPI D3DSurface_GetDesc(D3DSurface* pSurface, D3DSURFACE_DESC* pDesc);                     // RET 8
HRESULT XBOXAPI Get2DSurfaceDesc(D3DPixelContainer* pPixels, DWORD Level, D3DSURFACE_DESC* pDesc);    // RET 0xC

// ---- Tiles, render targets, copies (targets.cpp) ----
void XBOXAPI D3DDevice_GetTile(DWORD Index, D3DTILE* pTile);                                           // RET 8
void XBOXAPI D3DDevice_SetTile(DWORD Index, const D3DTILE* pTile);                                     // RET 8
HRESULT XBOXAPI D3DDevice_SetRenderTarget(D3DSurface* pRenderTarget, D3DSurface* pNewZStencil);       // RET 8
HRESULT XBOXAPI D3DDevice_CopyRects(D3DSurface* pSourceSurface, const D3DRECT* pSourceRectsArray, UINT cRects,
                                    D3DSurface* pDestinationSurface, const D3DPOINT* pDestPointsArray); // RET 0x14
```

In `libs/xd3d8/src/device.h`, add `D3DTILE tiles[8] = {};` to `Device` with the comment "SetTile/GetTile slots (notes §E); unused slots are all zeros".

- [ ] **Step 4: Implement**

Add to `libs/xd3d8/src/surfaces.h`, and implement in `surfaces.cpp`:

```cpp
// The references D3D itself holds on a bound resource (SetRenderTarget, SetTexture, SetStreamSource, SetIndices:
// Common += 0x80000; notes §2.2). drop_internal_ref destroys the resource when neither the game nor D3D holds it any
// more ((Common & 0x78FFFF) == 0, as SetTexture 0x0018DF10 tests).
void add_internal_ref(D3DResource* resource);
void drop_internal_ref(D3DResource* resource);
```

```cpp
void add_internal_ref(D3DResource* resource) {
    resource->Common += kCommonInternalRefOne;
}

void drop_internal_ref(D3DResource* resource) {
    if (common_internal_refs(resource->Common) == 0) {
        xkrnl::warn_once("drop_internal_ref", resource->Common, "dropped an internal reference that was not held");
        return;
    }
    resource->Common -= kCommonInternalRefOne;
    if ((resource->Common & (kCommonInternalRefMask | kCommonRefCountMask)) == 0) destroy_resource(resource);
}
```

Create `libs/xd3d8/src/resources.h`:

```cpp
#pragma once
// Where each level of a texture or surface lives (spec M3a §4.3). The layout is xd3d8's own: levels packed from Data,
// level 0 first; the game reaches levels only through LockRect, LockBox and GetSurfaceLevel.
#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

struct LevelLayout {
    DWORD offset = 0;   // bytes from Data
    DWORD width = 0, height = 0, depth = 1;
    DWORD pitch = 0;    // bytes per row (per row of 4x4 blocks for DXT)
    DWORD slice = 0;    // bytes per depth slice (pitch * height, or the whole level for DXT)
    DWORD bytes = 0;    // the whole level
};

// The layout of `level` of a texture or surface header. A level past the last one is a guest bug: logs and aborts.
LevelLayout level_layout(const D3DPixelContainer& pixels, UINT level);

// The bytes a whole mip chain needs.
DWORD chain_bytes(const D3DPixelContainer& pixels);

}  // namespace xd3d8::detail
```

Create `libs/xd3d8/src/resources.cpp`:

```cpp
// Texture, surface and buffer resources (spec M3a §4.3; notes §A, §C, §2.3).
#include "resources.h"

#include <xkrnl/functions.h>
#include <xkrnl/log.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "device.h"
#include "formats.h"
#include "guest_ptr.h"
#include "surfaces.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8 {
namespace detail {
namespace {

constexpr DWORD kPageReadWrite = 0x04;
constexpr DWORD kHighestAddress = 0x7FFFFFFF;
constexpr DWORD kDataAlignment = 0x1000;

DWORD log2_ceil(DWORD v) {
    DWORD n = 0;
    while ((1u << n) < v) ++n;
    return n;
}

DWORD round_up(DWORD value, DWORD multiple) {
    return (value + multiple - 1) / multiple * multiple;
}

// Width, height and depth of the whole resource (level 0).
void base_size(const D3DPixelContainer& p, DWORD& w, DWORD& h, DWORD& d) {
    if (p.Size != 0) {   // linear: dimensions in Size (notes §C)
        w = size_width(p.Size);
        h = size_height(p.Size);
        d = 1;
        return;
    }
    w = 1u << format_log2_width(p.Format);
    h = 1u << format_log2_height(p.Format);
    d = format_dimension(p.Format) == 3 ? 1u << format_log2_depth(p.Format) : 1;
}

void* allocate_data(DWORD bytes) {
    void* data = xkrnl::MmAllocateContiguousMemoryEx(bytes, 0, kHighestAddress, kDataAlignment, kPageReadWrite);
    if (data) std::memset(data, 0, bytes);
    return data;
}

template <typename T>
T* allocate_header() {
    auto* h = static_cast<T*>(xkrnl::ExAllocatePool(sizeof(T)));
    if (h) std::memset(h, 0, sizeof(T));
    return h;
}

// A texture header for (w, h, d) of `code` with `levels` (0 = the whole chain), and its memory.
HRESULT create_texture(UINT w, UINT h, UINT d, UINT levels, DWORD code, bool volume, D3DPixelContainer** out) {
    const FormatInfo info = format_info(code);
    if (!info.known || w == 0 || h == 0 || d == 0 || w > 4096 || h > 4096) {
        xkrnl::warn_once("D3DDevice_CreateTexture", code, "unsupported format or size; D3DERR_INVALIDCALL");
        return kInvalidCall;
    }
    auto* tex = allocate_header<D3DPixelContainer>();
    if (!tex) return kOutOfMemory;
    tex->Common = kCommonTypeTexture | kCommonD3DCreated | 1;
    if (info.linear) {
        // Linear textures have one level and their dimensions in Size, like a linear surface.
        if (levels > 1) xkrnl::warn_once("D3DDevice_CreateTexture", code, "a linear texture gets one level");
        const DWORD pitch = round_up(w * info.bits_per_pixel / 8, 64);
        tex->Format = make_format(code, 2, 1, 0, 0, 0);
        tex->Size = make_size(w, h, pitch);
    } else {
        const DWORD lw = log2_ceil(w), lh = log2_ceil(h), ld = volume ? log2_ceil(d) : 0;
        if ((1u << lw) != w || (1u << lh) != h)
            xkrnl::warn_once("D3DDevice_CreateTexture", w | (h << 16), "a swizzled size that is not a power of two "
                                                                     "is rounded up");
        const DWORD full_chain = std::max(lw, std::max(lh, ld)) + 1;
        const DWORD n = levels == 0 ? full_chain : std::min<DWORD>(levels, full_chain);
        tex->Format = make_format(code, volume ? 3 : 2, n, lw, lh, ld);
    }
    void* data = allocate_data(chain_bytes(*tex));
    if (!data) {
        xkrnl::ExFreePool(tex);
        return kOutOfMemory;
    }
    tex->Data = guest_address(data);
    *out = tex;
    return kS_OK;
}

}  // namespace

LevelLayout level_layout(const D3DPixelContainer& p, UINT level) {
    const DWORD code = format_code(p.Format);
    const FormatInfo info = format_info(code);
    const DWORD levels = p.Size != 0 ? 1 : std::max<DWORD>(1, format_levels(p.Format));
    if (level >= levels) {
        std::fprintf(stderr, "xd3d8: level %u of a %u-level resource\n", level, levels);
        std::abort();
    }
    DWORD w0, h0, d0;
    base_size(p, w0, h0, d0);
    LevelLayout l;
    for (UINT i = 0; i <= level; ++i) {
        l.offset += i == 0 ? 0 : l.bytes;
        l.width = std::max<DWORD>(1, w0 >> i);
        l.height = std::max<DWORD>(1, h0 >> i);
        l.depth = std::max<DWORD>(1, d0 >> i);
        if (p.Size != 0) {
            l.pitch = size_pitch(p.Size);
            l.slice = l.pitch * l.height;
        } else if (is_dxt(code)) {
            const DWORD block_bytes = code == 0x0C ? 8 : 16;
            l.pitch = l.width * (code == 0x0C ? 2 : 4);   // nominal row size (notes §2.3)
            l.slice = std::max<DWORD>(1, (l.width + 3) / 4) * std::max<DWORD>(1, (l.height + 3) / 4) * block_bytes;
        } else {
            l.pitch = l.width * info.bits_per_pixel / 8;
            l.slice = l.pitch * l.height;
        }
        l.bytes = l.slice * l.depth;
    }
    return l;
}

DWORD chain_bytes(const D3DPixelContainer& p) {
    const DWORD levels = p.Size != 0 ? 1 : std::max<DWORD>(1, format_levels(p.Format));
    const LevelLayout last = level_layout(p, levels - 1);
    return last.offset + last.bytes;
}

}  // namespace detail

using detail::guest_address;
using detail::guest_ptr;

HRESULT XBOXAPI D3DDevice_CreateTexture(UINT Width, UINT Height, UINT Levels, DWORD, DWORD Format, DWORD,
                                        D3DTexture** pp) {
    return detail::create_texture(Width, Height, 1, Levels, Format, false, pp);
}

HRESULT XBOXAPI D3DDevice_CreateVolumeTexture(UINT Width, UINT Height, UINT Depth, UINT Levels, DWORD, DWORD Format,
                                              DWORD, D3DVolumeTexture** pp) {
    return detail::create_texture(Width, Height, Depth, Levels, Format, true, pp);
}

HRESULT XBOXAPI D3DDevice_CreateImageSurface(UINT Width, UINT Height, DWORD Format, D3DSurface** pp) {
    // D3D_CreateStandAloneSurface (0x0018E800) writes Common 0x81050001: a surface that owns its memory. A linear
    // format gets a linear layout; any other format the same packed layout as a one-level texture.
    if (detail::format_info(Format).linear) {
        D3DSurface* s = detail::create_linear_surface(Width, Height, Format, 0);
        s->Common += 1;
        *pp = s;
        return kS_OK;
    }
    D3DPixelContainer* tex = nullptr;
    const HRESULT hr = detail::create_texture(Width, Height, 1, 1, Format, false, &tex);
    if (hr != kS_OK) return hr;
    auto* s = detail::allocate_header<D3DSurface>();
    std::memcpy(s, tex, sizeof *tex);
    s->Common = kCommonTypeSurface | kCommonD3DCreated | kCommonSurfaceOwnsMemory | 1;
    xkrnl::ExFreePool(tex);
    *pp = s;
    return kS_OK;
}

HRESULT XBOXAPI D3DDevice_CreateVertexBuffer(UINT Length, DWORD, DWORD, DWORD, D3DVertexBuffer** pp) {
    auto* vb = detail::allocate_header<D3DVertexBuffer>();
    void* data = detail::allocate_data(Length ? Length : 1);
    if (!vb || !data) return kOutOfMemory;
    vb->Common = kCommonTypeVertexBuffer | kCommonD3DCreated | 1;   // 0x01000001, as 0x00199760 writes
    vb->Data = guest_address(data);
    *pp = vb;
    return kS_OK;
}

HRESULT XBOXAPI D3DDevice_CreateIndexBuffer(UINT Length, DWORD, DWORD, DWORD, D3DIndexBuffer** pp) {
    // The original keeps the indices inline after the header in game-heap memory (0x00199720); xd3d8 gives them their
    // own contiguous block like a vertex buffer, so destroy_resource frees every resource the same way. The game only
    // uses Data as a pointer (0x0015603B), so the difference is invisible to it.
    auto* ib = detail::allocate_header<D3DIndexBuffer>();
    void* data = detail::allocate_data(Length ? Length : 1);
    if (!ib || !data) return kOutOfMemory;
    ib->Common = kCommonTypeIndexBuffer | kCommonD3DCreated | 1;    // 0x01010001
    ib->Data = guest_address(data);
    *pp = ib;
    return kS_OK;
}

void XBOXAPI D3DResource_Register(D3DResource* pResource, void* pBase) {
    // The original stores (Data + pBase) & 0x3FFFFFF, a 26-bit physical address (0x001929E0). Here the identity-mapped
    // address is kept whole, because every reader of Data is an xd3d8 function or uses it as a CPU pointer (notes §A).
    pResource->Data += guest_address(pBase);
}

HRESULT XBOXAPI D3DTexture_GetSurfaceLevel(D3DTexture* pTexture, UINT Level, D3DSurface** pp) {
    const detail::LevelLayout l = detail::level_layout(*pTexture, Level);
    auto* s = detail::allocate_header<D3DSurface>();
    if (!s) return kOutOfMemory;
    // A surface level owns no memory: it points into its texture and holds a reference on it (Parent, notes §C).
    s->Common = kCommonTypeSurface | kCommonD3DCreated | 1;
    s->Data = pTexture->Data + l.offset;
    s->Size = pTexture->Size;
    s->Format = pTexture->Size != 0 ? pTexture->Format
                                    : make_format(format_code(pTexture->Format), 2, 1, detail::log2_ceil(l.width),
                                                  detail::log2_ceil(l.height), 0);
    s->Parent = guest_address(pTexture);
    pTexture->Common += 1;
    *pp = s;
    return kS_OK;
}
```

Continue `resources.cpp` with the locks and descriptions:

```cpp
namespace {

// The byte offset of a rectangle's top-left corner in a level. A rectangle in a swizzled or DXT level has no simple
// offset; such locks warn once and lock the whole level, which is what every lock the game makes asks for anyway
// (notes §2.3: pRect is NULL at every traced site).
DWORD rect_offset(const D3DPixelContainer& p, const detail::LevelLayout& l, const D3DRECT* rect, const char* fn) {
    if (!rect) return 0;
    if (p.Size == 0) {
        xkrnl::warn_once(fn, format_code(p.Format), "a rectangle lock of a swizzled level locks the whole level");
        return 0;
    }
    return DWORD(rect->y1) * l.pitch + DWORD(rect->x1) * detail::format_info(format_code(p.Format)).bits_per_pixel / 8;
}

HRESULT lock_level(D3DPixelContainer* p, UINT level, D3DLOCKED_RECT* out, const D3DRECT* rect, const char* fn) {
    const detail::LevelLayout l = detail::level_layout(*p, level);
    out->Pitch = INT(l.pitch);
    out->pBits = p->Data + l.offset + rect_offset(*p, l, rect, fn);   // Data + offset; never | 0x80000000
    return kS_OK;
}

void describe(const D3DPixelContainer& p, UINT level, D3DSURFACE_DESC* desc) {
    const detail::LevelLayout l = detail::level_layout(p, level);
    const detail::FormatInfo info = detail::format_info(format_code(p.Format));
    desc->Format = format_code(p.Format);
    desc->Type = format_dimension(p.Format) == 3 ? kTypeVolume : kTypeSurface;
    desc->Usage = info.depth ? 2 : info.renderable ? 1 : 0;   // as Get2DSurfaceDesc 0x00192F50 derives it
    desc->Size = l.bytes;
    // The device's multisample type for the current render target, D3DMULTISAMPLE_NONE for anything else.
    const detail::Device* d = detail::current_device();
    desc->MultiSampleType = d && d->render_target && d->render_target->Data == p.Data ? d->params.MultiSampleType
                                                                                       : kMultisampleNone;
    desc->Width = l.width;
    desc->Height = l.height;
}

}  // namespace

HRESULT XBOXAPI D3DTexture_LockRect(D3DTexture* pTexture, UINT Level, D3DLOCKED_RECT* pLockedRect,
                                    const D3DRECT* pRect, DWORD) {
    return lock_level(pTexture, Level, pLockedRect, pRect, "D3DTexture_LockRect");
}

HRESULT XBOXAPI D3DSurface_LockRect(D3DSurface* pSurface, D3DLOCKED_RECT* pLockedRect, const D3DRECT* pRect, DWORD) {
    return lock_level(reinterpret_cast<D3DPixelContainer*>(pSurface), 0, pLockedRect, pRect, "D3DSurface_LockRect");
}

HRESULT XBOXAPI D3DVolumeTexture_LockBox(D3DVolumeTexture* pVolume, UINT Level, D3DLOCKED_BOX* out, const void* pBox,
                                         DWORD) {
    if (pBox) xkrnl::warn_once("D3DVolumeTexture_LockBox", 1, "a box lock locks the whole level");
    const detail::LevelLayout l = detail::level_layout(*pVolume, Level);
    out->RowPitch = INT(l.pitch);
    out->SlicePitch = INT(l.slice);
    out->pBits = pVolume->Data + l.offset;
    return kS_OK;
}

HRESULT XBOXAPI D3DVertexBuffer_Lock(D3DVertexBuffer* pVB, UINT OffsetToLock, UINT, BYTE** ppbData, DWORD) {
    *ppbData = guest_ptr<BYTE>(pVB->Data + OffsetToLock);   // (Data | 0x80000000) + offset in the original
    return kS_OK;
}

HRESULT XBOXAPI D3DSurface_GetDesc(D3DSurface* pSurface, D3DSURFACE_DESC* pDesc) {
    describe(*reinterpret_cast<D3DPixelContainer*>(pSurface), 0, pDesc);
    return kS_OK;
}

HRESULT XBOXAPI Get2DSurfaceDesc(D3DPixelContainer* pPixels, DWORD Level, D3DSURFACE_DESC* pDesc) {
    describe(*pPixels, Level, pDesc);
    return kS_OK;
}

}  // namespace xd3d8
```

Create `libs/xd3d8/src/targets.cpp`:

```cpp
// Tiles, render targets and CopyRects (spec M3a §4.3; notes §E).
#include <xkrnl/log.h>

#include <cstring>

#include "device.h"
#include "formats.h"
#include "guest_ptr.h"
#include "resources.h"
#include "surfaces.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8 {

void XBOXAPI D3DDevice_GetTile(DWORD Index, D3DTILE* pTile) {
    if (Index >= 8) {
        xkrnl::warn_once("D3DDevice_GetTile", Index, "tile index past 7; an empty tile is returned");
        std::memset(pTile, 0, sizeof *pTile);
        return;
    }
    *pTile = detail::device().tiles[Index];
}

void XBOXAPI D3DDevice_SetTile(DWORD Index, const D3DTILE* pTile) {
    if (Index >= 8) {
        xkrnl::warn_once("D3DDevice_SetTile", Index, "tile index past 7; ignored");
        return;
    }
    // Kept exactly: the game frees tile.pMemory with MmFreeContiguousMemory after GetTile (0x0014E5D0). The original
    // also programs the NV2A tile from pMemory & 0x3FFFFFF; there is no NV2A here. NULL (or pMemory 0) clears the slot.
    D3DTILE& slot = detail::device().tiles[Index];
    if (!pTile || pTile->pMemory == 0) std::memset(&slot, 0, sizeof slot);
    else slot = *pTile;
}

HRESULT XBOXAPI D3DDevice_SetRenderTarget(D3DSurface* pRenderTarget, D3DSurface* pNewZStencil) {
    detail::Device& d = detail::device();
    // The device holds an internal reference on what it renders to, like SetTexture does on textures (notes §2.2); the
    // old targets lose theirs and are destroyed if nothing else holds them. A NULL target keeps the current one.
    D3DSurface* new_rt = pRenderTarget ? pRenderTarget : d.render_target;
    if (new_rt != d.render_target) {
        detail::add_internal_ref(reinterpret_cast<D3DResource*>(new_rt));
        if (d.render_target) detail::drop_internal_ref(reinterpret_cast<D3DResource*>(d.render_target));
        d.render_target = new_rt;
    }
    if (pNewZStencil != d.depth_target) {
        if (pNewZStencil) detail::add_internal_ref(reinterpret_cast<D3DResource*>(pNewZStencil));
        if (d.depth_target) detail::drop_internal_ref(reinterpret_cast<D3DResource*>(d.depth_target));
        d.depth_target = pNewZStencil;
    }
    return kS_OK;
}

HRESULT XBOXAPI D3DDevice_CopyRects(D3DSurface* src, const D3DRECT* rects, UINT count, D3DSurface* dst,
                                    const D3DPOINT* points) {
    // A CPU copy between linear surfaces of the same format (the GPU blit is M3b's). The one game caller (0x001527FA)
    // copies one rectangle.
    if (src->Size == 0 || dst->Size == 0 || format_code(src->Format) != format_code(dst->Format)) {
        xkrnl::warn_once("D3DDevice_CopyRects", format_code(src->Format),
                         "only same-format linear copies are supported; nothing copied");
        return kS_OK;
    }
    const DWORD bpp = detail::format_info(format_code(src->Format)).bits_per_pixel / 8;
    const DWORD sp = size_pitch(src->Size), dp = size_pitch(dst->Size);
    const D3DRECT whole{0, 0, LONG(size_width(src->Size)), LONG(size_height(src->Size))};
    const UINT n = rects ? count : 1;
    for (UINT i = 0; i < n; ++i) {
        const D3DRECT& r = rects ? rects[i] : whole;
        const LONG dx = points ? points[i].x : r.x1, dy = points ? points[i].y : r.y1;
        for (LONG y = r.y1; y < r.y2; ++y) {
            const auto* from = detail::guest_ptr<uint8_t>(src->Data + DWORD(y) * sp + DWORD(r.x1) * bpp);
            auto* to = detail::guest_ptr<uint8_t>(dst->Data + DWORD(dy + (y - r.y1)) * dp + DWORD(dx) * bpp);
            std::memcpy(to, from, DWORD(r.x2 - r.x1) * bpp);
        }
    }
    return kS_OK;
}

}  // namespace xd3d8
```

The rectangles come from the game, so bound-check every rectangle against both surfaces before copying. Skip out-of-range rectangles with a `warn_once`. Add a test case for that: a rectangle past the destination's right edge is skipped and nothing outside the surface is written.

In `device.cpp`'s `Direct3D_CreateDevice`, after `d.render_target = d.back[0]; d.depth_target = d.depth;`, add one internal reference to each target, so that every bound target holds the "bound" reference `SetRenderTarget` later drops:

```cpp
    // The bound targets hold one more internal reference than the device's own, which SetRenderTarget drops when it
    // binds something else (targets.cpp).
    detail::add_internal_ref(reinterpret_cast<D3DResource*>(d.render_target));
    if (d.depth_target) detail::add_internal_ref(reinterpret_cast<D3DResource*>(d.depth_target));
```

Update `test_device.cpp`'s first test accordingly: the back buffer and depth surface now report 2 internal references, and the others 1. Add those CHECKs.

Add the 17 rows to `replacements.cpp` in two groups, `// Resources` and `// Tiles, targets, copies`, in the same order as the test's map. Add `src/resources.cpp src/targets.cpp` to `libs/xd3d8/CMakeLists.txt`.

- [ ] **Step 5: Run the tests and the boot**

1. Build both presets and run `--test-case="CreateTexture*,DXT texture*,a linear-format*,CreateVolumeTexture*,vertex and index*,Register*,GetSurfaceLevel*,Get2DSurfaceDesc*,unused tiles*,SetRenderTarget*,CopyRects*,xd3d8::replacements*"`, then all tests.
2. Boot 5 times with a fresh `--userdata` and `--hidden-window`. Record the new frontier in `tests/golden/boot_frontier.txt`. A trap in a function this task implements, a `CRASH`, or `xd3d8:` abort text in the log is a defect: debug it with a regression test first.
3. Check the log for `D3DDevice_CreateTexture` and other `warn_once` lines, and list them in the commit message. Each one names a case the game hits that this task treats as unsupported.

- [ ] **Step 6: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xd3d8 tests/xd3d8 tests/CMakeLists.txt tests/golden/boot_frontier.txt
git -c user.email="jaylon@kobo.io" commit -m "xd3d8 resources: textures, buffers, surface levels, locks, descriptions, tiles, render targets

Register keeps full pointers and every Lock returns Data + offset (notes §A).
New frontier: <TRAP line>.

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---
### Task 8: `xd3d8` state — shadow globals, render and texture state, transforms, lights, textures, streams

Spec §4.3 (State), M3a-D5. Notes §2.1 (the 17 `SetRenderState_Simple` methods), §2.2 (every setter's exact shadow writes and dirty bits), survey §2 (the globals the game touches itself).

**How the shadow globals are reached.**
- The XDK's D3D data lives in the XBE image. In `jsrf.exe` it is mapped at its original addresses, so the host hands `xd3d8` a pointer to guest address `0x0019DCE0`, the start of the region (`D3D_g_pDevice`).
- Tests hand it a zeroed buffer of the same size.
- Every shadow access goes through one small class that checks the address is inside the region `0x0019DCE0`–`0x0019E340`.
- Each setter writes exactly the slot and dirty bits notes §2.2 lists for the original. It also records the value in the device's state block for M3b.

**Files:**
- Create: `libs/xd3d8/src/shadows.h`, `libs/xd3d8/src/shadows.cpp`, `libs/xd3d8/src/state.h`, `libs/xd3d8/src/state.cpp`, `tests/xd3d8/test_state.cpp`
- Modify: `libs/xd3d8/include/xd3d8/xd3d8.h`, `libs/xd3d8/src/device.h`, `libs/xd3d8/src/device.cpp`, `libs/xd3d8/src/present.cpp`, `libs/xd3d8/src/replacements.cpp`, `libs/xd3d8/CMakeLists.txt`, `tests/xd3d8/d3d_fixture.h`, `tests/xd3d8/test_replacements.cpp`, `tests/CMakeLists.txt`, `host/boot.cpp`, `tests/golden/boot_frontier.txt`

**Interfaces:**
- Consumes: Task 6 (`Device`, `device()`, `set_services`), Task 7 (`add_internal_ref`, `drop_internal_ref`).
- Produces:
  ```cpp
  namespace xd3d8 {
  struct Services { rhi::FrameQueue* frames = nullptr; uint8_t* d3d_globals = nullptr; };   // + the new field
  constexpr DWORD kD3DGlobalsBase = 0x0019DCE0;   constexpr DWORD kD3DGlobalsEnd = 0x0019E340;
  namespace detail {
  class Shadows { public: void attach(uint8_t*); DWORD read(DWORD) const; void write(DWORD, DWORD); void or_dirty(DWORD); };
  Shadows& shadows();
  struct StateBlock;   // in Device: device().state
  }
  }
  ```

- [ ] **Step 1: Write the failing tests**

In `tests/xd3d8/d3d_fixture.h`, give the fixture the shadow region and pass it in:

```cpp
    // Stands in for the XBE's D3D data at 0x0019DCE0-0x0019E340 (spec M3a-D5).
    std::vector<uint8_t> d3d_globals = std::vector<uint8_t>(xd3d8::kD3DGlobalsEnd - xd3d8::kD3DGlobalsBase, 0);
```

and change the constructor's call to `xd3d8::set_services(xd3d8::Services{&frames, d3d_globals.data()});`. Add a helper:

```cpp
    // The shadow dword at guest address `address`, as the game would read it.
    uint32_t shadow(uint32_t address) const {
        uint32_t v;
        std::memcpy(&v, &d3d_globals[address - xd3d8::kD3DGlobalsBase], 4);
        return v;
    }
```

with `#include <cstring>` and `#include <vector>`.

Create `tests/xd3d8/test_state.cpp`:

```cpp
// State setters write the XDK's shadow slots and dirty bits (spec M3a-D5, notes §2.2), because the game reads them
// back (GetRenderState at 0x001507C0 reads [State*4 + 0x19E0E0]).
#include <doctest/doctest.h>

#include <algorithm>
#include <vector>

#include "d3d_fixture.h"
#include "state.h"

using namespace xd3d8;

namespace {

constexpr uint32_t kDirty = 0x0019DED8;

}  // namespace

TEST_CASE("complex render-state setters write their D3D_g_ComplexRenderState slot and dirty bits") {
    D3dFixture f;
    create_jsrf_device();
    struct Row {
        void(XBOXAPI* setter)(DWORD);
        uint32_t slot;
        uint32_t dirty;
    };
    // notes §2.2, one row per setter.
    const Row rows[] = {
        {&D3DDevice_SetRenderState_PSTextureModes, 0x0019E2B4, 0x4000},
        {&D3DDevice_SetRenderState_VertexBlend, 0x0019E2B8, 0x200},
        {&D3DDevice_SetRenderState_FogColor, 0x0019E2BC, 0},
        {&D3DDevice_SetRenderState_FillMode, 0x0019E2C0, 0},
        {&D3DDevice_SetRenderState_BackFillMode, 0x0019E2C4, 0},
        {&D3DDevice_SetRenderState_TwoSidedLighting, 0x0019E2C8, 0x1000},
        {&D3DDevice_SetRenderState_NormalizeNormals, 0x0019E2CC, 0x200},
        {&D3DDevice_SetRenderState_ZEnable, 0x0019E2D0, 0},
        {&D3DDevice_SetRenderState_StencilEnable, 0x0019E2D4, 0},
        {&D3DDevice_SetRenderState_StencilFail, 0x0019E2D8, 0},
        {&D3DDevice_SetRenderState_FrontFace, 0x0019E2DC, 0},
        {&D3DDevice_SetRenderState_CullMode, 0x0019E2E0, 0},
        {&D3DDevice_SetRenderState_TextureFactor, 0x0019E2E4, 0},
        {&D3DDevice_SetRenderState_ZBias, 0x0019E2E8, 0},
        {&D3DDevice_SetRenderState_LogicOp, 0x0019E2EC, 0},
        {&D3DDevice_SetRenderState_EdgeAntiAlias, 0x0019E2F0, 0},
        {&D3DDevice_SetRenderState_MultiSampleAntiAlias, 0x0019E2F4, 0},
        {&D3DDevice_SetRenderState_MultiSampleMask, 0x0019E2F8, 0},
        {&D3DDevice_SetRenderState_MultiSampleMode, 0x0019E2FC, 0x100},
        {&D3DDevice_SetRenderState_MultiSampleRenderTargetMode, 0x0019E300, 0x100},
        {&D3DDevice_SetRenderState_ShadowFunc, 0x0019E304, 0},
        {&D3DDevice_SetRenderState_LineWidth, 0x0019E308, 0},
        {&D3DDevice_SetRenderState_Dxt1NoiseEnable, 0x0019E30C, 0},
        {&D3DDevice_SetRenderState_YuvEnable, 0x0019E310, 0},
        {&D3DDevice_SetRenderState_OcclusionCullEnable, 0x0019E314, 0},
        {&D3DDevice_SetRenderState_StencilCullEnable, 0x0019E318, 0},
        {&D3DDevice_SetRenderState_RopZCmpAlwaysRead, 0x0019E31C, 0},
        {&D3DDevice_SetRenderState_RopZRead, 0x0019E320, 0},
        {&D3DDevice_SetRenderState_DoNotCullUncompressed, 0x0019E324, 0},
    };
    uint32_t value = 0x100;
    for (const Row& r : rows) {
        INFO("slot 0x" << std::hex << r.slot);
        std::fill(f.d3d_globals.begin(), f.d3d_globals.end(), uint8_t(0));
        r.setter(++value);
        CHECK(f.shadow(r.slot) == value);
        CHECK(f.shadow(kDirty) == r.dirty);
    }
}

TEST_CASE("SetRenderState_Simple writes no shadow slot; the game mirrors those 17 states itself") {
    D3dFixture f;
    create_jsrf_device();
    // 0x001507EC-0x001507FA: MOV ECX,0x4037C (shade mode); MOV EDX,ESI; CALL 0x0018E930. notes §2.1.
    D3DDevice_SetRenderState_Simple(0x4037C, 0x1D01);
    for (size_t i = 0; i < f.d3d_globals.size(); ++i) CHECK(f.d3d_globals[i] == 0);
    CHECK(detail::device().state.simple.at(0x4037C) == 0x1D01);   // recorded for M3b
}

TEST_CASE("texture-stage setters write D3D_g_DeferredTextureState at 0x19DEE0 + Stage*0x80 + Type*4") {
    D3dFixture f;
    create_jsrf_device();
    D3DDevice_SetTextureState_TexCoordIndex(2, 0x00010001);
    CHECK(f.shadow(0x0019DF50 + 2 * 0x80) == 0x00010001);
    CHECK(f.shadow(kDirty) == 0x47F);
    D3DDevice_SetTextureState_BumpEnv(1, 0x16, 0x3F800000);
    CHECK(f.shadow(0x0019DEE0 + (1 * 32 + 0x16) * 4) == 0x3F800000);
    D3DDevice_SetTextureState_BorderColor(3, 0xFF00FF00);
    CHECK(f.shadow(0x0019DF54 + 3 * 0x80) == 0xFF00FF00);
    D3DDevice_SetTextureState_ColorKeyColor(0, 0x12345678);
    CHECK(f.shadow(0x0019DF58) == 0x12345678);
}

TEST_CASE("SetTransform/GetTransform round-trip, with the dirty bits of 0x0019A108") {
    D3dFixture f;
    create_jsrf_device();
    D3DMATRIX m{};
    for (int i = 0; i < 16; ++i) m.m[i / 4][i % 4] = float(i);
    D3DDevice_SetTransform(0 /*VIEW*/, &m);
    CHECK(f.shadow(kDirty) == 0x1200);
    D3DMATRIX back{};
    D3DDevice_GetTransform(0, &back);
    CHECK(back.m[3][2] == 14.0f);
    std::fill(f.d3d_globals.begin(), f.d3d_globals.end(), uint8_t(0));
    D3DDevice_SetTransform(1 /*PROJECTION*/, &m);
    CHECK(f.shadow(kDirty) == 0x200);
}

TEST_CASE("material, lights, viewport and gamma are stored and read back") {
    D3dFixture f;
    create_jsrf_device();
    D3DMATERIAL8 mat{};
    mat.Power = 8.0f;
    D3DDevice_SetMaterial(&mat);
    CHECK(f.shadow(kDirty) == 0x1000);
    CHECK(detail::device().state.material.Power == 8.0f);
    D3DLIGHT8 light{};
    light.Type = 3;
    D3DDevice_SetLight(5, &light);
    D3DDevice_LightEnable(5, 1);
    CHECK(detail::device().state.lights.at(5).light.Type == 3);
    CHECK(detail::device().state.lights.at(5).enabled);
    D3DVIEWPORT8 vp{0, 0, 640, 480, 0.0f, 1.0f};
    D3DDevice_SetViewport(&vp);
    CHECK(detail::device().state.viewport.Width == 640);
    D3DGAMMARAMP ramp{};
    ramp.green[10] = 77;
    CHECK(D3DDevice_SetGammaRamp(0, &ramp) == kS_OK);
    D3DGAMMARAMP back{};
    D3DDevice_GetGammaRamp(&back);
    CHECK(back.green[10] == 77);
}

TEST_CASE("SetTexture holds internal references and GetTexture2 hands one out") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = nullptr;
    D3DDevice_CreateTexture(16, 16, 1, 0, 0x06, 0, &tex);
    D3DDevice_SetTexture(1, tex);
    CHECK(common_internal_refs(tex->Common) == 1);
    CHECK(f.shadow(kDirty) == 0x4000);
    D3DBaseTexture* got = nullptr;
    REQUIRE(D3DDevice_GetTexture2(1, &got) == kS_OK);
    CHECK(got == tex);
    CHECK(common_refcount(tex->Common) == 2);
    D3DResource_Release(got);
    D3DResource_Release(tex);   // the game's references are gone; the bound texture stays alive
    CHECK(tex->Data != 0);
    std::fill(f.d3d_globals.begin(), f.d3d_globals.end(), uint8_t(0));
    D3DDevice_SetTexture(1, nullptr);   // drops the last reference: destroyed
    CHECK(f.shadow(kDirty) == 0x4800);
}

TEST_CASE("SetStreamSource writes D3D_g_Stream and SetIndices writes the index pointer the game reads") {
    D3dFixture f;
    create_jsrf_device();
    D3DVertexBuffer* vb = nullptr;
    D3DDevice_CreateVertexBuffer(64, 0, 0, 0, &vb);
    D3DDevice_SetStreamSource(0, vb, 24);
    CHECK(f.shadow(0x0019DCE8) == 24);                                // Stride
    CHECK(f.shadow(0x0019DCF0) == detail::guest_address(vb));         // the vertex buffer
    CHECK(f.shadow(kDirty) == 0x70);
    D3DIndexBuffer* ib = nullptr;
    D3DDevice_CreateIndexBuffer(64, 0, 0x65, 0, &ib);
    D3DDevice_SetIndices(ib, 0);
    CHECK(f.shadow(0x0019DED4) == ib->Data);   // 0x00155F1A reads it and adds start*2 (notes §A)
    D3DDevice_SetIndices(nullptr, 0);
    CHECK(f.shadow(0x0019DED4) == 0);
    D3DDevice_SetStreamSource(0, nullptr, 0);
    D3DResource_Release(vb);
    D3DResource_Release(ib);
}

TEST_CASE("a shadow write outside 0x19DCE0-0x19E340 is refused (Shadows guards the region)") {
    detail::Shadows s;
    std::vector<uint8_t> region(kD3DGlobalsEnd - kD3DGlobalsBase, 0);
    s.attach(region.data());
    s.write(0x0019E2B4, 7);
    CHECK(s.read(0x0019E2B4) == 7);
    CHECK(detail::Shadows::in_region(0x0019DCE0));
    CHECK_FALSE(detail::Shadows::in_region(0x0019E340));
    CHECK_FALSE(detail::Shadows::in_region(0x0019DCDC));
}
```

The setter list above is written as a map from setter function to expected slot and dirty value. Before writing each row, re-check its slot and dirty value against notes §2.2. The notes list `MultiSampleMode` and `MultiSampleRenderTargetMode` as "via SetRenderTarget (0x100)", which is why the table expects 0x100 for those two.

`ZBias` also makes five `SetRenderStateNotInline` writes (`D3D_g_RenderState[0x4D..0x51]`, 0x0019E214–0x0019E224) derived from its float conversion. Implement those too: ask Ghidra (0x0018EE10) for the exact formula, then add a test row that checks the five slots for one value. If the formula cannot be read with certainty, write only the `ZBias` slot, add a `warn_once`, and say so in the report.

Add the new rows to `test_replacements.cpp`: the 29 complex setters, `SetRenderState_Simple` (with `xkrnl::CallConv::Fastcall`), the 4 texture-stage setters, and `SetTransform`, `GetTransform`, `SetMaterial`, `SetLight`, `LightEnable`, `SetViewport`, `SetGammaRamp`, `GetGammaRamp`, `SetTexture`, `GetTexture2`, `SetStreamSource`, `SetIndices` and `SetShaderConstantMode`. Add a `fastcall_row` helper next to `stdcall_row`.

Add `xd3d8/test_state.cpp` to the test sources.

- [ ] **Step 2: Run the build to see it fail**

Expected: undeclared functions and the missing `Services::d3d_globals`.

- [ ] **Step 3: Implement**

Add to `xd3d8.h`:

```cpp
// The XDK's D3D data in the XBE image (spec M3a-D5): D3D_g_pDevice (0x0019DCE0) up to just past D3D_SetPushBufferSize's
// globals (0x0019E32C). Game code reads and writes slots in here directly (notes survey §2).
constexpr DWORD kD3DGlobalsBase = 0x0019DCE0;
constexpr DWORD kD3DGlobalsEnd = 0x0019E340;
```

and the field `uint8_t* d3d_globals = nullptr;   // host address of guest 0x0019DCE0 (the mapped XBE), or a test buffer` in `Services`. Then add the prototypes, one per function in the notes §1 rows of this task, in a block `// ---- State (state.cpp) ----`:

```cpp
void XBOXAPI D3DDevice_SetRenderState_PSTextureModes(DWORD Value);                 // RET 4, and so on for every
// complex setter in the test's table: D3DDevice_SetRenderState_<Name>(DWORD Value), RET 4.
void XFASTCALL D3DDevice_SetRenderState_Simple(DWORD Method, DWORD Value);         // ECX, EDX; RET 0 (notes §2.1)
void XBOXAPI D3DDevice_SetTextureState_TexCoordIndex(DWORD Stage, DWORD Value);   // RET 8
void XBOXAPI D3DDevice_SetTextureState_BumpEnv(DWORD Stage, DWORD Type, DWORD Value);   // RET 0xC
void XBOXAPI D3DDevice_SetTextureState_BorderColor(DWORD Stage, DWORD Value);      // RET 8
void XBOXAPI D3DDevice_SetTextureState_ColorKeyColor(DWORD Stage, DWORD Value);    // RET 8
void XBOXAPI D3DDevice_SetTransform(DWORD State, const D3DMATRIX* pMatrix);        // RET 8
void XBOXAPI D3DDevice_GetTransform(DWORD State, D3DMATRIX* pMatrix);              // RET 8
void XBOXAPI D3DDevice_SetMaterial(const D3DMATERIAL8* pMaterial);                 // RET 4
void XBOXAPI D3DDevice_SetLight(DWORD Index, const D3DLIGHT8* pLight);             // RET 8
void XBOXAPI D3DDevice_LightEnable(DWORD Index, BOOL Enable);                      // RET 8
void XBOXAPI D3DDevice_SetViewport(const D3DVIEWPORT8* pViewport);                 // RET 4
HRESULT XBOXAPI D3DDevice_SetGammaRamp(DWORD Flags, const D3DGAMMARAMP* pRamp);    // RET 8
void XBOXAPI D3DDevice_GetGammaRamp(D3DGAMMARAMP* pRamp);                          // RET 4
void XBOXAPI D3DDevice_SetTexture(DWORD Stage, D3DBaseTexture* pTexture);          // RET 8
HRESULT XBOXAPI D3DDevice_GetTexture2(DWORD Stage, D3DBaseTexture** ppTexture);    // RET 8
void XBOXAPI D3DDevice_SetStreamSource(UINT StreamNumber, D3DVertexBuffer* pStreamData, UINT Stride);   // RET 0xC
void XBOXAPI D3DDevice_SetIndices(D3DIndexBuffer* pIndexData, UINT BaseVertexIndex);   // RET 8
void XBOXAPI D3DDevice_SetShaderConstantMode(DWORD Mode);                          // RET 4
```

Write out every complex setter's prototype, one line each: the comment "and so on" above is for this plan only, not for the header.

Create `libs/xd3d8/src/shadows.h`:

```cpp
#pragma once
// The XDK's D3D shadow globals (spec M3a-D5). Game code reads and writes some of them directly (survey §2), so the
// replacements keep them exactly as the originals would. All access goes through here, which checks the region.
#include <cstdint>

#include "xd3d8/xd3d8.h"

namespace xd3d8::detail {

constexpr DWORD kDirtyFlags = 0x0019DED8;           // ORed by setters and by the game (survey §2)
constexpr DWORD kIndexDataShadow = 0x0019DED4;      // SetIndices: the index buffer's Data (0x0018E0A6)
constexpr DWORD kStreamShadow = 0x0019DCE8;         // D3D_g_Stream: 12 bytes per stream {Stride, ?, pVB}
constexpr DWORD kStreamStride = 12;
constexpr DWORD kTextureStateBase = 0x0019DEE0;     // D3D_g_DeferredTextureState: 0x80 bytes per stage
constexpr DWORD kTextureStageStride = 0x80;
constexpr DWORD kRenderStateBase = 0x0019E0E0;      // D3D_g_RenderState: index = (address - base) / 4

class Shadows {
public:
    // `base` is the host address of guest address kD3DGlobalsBase. Until attached, every access aborts.
    void attach(uint8_t* base) { base_ = base; }
    static bool in_region(DWORD address) { return address >= kD3DGlobalsBase && address + 4 <= kD3DGlobalsEnd; }
    DWORD read(DWORD address) const;
    void write(DWORD address, DWORD value);
    void or_dirty(DWORD bits) { if (bits) write(kDirtyFlags, read(kDirtyFlags) | bits); }

private:
    uint8_t* checked(DWORD address) const;
    uint8_t* base_ = nullptr;
};

Shadows& shadows();

}  // namespace xd3d8::detail
```

Create `libs/xd3d8/src/shadows.cpp`:

```cpp
#include "shadows.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace xd3d8::detail {

uint8_t* Shadows::checked(DWORD address) const {
    if (!base_ || !in_region(address)) {
        std::fprintf(stderr, "xd3d8: shadow access at 0x%08X is outside 0x%08X-0x%08X or not attached\n", address,
                     kD3DGlobalsBase, kD3DGlobalsEnd);
        std::abort();
    }
    return base_ + (address - kD3DGlobalsBase);
}

DWORD Shadows::read(DWORD address) const {
    DWORD v;
    std::memcpy(&v, checked(address), 4);
    return v;
}

void Shadows::write(DWORD address, DWORD value) {
    std::memcpy(checked(address), &value, 4);
}

Shadows& shadows() {
    static Shadows s;
    return s;
}

}  // namespace xd3d8::detail
```

In `present.cpp`'s `set_services`, also call `detail::shadows().attach(services.d3d_globals);`.

Create `libs/xd3d8/src/state.h`:

```cpp
#pragma once
// What the state setters record for M3b (spec M3a §4.3): the device's state block. Nothing reads it in M3a except tests.
#include <array>
#include <map>

#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

struct LightSlot {
    D3DLIGHT8 light{};
    bool enabled = false;
};

struct StreamSlot {
    D3DVertexBuffer* buffer = nullptr;
    UINT stride = 0;
};

struct StateBlock {
    std::map<DWORD, DWORD> simple;               // SetRenderState_Simple: NV2A method -> value (notes §2.1)
    std::map<DWORD, DWORD> complex;              // complex setters: shadow address -> value
    std::array<D3DMATRIX, 10> transforms{};      // D3DTS_VIEW 0, PROJECTION 1, TEXTURE0-3 2-5, WORLD0-3 6-9
    D3DMATERIAL8 material{};
    std::map<DWORD, LightSlot> lights;
    D3DVIEWPORT8 viewport{};
    D3DGAMMARAMP gamma{};
    std::array<D3DBaseTexture*, 4> textures{};
    std::array<StreamSlot, 16> streams{};
    D3DIndexBuffer* indices = nullptr;
    UINT base_vertex = 0;
    DWORD shader_constant_mode = 0;
};

}  // namespace xd3d8::detail
```

Add `StateBlock state;` to `Device` in `device.h` (`#include "state.h"`).

Create `libs/xd3d8/src/state.cpp` with a helper and one short function per setter:

```cpp
// State setters (spec M3a §4.3, M3a-D5). Each writes the shadow slot and dirty bits the original writes (notes §2.2),
// and records the value in the device's state block for M3b. None touches a push buffer: there is none.
#include <xkrnl/log.h>

#include <cstring>

#include "device.h"
#include "guest_ptr.h"
#include "shadows.h"
#include "surfaces.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8 {
namespace {

using detail::shadows;

// A complex render state: one D3D_g_ComplexRenderState slot plus dirty bits (notes §2.2).
void set_complex(DWORD slot, DWORD value, DWORD dirty) {
    shadows().write(slot, value);
    shadows().or_dirty(dirty);
    detail::device().state.complex[slot] = value;
}

// The dirty bits SetTransform ORs per transform state: the table at 0x0019A108 (notes §2.2).
DWORD transform_dirty(DWORD state) {
    if (state == 0) return 0x1200;
    if (state >= 2 && state <= 5) return 0x400;
    return 0x200;   // PROJECTION (1) and the world matrices (6-9)
}

}  // namespace

void XBOXAPI D3DDevice_SetRenderState_PSTextureModes(DWORD v) { set_complex(0x0019E2B4, v, 0x4000); }
void XBOXAPI D3DDevice_SetRenderState_VertexBlend(DWORD v) { set_complex(0x0019E2B8, v, 0x200); }
void XBOXAPI D3DDevice_SetRenderState_FogColor(DWORD v) { set_complex(0x0019E2BC, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_FillMode(DWORD v) { set_complex(0x0019E2C0, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_BackFillMode(DWORD v) { set_complex(0x0019E2C4, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_TwoSidedLighting(DWORD v) { set_complex(0x0019E2C8, v, 0x1000); }
void XBOXAPI D3DDevice_SetRenderState_NormalizeNormals(DWORD v) { set_complex(0x0019E2CC, v, 0x200); }
void XBOXAPI D3DDevice_SetRenderState_ZEnable(DWORD v) { set_complex(0x0019E2D0, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_StencilEnable(DWORD v) { set_complex(0x0019E2D4, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_StencilFail(DWORD v) { set_complex(0x0019E2D8, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_FrontFace(DWORD v) { set_complex(0x0019E2DC, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_CullMode(DWORD v) { set_complex(0x0019E2E0, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_TextureFactor(DWORD v) { set_complex(0x0019E2E4, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_ZBias(DWORD v) { set_complex(0x0019E2E8, v, 0); /* + Step 1's derived slots */ }
void XBOXAPI D3DDevice_SetRenderState_LogicOp(DWORD v) { set_complex(0x0019E2EC, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_EdgeAntiAlias(DWORD v) { set_complex(0x0019E2F0, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_MultiSampleAntiAlias(DWORD v) { set_complex(0x0019E2F4, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_MultiSampleMask(DWORD v) { set_complex(0x0019E2F8, v, 0); }
// MultiSampleMode / MultiSampleRenderTargetMode also re-run SetRenderTarget with the current targets (0x0018E8A0,
// 0x0018E8D0), whose visible effect here is the dirty bit 0x100.
void XBOXAPI D3DDevice_SetRenderState_MultiSampleMode(DWORD v) { set_complex(0x0019E2FC, v, 0x100); }
void XBOXAPI D3DDevice_SetRenderState_MultiSampleRenderTargetMode(DWORD v) { set_complex(0x0019E300, v, 0x100); }
void XBOXAPI D3DDevice_SetRenderState_ShadowFunc(DWORD v) { set_complex(0x0019E304, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_LineWidth(DWORD v) { set_complex(0x0019E308, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_Dxt1NoiseEnable(DWORD v) { set_complex(0x0019E30C, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_YuvEnable(DWORD v) { set_complex(0x0019E310, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_OcclusionCullEnable(DWORD v) { set_complex(0x0019E314, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_StencilCullEnable(DWORD v) { set_complex(0x0019E318, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_RopZCmpAlwaysRead(DWORD v) { set_complex(0x0019E31C, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_RopZRead(DWORD v) { set_complex(0x0019E320, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_DoNotCullUncompressed(DWORD v) { set_complex(0x0019E324, v, 0); }

void XFASTCALL D3DDevice_SetRenderState_Simple(DWORD Method, DWORD Value) {
    // The original only appends (Method, Value) to the push buffer (0x0018E930, notes §2.1); the game writes the
    // matching D3D_g_RenderState mirror itself right after the call. So: record, and write no shadow slot.
    detail::device().state.simple[Method] = Value;
}

void XBOXAPI D3DDevice_SetTextureState_TexCoordIndex(DWORD Stage, DWORD Value) {
    // 0x0018F060: [Stage*0x80 + 0x19DF50] = Value, dirty 0x47F. It also writes a byte at 0x0022E55D + Stage (Value's
    // low byte + 9) that only D3D's own push-buffer code reads, and sets a device bit; neither exists here.
    shadows().write(detail::kTextureStateBase + Stage * detail::kTextureStageStride + 0x1C * 4, Value);
    shadows().or_dirty(0x47F);
}

void XBOXAPI D3DDevice_SetTextureState_BumpEnv(DWORD Stage, DWORD Type, DWORD Value) {
    shadows().write(detail::kTextureStateBase + (Stage * 32 + Type) * 4, Value);   // 0x0018F180
}

void XBOXAPI D3DDevice_SetTextureState_BorderColor(DWORD Stage, DWORD Value) {
    shadows().write(detail::kTextureStateBase + Stage * detail::kTextureStageStride + 0x1D * 4, Value);   // 0x0018F1F0
}

void XBOXAPI D3DDevice_SetTextureState_ColorKeyColor(DWORD Stage, DWORD Value) {
    shadows().write(detail::kTextureStateBase + Stage * detail::kTextureStageStride + 0x1E * 4, Value);   // 0x0018F230
}

void XBOXAPI D3DDevice_SetTransform(DWORD State, const D3DMATRIX* pMatrix) {
    detail::StateBlock& s = detail::device().state;
    if (State >= s.transforms.size()) {
        xkrnl::warn_once("D3DDevice_SetTransform", State, "transform state past WORLD3; ignored");
        return;
    }
    s.transforms[State] = *pMatrix;
    shadows().or_dirty(transform_dirty(State));
}

void XBOXAPI D3DDevice_GetTransform(DWORD State, D3DMATRIX* pMatrix) {
    const detail::StateBlock& s = detail::device().state;
    *pMatrix = State < s.transforms.size() ? s.transforms[State] : D3DMATRIX{};
}

void XBOXAPI D3DDevice_SetMaterial(const D3DMATERIAL8* pMaterial) {
    detail::device().state.material = *pMaterial;
    shadows().or_dirty(0x1000);
}

void XBOXAPI D3DDevice_SetLight(DWORD Index, const D3DLIGHT8* pLight) {
    detail::device().state.lights[Index].light = *pLight;
    shadows().or_dirty(0x1000);
}

void XBOXAPI D3DDevice_LightEnable(DWORD Index, BOOL Enable) {
    detail::device().state.lights[Index].enabled = Enable != 0;
    shadows().or_dirty(0x1000);
}

void XBOXAPI D3DDevice_SetViewport(const D3DVIEWPORT8* pViewport) {
    detail::device().state.viewport = *pViewport;
    shadows().or_dirty(0x100);
}

HRESULT XBOXAPI D3DDevice_SetGammaRamp(DWORD, const D3DGAMMARAMP* pRamp) {
    detail::device().state.gamma = *pRamp;   // the RAMDAC programming (0x0018E584) has nothing to talk to
    return kS_OK;
}

void XBOXAPI D3DDevice_GetGammaRamp(D3DGAMMARAMP* pRamp) {
    *pRamp = detail::device().state.gamma;
}

void XBOXAPI D3DDevice_SetTexture(DWORD Stage, D3DBaseTexture* pTexture) {
    detail::StateBlock& s = detail::device().state;
    if (Stage >= s.textures.size()) {
        xkrnl::warn_once("D3DDevice_SetTexture", Stage, "stage past 3; ignored");
        return;
    }
    D3DBaseTexture* old = s.textures[Stage];
    if (pTexture == old) return;
    if (pTexture) detail::add_internal_ref(reinterpret_cast<D3DResource*>(pTexture));
    s.textures[Stage] = pTexture;
    if (old) detail::drop_internal_ref(reinterpret_cast<D3DResource*>(old));
    // 0x0018DF10: 0x4800 for NULL, else 0x4000 (the original adds 0x800 when the format's 0xF4 bits change; the game
    // ORs that mask itself where it matters).
    shadows().or_dirty(pTexture ? 0x4000 : 0x4800);
}

HRESULT XBOXAPI D3DDevice_GetTexture2(DWORD Stage, D3DBaseTexture** pp) {
    const detail::StateBlock& s = detail::device().state;
    D3DBaseTexture* t = Stage < s.textures.size() ? s.textures[Stage] : nullptr;
    if (t) t->Common += 1;   // AddRef
    *pp = t;
    return kS_OK;
}

void XBOXAPI D3DDevice_SetStreamSource(UINT n, D3DVertexBuffer* pVB, UINT Stride) {
    detail::StateBlock& s = detail::device().state;
    if (n >= s.streams.size()) {
        xkrnl::warn_once("D3DDevice_SetStreamSource", n, "stream past 15; ignored");
        return;
    }
    detail::StreamSlot& slot = s.streams[n];
    const bool same_stride = slot.stride == Stride;
    if (pVB != slot.buffer) {
        if (pVB) detail::add_internal_ref(pVB);
        if (slot.buffer) detail::drop_internal_ref(slot.buffer);
        slot.buffer = pVB;
    }
    slot.stride = Stride;
    // D3D_g_Stream (0x001900D0): Stride at +0, the buffer at +8.
    shadows().write(detail::kStreamShadow + n * detail::kStreamStride, Stride);
    shadows().write(detail::kStreamShadow + n * detail::kStreamStride + 8, pVB ? detail::guest_address(pVB) : 0);
    shadows().or_dirty(same_stride ? 0x40 : 0x70);
}

void XBOXAPI D3DDevice_SetIndices(D3DIndexBuffer* pIB, UINT BaseVertexIndex) {
    detail::StateBlock& s = detail::device().state;
    if (pIB != s.indices) {
        if (pIB) detail::add_internal_ref(pIB);
        if (s.indices) detail::drop_internal_ref(s.indices);
        s.indices = pIB;
    }
    s.base_vertex = BaseVertexIndex;
    // The game reads this right after (0x00155F1A) and passes it, plus start*2, back to DrawIndexedVertices (notes §A).
    shadows().write(detail::kIndexDataShadow, pIB ? pIB->Data : 0);
}

void XBOXAPI D3DDevice_SetShaderConstantMode(DWORD Mode) {
    detail::device().state.shader_constant_mode = Mode;
    shadows().or_dirty(0x1600);
}

}  // namespace xd3d8
```

The test of `SetStreamSource` expects dirty 0x70 on the first call. The slot starts with stride 0 and the call passes 24, so the stride changed, which gives 0x70. That is consistent.

In `device.cpp`'s `destroy_device`, unbind textures, streams and indices before freeing the device's surfaces. The resources the game created are the tests' to release, so only drop the device's internal references with `drop_internal_ref`.

Add every new function to `replacements.cpp` (`SetRenderState_Simple` with `xkrnl::CallConv::Fastcall` through a `fastcall_row` helper), and add `src/shadows.cpp src/state.cpp` to the CMake list.

In `host/boot.cpp`, pass the mapped XBE's D3D data:

```cpp
    // The XBE is mapped at its original addresses (spec §6.1), so the D3D shadow globals are at their guest address.
    xd3d8::set_services(xd3d8::Services{&rt.frames(), reinterpret_cast<uint8_t*>(uintptr_t(xd3d8::kD3DGlobalsBase))});
```

- [ ] **Step 4: Run the tests and the boot**

1. Build both presets and run `--test-case="complex render-state*,SetRenderState_Simple*,texture-stage*,SetTransform*,material*,SetTexture holds*,SetStreamSource*,a shadow write*,xd3d8::replacements*"`, then all tests.
2. Boot 5 times with a fresh `--userdata` and `--hidden-window`, and record the new frontier in the golden file.
3. Check the boot log for `xd3d8: shadow access` aborts or `D3DDevice_*` warnings, and list any in the commit message.

- [ ] **Step 5: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xd3d8 tests/xd3d8 tests/CMakeLists.txt host/boot.cpp tests/golden/boot_frontier.txt
git -c user.email="jaylon@kobo.io" commit -m "xd3d8 state: shadow globals kept as the XDK writes them, render/texture state, transforms, textures, streams

New frontier: <TRAP line>.

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---
### Task 9: `xd3d8` shaders, constants and draws

Spec §4.3 (Shaders, Draws), §5.4 (the `d3d: first <draw>` line). Notes §1 rows 0x0018FF90–0x00190490 and 0x00199060–0x00199DB0, §2.2 (`SetPixelShader`'s shadow writes), §2.4 (primitive types), §D (how the game uses handles).

**Handles** (notes §D: the game never dereferences them):
- A vertex-shader handle is the address of `xd3d8`'s shader record with bit 0 set, which marks it as a shader rather than an FVF code. FVF codes, which have bit 0 clear, are accepted by `SetVertexShader` as they are.
- A pixel-shader handle is the record's address.
- Records come from the kernel pool, so the addresses are below 2 GB.

**Files:**
- Create: `libs/xd3d8/src/shaders.h`, `libs/xd3d8/src/shaders.cpp`, `libs/xd3d8/src/draws.cpp`, `tests/xd3d8/test_shaders.cpp`, `tests/xd3d8/test_draws.cpp`
- Modify: `libs/xd3d8/include/xd3d8/xd3d8.h`, `libs/xd3d8/src/device.h`, `libs/xd3d8/src/device.cpp`, `libs/xd3d8/src/replacements.cpp`, `libs/xd3d8/CMakeLists.txt`, `tests/xd3d8/test_replacements.cpp`, `tests/CMakeLists.txt`, `tests/golden/boot_frontier.txt`, `README.md`

**Interfaces:**
- Consumes: Task 8 (`shadows()`, `kRenderStateBase`, `StateBlock`), Task 6 (`device()`, `guest_address`, `guest_ptr`).
- Produces:
  ```cpp
  namespace xd3d8::detail {
  struct VertexShaderRecord { std::vector<DWORD> declaration; std::vector<DWORD> microcode; DWORD usage; };
  struct PixelShaderRecord { uint8_t definition[0xF0]; };
  VertexShaderRecord* vertex_shader(DWORD handle);   // nullptr for an FVF code
  PixelShaderRecord* pixel_shader(DWORD handle);
  struct DrawCounters { uint64_t by_kind[6] = {}; uint64_t vertices = 0; };   // in Device: device().draws
  }
  ```

- [ ] **Step 1: Check the shader formats in Ghidra**

Write down, as comments in `shaders.cpp`, what the originals copy:
1. `CreateVertexShader` 0x0018FF90 parses the declaration with 0x0018FCF0. Find the token that ends it (D3DVSD_END, 0xFFFFFFFF) and confirm the parser stops there.
2. It copies the microcode with 0x0018FE90. Find how that function computes the program's length from its first dword: XVS programs start with a header whose type word is 0x2078, followed by an instruction count, each instruction 16 bytes. Record the exact field and the byte count it copies.
3. `CreatePixelShader` 0x00199B70 copies 0x3C dwords (0xF0 bytes) of the `D3DPIXELSHADERDEF` (notes §1).
4. `SetPixelShader` 0x00199BE0, for a non-zero handle, copies 0x39 dwords of the definition into `D3D_g_RenderState[0..0x38]` (0x0019E0E0–0x0019E1C3) and writes `[0x0019E2B4]` = the dword at definition offset 0xD8 (notes §2.2). Confirm the device flag 0x10 condition: whether anything in the boot path sets it. If nothing sets it, the copy always happens.

If any of these differs from what this task's code assumes, follow Ghidra, adjust the code, and note it in the report.

- [ ] **Step 2: Write the failing tests**

Create `tests/xd3d8/test_shaders.cpp`:

```cpp
// Shader handles and constants (spec M3a §4.3; notes §D, §2.2).
#include <doctest/doctest.h>

#include <cstring>

#include "d3d_fixture.h"
#include "shaders.h"

using namespace xd3d8;

namespace {

// A tiny XVS program: header {type 0x2078, 2 instructions}, then 2 x 16 bytes (the length rule from Step 1).
const DWORD kProgram[] = {0x00022078, 1, 2, 3, 4, 5, 6, 7, 8};
// A declaration: one stream, one register, then D3DVSD_END.
const DWORD kDeclaration[] = {0x20000000, 0x40020000, 0xFFFFFFFF};

}  // namespace

TEST_CASE("CreateVertexShader returns a bit-0 handle whose record holds copies of the declaration and program") {
    D3dFixture f;
    create_jsrf_device();
    DWORD handle = 0;
    REQUIRE(D3DDevice_CreateVertexShader(kDeclaration, kProgram, &handle, 0) == kS_OK);
    CHECK((handle & 1) == 1);
    const detail::VertexShaderRecord* rec = detail::vertex_shader(handle);
    REQUIRE(rec);
    CHECK(rec->declaration.size() == 3);   // up to and including D3DVSD_END
    CHECK(rec->microcode.size() == 9);     // header + 2 instructions of 4 dwords
    CHECK(rec->microcode[8] == 8);
    D3DDevice_SetVertexShader(handle);
    CHECK(detail::device().state.vertex_shader == handle);
    D3DDevice_SetVertexShader(0x1C4);   // an FVF code (0x00151862): bit 0 clear, accepted as is
    CHECK(detail::device().state.vertex_shader == 0x1C4);
    CHECK(detail::vertex_shader(0x1C4) == nullptr);
    D3DDevice_DeleteVertexShader(handle);
}

TEST_CASE("CreatePixelShader copies the definition; SetPixelShader mirrors it into D3D_g_RenderState") {
    D3dFixture f;
    create_jsrf_device();
    uint8_t def[0xF0];
    for (int i = 0; i < 0xF0; ++i) def[i] = uint8_t(i);
    DWORD handle = 0;
    REQUIRE(D3DDevice_CreatePixelShader(def, &handle) == kS_OK);
    CHECK((handle & 1) == 0);
    REQUIRE(detail::pixel_shader(handle));
    CHECK(std::memcmp(detail::pixel_shader(handle)->definition, def, 0xF0) == 0);
    D3DDevice_SetPixelShader(handle);
    // 0x00199BE0: memcpy(0x19E0E0, def, 0x39 * 4), [0x19E2B4] = def[0xD8].
    for (uint32_t i = 0; i < 0x39; ++i) {
        uint32_t expected;
        std::memcpy(&expected, def + i * 4, 4);
        CHECK(f.shadow(0x0019E0E0 + i * 4) == expected);
    }
    uint32_t mode;
    std::memcpy(&mode, def + 0xD8, 4);
    CHECK(f.shadow(0x0019E2B4) == mode);
    CHECK((f.shadow(0x0019DED8) & 0x4000) != 0);
    D3DDevice_SetPixelShader(0);   // 0x00153788 passes a literal 0
    CHECK((f.shadow(0x0019DED8) & 0x4800) == 0x4800);
    D3DDevice_DeletePixelShader(handle);
}

TEST_CASE("shader constants are stored at their registers") {
    D3dFixture f;
    create_jsrf_device();
    const float c[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    D3DDevice_SetVertexShaderConstant(-96, c, 2);   // c[-96] is the first NV2A constant
    CHECK(detail::device().state.vs_constants[0][0] == 1.0f);
    CHECK(detail::device().state.vs_constants[1][3] == 8.0f);
    D3DDevice_SetVertexShaderConstant(95, c, 1);
    CHECK(detail::device().state.vs_constants[191][2] == 3.0f);
    D3DDevice_SetPixelShaderConstant(2, c, 1);
    CHECK(detail::device().state.ps_constants[2][1] == 2.0f);
}
```

Create `tests/xd3d8/test_draws.cpp`:

```cpp
// Draws are validated, counted and logged once per kind; nothing is drawn in M3a (spec M3a §4.3, §5.4).
#include <doctest/doctest.h>

#include "d3d_fixture.h"

using namespace xd3d8;

TEST_CASE("each draw kind is counted and logged once") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    D3DDevice_DrawVertices(5 /*triangle list*/, 0, 300);
    D3DDevice_DrawVertices(6 /*strip*/, 0, 10);
    const uint16_t indices[6] = {0, 1, 2, 2, 1, 3};
    D3DDevice_DrawIndexedVertices(5, 6, indices);
    const float verts[12] = {};
    D3DDevice_DrawVerticesUP(8 /*quad list*/, 4, verts, 12);
    D3DDevice_DrawIndexedVerticesUP(5, 6, indices, verts, 12);
    D3DDevice_Begin(8);
    D3DDevice_SetVertexData2f(0, 0.0f, 0.0f);
    D3DDevice_SetVertexData4f(1, 0.0f, 0.0f, 0.0f, 1.0f);
    D3DDevice_End();
    CHECK(count_log_lines_starting_with("d3d: first DrawVertices (prim 5, 300)") == 1);
    CHECK(count_log_lines_starting_with("d3d: first DrawVertices") == 1);   // the second call logs nothing
    CHECK(count_log_lines_starting_with("d3d: first DrawIndexedVertices (prim 5, 6)") == 1);
    CHECK(count_log_lines_starting_with("d3d: first DrawVerticesUP (prim 8, 4)") == 1);
    CHECK(count_log_lines_starting_with("d3d: first DrawIndexedVerticesUP (prim 5, 6)") == 1);
    CHECK(count_log_lines_starting_with("d3d: first Begin/End (prim 8, 2)") == 1);
    const detail::DrawCounters& c = detail::device().draws;
    CHECK(c.by_kind[detail::kDrawVertices] == 2);
    CHECK(c.vertices == 300 + 10 + 6 + 4 + 6 + 2);
}

TEST_CASE("a draw with an unknown primitive type warns and draws nothing") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    D3DDevice_DrawVertices(42, 0, 3);
    CHECK(count_log_lines_starting_with("D3DDevice_DrawVertices") == 1);   // warn_once
    CHECK(detail::device().draws.by_kind[detail::kDrawVertices] == 0);
}

TEST_CASE("End without Begin warns; SetVertexData outside Begin/End warns") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    D3DDevice_End();
    D3DDevice_SetVertexData4f(0, 0, 0, 0, 0);
    CHECK(count_log_lines_starting_with("D3DDevice_End") == 1);
    CHECK(count_log_lines_starting_with("D3DDevice_SetVertexData4f") == 1);
}
```

These tests assume `warn_once` lines start with the function name; Task 4 confirmed the real format. Use the same prefix that Task 4's `test_public_log.cpp` uses.

Add the rows to `test_replacements.cpp`: `CreateVertexShader`, `DeleteVertexShader`, `SetVertexShader`, `SetVertexShaderConstant`, `CreatePixelShader`, `DeletePixelShader`, `SetPixelShader`, `SetPixelShaderConstant`, `DrawVertices`, `DrawIndexedVertices`, `DrawVerticesUP`, `DrawIndexedVerticesUP`, `Begin`, `End`, `SetVertexData2f`, `SetVertexData4f` (all stdcall, with the `D3DDevice_` prefix as in `xdk.csv`). After this task the table must hold exactly the 92 replaced D3D8 functions of Task 1. Add a test that compares `replacements().size()` with 92, with a comment pointing at Task 1's table.

Add both test files to `tests/CMakeLists.txt`.

- [ ] **Step 3: Run the build to see it fail**

Expected: undeclared functions.

- [ ] **Step 4: Implement**

Add to `StateBlock` (`state.h`):

```cpp
    DWORD vertex_shader = 0;                     // SetVertexShader's argument: a handle (bit 0 set) or an FVF code
    DWORD pixel_shader = 0;
    float vs_constants[192][4] = {};             // NV2A constants c[-96..95] at index Register + 96
    float ps_constants[16][4] = {};
```

Create `libs/xd3d8/src/shaders.h`:

```cpp
#pragma once
// Shader records behind the handles the game holds (spec M3a §4.3; notes §D). M3a only stores the programs; M3b
// translates them (umbrella spec §9.3).
#include <cstdint>
#include <vector>

#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

struct VertexShaderRecord {
    std::vector<DWORD> declaration;   // D3DVSD tokens up to and including D3DVSD_END (0xFFFFFFFF)
    std::vector<DWORD> microcode;     // the XVS program, header included
    DWORD usage = 0;
};

struct PixelShaderRecord {
    uint8_t definition[0xF0];         // D3DPIXELSHADERDEF, as CreatePixelShader copies it (0x00199B70)
};

// The record behind a handle; nullptr for an FVF code (bit 0 clear) or 0. A handle xd3d8 never issued is a guest bug.
VertexShaderRecord* vertex_shader(DWORD handle);
PixelShaderRecord* pixel_shader(DWORD handle);

}  // namespace xd3d8::detail
```

Create `libs/xd3d8/src/shaders.cpp`:

```cpp
// Vertex and pixel shaders (spec M3a §4.3). Formats checked in Ghidra in plan Task 9 Step 1; see the comments below.
#include "shaders.h"

#include <xkrnl/functions.h>
#include <xkrnl/log.h>

#include <cstring>
#include <new>
#include <set>

#include "device.h"
#include "guest_ptr.h"
#include "shadows.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8 {
namespace detail {
namespace {

constexpr DWORD kDeclarationEnd = 0xFFFFFFFF;   // D3DVSD_END
constexpr size_t kMaxDeclarationTokens = 256;   // a bound for a corrupt declaration; the game's are short

// Every handle xd3d8 issued, so a stale or foreign handle is caught instead of dereferenced.
std::set<DWORD> g_vertex_handles;
std::set<DWORD> g_pixel_handles;

template <typename T>
T* new_in_pool() {
    void* p = xkrnl::ExAllocatePool(sizeof(T));
    return p ? new (p) T() : nullptr;
}

template <typename T>
void delete_in_pool(T* p) {
    p->~T();
    xkrnl::ExFreePool(p);
}

// The XVS program's length in dwords: the header, then its instructions of 4 dwords each. The instruction count is
// the header's high 16 bits (plan Task 9 Step 1, 0x0018FE90).
size_t program_dwords(const DWORD* program) {
    return 1 + size_t(program[0] >> 16) * 4;
}

}  // namespace

VertexShaderRecord* vertex_shader(DWORD handle) {
    if ((handle & 1) == 0) return nullptr;
    if (!g_vertex_handles.count(handle)) {
        xkrnl::warn_once("vertex_shader", handle, "a vertex-shader handle xd3d8 did not issue; treated as none");
        return nullptr;
    }
    return guest_ptr<VertexShaderRecord>(handle & ~1u);
}

PixelShaderRecord* pixel_shader(DWORD handle) {
    if (handle == 0) return nullptr;
    if (!g_pixel_handles.count(handle)) {
        xkrnl::warn_once("pixel_shader", handle, "a pixel-shader handle xd3d8 did not issue; treated as none");
        return nullptr;
    }
    return guest_ptr<PixelShaderRecord>(handle);
}

}  // namespace detail

HRESULT XBOXAPI D3DDevice_CreateVertexShader(const DWORD* pDeclaration, const DWORD* pFunction, DWORD* pHandle,
                                             DWORD Usage) {
    auto* rec = detail::new_in_pool<detail::VertexShaderRecord>();
    if (!rec) return kOutOfMemory;
    if (pDeclaration) {
        for (size_t i = 0; i < detail::kMaxDeclarationTokens; ++i) {
            rec->declaration.push_back(pDeclaration[i]);
            if (pDeclaration[i] == detail::kDeclarationEnd) break;
        }
    }
    if (pFunction) rec->microcode.assign(pFunction, pFunction + detail::program_dwords(pFunction));
    rec->usage = Usage;
    const DWORD handle = detail::guest_address(rec) | 1;   // bit 0 marks a shader, not an FVF code (notes §D)
    detail::g_vertex_handles.insert(handle);
    *pHandle = handle;
    return kS_OK;
}

void XBOXAPI D3DDevice_DeleteVertexShader(DWORD Handle) {
    if (detail::VertexShaderRecord* rec = detail::vertex_shader(Handle)) {
        detail::g_vertex_handles.erase(Handle);
        detail::delete_in_pool(rec);
    }
}

void XBOXAPI D3DDevice_SetVertexShader(DWORD Handle) {
    detail::device().state.vertex_shader = Handle;
    detail::shadows().or_dirty(0x70 | 0x400 | 0x1200);   // 0x00190490 (notes §2.2)
}

void XBOXAPI D3DDevice_SetVertexShaderConstant(INT Register, const void* pConstantData, DWORD ConstantCount) {
    detail::StateBlock& s = detail::device().state;
    const INT first = Register + 96;   // c[-96..95] (umbrella spec §9.3)
    if (first < 0 || first + INT(ConstantCount) > 192) {
        xkrnl::warn_once("D3DDevice_SetVertexShaderConstant", DWORD(Register), "constants outside c[-96..95]; ignored");
        return;
    }
    std::memcpy(s.vs_constants[first], pConstantData, ConstantCount * 16);
}

HRESULT XBOXAPI D3DDevice_CreatePixelShader(const void* pPSDef, DWORD* pHandle) {
    auto* rec = detail::new_in_pool<detail::PixelShaderRecord>();
    if (!rec) return kOutOfMemory;
    std::memcpy(rec->definition, pPSDef, sizeof rec->definition);
    const DWORD handle = detail::guest_address(rec);   // pixel-shader handles are the plain address (notes §D)
    detail::g_pixel_handles.insert(handle);
    *pHandle = handle;
    return kS_OK;
}

void XBOXAPI D3DDevice_DeletePixelShader(DWORD Handle) {
    if (detail::PixelShaderRecord* rec = detail::pixel_shader(Handle)) {
        detail::g_pixel_handles.erase(Handle);
        detail::delete_in_pool(rec);
    }
}

void XBOXAPI D3DDevice_SetPixelShader(DWORD Handle) {
    detail::device().state.pixel_shader = Handle;
    const detail::PixelShaderRecord* rec = detail::pixel_shader(Handle);
    if (!rec) {
        detail::shadows().or_dirty(0x4800);
        return;
    }
    // 0x00199BE0: the definition's first 0x39 dwords become D3D_g_RenderState[0..0x38], which the game can read back
    // through GetRenderState (0x001507C0), and [0x19E2B4] gets the dword at offset 0xD8 (notes §2.2).
    for (DWORD i = 0; i < 0x39; ++i) {
        DWORD v;
        std::memcpy(&v, rec->definition + i * 4, 4);
        detail::shadows().write(detail::kRenderStateBase + i * 4, v);
    }
    DWORD mode;
    std::memcpy(&mode, rec->definition + 0xD8, 4);
    detail::shadows().write(0x0019E2B4, mode);
    detail::shadows().or_dirty(0x4000);
}

void XBOXAPI D3DDevice_SetPixelShaderConstant(DWORD Register, const void* pConstantData, DWORD ConstantCount) {
    detail::StateBlock& s = detail::device().state;
    if (Register + ConstantCount > 16) {
        xkrnl::warn_once("D3DDevice_SetPixelShaderConstant", Register, "constants past c15; ignored");
        return;
    }
    std::memcpy(s.ps_constants[Register], pConstantData, ConstantCount * 16);
}

}  // namespace xd3d8
```

Also clear `g_vertex_handles`/`g_pixel_handles` in `destroy_device` (tests), freeing the records still listed. Add a `detail::forget_shaders()` in `shaders.cpp` and call it there.

Create `libs/xd3d8/src/draws.cpp`:

```cpp
// Draws (spec M3a §4.3, §5.4): validated, counted, logged once per kind, and otherwise ignored. M3b turns them into
// rhi draws.
#include <xkrnl/log.h>

#include "device.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8 {
namespace {

constexpr DWORD kMaxPrimitive = 10;   // XDK D3DPRIMITIVETYPE: 1 point list ... 10 polygon (notes §2.4)

const char* const kKindNames[] = {"DrawVertices", "DrawIndexedVertices", "DrawVerticesUP", "DrawIndexedVerticesUP",
                                  "Begin/End"};

bool valid_primitive(DWORD prim, const char* function) {
    if (prim >= 1 && prim <= kMaxPrimitive) return true;
    xkrnl::warn_once(function, prim, "unknown primitive type; nothing drawn");
    return false;
}

void count(detail::DrawKind kind, DWORD prim, DWORD vertices) {
    detail::DrawCounters& c = detail::device().draws;
    if (c.by_kind[kind]++ == 0)
        xkrnl::log(xkrnl::LogLevel::Info, "d3d: first %s (prim %u, %u)", kKindNames[kind], prim, vertices);
    c.vertices += vertices;
}

}  // namespace

void XBOXAPI D3DDevice_DrawVertices(DWORD PrimitiveType, UINT, UINT VertexCount) {
    if (valid_primitive(PrimitiveType, "D3DDevice_DrawVertices")) count(detail::kDrawVertices, PrimitiveType, VertexCount);
}

void XBOXAPI D3DDevice_DrawIndexedVertices(DWORD PrimitiveType, UINT VertexCount, const uint16_t*) {
    if (valid_primitive(PrimitiveType, "D3DDevice_DrawIndexedVertices"))
        count(detail::kDrawIndexedVertices, PrimitiveType, VertexCount);
}

void XBOXAPI D3DDevice_DrawVerticesUP(DWORD PrimitiveType, UINT VertexCount, const void*, UINT) {
    if (valid_primitive(PrimitiveType, "D3DDevice_DrawVerticesUP"))
        count(detail::kDrawVerticesUP, PrimitiveType, VertexCount);
}

void XBOXAPI D3DDevice_DrawIndexedVerticesUP(DWORD PrimitiveType, UINT VertexCount, const void*, const void*, UINT) {
    if (valid_primitive(PrimitiveType, "D3DDevice_DrawIndexedVerticesUP"))
        count(detail::kDrawIndexedVerticesUP, PrimitiveType, VertexCount);
}

void XBOXAPI D3DDevice_Begin(DWORD PrimitiveType) {
    detail::Device& d = detail::device();
    if (d.immediate.active) xkrnl::warn_once("D3DDevice_Begin", PrimitiveType, "Begin inside Begin/End; restarted");
    d.immediate = {true, PrimitiveType, 0};
}

void XBOXAPI D3DDevice_SetVertexData2f(INT, float, float) {
    detail::Device& d = detail::device();
    if (!d.immediate.active) {
        xkrnl::warn_once("D3DDevice_SetVertexData2f", 0, "vertex data outside Begin/End; ignored");
        return;
    }
    ++d.immediate.data_calls;
}

void XBOXAPI D3DDevice_SetVertexData4f(INT Register, float, float, float, float) {
    detail::Device& d = detail::device();
    if (!d.immediate.active) {
        xkrnl::warn_once("D3DDevice_SetVertexData4f", DWORD(Register), "vertex data outside Begin/End; ignored");
        return;
    }
    ++d.immediate.data_calls;
}

void XBOXAPI D3DDevice_End() {
    detail::Device& d = detail::device();
    if (!d.immediate.active) {
        xkrnl::warn_once("D3DDevice_End", 0, "End without Begin; ignored");
        return;
    }
    // Without a vertex declaration a vertex's size is unknown in M3a; each SetVertexData call stands for one vertex
    // attribute write, and the count logged is the number of such calls.
    if (valid_primitive(d.immediate.primitive, "D3DDevice_End"))
        count(detail::kDrawBeginEnd, d.immediate.primitive, d.immediate.data_calls);
    d.immediate = {};
}

}  // namespace xd3d8
```

In `device.h`, add:

```cpp
enum DrawKind { kDrawVertices, kDrawIndexedVertices, kDrawVerticesUP, kDrawIndexedVerticesUP, kDrawBeginEnd,
                kDrawKinds };
struct DrawCounters {
    uint64_t by_kind[kDrawKinds] = {};
    uint64_t vertices = 0;
};
struct ImmediateDraw {   // Begin ... End (0x001996A0, 0x001996E0)
    bool active = false;
    DWORD primitive = 0;
    UINT data_calls = 0;
};
```

and `DrawCounters draws; ImmediateDraw immediate;` in `Device`.

The Begin/End test above calls `SetVertexData` twice between `Begin(8)` and `End()` and expects `(prim 8, 2)`. That matches the data-call count, and so does its `vertices` sum (`+ 2`).

Add the declarations to `xd3d8.h`, with prototypes and `RET n` from notes §1:

```cpp
// ---- Shaders (shaders.cpp) ----
HRESULT XBOXAPI D3DDevice_CreateVertexShader(const DWORD* pDeclaration, const DWORD* pFunction, DWORD* pHandle,
                                             DWORD Usage);                                             // RET 0x10
void XBOXAPI D3DDevice_DeleteVertexShader(DWORD Handle);                                               // RET 4
void XBOXAPI D3DDevice_SetVertexShader(DWORD Handle);                                                  // RET 4
void XBOXAPI D3DDevice_SetVertexShaderConstant(INT Register, const void* pConstantData, DWORD ConstantCount);  // 0xC
HRESULT XBOXAPI D3DDevice_CreatePixelShader(const void* pPSDef, DWORD* pHandle);                       // RET 8
void XBOXAPI D3DDevice_DeletePixelShader(DWORD Handle);                                                // RET 4
void XBOXAPI D3DDevice_SetPixelShader(DWORD Handle);                                                   // RET 4
void XBOXAPI D3DDevice_SetPixelShaderConstant(DWORD Register, const void* pConstantData, DWORD ConstantCount); // 0xC
// ---- Draws (draws.cpp) ----
void XBOXAPI D3DDevice_DrawVertices(DWORD PrimitiveType, UINT StartVertex, UINT VertexCount);         // RET 0xC
void XBOXAPI D3DDevice_DrawIndexedVertices(DWORD PrimitiveType, UINT VertexCount, const uint16_t* pIndexData); // 0xC
void XBOXAPI D3DDevice_DrawVerticesUP(DWORD PrimitiveType, UINT VertexCount, const void* pVertexStreamZeroData,
                                      UINT VertexStreamZeroStride);                                    // RET 0x10
void XBOXAPI D3DDevice_DrawIndexedVerticesUP(DWORD PrimitiveType, UINT VertexCount, const void* pIndexData,
                                             const void* pVertexStreamZeroData, UINT VertexStreamZeroStride); // 0x14
void XBOXAPI D3DDevice_Begin(DWORD PrimitiveType);                                                     // RET 4
void XBOXAPI D3DDevice_End();                                                                          // RET 0
void XBOXAPI D3DDevice_SetVertexData2f(INT Register, float a, float b);                               // RET 0xC
void XBOXAPI D3DDevice_SetVertexData4f(INT Register, float a, float b, float c, float d);             // RET 0x14
```

Add the rows to `replacements.cpp` and the two sources to CMake.

- [ ] **Step 5: Run the tests and the boot**

1. Build both presets and run `--test-case="CreateVertexShader*,CreatePixelShader*,shader constants*,each draw kind*,a draw with*,End without*,xd3d8::replacements*"`, then all tests.
2. Boot 5 times with a fresh `--userdata` and `--hidden-window`. Record the frontier in the golden file. The game should now get further into its main loop. The log shows the `d3d: first ...` lines for each draw kind it reaches; list them in the commit message.
3. Add the `d3d: first <kind> (prim <n>, <count>)` line to README's "What you'll see".

- [ ] **Step 6: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xd3d8 tests/xd3d8 tests/CMakeLists.txt tests/golden/boot_frontier.txt README.md
git -c user.email="jaylon@kobo.io" commit -m "xd3d8 shaders, constants and draws: handles as the game expects them, no-op draws counted and logged once

New frontier: <TRAP line>.

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---
### Task 10: `xdsound` — silent DirectSound that keeps time

Spec §4.4, survey §5, notes §1 (the DSOUND table: 50 replaced rows), §F (arguments and semantics).

**What the game needs** (survey §5.1, notes §F):
- The play cursor advances in real time at the buffer's byte rate and wraps inside the loop region of a looping buffer.
- A one-shot buffer stops by itself at its end.
- `Stop` makes `GetStatus` return exactly 0 at once.
- `Lock` returns real, writable segments, and tolerates a NULL second segment and `DSBLOCK_ENTIREBUFFER` (2).
- `SetBufferData` plays from the game's own memory, which is not copied.
- The effects image is accepted, and effect parameters round-trip.

The game never reads inside the objects (notes §F), so they are `xdsound`'s own structures.

**Files:**
- Create:
  - `libs/xdsound/CMakeLists.txt`
  - `libs/xdsound/include/xdsound/xdsound.h`, `libs/xdsound/include/xdsound/dsound_types.h`
  - `libs/xdsound/src/clock.h`, `libs/xdsound/src/clock.cpp`
  - `libs/xdsound/src/buffer.h`, `libs/xdsound/src/buffer.cpp`
  - `libs/xdsound/src/dsound.cpp`, `libs/xdsound/src/buffer_api.cpp`, `libs/xdsound/src/replacements.cpp`
  - `tests/xdsound/test_cursor.cpp`, `tests/xdsound/test_dsound.cpp`, `tests/xdsound/test_replacements.cpp`
- Modify: `CMakeLists.txt` (root), `tests/CMakeLists.txt`, `host/CMakeLists.txt`, `host/boot.cpp`, `tests/golden/boot_frontier.txt`

**Interfaces:**
- Consumes: Task 4 (`xkrnl::log`, `warn_once`, `XdkReplacement`); kernel `KeQueryInterruptTime`, `ExAllocatePool`, `ExFreePool`, `MmAllocateContiguousMemoryEx`, `MmFreeContiguousMemory`.
- Produces:
  ```cpp
  namespace xdsound {
  const std::vector<xkrnl::XdkReplacement>& replacements();   // the 50 rows
  namespace detail {
  using Clock = uint64_t (*)();                // 100 ns ticks; KeQueryInterruptTime by default
  void set_clock(Clock clock);                 // tests
  struct Buffer;  DWORD play_cursor(Buffer&);  DWORD status(Buffer&);
  }
  }
  ```

- [ ] **Step 1: Check the unsettled facts in Ghidra**

1. `IDirectSound_GetSpeakerConfig` (0x0019F040): what does it write for the default audio settings? M2's `ExQueryNonVolatileSetting` answers `XC_AUDIO_FLAGS` with 0. Record the value; the replacement returns it.
2. `IDirectSound_GetCaps` (0x0019F024): the `DSCAPS` fields it fills (4 dwords) and their values for an idle system. The replacement returns those.
3. The `DSBLOCK_*` flag values `IDirectSoundBuffer_Lock` (0x0019F230) tests: `DSBLOCK_FROMWRITECURSOR` (expected 1) and `DSBLOCK_ENTIREBUFFER` (expected 2, notes §F).
4. `WAVEFORMATEX`'s layout as CRI fills it (0x00141434 and nearby): 18 bytes, `{wFormatTag, nChannels, nSamplesPerSec, nAvgBytesPerSec, nBlockAlign, wBitsPerSample, cbSize}`.

Record each in a comment at the code that uses it.

- [ ] **Step 2: Write the failing tests**

Create `tests/xdsound/test_cursor.cpp`:

```cpp
// The silent play cursor (spec M3a §4.4) against a clock the test controls.
#include <doctest/doctest.h>
#include <xdsound/xdsound.h>

#include "../xkrnl/kernel_fixture.h"
#include "buffer.h"
#include "clock.h"

using namespace xdsound;

namespace {

uint64_t g_now = 0;
uint64_t fake_clock() { return g_now; }

// CRI's ring buffer (0x00141434): stereo 16-bit PCM at 44100 Hz, channels * 0x8000 bytes.
DSBUFFERDESC cri_desc(WAVEFORMATEX& wfx) {
    wfx = WAVEFORMATEX{1, 2, 44100, 44100 * 4, 4, 16, 0};
    return DSBUFFERDESC{0x18, 0x400A0, 2 * 0x8000, &wfx, nullptr, 0};
}

struct SoundFixture : KernelFixture {
    SoundFixture() {
        g_now = 1'000'000;
        detail::set_clock(&fake_clock);
        DirectSoundCreate(nullptr, &ds, nullptr);
    }
    ~SoundFixture() {
        IDirectSound_Release(ds);
        detail::set_clock(nullptr);   // back to KeQueryInterruptTime
    }
    void* ds = nullptr;
};

}  // namespace

TEST_CASE("a looping buffer's cursor advances at the byte rate and wraps") {
    SoundFixture f;
    WAVEFORMATEX wfx;
    DSBUFFERDESC desc = cri_desc(wfx);
    void* buf = nullptr;
    REQUIRE(IDirectSound_CreateSoundBuffer(f.ds, &desc, &buf, nullptr) == kDS_OK);
    REQUIRE(IDirectSoundBuffer_Play(buf, 0, 0, kPlayLooping) == kDS_OK);
    DWORD play = 0, write = 0;
    g_now += 10'000'000 / 100;   // 10 ms: 176,400 bytes/s * 0.01 s = 1764 bytes
    IDirectSoundBuffer_GetCurrentPosition(buf, &play, &write);
    CHECK(play == 1764);
    CHECK(write == play);
    g_now += 10'000'000;         // one more second: 176,400 bytes, wrapped in a 65,536-byte buffer
    IDirectSoundBuffer_GetCurrentPosition(buf, &play, nullptr);   // a NULL write cursor (0x0016C3C5)
    CHECK(play == (1764 + 176'400) % 65'536);
    CHECK(play % 4 == 0);        // always whole sample frames (nBlockAlign 4)
    DWORD status = 0;
    IDirectSoundBuffer_GetStatus(buf, &status);
    CHECK(status == (kStatusPlaying | kStatusLooping));
    IDirectSoundBuffer_Release(buf);
}

TEST_CASE("Stop clears the status at once and freezes the cursor (CRI polls GetStatus until 0, 0x00141689)") {
    SoundFixture f;
    WAVEFORMATEX wfx;
    DSBUFFERDESC desc = cri_desc(wfx);
    void* buf = nullptr;
    IDirectSound_CreateSoundBuffer(f.ds, &desc, &buf, nullptr);
    IDirectSoundBuffer_Play(buf, 0, 0, kPlayLooping);
    g_now += 100'000;
    IDirectSoundBuffer_Stop(buf);
    DWORD status = 1;
    IDirectSoundBuffer_GetStatus(buf, &status);
    CHECK(status == 0);
    DWORD a = 0, b = 0;
    IDirectSoundBuffer_GetCurrentPosition(buf, &a, nullptr);
    g_now += 10'000'000;
    IDirectSoundBuffer_GetCurrentPosition(buf, &b, nullptr);
    CHECK(a == b);
    IDirectSoundBuffer_Release(buf);
}

TEST_CASE("a one-shot buffer stops by itself at its end") {
    SoundFixture f;
    WAVEFORMATEX wfx{1, 1, 22050, 44100, 2, 16, 0};
    DSBUFFERDESC desc{0x18, 0, 0, &wfx, nullptr, 0};
    void* buf = nullptr;
    IDirectSound_CreateSoundBuffer(f.ds, &desc, &buf, nullptr);
    static uint8_t sound[4410];   // 0.1 s of game memory (SetBufferData, 0x0016C7BA)
    REQUIRE(IDirectSoundBuffer_SetBufferData(buf, sound, sizeof sound) == kDS_OK);
    IDirectSoundBuffer_Play(buf, 0, 0, 0);
    DWORD status = 0;
    g_now += 500'000;   // 50 ms: still playing
    IDirectSoundBuffer_GetStatus(buf, &status);
    CHECK(status == kStatusPlaying);
    g_now += 600'000;   // 110 ms in total: past the end
    IDirectSoundBuffer_GetStatus(buf, &status);
    CHECK(status == 0);
    DWORD play = 0;
    IDirectSoundBuffer_GetCurrentPosition(buf, &play, nullptr);
    CHECK(play == sizeof sound);   // the cursor stays at the end, never past it
    IDirectSoundBuffer_Release(buf);
}

TEST_CASE("SetLoopRegion and SetCurrentPosition shape where the cursor goes") {
    SoundFixture f;
    WAVEFORMATEX wfx;
    DSBUFFERDESC desc = cri_desc(wfx);
    void* buf = nullptr;
    IDirectSound_CreateSoundBuffer(f.ds, &desc, &buf, nullptr);
    IDirectSoundBuffer_SetLoopRegion(buf, 4096, 8192);   // (start, length), 0x0016CD9D
    IDirectSoundBuffer_SetCurrentPosition(buf, 4096);
    IDirectSoundBuffer_Play(buf, 0, 0, kPlayLooping);
    g_now += 10'000'000 / 10;   // 100 ms = 17,640 bytes from 4096
    DWORD play = 0;
    IDirectSoundBuffer_GetCurrentPosition(buf, &play, nullptr);
    CHECK(play == 4096 + (17'640 % 8192));
    IDirectSoundBuffer_Release(buf);
}

TEST_CASE("SetFrequency changes the rate without moving the cursor") {
    SoundFixture f;
    WAVEFORMATEX wfx;
    DSBUFFERDESC desc = cri_desc(wfx);
    void* buf = nullptr;
    IDirectSound_CreateSoundBuffer(f.ds, &desc, &buf, nullptr);
    IDirectSoundBuffer_Play(buf, 0, 0, kPlayLooping);
    g_now += 100'000;   // 10 ms at 44100 Hz: 1764 bytes
    IDirectSoundBuffer_SetFrequency(buf, 22050);
    DWORD play = 0;
    IDirectSoundBuffer_GetCurrentPosition(buf, &play, nullptr);
    CHECK(play == 1764);
    g_now += 100'000;   // 10 ms at 22050 Hz * 4 bytes: 882 more
    IDirectSoundBuffer_GetCurrentPosition(buf, &play, nullptr);
    CHECK(play == 1764 + 882);
    IDirectSoundBuffer_Release(buf);
}
```

Create `tests/xdsound/test_dsound.cpp`:

```cpp
// DirectSound objects, Lock, the effects image and effect data (spec M3a §4.4; notes §F).
#include <doctest/doctest.h>
#include <xdsound/xdsound.h>

#include <cstring>

#include "../xkrnl/kernel_fixture.h"

using namespace xdsound;

TEST_CASE("Lock returns real segments, splits at the end of the buffer, and tolerates NULL second segments") {
    KernelFixture f;
    void* ds = nullptr;
    REQUIRE(DirectSoundCreate(nullptr, &ds, nullptr) == kDS_OK);
    WAVEFORMATEX wfx{1, 2, 44100, 176400, 4, 16, 0};
    DSBUFFERDESC desc{0x18, 0x400A0, 0x10000, &wfx, nullptr, 0};
    void* buf = nullptr;
    REQUIRE(IDirectSound_CreateSoundBuffer(ds, &desc, &buf, nullptr) == kDS_OK);
    void *p1 = nullptr, *p2 = nullptr;
    DWORD n1 = 0, n2 = 0;
    // CRI's refill (0x00141A82): a range that wraps past the end.
    REQUIRE(IDirectSoundBuffer_Lock(buf, 0xF000, 0x2000, &p1, &n1, &p2, &n2, 0) == kDS_OK);
    CHECK(n1 == 0x1000);
    CHECK(n2 == 0x1000);
    REQUIRE(p1);
    REQUIRE(p2);
    CHECK(static_cast<uint8_t*>(p1) - static_cast<uint8_t*>(p2) == 0xF000);   // p2 is the buffer's start
    std::memset(p1, 1, n1);
    std::memset(p2, 2, n2);
    // The wrapper's whole-buffer lock (0x0016C8A9): offset and length ignored, NULL second segment.
    REQUIRE(IDirectSoundBuffer_Lock(buf, 0, 0, &p1, &n1, nullptr, nullptr, kLockEntireBuffer) == kDS_OK);
    CHECK(n1 == 0x10000);
    CHECK(static_cast<uint8_t*>(p1)[0] == 2);
    IDirectSoundBuffer_Release(buf);
    IDirectSound_Release(ds);
}

TEST_CASE("the effects image is accepted and effect parameters round-trip") {
    KernelFixture f;
    void* ds = nullptr;
    DirectSoundCreate(nullptr, &ds, nullptr);
    const uint8_t image[64] = {1, 2, 3};
    void* image_desc = nullptr;
    CHECK(IDirectSound_DownloadEffectsImage(ds, image, sizeof image, nullptr, &image_desc) == kDS_OK);
    // 0x0016DCA8: SetEffectData(ds, index, offset 0x20, &block, 8, DSFX_IMMEDIATE), then GetEffectData reads it back.
    const uint8_t block[8] = {9, 8, 7, 6, 5, 4, 3, 2};
    CHECK(IDirectSound_SetEffectData(ds, 3, 0x20, block, sizeof block, 0) == kDS_OK);
    uint8_t back[8] = {};
    CHECK(IDirectSound_GetEffectData(ds, 3, 0x20, back, sizeof back) == kDS_OK);
    CHECK(std::memcmp(back, block, 8) == 0);
    uint8_t untouched[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    CHECK(IDirectSound_GetEffectData(ds, 7, 0x1C, untouched, 4) == kDS_OK);
    CHECK(untouched[0] == 0);   // never-set parameters read as zeros
    IDirectSound_Release(ds);
}

TEST_CASE("caps and speaker config answer what the originals do (plan Task 10 Step 1)") {
    KernelFixture f;
    void* ds = nullptr;
    DirectSoundCreate(nullptr, &ds, nullptr);
    DSCAPS caps{};
    CHECK(IDirectSound_GetCaps(ds, &caps) == kDS_OK);
    CHECK(caps.dwFree2DBuffers > 0);
    DWORD speakers = 0xFFFFFFFF;
    CHECK(IDirectSound_GetSpeakerConfig(ds, &speakers) == kDS_OK);
    CHECK(speakers == kDefaultSpeakerConfig);
    IDirectSound_Release(ds);
}

TEST_CASE("a pointer xdsound did not create is refused instead of dereferenced") {
    KernelFixture f;
    uint32_t junk[16] = {};
    DWORD status = 0;
    CHECK(IDirectSoundBuffer_GetStatus(junk, &status) == kDSErrInvalidCall);
}
```

Create `tests/xdsound/test_replacements.cpp` on the same pattern as `tests/xd3d8/test_replacements.cpp`. It holds an `expected` map with all 50 rows of the notes §1 DSOUND table, minus the three native ones, each `stdcall`. One of the rows is `dsound__FUN_0019E523`. The test checks `replacements().size() == 50` and each row's name, function and convention.

In `tests/CMakeLists.txt`:

```cmake
target_sources(jsrf_tests PRIVATE xdsound/test_cursor.cpp xdsound/test_dsound.cpp xdsound/test_replacements.cpp)
target_link_libraries(jsrf_tests PRIVATE xdsound)
target_include_directories(jsrf_tests PRIVATE ${CMAKE_SOURCE_DIR}/libs/xdsound/src)
```

and `add_subdirectory(libs/xdsound)` in the root `CMakeLists.txt` after `libs/xd3d8`.

- [ ] **Step 3: Run the build to see it fail**

Expected: configure fails, because `libs/xdsound` does not exist.

- [ ] **Step 4: Implement**

Create `libs/xdsound/include/xdsound/dsound_types.h`:

```cpp
#pragma once
// Xbox DirectSound structures and constants (XDK 4134) as the game passes them (spec M3a §4.4; notes §F).
#include <xkrnl/callconv.h>

#include <cstddef>
#include <cstdint>

namespace xdsound {

using DWORD = uint32_t;
using LONG = int32_t;
using WORD = uint16_t;
using HRESULT = int32_t;

constexpr HRESULT kDS_OK = 0;
constexpr HRESULT kDSErrInvalidCall = int32_t(0x88780032);   // DSERR_INVALIDCALL
constexpr HRESULT kDSErrOutOfMemory = int32_t(0x8007000E);

constexpr DWORD kPlayLooping = 1;          // DSBPLAY_LOOPING (Play's dwFlags at 0x001415A6)
constexpr DWORD kStatusPlaying = 1;        // DSBSTATUS_PLAYING (tested & 1 at 0x00170AD2)
constexpr DWORD kStatusLooping = 4;        // DSBSTATUS_LOOPING
constexpr DWORD kLockFromWriteCursor = 1;  // DSBLOCK_FROMWRITECURSOR (plan Task 10 Step 1)
constexpr DWORD kLockEntireBuffer = 2;     // DSBLOCK_ENTIREBUFFER (0x0016C8A9 passes 2)

#pragma pack(push, 2)
struct WAVEFORMATEX {   // 18 bytes (mmreg.h packs it)
    WORD wFormatTag;
    WORD nChannels;
    DWORD nSamplesPerSec;
    DWORD nAvgBytesPerSec;
    WORD nBlockAlign;
    WORD wBitsPerSample;
    WORD cbSize;
};
#pragma pack(pop)
static_assert(sizeof(WAVEFORMATEX) == 18 && offsetof(WAVEFORMATEX, nBlockAlign) == 12);

struct DSBUFFERDESC {   // 6 dwords (notes §F; CRI fills it at 0x00141434)
    DWORD dwSize;
    DWORD dwFlags;
    DWORD dwBufferBytes;
    const WAVEFORMATEX* lpwfxFormat;
    const void* lpMixBins;
    DWORD dwInputMixBin;
};
// The game is 32-bit: in the guest this is 0x18 bytes. Host code only ever receives it from guest code on x86, where
// pointers are 4 bytes; the x64 test build uses its own layout for the tests' own descriptors.
#if defined(_M_IX86)
static_assert(sizeof(DSBUFFERDESC) == 0x18);
#endif

struct DSCAPS {   // GetCaps fills 4 dwords (the game zeroes them first at 0x00168517)
    DWORD dwFree2DBuffers;
    DWORD dwFree3DBuffers;
    DWORD dwFreeBufferSGEs;
    DWORD dwMemoryAllocated;
};
static_assert(sizeof(DSCAPS) == 16);

}  // namespace xdsound
```

Create `libs/xdsound/include/xdsound/xdsound.h` with `replacements()` and all 50 prototypes. Each follows the notes §1 DSOUND table's prototype, with `void*` for `LPDIRECTSOUND`/`LPDIRECTSOUNDBUFFER` and the RET n in a trailing comment, for example:

```cpp
#pragma once
// xdsound: silent DirectSound (spec M3a §4.4). Every buffer keeps time as if it were playing; nothing is mixed or heard
// (audio output is milestone M6).
#include <xkrnl/xdk_replacement.h>

#include <vector>

#include "xdsound/dsound_types.h"

namespace xdsound {

const std::vector<xkrnl::XdkReplacement>& replacements();

// What GetSpeakerConfig reports (plan Task 10 Step 1: the original's answer for XC_AUDIO_FLAGS = 0).
extern const DWORD kDefaultSpeakerConfig;

// ---- The DirectSound object (dsound.cpp) ----
HRESULT XBOXAPI DirectSoundCreate(const void* pguidDeviceId, void** ppDirectSound, void* pUnkOuter);   // RET 0xC
DWORD XBOXAPI IDirectSound_AddRef(void* pDS);                                                           // RET 4
DWORD XBOXAPI IDirectSound_Release(void* pDS);                                                          // RET 4
HRESULT XBOXAPI IDirectSound_GetCaps(void* pDS, DSCAPS* pDSCaps);                                       // RET 8
HRESULT XBOXAPI IDirectSound_GetSpeakerConfig(void* pDS, DWORD* pdwSpeakerConfig);                      // RET 8
HRESULT XBOXAPI IDirectSound_DownloadEffectsImage(void* pDS, const void* pvImageBuffer, DWORD dwImageSize,
                                                  void* pImageLoc, void** ppImageDesc);                 // RET 0x14
HRESULT XBOXAPI IDirectSound_GetEffectData(void* pDS, DWORD dwEffectIndex, DWORD dwOffset, void* pvData,
                                           DWORD dwDataSize);                                           // RET 0x14
HRESULT XBOXAPI IDirectSound_SetEffectData(void* pDS, DWORD dwEffectIndex, DWORD dwOffset, const void* pvData,
                                           DWORD dwDataSize, DWORD dwApply);                            // RET 0x18
HRESULT XBOXAPI IDirectSound_CommitDeferredSettings(void* pDS);                                         // RET 4
HRESULT XBOXAPI IDirectSound_CreateSoundBuffer(void* pDS, const DSBUFFERDESC* pdsbd, void** ppBuffer,
                                               void* pUnkOuter);                                        // RET 0x10
HRESULT XBOXAPI IDirectSound_SetAllParameters(void* pDS, const void* pListener, DWORD dwApply);         // RET 0xC
HRESULT XBOXAPI IDirectSound_SetDistanceFactor(void* pDS, float flDistanceFactor, DWORD dwApply);       // RET 0xC
HRESULT XBOXAPI IDirectSound_SetDopplerFactor(void* pDS, float flDopplerFactor, DWORD dwApply);         // RET 0xC
HRESULT XBOXAPI IDirectSound_SetOrientation(void* pDS, float xFront, float yFront, float zFront, float xTop,
                                            float yTop, float zTop, DWORD dwApply);                     // RET 0x20
HRESULT XBOXAPI IDirectSound_SetPosition(void* pDS, float x, float y, float z, DWORD dwApply);          // RET 0x14
HRESULT XBOXAPI IDirectSound_SetRolloffFactor(void* pDS, float flRolloffFactor, DWORD dwApply);         // RET 0xC
HRESULT XBOXAPI IDirectSound_SetVelocity(void* pDS, float x, float y, float z, DWORD dwApply);          // RET 0x14
HRESULT XBOXAPI IDirectSound_SetI3DL2Listener(void* pDS, const void* pListener, DWORD dwApply);         // RET 0xC
void XBOXAPI DirectSoundDoWork();                                                                       // RET 0
void XBOXAPI dsound__FUN_0019E523();   // DSOUND's internal init (installs hooks); nothing to do here, RET 0

// ---- Buffers (buffer_api.cpp) ----
DWORD XBOXAPI IDirectSoundBuffer_AddRef(void* pBuffer);                                                 // RET 4
DWORD XBOXAPI IDirectSoundBuffer_Release(void* pBuffer);                                                // RET 4
HRESULT XBOXAPI IDirectSoundBuffer_SetVolume(void* pBuffer, LONG lVolume);                              // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_SetLFO(void* pBuffer, const void* pLFODesc);                         // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_SetEG(void* pBuffer, const void* pEnvelopeDesc);                     // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_SetFilter(void* pBuffer, const void* pFilterDesc);                   // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_SetHeadroom(void* pBuffer, DWORD dwHeadroom);                        // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_SetMixBins(void* pBuffer, const void* pMixBins);                     // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_Play(void* pBuffer, DWORD dwReserved1, DWORD dwReserved2, DWORD dwFlags); // 0x10
HRESULT XBOXAPI IDirectSoundBuffer_Stop(void* pBuffer);                                                 // RET 4
HRESULT XBOXAPI IDirectSoundBuffer_SetLoopRegion(void* pBuffer, DWORD dwLoopStart, DWORD dwLoopLength); // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_GetStatus(void* pBuffer, DWORD* pdwStatus);                          // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_GetCurrentPosition(void* pBuffer, DWORD* pdwPlayCursor, DWORD* pdwWriteCursor);
HRESULT XBOXAPI IDirectSoundBuffer_SetCurrentPosition(void* pBuffer, DWORD dwNewPosition);              // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_Lock(void* pBuffer, DWORD dwOffset, DWORD dwBytes, void** ppvAudioPtr1,
                                        DWORD* pdwAudioBytes1, void** ppvAudioPtr2, DWORD* pdwAudioBytes2,
                                        DWORD dwFlags);                                                 // RET 0x20
HRESULT XBOXAPI IDirectSoundBuffer_SetFrequency(void* pBuffer, DWORD dwFrequency);                      // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_SetBufferData(void* pBuffer, void* pvBufferData, DWORD dwBufferBytes); // RET 0xC
// 3D source parameters: accepted and ignored in M3a (nothing is spatialised).
HRESULT XBOXAPI IDirectSoundBuffer_SetAllParameters(void* pBuffer, const void* pds3db, DWORD dwApply);   // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_SetConeAngles(void* pBuffer, DWORD dwInside, DWORD dwOutside, DWORD dwApply);
HRESULT XBOXAPI IDirectSoundBuffer_SetConeOrientation(void* pBuffer, float x, float y, float z, DWORD dwApply);
HRESULT XBOXAPI IDirectSoundBuffer_SetConeOutsideVolume(void* pBuffer, LONG lConeOutsideVolume, DWORD dwApply);
HRESULT XBOXAPI IDirectSoundBuffer_SetMaxDistance(void* pBuffer, float flMaxDistance, DWORD dwApply);
HRESULT XBOXAPI IDirectSoundBuffer_SetMinDistance(void* pBuffer, float flMinDistance, DWORD dwApply);
HRESULT XBOXAPI IDirectSoundBuffer_SetMode(void* pBuffer, DWORD dwMode, DWORD dwApply);
HRESULT XBOXAPI IDirectSoundBuffer_SetPosition(void* pBuffer, float x, float y, float z, DWORD dwApply);
HRESULT XBOXAPI IDirectSoundBuffer_SetVelocity(void* pBuffer, float x, float y, float z, DWORD dwApply);
HRESULT XBOXAPI IDirectSoundBuffer_SetDistanceFactor(void* pBuffer, float flDistanceFactor, DWORD dwApply);
HRESULT XBOXAPI IDirectSoundBuffer_SetDopplerFactor(void* pBuffer, float flDopplerFactor, DWORD dwApply);
HRESULT XBOXAPI IDirectSoundBuffer_SetRolloffFactor(void* pBuffer, float flRolloffFactor, DWORD dwApply);
HRESULT XBOXAPI IDirectSoundBuffer_SetI3DL2Source(void* pBuffer, const void* pds3db, DWORD dwApply);

}  // namespace xdsound
```

Every buffer-API prototype carries its `RET n` comment in the real header, as the device ones above do. Take the values from notes §1.

Create `libs/xdsound/src/clock.h` / `clock.cpp`:

```cpp
#pragma once
// The clock silent buffers keep time with: kernel interrupt time in 100 ns ticks, replaceable by tests.
#include <cstdint>

namespace xdsound::detail {
using Clock = uint64_t (*)();
void set_clock(Clock clock);   // nullptr restores KeQueryInterruptTime
uint64_t now();
}  // namespace xdsound::detail
```

```cpp
#include "clock.h"

#include <xkrnl/functions.h>

namespace xdsound::detail {
namespace {
uint64_t kernel_clock() { return xkrnl::KeQueryInterruptTime(); }
Clock g_clock = &kernel_clock;
}  // namespace

void set_clock(Clock clock) { g_clock = clock ? clock : &kernel_clock; }
uint64_t now() { return g_clock(); }
}  // namespace xdsound::detail
```

Create `libs/xdsound/src/buffer.h`:

```cpp
#pragma once
// A silent sound buffer (spec M3a §4.4): real memory, and a play cursor computed from the clock.
#include <cstdint>

#include "xdsound/dsound_types.h"

namespace xdsound::detail {

constexpr DWORD kBufferMagic = 0x42534458;   // "XDSB": a pointer the game passes back is checked against it

struct Buffer {
    DWORD magic = kBufferMagic;
    DWORD refcount = 1;
    WAVEFORMATEX format{};
    uint8_t* data = nullptr;
    DWORD bytes = 0;
    bool owns_data = false;       // false after SetBufferData: the memory is the game's
    DWORD frequency = 0;          // 0 = the format's nSamplesPerSec
    LONG volume = 0;
    DWORD headroom = 0;
    DWORD loop_start = 0;
    DWORD loop_length = 0;        // 0 = the whole buffer
    bool playing = false;
    bool looping = false;
    DWORD position = 0;           // the cursor when it last changed (Play, Stop, SetCurrentPosition, SetFrequency)
    uint64_t position_time = 0;   // the clock at that moment
};

// The buffer behind a pointer from the game; nullptr if it is not one xdsound created.
Buffer* as_buffer(void* pointer);
// Brings `position`/`playing` up to the present (a one-shot that ran past its end stops) and returns the cursor.
DWORD update(Buffer& b);
// Moves the reference point to now, so a change of rate or position starts from the current cursor.
void rebase(Buffer& b);
DWORD bytes_per_second(const Buffer& b);

}  // namespace xdsound::detail
```

Create `libs/xdsound/src/buffer.cpp`:

```cpp
#include "buffer.h"

#include <algorithm>

#include "clock.h"

namespace xdsound::detail {

Buffer* as_buffer(void* pointer) {
    auto* b = static_cast<Buffer*>(pointer);
    return b && b->magic == kBufferMagic ? b : nullptr;
}

DWORD bytes_per_second(const Buffer& b) {
    // SetFrequency overrides the sample rate; the block size stays the format's.
    return b.frequency ? b.frequency * b.format.nBlockAlign : b.format.nAvgBytesPerSec;
}

DWORD update(Buffer& b) {
    if (!b.playing || b.bytes == 0) return b.position;
    const uint64_t t = now();
    const uint64_t elapsed = t > b.position_time ? t - b.position_time : 0;
    uint64_t advanced = elapsed * bytes_per_second(b) / 10'000'000;   // 100 ns ticks
    const DWORD block = std::max<DWORD>(1, b.format.nBlockAlign);
    advanced -= advanced % block;                                       // whole sample frames only
    uint64_t p = uint64_t(b.position) + advanced;
    if (b.looping) {
        const uint64_t start = b.loop_length ? b.loop_start : 0;
        const uint64_t length = b.loop_length ? b.loop_length : b.bytes;
        if (p >= start + length) p = start + (p - start) % length;
    } else if (p >= b.bytes) {
        // A one-shot that reached its end stops by itself; the game's wrapper notices through GetStatus (0x00170AD2).
        b.playing = false;
        p = b.bytes;
    }
    return DWORD(p);
}

void rebase(Buffer& b) {
    b.position = update(b);
    b.position_time = now();
}

}  // namespace xdsound::detail
```

Create `libs/xdsound/src/buffer_api.cpp`. The core functions:

```cpp
// The IDirectSoundBuffer functions (spec M3a §4.4). Arguments as notes §F records them.
#include <xkrnl/functions.h>
#include <xkrnl/log.h>

#include <algorithm>
#include <cstring>

#include "buffer.h"
#include "clock.h"
#include "xdsound/xdsound.h"

namespace xdsound {
namespace {

using detail::Buffer;

// Every buffer function starts here: an unknown pointer is a guest bug, reported once and refused.
Buffer* checked(void* pointer, const char* function) {
    Buffer* b = detail::as_buffer(pointer);
    if (!b) xkrnl::warn_once(function, 0, "not a buffer xdsound created; DSERR_INVALIDCALL");
    return b;
}

void free_owned_data(Buffer& b) {
    if (b.owns_data && b.data) xkrnl::MmFreeContiguousMemory(b.data);
    b.data = nullptr;
    b.owns_data = false;
}

}  // namespace

DWORD XBOXAPI IDirectSoundBuffer_AddRef(void* p) {
    Buffer* b = checked(p, "IDirectSoundBuffer_AddRef");
    return b ? ++b->refcount : 0;
}

DWORD XBOXAPI IDirectSoundBuffer_Release(void* p) {
    Buffer* b = checked(p, "IDirectSoundBuffer_Release");
    if (!b) return 0;
    if (--b->refcount > 0) return b->refcount;
    free_owned_data(*b);
    b->magic = 0;
    xkrnl::ExFreePool(b);
    return 0;
}

HRESULT XBOXAPI IDirectSoundBuffer_Play(void* p, DWORD, DWORD, DWORD dwFlags) {
    Buffer* b = checked(p, "IDirectSoundBuffer_Play");
    if (!b) return kDSErrInvalidCall;
    detail::rebase(*b);
    if (b->position >= b->bytes) b->position = 0;   // replaying a finished one-shot starts over
    b->playing = true;
    b->looping = (dwFlags & kPlayLooping) != 0;
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSoundBuffer_Stop(void* p) {
    Buffer* b = checked(p, "IDirectSoundBuffer_Stop");
    if (!b) return kDSErrInvalidCall;
    detail::rebase(*b);   // freeze the cursor where it is
    b->playing = false;   // GetStatus reads 0 from now on (CRI polls for it, 0x00141689)
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSoundBuffer_GetStatus(void* p, DWORD* pdwStatus) {
    Buffer* b = checked(p, "IDirectSoundBuffer_GetStatus");
    if (!b) return kDSErrInvalidCall;
    detail::update(*b);
    *pdwStatus = b->playing ? (kStatusPlaying | (b->looping ? kStatusLooping : 0)) : 0;
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSoundBuffer_GetCurrentPosition(void* p, DWORD* pdwPlayCursor, DWORD* pdwWriteCursor) {
    Buffer* b = checked(p, "IDirectSoundBuffer_GetCurrentPosition");
    if (!b) return kDSErrInvalidCall;
    const DWORD cursor = detail::update(*b);
    if (pdwPlayCursor) *pdwPlayCursor = cursor;
    if (pdwWriteCursor) *pdwWriteCursor = cursor;   // silent: nothing is ahead of the play cursor
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSoundBuffer_SetCurrentPosition(void* p, DWORD dwNewPosition) {
    Buffer* b = checked(p, "IDirectSoundBuffer_SetCurrentPosition");
    if (!b) return kDSErrInvalidCall;
    b->position = std::min(dwNewPosition, b->bytes);
    b->position_time = detail::now();
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSoundBuffer_SetLoopRegion(void* p, DWORD dwLoopStart, DWORD dwLoopLength) {
    Buffer* b = checked(p, "IDirectSoundBuffer_SetLoopRegion");
    if (!b) return kDSErrInvalidCall;
    if (dwLoopStart + dwLoopLength > b->bytes) {
        xkrnl::warn_once("IDirectSoundBuffer_SetLoopRegion", dwLoopStart, "region past the buffer's end; clamped");
        dwLoopStart = std::min(dwLoopStart, b->bytes);
        dwLoopLength = b->bytes - dwLoopStart;
    }
    detail::rebase(*b);
    b->loop_start = dwLoopStart;
    b->loop_length = dwLoopLength;
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSoundBuffer_SetFrequency(void* p, DWORD dwFrequency) {
    Buffer* b = checked(p, "IDirectSoundBuffer_SetFrequency");
    if (!b) return kDSErrInvalidCall;
    detail::rebase(*b);   // the cursor so far ran at the old rate
    b->frequency = dwFrequency;
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSoundBuffer_SetBufferData(void* p, void* pvBufferData, DWORD dwBufferBytes) {
    Buffer* b = checked(p, "IDirectSoundBuffer_SetBufferData");
    if (!b) return kDSErrInvalidCall;
    // The buffer plays from the game's memory directly (0x0016C7BA, 0x0016CD59): keep the pointer, do not copy.
    free_owned_data(*b);
    b->data = static_cast<uint8_t*>(pvBufferData);
    b->bytes = dwBufferBytes;
    b->position = 0;
    b->position_time = detail::now();
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSoundBuffer_Lock(void* p, DWORD dwOffset, DWORD dwBytes, void** pp1, DWORD* pn1, void** pp2,
                                        DWORD* pn2, DWORD dwFlags) {
    Buffer* b = checked(p, "IDirectSoundBuffer_Lock");
    if (!b || !pp1 || !pn1) return kDSErrInvalidCall;
    if (dwFlags & kLockEntireBuffer) {
        dwOffset = 0;
        dwBytes = b->bytes;
    } else if (dwFlags & kLockFromWriteCursor) {
        dwOffset = detail::update(*b);
    }
    if (b->bytes == 0 || dwOffset >= b->bytes) {
        *pp1 = nullptr;
        *pn1 = 0;
        if (pp2) *pp2 = nullptr;
        if (pn2) *pn2 = 0;
        return dwBytes == 0 ? kDS_OK : kDSErrInvalidCall;
    }
    dwBytes = std::min(dwBytes, b->bytes);
    const DWORD first = std::min(dwBytes, b->bytes - dwOffset);
    *pp1 = b->data + dwOffset;
    *pn1 = first;
    // The part past the end wraps to the start (CRI's ring buffer, 0x00141A82); without a second segment the lock
    // stops at the end of the buffer (the wrapper's whole-buffer lock passes NULL, 0x0016C8A9).
    const DWORD rest = dwBytes - first;
    if (pp2) *pp2 = rest ? b->data : nullptr;
    if (pn2) *pn2 = rest;
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSoundBuffer_SetVolume(void* p, LONG lVolume) {
    Buffer* b = checked(p, "IDirectSoundBuffer_SetVolume");
    if (!b) return kDSErrInvalidCall;
    b->volume = lVolume;
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSoundBuffer_SetHeadroom(void* p, DWORD dwHeadroom) {
    Buffer* b = checked(p, "IDirectSoundBuffer_SetHeadroom");
    if (!b) return kDSErrInvalidCall;
    b->headroom = dwHeadroom;
    return kDS_OK;
}

}  // namespace xdsound
```

The remaining buffer functions (`SetLFO`, `SetEG`, `SetFilter`, `SetMixBins` and the thirteen 3D setters) each check the pointer with `checked(...)` and return `kDS_OK`, or `kDSErrInvalidCall` for a bad pointer. Write each out as its own three-line function, for example:

```cpp
HRESULT XBOXAPI IDirectSoundBuffer_SetLFO(void* p, const void*) {
    return checked(p, "IDirectSoundBuffer_SetLFO") ? kDS_OK : kDSErrInvalidCall;
}
```

Create `libs/xdsound/src/dsound.cpp`. It holds:
- the DirectSound object (`struct DirectSound { DWORD magic = 0x53445844 /*"XDDS"*/; DWORD refcount = 1; std::vector<uint8_t> effects_image; std::map<DWORD, std::vector<uint8_t>> effect_parameters; }`, placement-new'd in `ExAllocatePool` memory);
- `DirectSoundCreate`, `AddRef`, `Release`;
- `GetCaps` and `GetSpeakerConfig`, with Step 1's values;
- `DownloadEffectsImage`, which copies the image and sets `*ppImageDesc` to a zeroed 16-byte pool block that the object owns and frees on release, because the game does not read it (0x001681D9);
- `GetEffectData`/`SetEffectData`, which work on byte ranges of the effect's parameter block and grow it on a write past its end. A read past what was written returns zeros.
- `CommitDeferredSettings` → `kDS_OK`, the eight listener setters → `kDS_OK` after the pointer check, `DirectSoundDoWork` → nothing, `dsound__FUN_0019E523` → nothing.

`IDirectSound_CreateSoundBuffer` does the following:
- checks `pdsbd` and `lpwfxFormat`;
- placement-news a `Buffer` in `ExAllocatePool` memory;
- copies the format;
- allocates `dwBufferBytes` from `MmAllocateContiguousMemoryEx(bytes, 0, 0x7FFFFFFF, 0x1000, 4)` when it is non-zero, zeroed and owned;
- stores the pointer in `*ppBuffer`.

`kDefaultSpeakerConfig` is defined here with Step 1's value and its evidence comment.

Create `libs/xdsound/src/replacements.cpp` with the 50 rows (all `xkrnl::CallConv::Stdcall`), and `libs/xdsound/CMakeLists.txt`:

```cmake
# Silent DirectSound (spec M3a §4.4): portable C++17 over xkrnl.
add_library(xdsound STATIC src/clock.cpp src/buffer.cpp src/buffer_api.cpp src/dsound.cpp src/replacements.cpp)
target_include_directories(xdsound PUBLIC include PRIVATE src)
target_compile_features(xdsound PUBLIC cxx_std_17)
target_link_libraries(xdsound PUBLIC xkrnl)
```

- [ ] **Step 5: Register in the host and boot**

In `host/CMakeLists.txt`, add `xdsound` to `jsrf_host_core`'s link libraries. In `host/boot.cpp`, after the `xd3d8` loop:

```cpp
    // DirectSound, silent but keeping time (spec M3a §4.4).
    for (const xkrnl::XdkReplacement& r : xdsound::replacements()) {
        if (!registry.add_xdk(r.name, r.function, r.conv, err)) return fail("registry: " + err);
    }
```

with `#include <xdsound/xdsound.h>`.

1. Build both presets and run `--test-case="a looping buffer*,Stop clears*,a one-shot*,SetLoopRegion*,SetFrequency*,Lock returns*,the effects image*,caps and speaker*,a pointer xdsound*,xdsound::replacements*"` (15 times for the cursor tests), then all tests.
2. Boot 5 times with a fresh `--userdata` and `--hidden-window`, and record the frontier.
3. If the game now runs long enough for CRI's threads to start, check the log for `adxm_goto_mwidle_border`, CRI's starvation message (survey §4 item 6). If it appears, that is a defect: see risk M3a-R4 and debug it with a regression test.

- [ ] **Step 6: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add CMakeLists.txt libs/xdsound tests/xdsound tests/CMakeLists.txt host/CMakeLists.txt host/boot.cpp tests/golden/boot_frontier.txt
git -c user.email="jaylon@kobo.io" commit -m "xdsound: silent DirectSound whose cursors keep real time; effects image and parameters accepted

New frontier: <TRAP line>.

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---
### Task 11: The trap loop, until the game reaches its title screen

Spec §5.3 (the trap loop), §1 criterion 1, risks M3a-R2, R4, R5. The procedure is M2-D6's.

**Files (per iteration, depending on the trap):** one library source and its test (`libs/xkrnl`, `libs/xapi`, `libs/xd3d8` or `libs/xdsound`), the matching `replacements.cpp` or `implementations.cpp` row, `tests/golden/boot_frontier.txt`, and `docs/superpowers/notes/2026-10-02-m3a-trap-loop.md` (created in Step 1).

**Interfaces:**
- Consumes: everything from Tasks 1–10.
- Produces:
  - the boot reaching the first open of `\Device\CdRom0\Media\Title\Title*.dat`;
  - the ordered list of `\Media\Title\` opens before it;
  - the time from boot to that open (Task 12 sizes `--run-for` from it);
  - the trap-loop record.

- [ ] **Step 1: Start the record**

Create `docs/superpowers/notes/2026-10-02-m3a-trap-loop.md`:

```markdown
# M3a trap loop record

One row per iteration of plan Task 11 (spec M3a §5.3). "Evidence" is what Ghidra showed: the caller, the arguments
pushed, the callee convention, and which structure fields the guest reads.

| # | Trap line or symptom (before) | Function | Evidence | Change | Commit |
|---|---|---|---|---|---|
```

- [ ] **Step 2: Run one iteration** (repeat; the cap is 25 iterations)

1. **Run the boot** with a fresh `--userdata` (deleted afterwards):
   ```powershell
   $u = Join-Path $env:TEMP ("jsrf_ud_" + [guid]::NewGuid()); & "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\host\jsrf.exe" --xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe" --userdata $u --hidden-window --run-for 120 --log "$env:TEMP\jsrf_loop.log"; "exit=$LASTEXITCODE"; Remove-Item -Recurse -Force $u; Select-String -Path "$env:TEMP\jsrf_loop.log" -Pattern 'TRAP|CRASH|Media\\Title|run-for|frame |WARN|xd3d8:|xdsound:' | Select-Object -Last 60
   ```
2. **Decide what it is:**

   | What the log shows | Action |
   |---|---|
   | An open of `\Device\CdRom0\Media\Title\Title*.dat`, then `run-for elapsed` with no `TRAP`/`CRASH` | Done: go to Step 3. |
   | `TRAP kernel <name> (ordinal N)` | Implement the kernel function: the M2 procedure, with a test in its family file and an `implementations.cpp` row in a `// M3a trap loop` group. |
   | `TRAP xdk <D3D8 or DSOUND function>` that the game calls | Add the replacement (spec §5.3; never run it natively): find its convention in Ghidra, set it, re-export, then write the test, the replacement and its `replacements.cpp` row, and extend the exact-table test. |
   | `TRAP xdk <XPP function>` | An XPP stub, as in M2 Task 11 (stdcall, `xpp_replacements()` row, the exact-table test). |
   | `TRAP xdk <XGRAPHC or other XDK function>` | Check in Ghidra whether it is pure CPU code. If it is, add a `redirect=no` override with evidence (plan ruling P3). Otherwise stop and report. |
   | `CRASH` block | Debug with superpowers:systematic-debugging. The cause is usually a replacement returning something the game does not expect; the `CRASH` stack names the guest function. Fix it with a regression test first. |
   | No trap, but no Title open within the run, and the frame count still rising | The game runs but has not reached the title. Look at the last opens and the warnings: a `warn_once` the game depends on, or a state it waits for. Typical causes are vblank pacing (risk M3a-R4), DSOUND status, or a resource the game reads back. Fix with a regression test. |
   | The frame count stops rising (a hang) | Find the wait that never ends: attach a debugger, or add temporary logging. Typical causes are vblank, `BlockUntilVerticalBlank`, CRI's suspend/resume ping-pong, or an APC that is never delivered. |
   | `adxm_goto_mwidle_border` in the log | CRI's starvation timeout (survey §4 item 6, risk M3a-R4): the server thread is not getting CPU. Check the host priorities of the CRI threads (HIGHEST and IDLE, set through `KeSetBasePriorityThread` in M2). |
   | A subsystem the M3a spec does not cover (network, USB beyond the XPP stubs) | Stop and report. |

3. **Run the boot five times.** Each run must end the same way (risk M2-R4: investigate any difference). Until the title is reached, write the TRAP line into `tests/golden/boot_frontier.txt`.
4. **Run both presets.** Everything must pass.
5. **Record and commit** one row and one commit per iteration:
   ```bash
   cd "/c/Users/jaylo/JSRF Decompilation"
   git add <the files you changed, by name> tests/golden/boot_frontier.txt docs/superpowers/notes/2026-10-02-m3a-trap-loop.md
   git -c user.email="jaylon@kobo.io" commit -m "M3a trap loop <n>: <function or fix>

   <one line of Ghidra evidence>
   Now: <TRAP line, or how far the boot gets>

   Co-Authored-By: <model> <noreply@anthropic.com>"
   ```

**Iteration cap:** after 25 iterations without reaching the title, stop and report the record.

- [ ] **Step 3: Record the title path**

Once the title is reached, boot 5 more times with a fresh `--userdata`. In the record, write:
1. the ordered list of `\Media\Title\` opens up to and including the first `Title*.dat` (risk M3a-R2: confirm the logo-then-title order the survey could not trace);
2. the log timestamp of that open in each run, as milliseconds since the log started; Task 12 sizes `--run-for` from the longest;
3. the `frame <n>: <fps> fps, game QPC drift <x>%` lines after it.

Commit the record (`docs/superpowers/notes/2026-10-02-m3a-trap-loop.md`) with the message "M3a trap loop: title screen reached".

---

### Task 12: The integration test for exit criteria 1–3, and the golden title path

Spec §1 criteria 1–3, §5.2.

**Files:**
- Modify: `tests/integration/test_boot.cpp`, `tests/CMakeLists.txt` (the integration `TIMEOUT`)
- Create: `tests/golden/title_path.txt`
- Delete: `tests/golden/boot_frontier.txt` (the frontier is gone: M3a runs past every trap)

**Interfaces:**
- Consumes: Task 11's record (the title path, the longest time to the title), Task 5's `--hidden-window`/`--run-for`, the log line formats (`[ms][tid] LEVEL: text`; `NtCreateFile "<path>" -> "<host>": <status>`; `frame <n>: <fps> fps, game QPC drift <x>%`; `run-for elapsed`).
- Produces: the test the M3a exit criteria are measured by.

- [ ] **Step 1: Write the golden file**

Create `tests/golden/title_path.txt` with the ordered `\Media\Title\` object paths from Task 11 Step 3, one per line, as the log prints them, without the host path or status. For example:

```
\Device\CdRom0\Media\Title\LogoE.dat
\Device\CdRom0\Media\Title\Title.dat
```

Use the exact list Task 11 recorded; the lines above only show the format.

- [ ] **Step 2: Replace the frontier test**

In `tests/integration/test_boot.cpp`, replace the M2 frontier test case with:

```cpp
namespace {

// One parsed log line: the "[ms][tid] LEVEL: text" prefix split off.
struct LogLine {
    uint64_t ms = 0;
    std::string text;
};

std::vector<LogLine> parse_log(const std::string& log) {
    std::vector<LogLine> lines;
    std::istringstream in(log);
    std::string raw;
    while (std::getline(in, raw)) {
        if (raw.size() < 3 || raw[0] != '[') continue;
        LogLine l;
        l.ms = std::strtoull(raw.c_str() + 1, nullptr, 10);
        const size_t colon = raw.find(": ");
        l.text = trim(colon == std::string::npos ? raw : raw.substr(colon + 2));
        lines.push_back(l);
    }
    return lines;
}

// The object path of a successful open line under \Media\Title\, or "".
std::string title_open(const std::string& text) {
    if (text.rfind("NtCreateFile \"", 0) != 0 && text.rfind("NtOpenFile \"", 0) != 0) return {};
    const size_t start = text.find('"') + 1;
    const size_t end = text.find('"', start);
    const std::string path = text.substr(start, end - start);
    if (path.find("\\Media\\Title\\") == std::string::npos) return {};
    if (text.size() < 10 || text.compare(text.size() - 10, 10, "0x00000000") != 0) return {};
    return path;
}

bool is_title_file(const std::string& path) {
    const size_t slash = path.find_last_of('\\');
    const std::string name = path.substr(slash + 1);
    return name.rfind("Title", 0) == 0 && name.size() > 4 && name.compare(name.size() - 4, 4, ".dat") == 0;
}

}  // namespace

// Spec M3a §1 criteria 1-3: the boot reaches the title screen on the same path, runs 20 s past it without a trap or a
// crash, presents at 59.94 Hz, and the game's clock keeps host time.
TEST_CASE("boot: jsrf.exe reaches the title screen the same way on 5 runs and keeps pace") {
    const std::string xbe = xbe_from_env();
    if (xbe.empty()) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    const fs::path golden = fs::path(JSRF_SOURCE_DIR) / "tests" / "golden" / "title_path.txt";
    std::vector<std::string> expected_path;
    {
        std::istringstream g(read_all(golden));
        for (std::string line; std::getline(g, line);)
            if (!trim(line).empty()) expected_path.push_back(trim(line));
    }
    REQUIRE_FALSE(expected_path.empty());
    const fs::path log = unique_temp_path("jsrf_title").replace_extension(".log");
    for (int run_index = 0; run_index < 5; ++run_index) {
        const fs::path userdata = unique_temp_path("jsrf_title_ud_" + std::to_string(run_index));
        std::error_code ec;
        fs::remove_all(userdata, ec);
        fs::remove(log, ec);
        const std::wstring cmd = L"\"" + fs::path(JSRF_HOST_EXE).wstring() + L"\" --xbe \"" + fs::path(xbe).wstring() +
                                 L"\" --userdata \"" + userdata.wstring() + L"\" --hidden-window --run-for " +
                                 std::to_wstring(kRunForSeconds) + L" --log \"" + log.wstring() + L"\"";
        const DWORD code = run(cmd, (kRunForSeconds + 60) * 1000);
        const std::vector<LogLine> lines = parse_log(read_all(log));
        fs::remove_all(userdata, ec);
        INFO("run ", run_index, ", exit code ", code);
        CHECK(code == 0);

        // Criterion 1: the title path, ending at the first Title*.dat open.
        std::vector<std::string> path;
        uint64_t title_ms = 0;
        for (const LogLine& l : lines) {
            const std::string p = title_open(l.text);
            if (p.empty()) continue;
            path.push_back(p);
            if (is_title_file(p)) {
                title_ms = l.ms;
                break;
            }
        }
        CHECK(path == expected_path);
        REQUIRE(title_ms != 0);

        // Criterion 2: nothing traps or crashes, and the run lasts 20 s past the title with 1,000 frames by then.
        uint64_t end_ms = 0;
        uint64_t frames_by_window_end = 0;
        std::vector<std::pair<double, double>> pacing;   // (fps, drift %) of lines inside the 20 s window
        for (const LogLine& l : lines) {
            CHECK(l.text.rfind("TRAP ", 0) != 0);
            CHECK(l.text.find("CRASH") == std::string::npos);
            if (l.text == "run-for elapsed") end_ms = l.ms;
            unsigned long long n = 0;
            double fps = 0, drift = 0;
            if (std::sscanf(l.text.c_str(), "frame %llu: %lf fps, game QPC drift %lf%%", &n, &fps, &drift) == 3) {
                if (l.ms <= title_ms + 20'000) frames_by_window_end = n;
                if (l.ms > title_ms && l.ms <= title_ms + 20'000) pacing.emplace_back(fps, drift);
            }
        }
        CHECK(end_ms >= title_ms + 20'000);
        CHECK(frames_by_window_end >= 1000);

        // Criterion 3: 59.94 Hz +/- 5%, and the game's clock within 1% of host time.
        CHECK_FALSE(pacing.empty());
        for (const auto& [fps, drift] : pacing) {
            CHECK(fps == doctest::Approx(59.94).epsilon(0.05));
            CHECK(std::abs(drift) <= 1.0);
        }
    }
    std::error_code ec;
    fs::remove(log, ec);
}
```

At the top of the file:
- add `constexpr unsigned kRunForSeconds = <longest time to the title in Task 11, in whole seconds> + 25;` with a comment giving that measurement;
- add `#include <cmath>`, `<cstdio>`, `<sstream>` and `<vector>`.

Give `run()` a timeout parameter (`DWORD run(std::wstring cmd, DWORD timeout_ms = 60000)`) and pass it to `WaitForSingleObject`. Keep the other test cases (the `--data` refusal, the crash and exit probes) as they are, apart from `--hidden-window`, which they already pass.

Criterion 2's "1,000 frames by then" uses the frame count of the last pacing line inside the window. A line is printed every 600 frames, so at 59.94 Hz the line at about 1,200 frames falls inside a 20 s window, which is what the check needs.

In `tests/CMakeLists.txt`, raise the integration test's `TIMEOUT` to `5 * (kRunForSeconds + 60) + 120`, rounded up. Put the arithmetic in a comment.

Delete `tests/golden/boot_frontier.txt` (`git rm`).

- [ ] **Step 3: Run it**

Build `win-x86-debug` with `-Xbe` and run `ctest --test-dir build\win-x86-debug -R integration --output-on-failure`.
- Expected: pass.
- If a pacing check fails, the margin is not the thing to change. Find out why (risk M3a-R4) and fix the cause with a regression test.
- Then run both presets fully.

- [ ] **Step 4: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add tests/integration/test_boot.cpp tests/CMakeLists.txt tests/golden/title_path.txt
git rm tests/golden/boot_frontier.txt
git -c user.email="jaylon@kobo.io" commit -m "Integration test for M3a exit criteria 1-3: title path, 20 s without traps, 59.94 Hz, game clock

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---

### Task 13: Documentation and the hand check of the window

Spec §1 criteria 4–6, AGENTS.md rule 6.

**Files:**
- Modify: `README.md`, `AGENTS.md`, `docs/superpowers/specs/2026-10-02-m3a-frames-on-screen-design.md` (status), `docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md` (only where it no longer matches), `docs/superpowers/notes/2026-10-02-m3a-trap-loop.md`

**Interfaces:**
- Consumes: the final state after Task 12.
- Produces: documentation only, plus the criterion-4 record.

- [ ] **Step 1: Criterion 4, a real window**

Run `jsrf.exe` without `--hidden-window`, with a fresh `--userdata` and `--run-for 60`. While it runs, capture the window. For example, use PowerShell's `System.Drawing` to copy the screen area of the window titled `JSRF - frame <n>` to `docs/superpowers/notes/2026-10-02-m3a-window.png`. Check that:
- the image shows a solid colour (the game's clear colour), not black;
- the window title shows a frame count.

Add a line to the trap-loop record saying what was seen, with the image's file name.

The screenshot shows only the clear colour, which the game computes, and the window frame. It contains no game assets, so committing it does not break AGENTS.md rule 3. If anything from the game's data is visible, do not commit it: describe it in the record instead.

- [ ] **Step 2: README**

1. **Status:** milestone M3a. The game runs from its startup code through the boot logos to the title screen in a 640×480 window, with silent audio and nothing drawn yet: the window shows the game's clear colour. Drawing is M3b.
2. **Options table:** `--hidden-window`, `--run-for <seconds>`.
3. **"What you'll see":** describe a real run.
   - Take the lines from a real log: `rhi: SDL GPU device ...`, `d3d: CreateDevice ...`, the `d3d: first ...` lines, the `\Media\Title\` opens, and the `frame <n>: ...` pacing lines.
   - Say that the process runs until the window is closed (exit code 0) or `--run-for` elapses.
4. **Exit codes:** code 0 also covers a closed window and `--run-for`; code 1 also covers no usable GPU.
5. **Tests table:**
   - add the `rhi`, `xd3d8` and `xdsound` unit tests;
   - describe the integration test as Task 12 built it: the title path over 5 runs, 20 s without traps, 59.94 Hz, the game clock, the refusal test and the probes.
6. **Repository layout `libs/` row:** add `rhi` (render interface, SDL GPU backend), `xd3d8` (Direct3D 8 replacements) and `xdsound` (silent DirectSound).

- [ ] **Step 3: AGENTS.md**

1. **Layout block `libs/` line:** `xplat (platform layer), xkrnl (kernel), xapi (XPP stubs, QueryPerformanceCounter), rhi (render interface), xd3d8 (Direct3D 8), xdsound (DirectSound); later xgraphics`.
2. **Dependency direction:** `game → xd3d8/xdsound/xapi → rhi/xkrnl → xplat` (unchanged), plus "`rhi` does not depend on `xkrnl`".
3. **"Implementing a kernel function or an XDK replacement" section**, add:
   - D3D8 and DSOUND replacements live in `libs/xd3d8` and `libs/xdsound`, registered through their `replacements()` tables. Each table has an exact-table test; extend it with every new row.
   - The D3D shadow globals (0x0019DCE0–0x0019E340) are written only through `xd3d8::detail::shadows()`, with the slot and dirty bits the original writes (`docs/superpowers/notes/2026-10-02-m3a-surface.md` §2.2).
   - An XDK function the game calls may run natively through a `redirect=no` override only when Ghidra shows it is pure CPU code, with the evidence in the row's reason (plan M3a ruling P3).
4. **Verified binary facts table:** add rows for the D3D globals region, the vblank counter `0x00265174` with its callback `0x0015F9D0`, `QueryPerformanceCounter` at `0x00145560` (RDTSC), and `NtUserIoApcDispatcher` (ordinal 232).

- [ ] **Step 4: Specs**

- M3a spec header: `**Status:** Implemented (plan docs/superpowers/plans/2026-10-02-m3a-frames-on-screen.md; trap loop record docs/superpowers/notes/2026-10-02-m3a-trap-loop.md)`.
- Umbrella spec §11: the M3 row is now covered by M3a (done) and M3b (next). Add a sentence under the table, and check §9.1/§9.2 against what was built (the `FrameList`/render-thread structure, the shadow globals). Correct anything that no longer matches and say so in the commit message.

- [ ] **Step 5: Check every exit criterion, then commit**

Go through spec M3a §1 one by one and note the evidence in the commit message:
1. **Title reached:** the integration test passes, 5 runs on `tests/golden/title_path.txt`.
2. **No trap, no crash:** the same test, with the `run-for elapsed` window of 20 s and the frame count.
3. **Pacing:** the same test's fps and drift checks; quote one pacing line from a run.
4. **A real window:** Step 1's record.
5. **Unit tests:** every new replacement has a test. Check with the exact-table tests: `xd3d8` has 92 rows plus any the trap loop added, and `xdsound` has 50. Every new kernel function has a row in `implementations.cpp` and a test; `grep` each name in `tests/`.
6. **Builds and docs:** both presets build warning-free and pass; README and AGENTS.md are updated.

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add README.md AGENTS.md docs/superpowers/specs docs/superpowers/notes
git -c user.email="jaylon@kobo.io" commit -m "Document M3a: README run output and options, AGENTS.md replacement rules, spec status

Exit criteria (spec M3a §1): <evidence for 1-6>

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---

## Self-review notes (for the executor)

- **Spec coverage:**
  - Spec §7's items map to tasks in order: 1 → Task 1, 2 → Task 2, 3 → Tasks 3 and 5, 4 → Task 4, 5 → Task 6, 6 → Task 7, 7 → Tasks 8 and 9, 8 → Task 9, 9 → Task 10, 10 → Tasks 11 and 12, 11 → Task 13.
  - Spec §5.1's test list is spread over the tasks' Step 1s. §5.2 is Task 12. §5.4's log lines are Tasks 5, 6 and 9.
- **Names used across tasks:**
  - `xkrnl::log`, `xkrnl::warn_once`, `xkrnl::XdkReplacement`, `Kernel::wait_for_exit_for`;
  - `rhi::{FrameList, validate, Backend, NullBackend, FrameQueue, create_sdlgpu_backend}`;
  - `xd3d8::{Services, set_services, replacements, kD3DGlobalsBase, kD3DGlobalsEnd}`;
  - `xd3d8::detail::{Device, device, current_device, destroy_device, VblankSource, FieldClock, raster_status_at, create_linear_surface, destroy_resource, add_internal_ref, drop_internal_ref, level_layout, Shadows, shadows, StateBlock, vertex_shader, pixel_shader}`;
  - `xdsound::{replacements, kDefaultSpeakerConfig}`, `xdsound::detail::{set_clock, now, Buffer, update, rebase}`;
  - `host::{run_render_loop, LoopEnd, LoopResult, RenderLoopHooks, FrameStats}`, `host::runtime::end_process`.

  A later task that seems to need a different name is wrong: use these.
- **Binary facts** come from `docs/superpowers/notes/2026-10-02-m3a-surface.md`. Where a task says to check something in Ghidra first, its code is written for the expected answer. If Ghidra says otherwise, follow Ghidra and record the difference.
