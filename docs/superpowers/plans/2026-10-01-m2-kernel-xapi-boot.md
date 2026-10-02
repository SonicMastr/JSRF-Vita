# M2: Kernel + Native XAPI Boot Path — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Run JSRF's original startup code (the XBE entry, native XAPI, the CRT and the game's `main`) on real host threads, with real file I/O against the user's extracted disc, real memory and real synchronization, until the first Direct3D call: `TRAP xdk Direct3D_CreateDevice (0x0018E460)`.

**Architecture:**
- `libs/xplat` is a small C API over SDL3, plus a few per-OS files for what SDL3 cannot do (virtual memory, changing a file's length, ending a thread from deep inside guest code).
- `libs/xkrnl` becomes a real Xbox kernel on top of `xplat`, with Xbox-exact structure layouts:
  - objects and handles, events and waits, IRQL;
  - threads, memory, the object namespace and files;
  - time, DPCs and timers, settings, `Hal*`, `Rtl*`, `Xc*`.
- The host stops redirecting every `redirect=yes` XDK function. A replacement registry plus a per-library policy decides each one:
  - registered → JMP to our implementation;
  - XAPILIB outside the XPP section → left alone, runs natively;
  - XPP, D3D8, DSOUND, XGRAPHC → trap.
- `libs/xapi` holds only the XPP stubs (input and memory units report "nothing attached").
- The XBE header is copied over `jsrf.exe`'s own PE header page at `0x10000`, because native XAPI reads it there.
- After the foundation tasks, a trap loop implements whatever the next trap names until the frontier is `Direct3D_CreateDevice`.

**Tech Stack:**
- C++17 for `libs/`, C++20 for `host/` and `tests/`.
- MSVC v14.5x (Visual Studio 18 Build Tools), CMake ≥ 3.28 + Ninja, doctest 2.4.11.
- **SDL3 at tag `release-3.4.16`** (new submodule `external/SDL`, static).
- Ghidra 12.0.3 through the Ghidra MCP (program `default.xbe`), Python 3 (validator only).

**Spec:** `docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md` (the M2 spec). Its parent is `docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md`. Read the M2 spec in full, and `docs/superpowers/notes/2026-10-01-m0-m1-carryover.md`, before starting.

## Global Constraints

Every task's requirements include this section.

- **Repo root:** `C:\Users\jaylo\JSRF Decompilation`. The path contains a space, so always quote it. Work on branch `m2`.
- **Game files are never committed:** `*.xbe`, `*.iso`, `*.xiso`, media, saves. `symbols/` holds only addresses, names, sizes and short instruction bytes.
- **Languages:** `libs/` is C++17 (`cxx_std_17`), `host/` and `tests/` are C++20. `libs/` never includes anything from `host/`. Dependency direction: `host → xapi → xkrnl → xplat → SDL3`.
- **Portability:** `xkrnl` and `xapi` never include `<windows.h>`, except files under `libs/xkrnl/src/x86/`, which build only for 32-bit Windows. `xplat` per-OS code lives in `libs/xplat/src/win32/`.
- **Xbox layouts:** every Xbox structure is declared in `libs/xkrnl/include/xkrnl/xbox_types.h` with `static_assert`s on its size and field offsets, guarded by `XKRNL_XBOX_LAYOUT` (32-bit pointers), and a comment citing the XDK structure (spec M2 §4).
- **Below 2 GB:** every address the guest can see that the kernel hands out (kernel objects, fake KPCRs, TLS areas, data exports, pool, virtual memory) is below `0x80000000` (spec M2 §4.4).
- **Calling conventions:** guest-callable kernel functions use `XBOXAPI` (`__stdcall`), `XFASTCALL` (`__fastcall`) or `XCDECL` (`__cdecl`) from `xkrnl/callconv.h`, matching the `CallConv` column of `libs/xkrnl/src/exports.cpp`. Every argument list and return type is checked in Ghidra (look at a call site: what is pushed, and the callee's `RET n`) before the function is registered. Write the evidence in a comment above the declaration.
- **M2-D4:** file I/O completes synchronously. `STATUS_PENDING` is never returned.
- **M2-D7:** inside an implemented function, an unsupported flag or information class returns `STATUS_NOT_IMPLEMENTED` and calls `detail::warn_once(function, value, what)`. Unimplemented *functions* keep trapping.
- **Readability (AGENTS.md rules 1–2):** descriptive names, small functions, one responsibility per file. Comment anything non-obvious: offsets, Xbox ABI quirks, ordering constraints, lock order. Cite the source of each fact (spec section, Ghidra address, XDK structure name).
- **Test first (AGENTS.md rule 5):** write the failing test, run it and watch it fail, implement, watch it pass. Build and test output must be warning-free.
- **Build commands:** always build through `scripts/build.ps1`, each preset in its **own** PowerShell tool call (a fresh process):
  ```powershell
  & "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
  ```
  `-NoTest` builds without running ctest. To run a subset of unit tests after a `-NoTest` build:
  ```powershell
  & "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_tests.exe" --test-case="LowPool*"
  ```
  A task is done only when `win-x86-debug` and `win-x64-debug` both build warning-free and all their tests pass. Pass `-Xbe` on the x86 run.
- **README (AGENTS.md rule 6):** update `README.md` in the same commit whenever build steps, command-line behavior, exit codes or the log lines a user relies on change.
- **Spec (AGENTS.md rule 4):** if a task finds the spec wrong or underspecified, fix the spec in the same commit and say so in the commit message. The rulings below already list the amendments this plan makes.
- **Commits:** one logical change per commit. Never `git add -A`; add the files you changed by name. `.claude/` and `.superpowers/` are local scratch. Commit with:
  ```bash
  git -c user.email="jaylon@kobo.io" commit -m "<message>"
  ```
  and end every message with a `Co-Authored-By:` line naming the model that actually wrote the change (for example `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`).
- **Ghidra:** program `default.xbe`. Before every export run, copy the script:
  ```bash
  cp "/c/Users/jaylo/JSRF Decompilation/tools/ghidra/ExportSymbols.java" /c/Users/jaylo/ghidra_scripts/ExportSymbols.java
  ```
  Then call `mcp__ghidra__run_ghidra_script` with `script_name` `ExportSymbols.java`, `program` `default.xbe`, `args` `C:\Users\jaylo\JSRF Decompilation\symbols`. Afterwards run `python tools/validate_symbols.py symbols`. Record every rename in `symbols/gap_notes.md`.

## Rulings and spec amendments this plan makes

The spec is binding (AGENTS.md rule 4). Where the plan refines it, the task that does so also edits the spec in the same commit.

| # | Task | Ruling | Why |
|---|---|---|---|
| R1 | 1 | `xplat_vm_reserve(address, size, below_2gb)` takes an optional address. `xplat_thread_detach` exists. `xplat_thread_exit` is per-OS. Precise sleeps use SDL3's `SDL_DelayPrecise`, not a per-OS file. | `NtAllocateVirtualMemory` can request a base address. Guest threads end inside guest code that never returns (`0x00147EBB` calls `PsTerminateSystemThread`). SDL3 has a precise delay. |
| R2 | 2 | The low-address pool (`detail::LowPool`) arrives in Task 2, not Task 7, because thread contexts (fake KPCRs) need it. Task 7 adds the memory functions on top. | §8 order otherwise unchanged. |
| R3 | 5 | Kernel data exports move into the kernel in Task 5. | `ExEventObjectType` / `PsThreadObjectType` must be the kernel's own type objects as soon as `ObReferenceObjectByHandle` exists. |
| R4 | 5 | No semaphore or mutant objects. Object types are Event, Thread, File, SymbolicLink. Timers exist only as guest-memory `KTIMER`s. Devices are internal to the namespace. | None of JSRF's 120 imports can create, initialize or release a semaphore or mutant (`libs/xkrnl/src/exports.cpp`), and none creates a timer object by handle. |
| R5 | 6 | Thread ids are kernel-assigned (multiples of 4, starting at 4), not host ids. `CreateSuspended` holds the new thread at a start gate until `NtResumeThread`. Suspending a running thread returns `STATUS_NOT_IMPLEMENTED` (M2-D7). Priorities are kept host-side: applied to the calling thread, or to a not-yet-started thread when it starts. | SDL3 cannot suspend or reprioritize another thread. Deterministic ids help the 5-run frontier check. |
| R6 | 8 | `\Device\Harddisk0\Partition2` (the Xbox system partition) is not mapped. Named objects (an `ObjectName` passed to `NtCreateEvent`) return `STATUS_NOT_IMPLEMENTED`. | Spec §4.5's device table lists partitions 1 and 3–5 only. Named objects are not in the spec; the trap loop adds them if the boot path needs them. |
| R7 | 4 | The integration test and its golden file are renamed from `m1_*` to `boot` / `boot_frontier.txt`. The refusal test corrupts a row that the new policy still patches (the first D3D8 `redirect=yes` row). | After Task 4 the first `redirect=yes` row (`QueryPerformanceCounter`, XAPILIB) runs natively, so corrupting its prologue no longer refuses. |

## Verified facts this plan relies on

All from Ghidra on `default.xbe`, checked while writing this plan.

- **TLS size.** The XBE entry `0x00148023` computes `TlsDataSize = align16(RawDataEnd - RawDataStart + SizeOfZeroFill) + 4` (TLS directory `0x001E0C2C`). It stores it at `0x0027DCE0`, then stores `_tls_index = TlsDataSize / -4` through `AddressOfIndex`. For JSRF that is `0x14` and `-5`.
- **CreateThread.** `CreateThread` (`0x00147F53`, `RET 0x18`) calls `PsCreateSystemThreadEx` through thunk slot `[0x001C4088]`, at `0x00147F8C`; the return address is `0x00147F92`. Arguments, first to last:
  1. `&hThread`;
  2. `0`;
  3. `dwStackSize`, or `[0x00010130]` (XBE header stack size) if it is 0;
  4. `[0x0027DCE0]`;
  5. `lpThreadId`;
  6. `lpStartAddress`;
  7. `lpParameter`;
  8. `(dwCreationFlags >> 2) & 1`;
  9. `0`;
  10. `0x00147EBB`.
- **XAPI thread startup** `0x00147EBB` is `__stdcall (StartRoutine, StartContext)`. It:
  1. Builds an SEH frame (scope table `0x001E0B88`: filter `0x00147F39`, handler `0x00147F42`).
  2. Reads `fs:[0x28]` (KTHREAD) at `0x00147ECB`, takes `TlsData = [KTHREAD+0x28]`, and stores `TlsData+4` at `[TlsData]`.
  3. Copies the TLS template to `TlsData+4` and zero-fills `SizeOfZeroFill` bytes after it.
  4. Calls the notify routines with 1, then `StartRoutine(StartContext)`, then the notify routines with 0.
  5. Calls `PsTerminateSystemThread(result)` through `[0x001C4084]`. It never returns.
- **Exception filter.** The filter calls `0x00147CA3`. That returns `EXCEPTION_CONTINUE_SEARCH` unless the game registered a top-level filter at `[0x0027DCDC]`. So a crash on a game thread reaches the host's unhandled-exception filter.
- **Main thread start.** The main thread's start routine `0x00147FB4` (`RET 4`) runs, in order:
  1. `XapiInitProcess` (`0x0014AE08`);
  2. a TLS fix-up when `[Prcb+0x250]` is non-zero (zero in our KPCR, so it is skipped);
  3. `_rtinit` / `_cinit`;
  4. `main` at `0x0006F9E0`;
  5. `XapiBootToDash(1, 1, 0)`.
- **XAPI fs: reads.** XAPI's `GetLastError` (`0x00146401`) and `SetLastError` (`0x00146429`) read `fs:[0x24]` (Irql), `fs:[0x28]` and `fs:[0x4]`. Under the new policy they run natively, so their `fs:` sites are rewritten.
- **XPP section** (functions.csv section `XPP`) holds 11 `redirect=yes` XAPILIB rows: `XInitDevices` `0x001BD5FA`, `XGetDevices` `0x001BD5FF`, `XGetDeviceChanges` `0x001BD621`, `XMountMUA` `0x001BE7DE`, `XUnmountMU` `0x001BE8ED`, `XInputOpen` `0x001C3BA1`, `XInputClose` `0x001C3C16`, `XInputGetCapabilities` `0x001C3C22`, `XInputGetState` `0x001C3E14`, `XInputSetState` `0x001C3E85`, `XInputPoll` `0x001C3EBD`.
- **Policy counts** for the current `symbols/` with an empty registry: 66 native XAPILIB rows and 187 trapped rows (D3D8 103, DSOUND 69, XGRAPHC 4, XPP 11).
- **Kernel imports:** 120 in total, of which 10 are data exports (ordinals 16, 40, 156, 164, 259, 322, 323, 325, 354, 356).
- **Kernel fs: sites:** 24, all `class=kpcr`, none `dynamic`. M1 rewrote 17. With GetLastError, SetLastError and `0x00147FA7` running natively, all 24 are rewritten.

## Expected frontier lines

The integration test's golden file `tests/golden/boot_frontier.txt` is updated by every task that moves the frontier. The first two are known in advance:

| After task | First trap line |
|---|---|
| 1–3 | `TRAP xdk CreateThread (0x00147F53) called from 0x00148064 [xapi__FUN_00148023+0x41]` (unchanged from M1) |
| 4–5 | `TRAP kernel PsCreateSystemThreadEx (ordinal 255) called from 0x00147F92 [CreateThread+0x3F]` |
| 6 onward | whatever the run reports. Each task records the line it saw in its commit message. |

---

## File structure

New and changed files, by task. One responsibility per file.

```
external/SDL/                                   T1  submodule, tag release-3.4.16
libs/xplat/
  CMakeLists.txt                                T1
  include/xplat/xplat.h                         T1  the whole C API
  src/sdl/file_internal.h                       T1  struct xplat_file (shared with win32/file_size.cpp)
  src/sdl/thread.cpp sync.cpp time.cpp file.cpp T1  SDL3 backend
  src/win32/thread_exit.cpp                     T1  xplat_thread_exit (ExitThread)
  src/win32/file_size.cpp                       T1  xplat_file_set_size, xplat_resolve_case
  src/win32/vm.cpp                              T1  xplat_vm_* (VirtualAlloc family)
libs/xkrnl/
  CMakeLists.txt                                T2+ (each task adds its sources)
  include/xkrnl/callconv.h                      T2  XBOXAPI / XFASTCALL / XCDECL
  include/xkrnl/kpcr.h                          T2  fake KPCR / KTHREAD offsets (moved from host/runtime/xthread.h)
  include/xkrnl/kernel.h                        T2  Kernel class: the host-facing API
  include/xkrnl/xbox_types.h                    T5  Xbox types and structures with static_asserts
  include/xkrnl/status.h                        T5  NTSTATUS values
  include/xkrnl/functions.h                     T5+ guest-callable functions, grouped by family
  src/kernel_state.h                            T2+ KernelState: everything one kernel owns
  src/kernel.cpp                                T2+ Kernel, current-kernel pointer, log, warn_once, exit signal
  src/low_pool.h/.cpp                           T2  memory below 2 GB for guest-visible kernel data
  src/thread_context.h/.cpp                     T2+ ThreadContext, ThreadManager, fake KPCR setup
  src/implementations.cpp                       T4+ ordinal -> function table
  src/ob.h/.cpp                                 T5  objects and handles
  src/data_exports.h/.cpp                       T5+ storage and initial values of data exports
  src/time_util.h                               T5  100 ns system time helpers
  src/ke_dispatcher.h/.cpp                      T5  waits, events, APC delivery
  src/ke_irql.cpp                               T5  KfRaiseIrql / KfLowerIrql / KeRaiseIrqlToDpcLevel
  src/ps_thread.cpp                             T6  PsCreateSystemThreadEx and friends
  src/mm.cpp  src/ex_pool.cpp                   T7  virtual/contiguous/system memory, pool
  src/io_namespace.h/.cpp                       T8  devices, symbolic links, path resolution
  src/io_file.h/.cpp  src/io_info.cpp           T8  file objects, NtCreateFile/Read/Write, information classes
  src/io_directory.cpp                          T8  NtQueryDirectoryFile, wildcard matching
  src/ke_time.cpp  src/ke_timer_dpc.h/.cpp      T9  time, delays, tick thread, timers and DPCs
  src/ex_settings.cpp  src/hal.cpp              T10
  src/rtl.cpp  src/rtl_critical_section.cpp     T10
  src/xc_sha1.cpp                               T10
  src/x86/rtl_seh.cpp                           T10 RtlUnwind / RtlRaiseException forwards (x86 only)
libs/xapi/
  CMakeLists.txt  include/xapi/xpp.h  src/xpp.cpp   T11
host/
  loader/xbe_header.h/.cpp                      T3  copy the XBE header over the PE header page
  patch/registry.h/.cpp                         T4  replacement registry
  patch/policy.h/.cpp                           T4  per-library patch policy
  patch/redirect.h/.cpp                         T4  apply_xdk_plan replaces apply_xdk_redirects
  loader/kernel_thunks.h/.cpp                   T4  thunk slots: registered / trap / data storage
  runtime/host_runtime.h/.cpp                   T2+ owns the kernel and the saved PE header
  runtime/xthread.h/.cpp                        T2  deleted (moved into xkrnl)
  boot.cpp                                      T2+
tests/
  xplat/test_xplat.cpp                          T1
  xkrnl/kernel_fixture.h                        T5  one fresh kernel per test case
  xkrnl/test_low_pool.cpp test_thread_context.cpp test_kernel_lifetime.cpp   T2
  xkrnl/test_implementations.cpp                T4
  xkrnl/test_types.cpp test_ob.cpp test_dispatcher.cpp test_irql.cpp         T5
  xkrnl/test_threads.cpp                        T6
  xkrnl/test_memory.cpp                         T7
  xkrnl/test_namespace.cpp test_files.cpp test_directory.cpp                 T8
  xkrnl/test_time.cpp test_timer_dpc.cpp        T9
  xkrnl/test_settings_hal.cpp test_rtl.cpp test_sha1.cpp                     T10
  xapi/test_xpp.cpp                             T11
  host/test_kernel_fs.cpp                       T2  rewritten fs: code against a kernel thread
  host/test_xbe_header.cpp                      T3
  host/test_registry_policy.cpp                 T4
  host/test_xthread.cpp                         T2  deleted (moved to xkrnl tests)
  spike/header_overwrite.cpp                    T3  jsrf_header_spike.exe (ctest header_overwrite)
  probes/guest_thread_crash.cpp                 T6  jsrf_crash_probe.exe
  integration/test_boot.cpp                     T4  renamed from test_m1_boot.cpp
  golden/boot_frontier.txt                      T4  renamed from m1_first_trap.txt
```

Internal headers under `libs/xkrnl/src/` are visible to `tests/` (the test target adds that include directory in Task 2), so tests can check kernel state directly.

---

## Task 1: SDL3 submodule and the `xplat` API

Spec: M2 §6, M2-D5. Ruling R1.

**Files:**
- Create: `external/SDL` (submodule), `libs/xplat/CMakeLists.txt`, `libs/xplat/include/xplat/xplat.h`, `libs/xplat/src/sdl/file_internal.h`, `libs/xplat/src/sdl/thread.cpp`, `libs/xplat/src/sdl/sync.cpp`, `libs/xplat/src/sdl/time.cpp`, `libs/xplat/src/sdl/file.cpp`, `libs/xplat/src/win32/thread_exit.cpp`, `libs/xplat/src/win32/file_size.cpp`, `libs/xplat/src/win32/vm.cpp`, `tests/xplat/test_xplat.cpp`
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt`, `README.md`, `AGENTS.md`, `docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md`

**Interfaces:**
- Consumes: nothing.
- Produces: the C API in `xplat/xplat.h` exactly as written in Step 4, and CMake target `xplat` (static, links `SDL3::SDL3-static` privately). Every later task uses these names.

- [ ] **Step 1: Add the SDL3 submodule at `release-3.4.16`**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git submodule add https://github.com/libsdl-org/SDL.git external/SDL
git -C external/SDL checkout release-3.4.16
git -C external/SDL describe --tags
```
Expected: `release-3.4.16`.

- [ ] **Step 2: Write the failing tests**

`tests/xplat/test_xplat.cpp`:

```cpp
#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <atomic>
#include <cstring>
#include <filesystem>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

// A fresh, empty folder under %TEMP% for one test case, removed again at the end.
struct TempDir {
    fs::path path;
    TempDir() {
        path = fs::temp_directory_path() / ("xplat_test_" + std::to_string(std::random_device{}()));
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    std::string str(const char* child = nullptr) const {
        const fs::path p = child ? path / child : path;
        const auto u8 = p.u8string();
        return std::string(u8.begin(), u8.end());
    }
};

int return_arg_times_two(void* arg) {
    return *static_cast<int*>(arg) * 2;
}

}  // namespace

TEST_CASE("xplat threads run, join with their result, and have distinct ids") {
    int value = 21;
    xplat_thread* t = xplat_thread_create(&return_arg_times_two, &value, 0x40000, "test");
    REQUIRE(t != nullptr);
    CHECK(xplat_thread_join(t) == 42);

    static std::atomic<uint64_t> other_id{0};
    xplat_thread* u = xplat_thread_create([](void*) -> int { other_id = xplat_thread_current_id(); return 0; }, nullptr, 0, "id");
    REQUIRE(u != nullptr);
    xplat_thread_join(u);
    CHECK(other_id != 0);
    CHECK(other_id != xplat_thread_current_id());
    CHECK(xplat_thread_set_priority(XPLAT_PRIORITY_NORMAL) == 1);
}

TEST_CASE("xplat mutexes are recursive and keep other threads out") {
    xplat_mutex* m = xplat_mutex_create();
    REQUIRE(m != nullptr);
    // Recursive: the owner may lock again and must unlock as many times.
    xplat_mutex_lock(m);
    xplat_mutex_lock(m);
    static std::atomic<int> other_got_it{-1};
    struct Args { xplat_mutex* m; } args{m};
    xplat_thread* t = xplat_thread_create([](void* p) -> int {
        auto* a = static_cast<Args*>(p);
        other_got_it = xplat_mutex_try_lock(a->m);
        if (other_got_it == 1) xplat_mutex_unlock(a->m);
        return 0;
    }, &args, 0, "trylock");
    xplat_thread_join(t);
    CHECK(other_got_it == 0);
    xplat_mutex_unlock(m);
    xplat_mutex_unlock(m);

    // Mutual exclusion: 4 threads x 10000 increments of a plain int.
    struct Counter { xplat_mutex* m; int n; } c{m, 0};
    std::vector<xplat_thread*> threads;
    for (int i = 0; i < 4; ++i) {
        threads.push_back(xplat_thread_create([](void* p) -> int {
            auto* c = static_cast<Counter*>(p);
            for (int k = 0; k < 10000; ++k) {
                xplat_mutex_lock(c->m);
                ++c->n;
                xplat_mutex_unlock(c->m);
            }
            return 0;
        }, &c, 0, "count"));
    }
    for (auto* t2 : threads) xplat_thread_join(t2);
    CHECK(c.n == 40000);
    xplat_mutex_destroy(m);
}

TEST_CASE("xplat condition variables wake a waiter and time out") {
    struct Shared { xplat_mutex* m; xplat_cond* c; bool ready; bool woke; } s{xplat_mutex_create(), xplat_cond_create(), false, false};
    xplat_thread* t = xplat_thread_create([](void* p) -> int {
        auto* s = static_cast<Shared*>(p);
        xplat_mutex_lock(s->m);
        while (!s->ready) xplat_cond_wait(s->c, s->m);
        s->woke = true;
        xplat_mutex_unlock(s->m);
        return 0;
    }, &s, 0, "waiter");
    xplat_sleep_ns(10'000'000);
    xplat_mutex_lock(s.m);
    s.ready = true;
    xplat_cond_signal(s.c);
    xplat_mutex_unlock(s.m);
    xplat_thread_join(t);
    CHECK(s.woke);

    xplat_mutex_lock(s.m);
    const uint64_t before = xplat_monotonic_ns();
    CHECK(xplat_cond_wait_timeout_ns(s.c, s.m, 50'000'000) == 0);
    const uint64_t waited = xplat_monotonic_ns() - before;
    xplat_mutex_unlock(s.m);
    CHECK(waited >= 45'000'000);
    xplat_cond_destroy(s.c);
    xplat_mutex_destroy(s.m);
}

TEST_CASE("xplat time is monotonic and UTC is after 2020") {
    const uint64_t a = xplat_monotonic_ns();
    xplat_sleep_ns(2'000'000);
    const uint64_t b = xplat_monotonic_ns();
    CHECK(b - a >= 1'500'000);
    CHECK(xplat_utc_ns() > int64_t(1577836800) * 1'000'000'000);   // 2020-01-01T00:00:00Z
    xplat_yield();
}

TEST_CASE("xplat files: create, write, read, resize, stat, list, rename, remove") {
    TempDir dir;
    const std::string sub = dir.str("a/b");
    REQUIRE(xplat_mkdir(sub.c_str()) == 1);   // creates the missing parent "a" too
    const std::string file = sub + "/file.bin";

    xplat_file* f = xplat_file_open(file.c_str(), XPLAT_CREATE_READ_WRITE);
    REQUIRE(f != nullptr);
    CHECK(xplat_file_write_at(f, 0, "hello", 5) == 5);
    CHECK(xplat_file_write_at(f, 10, "x", 1) == 1);   // writing past the end leaves a gap
    CHECK(xplat_file_size(f) == 11);
    char buf[16] = {};
    CHECK(xplat_file_read_at(f, 1, buf, 4) == 4);
    CHECK(std::string(buf, 4) == "ello");
    CHECK(xplat_file_read_at(f, 11, buf, 4) == 0);    // at the end: nothing to read, not an error
    CHECK(xplat_file_set_size(f, 3) == 1);
    CHECK(xplat_file_size(f) == 3);
    CHECK(xplat_file_flush(f) == 1);
    xplat_file_close(f);

    xplat_path_info info{};
    REQUIRE(xplat_stat(file.c_str(), &info) == 1);
    CHECK(info.type == XPLAT_PATH_FILE);
    CHECK(info.size == 3);
    CHECK(info.modify_ns > 0);
    REQUIRE(xplat_stat(sub.c_str(), &info) == 1);
    CHECK(info.type == XPLAT_PATH_DIRECTORY);

    f = xplat_file_open(file.c_str(), XPLAT_OPEN_READ);
    REQUIRE(f != nullptr);
    CHECK(xplat_file_read_at(f, 0, buf, 3) == 3);
    CHECK(std::string(buf, 3) == "hel");
    xplat_file_close(f);

    std::set<std::string> names;
    CHECK(xplat_list_dir(sub.c_str(), [](void* user, const char* name) -> int {
        static_cast<std::set<std::string>*>(user)->insert(name);
        return 1;
    }, &names) == 1);
    CHECK(names == std::set<std::string>{"file.bin"});

    const std::string renamed = sub + "/renamed.bin";
    CHECK(xplat_rename(file.c_str(), renamed.c_str()) == 1);
    CHECK(xplat_stat(file.c_str(), &info) == 0);
    CHECK(info.type == XPLAT_PATH_NONE);
    CHECK(xplat_remove(sub.c_str()) == 0);            // not empty
    CHECK(xplat_remove(renamed.c_str()) == 1);
    CHECK(xplat_remove(sub.c_str()) == 1);
    CHECK(xplat_file_open(file.c_str(), XPLAT_OPEN_READ) == nullptr);
}

TEST_CASE("xplat_resolve_case finds a file whatever the case of the name") {
    TempDir dir;
    xplat_file* f = xplat_file_open(dir.str("Mixed.TXT").c_str(), XPLAT_CREATE_READ_WRITE);
    REQUIRE(f != nullptr);
    xplat_file_close(f);
    char resolved[1024];
    REQUIRE(xplat_resolve_case(dir.str("mixed.txt").c_str(), resolved, sizeof resolved) == 1);
    xplat_file* g = xplat_file_open(resolved, XPLAT_OPEN_READ);
    CHECK(g != nullptr);
    if (g) xplat_file_close(g);
    char tiny[4];
    CHECK(xplat_resolve_case(dir.str("mixed.txt").c_str(), tiny, sizeof tiny) == 0);   // does not fit
}

TEST_CASE("xplat virtual memory: reserve below 2 GB, commit, protect, query, release") {
    const size_t gran = xplat_vm_granularity();
    const size_t page = xplat_vm_page_size();
    CHECK(gran >= page);
    void* p = xplat_vm_reserve(nullptr, 4 * gran, 1);
    REQUIRE(p != nullptr);
    CHECK(uintptr_t(p) + 4 * gran <= 0x80000000u);

    xplat_vm_region r{};
    REQUIRE(xplat_vm_query(p, &r) == 1);
    CHECK(r.state == XPLAT_VM_RESERVED);
    CHECK(r.allocation_base == p);

    REQUIRE(xplat_vm_commit(p, page, XPLAT_VM_READ | XPLAT_VM_WRITE) == 1);
    static_cast<uint8_t*>(p)[0] = 0x5A;
    REQUIRE(xplat_vm_query(p, &r) == 1);
    CHECK(r.state == XPLAT_VM_COMMITTED);
    CHECK(r.prot == (XPLAT_VM_READ | XPLAT_VM_WRITE));
    CHECK(r.size == page);

    int old = 0;
    REQUIRE(xplat_vm_protect(p, page, XPLAT_VM_READ, &old) == 1);
    CHECK(old == (XPLAT_VM_READ | XPLAT_VM_WRITE));
    REQUIRE(xplat_vm_query(p, &r) == 1);
    CHECK(r.prot == XPLAT_VM_READ);
    CHECK(static_cast<uint8_t*>(p)[0] == 0x5A);

    REQUIRE(xplat_vm_decommit(p, page) == 1);
    REQUIRE(xplat_vm_query(p, &r) == 1);
    CHECK(r.state == XPLAT_VM_RESERVED);
    REQUIRE(xplat_vm_release(p) == 1);
    REQUIRE(xplat_vm_query(p, &r) == 1);
    CHECK(r.state == XPLAT_VM_FREE);

    // A requested address: reserve exactly where the previous block was.
    void* q = xplat_vm_reserve(p, gran, 0);
    CHECK(q == p);
    if (q) xplat_vm_release(q);
}

namespace {
std::atomic<bool> g_before_exit{false};
std::atomic<bool> g_after_exit{false};
void exit_from_deep_inside(int depth) {
    if (depth == 0) xplat_thread_exit(3);
    exit_from_deep_inside(depth - 1);
}
}  // namespace

TEST_CASE("xplat_thread_exit ends a thread from inside nested calls") {
    xplat_thread* t = xplat_thread_create([](void*) -> int {
        g_before_exit = true;
        exit_from_deep_inside(5);
        g_after_exit = true;   // never reached
        return 0;
    }, nullptr, 0, "exit");
    REQUIRE(t != nullptr);
    xplat_thread_detach(t);   // required before xplat_thread_exit (see xplat.h)
    for (int i = 0; i < 200 && !g_before_exit; ++i) xplat_sleep_ns(1'000'000);
    xplat_sleep_ns(50'000'000);
    CHECK(g_before_exit);
    CHECK_FALSE(g_after_exit);
}
```

Register it and the not-yet-existing library. In `tests/CMakeLists.txt`, after the `xkrnl/test_exports.cpp` lines, add:

```cmake
target_sources(jsrf_tests PRIVATE xplat/test_xplat.cpp)
target_link_libraries(jsrf_tests PRIVATE xplat)
```

In the root `CMakeLists.txt`, add `add_subdirectory(libs/xplat)` on the line before `add_subdirectory(libs/xkrnl)`.

- [ ] **Step 3: Run the build to see it fail**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```
Expected: CMake fails with `add_subdirectory given source "libs/xplat" which is not an existing directory`.

- [ ] **Step 4: Write `xplat.h`**

`libs/xplat/include/xplat/xplat.h`:

```c
#ifndef XPLAT_XPLAT_H
#define XPLAT_XPLAT_H
/*
 * xplat: the platform layer under xkrnl (spec M2 §6, M2-D5). A plain C API, so any backend can implement it.
 *
 * The reference backend is SDL3 (src/sdl/). The few functions SDL3 has no API for live in src/<os>/, and each
 * of those files starts with a comment saying why.
 *
 * Conventions: paths are UTF-8 and may use '/' or '\\'. Functions returning int return 1 on success and 0 on
 * failure unless their comment says otherwise.
 */
#include <stddef.h>
#include <stdint.h>

#if defined(_MSC_VER)
#define XPLAT_NORETURN __declspec(noreturn)
#else
#define XPLAT_NORETURN __attribute__((noreturn))
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Threads ---------------------------------------------------------------------------------------------- */

typedef struct xplat_thread xplat_thread;
typedef int (*xplat_thread_fn)(void* arg);

/* Starts fn(arg) on a new thread with a stack of at least stack_size bytes (0 = the backend's default).
 * Returns NULL on failure. Every thread must be joined or detached exactly once. */
xplat_thread* xplat_thread_create(xplat_thread_fn fn, void* arg, size_t stack_size, const char* name);
/* Waits for the thread to finish, frees it and returns fn's result. */
int xplat_thread_join(xplat_thread* thread);
/* Lets the thread run on its own; it is cleaned up when it ends. */
void xplat_thread_detach(xplat_thread* thread);
/* An id for the calling thread, unique among running threads. */
uint64_t xplat_thread_current_id(void);

typedef enum xplat_priority {
    XPLAT_PRIORITY_LOW,
    XPLAT_PRIORITY_NORMAL,
    XPLAT_PRIORITY_HIGH,
    XPLAT_PRIORITY_TIME_CRITICAL
} xplat_priority;
/* Sets the calling thread's scheduling priority. */
int xplat_thread_set_priority(xplat_priority priority);

/* Ends the calling thread at once, from any call depth (per-OS: SDL3 can only end a thread by returning from
 * its function). The thread must have been detached; joining it afterwards is not supported. */
XPLAT_NORETURN void xplat_thread_exit(int code);

void xplat_sleep_ns(uint64_t ns);
/* Gives up the rest of the calling thread's time slice. */
void xplat_yield(void);

/* ---- Mutexes and condition variables ------------------------------------------------------------------- */

typedef struct xplat_mutex xplat_mutex;
/* Mutexes are recursive: the owner may lock again and must unlock as many times. */
xplat_mutex* xplat_mutex_create(void);
void xplat_mutex_lock(xplat_mutex* m);
/* 1 if the mutex is now held by the caller, 0 if another thread holds it. */
int xplat_mutex_try_lock(xplat_mutex* m);
void xplat_mutex_unlock(xplat_mutex* m);
void xplat_mutex_destroy(xplat_mutex* m);

typedef struct xplat_cond xplat_cond;
xplat_cond* xplat_cond_create(void);
/* The mutex must be locked exactly once by the caller (not recursively). */
void xplat_cond_wait(xplat_cond* c, xplat_mutex* m);
/* 1 if signaled, 0 on timeout. The timeout is rounded up to whole milliseconds. */
int xplat_cond_wait_timeout_ns(xplat_cond* c, xplat_mutex* m, uint64_t ns);
void xplat_cond_signal(xplat_cond* c);
void xplat_cond_broadcast(xplat_cond* c);
void xplat_cond_destroy(xplat_cond* c);

/* ---- Time --------------------------------------------------------------------------------------------- */

/* Nanoseconds from an arbitrary start; never goes backwards. */
uint64_t xplat_monotonic_ns(void);
/* Wall-clock time: nanoseconds since 1970-01-01 00:00:00 UTC. */
int64_t xplat_utc_ns(void);

/* ---- Files -------------------------------------------------------------------------------------------- */

typedef struct xplat_file xplat_file;
typedef enum xplat_open_mode {
    XPLAT_OPEN_READ,          /* existing file, read only */
    XPLAT_OPEN_READ_WRITE,    /* existing file, read and write */
    XPLAT_CREATE_READ_WRITE   /* create the file, or empty an existing one; read and write */
} xplat_open_mode;

/* NULL if the file cannot be opened (for example it does not exist and the mode does not create it). */
xplat_file* xplat_file_open(const char* path, xplat_open_mode mode);
/* Bytes read (0 at or past the end), or -1 on error. */
int64_t xplat_file_read_at(xplat_file* f, uint64_t offset, void* buffer, size_t length);
/* Bytes written (always `length` on success), or -1 on error. Writing past the end extends the file. */
int64_t xplat_file_write_at(xplat_file* f, uint64_t offset, const void* buffer, size_t length);
/* The file's length in bytes, or -1 on error. */
int64_t xplat_file_size(xplat_file* f);
/* Truncates or extends the file to `size` bytes (per-OS: SDL3 cannot change a file's length). */
int xplat_file_set_size(xplat_file* f, uint64_t size);
int xplat_file_flush(xplat_file* f);
void xplat_file_close(xplat_file* f);

typedef enum xplat_path_type { XPLAT_PATH_NONE, XPLAT_PATH_FILE, XPLAT_PATH_DIRECTORY } xplat_path_type;
typedef struct xplat_path_info {
    xplat_path_type type;
    uint64_t size;                               /* bytes, files only */
    int64_t create_ns, modify_ns, access_ns;     /* like xplat_utc_ns */
} xplat_path_info;
/* 1 and fills *out if the path exists; 0 (with out->type = XPLAT_PATH_NONE) if it does not. */
int xplat_stat(const char* path, xplat_path_info* out);

/* Called once per entry (not "." or ".."); return 1 to continue, 0 to stop. */
typedef int (*xplat_dir_fn)(void* user, const char* name);
int xplat_list_dir(const char* path, xplat_dir_fn fn, void* user);
/* Creates the directory and any missing parents. Succeeds if it already exists. */
int xplat_mkdir(const char* path);
/* Removes a file or an empty directory. */
int xplat_remove(const char* path);
/* Renames a file or directory, replacing an existing file at `to`. */
int xplat_rename(const char* from, const char* to);
/* Writes to `out` the path with each component in the case it has on disk, so that a name looked up without
 * regard to case (like FATX does) also works on case-sensitive host file systems (per-OS). 0 if it does not
 * fit in out_size bytes. */
int xplat_resolve_case(const char* path, char* out, size_t out_size);

/* ---- Virtual memory (per-OS: SDL3 has no virtual-memory API) ---------------------------------------- */

enum { XPLAT_VM_NOACCESS = 0, XPLAT_VM_READ = 1, XPLAT_VM_WRITE = 2, XPLAT_VM_EXEC = 4 };
enum { XPLAT_VM_FREE, XPLAT_VM_RESERVED, XPLAT_VM_COMMITTED };

/* Reserves `size` bytes of address space, inaccessible until committed. With a non-NULL address the reservation
 * must start exactly there. With below_2gb set, the whole range is below 0x80000000. NULL on failure. */
void* xplat_vm_reserve(void* address, size_t size, int below_2gb);
/* Commits pages inside a reservation; committed memory reads as zero until written. */
int xplat_vm_commit(void* address, size_t size, int prot);
int xplat_vm_decommit(void* address, size_t size);
/* Releases a whole reservation; `address` must be what xplat_vm_reserve returned. */
int xplat_vm_release(void* address);
/* Changes the protection of committed pages; *old_prot (if not NULL) receives the previous protection. */
int xplat_vm_protect(void* address, size_t size, int prot, int* old_prot);

typedef struct xplat_vm_region {
    void* base;              /* start of the run of pages with the same state and protection */
    void* allocation_base;   /* start of the reservation (NULL for free memory) */
    size_t size;             /* bytes in the run */
    int state;               /* XPLAT_VM_FREE / _RESERVED / _COMMITTED */
    int prot;                /* XPLAT_VM_* bits of committed pages, 0 otherwise */
    int allocation_prot;     /* protection the reservation was made with */
} xplat_vm_region;
int xplat_vm_query(const void* address, xplat_vm_region* out);
size_t xplat_vm_page_size(void);
/* Reservations start at multiples of this. */
size_t xplat_vm_granularity(void);

#ifdef __cplusplus
}
#endif

#endif /* XPLAT_XPLAT_H */
```

- [ ] **Step 5: Write the SDL3 backend**

`libs/xplat/src/sdl/file_internal.h`:

```cpp
#pragma once
// The definition of xplat_file, shared by the SDL3 file backend and the per-OS functions that need the stream
// (src/win32/file_size.cpp).
#include <SDL3/SDL.h>

struct xplat_file {
    SDL_IOStream* io = nullptr;
};
```

`libs/xplat/src/sdl/thread.cpp`:

```cpp
// xplat threads on SDL3 (spec M2 §6).
#include <SDL3/SDL.h>

#include "xplat/xplat.h"

// Wraps SDL's handle so the C API does not expose SDL types.
struct xplat_thread {
    SDL_Thread* sdl = nullptr;
};

extern "C" xplat_thread* xplat_thread_create(xplat_thread_fn fn, void* arg, size_t stack_size, const char* name) {
    SDL_PropertiesID props = SDL_CreateProperties();
    if (!props) return nullptr;
    // xplat_thread_fn and SDL_ThreadFunction are both int (*)(void*) with the default calling convention.
    SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, reinterpret_cast<void*>(fn));
    SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_USERDATA_POINTER, arg);
    SDL_SetStringProperty(props, SDL_PROP_THREAD_CREATE_NAME_STRING, name ? name : "xplat");
    if (stack_size != 0) SDL_SetNumberProperty(props, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, Sint64(stack_size));
    SDL_Thread* t = SDL_CreateThreadWithProperties(props);
    SDL_DestroyProperties(props);
    if (!t) return nullptr;
    return new xplat_thread{t};
}

extern "C" int xplat_thread_join(xplat_thread* thread) {
    int status = 0;
    SDL_WaitThread(thread->sdl, &status);
    delete thread;
    return status;
}

extern "C" void xplat_thread_detach(xplat_thread* thread) {
    SDL_DetachThread(thread->sdl);
    delete thread;
}

extern "C" uint64_t xplat_thread_current_id(void) {
    return SDL_GetCurrentThreadID();
}

extern "C" int xplat_thread_set_priority(xplat_priority priority) {
    SDL_ThreadPriority p = SDL_THREAD_PRIORITY_NORMAL;
    switch (priority) {
        case XPLAT_PRIORITY_LOW: p = SDL_THREAD_PRIORITY_LOW; break;
        case XPLAT_PRIORITY_NORMAL: p = SDL_THREAD_PRIORITY_NORMAL; break;
        case XPLAT_PRIORITY_HIGH: p = SDL_THREAD_PRIORITY_HIGH; break;
        case XPLAT_PRIORITY_TIME_CRITICAL: p = SDL_THREAD_PRIORITY_TIME_CRITICAL; break;
    }
    return SDL_SetCurrentThreadPriority(p) ? 1 : 0;
}

extern "C" void xplat_sleep_ns(uint64_t ns) {
    // SDL_DelayPrecise busy-waits the last stretch, so short Xbox delays (KeDelayExecutionThread) stay accurate.
    SDL_DelayPrecise(ns);
}

extern "C" void xplat_yield(void) {
    // A zero-length delay gives up the rest of the time slice.
    SDL_DelayNS(0);
}
```

`libs/xplat/src/sdl/sync.cpp`:

```cpp
// xplat mutexes and condition variables on SDL3 (spec M2 §6). The opaque xplat types are SDL's own objects
// under another name: they are only ever converted back here, never dereferenced as xplat types.
#include <SDL3/SDL.h>

#include <cstdint>

#include "xplat/xplat.h"

namespace {
SDL_Mutex* sdl(xplat_mutex* m) { return reinterpret_cast<SDL_Mutex*>(m); }
SDL_Condition* sdl(xplat_cond* c) { return reinterpret_cast<SDL_Condition*>(c); }
}  // namespace

// SDL3 mutexes are recursive, which is what xplat.h promises.
extern "C" xplat_mutex* xplat_mutex_create(void) { return reinterpret_cast<xplat_mutex*>(SDL_CreateMutex()); }
extern "C" void xplat_mutex_lock(xplat_mutex* m) { SDL_LockMutex(sdl(m)); }
extern "C" int xplat_mutex_try_lock(xplat_mutex* m) { return SDL_TryLockMutex(sdl(m)) ? 1 : 0; }
extern "C" void xplat_mutex_unlock(xplat_mutex* m) { SDL_UnlockMutex(sdl(m)); }
extern "C" void xplat_mutex_destroy(xplat_mutex* m) { SDL_DestroyMutex(sdl(m)); }

extern "C" xplat_cond* xplat_cond_create(void) { return reinterpret_cast<xplat_cond*>(SDL_CreateCondition()); }
extern "C" void xplat_cond_wait(xplat_cond* c, xplat_mutex* m) { SDL_WaitCondition(sdl(c), sdl(m)); }

extern "C" int xplat_cond_wait_timeout_ns(xplat_cond* c, xplat_mutex* m, uint64_t ns) {
    // SDL's public API takes whole milliseconds; round up so a wait never ends early.
    uint64_t ms = (ns + 999'999) / 1'000'000;
    if (ms > INT32_MAX) ms = INT32_MAX;
    return SDL_WaitConditionTimeout(sdl(c), sdl(m), Sint32(ms)) ? 1 : 0;
}

extern "C" void xplat_cond_signal(xplat_cond* c) { SDL_SignalCondition(sdl(c)); }
extern "C" void xplat_cond_broadcast(xplat_cond* c) { SDL_BroadcastCondition(sdl(c)); }
extern "C" void xplat_cond_destroy(xplat_cond* c) { SDL_DestroyCondition(sdl(c)); }
```

`libs/xplat/src/sdl/time.cpp`:

```cpp
// xplat time on SDL3 (spec M2 §6).
#include <SDL3/SDL.h>

#include "xplat/xplat.h"

extern "C" uint64_t xplat_monotonic_ns(void) {
    return SDL_GetTicksNS();
}

extern "C" int64_t xplat_utc_ns(void) {
    SDL_Time now = 0;   // nanoseconds since 1970-01-01 UTC
    SDL_GetCurrentTime(&now);
    return now;
}
```

`libs/xplat/src/sdl/file.cpp`:

```cpp
// xplat files on SDL3 (spec M2 §6). SDL streams have one position, so the positional calls seek first; seeking
// also discards SDL's read-ahead buffer, which src/win32/file_size.cpp relies on.
#include <SDL3/SDL.h>

#include "sdl/file_internal.h"
#include "xplat/xplat.h"

extern "C" xplat_file* xplat_file_open(const char* path, xplat_open_mode mode) {
    const char* sdl_mode = "rb";
    if (mode == XPLAT_OPEN_READ_WRITE) sdl_mode = "r+b";
    if (mode == XPLAT_CREATE_READ_WRITE) sdl_mode = "w+b";
    SDL_IOStream* io = SDL_IOFromFile(path, sdl_mode);
    if (!io) return nullptr;
    return new xplat_file{io};
}

extern "C" int64_t xplat_file_read_at(xplat_file* f, uint64_t offset, void* buffer, size_t length) {
    if (SDL_SeekIO(f->io, Sint64(offset), SDL_IO_SEEK_SET) < 0) return -1;
    const size_t n = SDL_ReadIO(f->io, buffer, length);
    // A short read is either the end of the file (fine) or an error; only the stream status tells them apart.
    if (n < length && SDL_GetIOStatus(f->io) == SDL_IO_STATUS_ERROR) return -1;
    return int64_t(n);
}

extern "C" int64_t xplat_file_write_at(xplat_file* f, uint64_t offset, const void* buffer, size_t length) {
    if (SDL_SeekIO(f->io, Sint64(offset), SDL_IO_SEEK_SET) < 0) return -1;
    const size_t n = SDL_WriteIO(f->io, buffer, length);
    return n == length ? int64_t(n) : -1;
}

extern "C" int64_t xplat_file_size(xplat_file* f) {
    return SDL_GetIOSize(f->io);
}

extern "C" int xplat_file_flush(xplat_file* f) {
    return SDL_FlushIO(f->io) ? 1 : 0;
}

extern "C" void xplat_file_close(xplat_file* f) {
    SDL_CloseIO(f->io);
    delete f;
}

extern "C" int xplat_stat(const char* path, xplat_path_info* out) {
    *out = xplat_path_info{};
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path, &info) || info.type == SDL_PATHTYPE_NONE) {
        out->type = XPLAT_PATH_NONE;
        return 0;
    }
    out->type = info.type == SDL_PATHTYPE_DIRECTORY ? XPLAT_PATH_DIRECTORY : XPLAT_PATH_FILE;
    out->size = info.size;
    out->create_ns = info.create_time;
    out->modify_ns = info.modify_time;
    out->access_ns = info.access_time;
    return 1;
}

namespace {
struct ListContext {
    xplat_dir_fn fn;
    void* user;
};

SDL_EnumerationResult SDLCALL on_entry(void* userdata, const char* /*dirname*/, const char* fname) {
    auto* ctx = static_cast<ListContext*>(userdata);
    return ctx->fn(ctx->user, fname) ? SDL_ENUM_CONTINUE : SDL_ENUM_SUCCESS;
}
}  // namespace

extern "C" int xplat_list_dir(const char* path, xplat_dir_fn fn, void* user) {
    ListContext ctx{fn, user};
    return SDL_EnumerateDirectory(path, &on_entry, &ctx) ? 1 : 0;
}

extern "C" int xplat_mkdir(const char* path) {
    return SDL_CreateDirectory(path) ? 1 : 0;   // also creates missing parents
}

extern "C" int xplat_remove(const char* path) {
    return SDL_RemovePath(path) ? 1 : 0;   // fails on a non-empty directory
}

extern "C" int xplat_rename(const char* from, const char* to) {
    return SDL_RenamePath(from, to) ? 1 : 0;   // replaces an existing file at `to`
}
```

- [ ] **Step 6: Write the Windows per-OS files**

`libs/xplat/src/win32/thread_exit.cpp`:

```cpp
// Why this is per-OS: SDL3 can only end a thread by returning from its thread function. The Xbox kernel's
// PsTerminateSystemThread must end the calling thread from deep inside guest code that never returns (XAPI's
// thread startup at 0x00147EBB calls it directly; spec M2 §4.3), so Windows' ExitThread is used. The thread was
// detached first (xplat.h requires it); SDL's small per-thread record is then never freed, which is acceptable
// for the handful of threads a game creates.
#include <windows.h>

#include "xplat/xplat.h"

extern "C" void xplat_thread_exit(int code) {
    ExitThread(DWORD(code));
}
```

`libs/xplat/src/win32/file_size.cpp`:

```cpp
// Why this is per-OS: SDL3 has no call that changes a file's length, and no notion of name case. Windows file
// systems look names up without regard to case, so xplat_resolve_case only has to copy the path here.
#include <windows.h>

#include <cstring>

#include "sdl/file_internal.h"
#include "xplat/xplat.h"

extern "C" int xplat_file_set_size(xplat_file* f, uint64_t size) {
    // SDL keeps the Win32 handle of the stream as a property.
    HANDLE h = static_cast<HANDLE>(
        SDL_GetPointerProperty(SDL_GetIOProperties(f->io), SDL_PROP_IOSTREAM_WINDOWS_HANDLE_POINTER, nullptr));
    if (!h) return 0;
    // SDL buffers reads ahead, but every xplat read and write seeks first, which empties that buffer, so changing
    // the length underneath the stream is safe.
    LARGE_INTEGER position;
    position.QuadPart = LONGLONG(size);
    if (!SetFilePointerEx(h, position, nullptr, FILE_BEGIN)) return 0;
    return SetEndOfFile(h) ? 1 : 0;
}

extern "C" int xplat_resolve_case(const char* path, char* out, size_t out_size) {
    const size_t n = std::strlen(path);
    if (n + 1 > out_size) return 0;
    std::memcpy(out, path, n + 1);
    return 1;
}
```

`libs/xplat/src/win32/vm.cpp`:

```cpp
// Why this is per-OS: SDL3 has no virtual-memory API. This maps xplat_vm_* onto VirtualAlloc and friends.
#include <windows.h>

#include "xplat/xplat.h"

namespace {

// The highest address below_2gb reservations may reach (spec M2 §4.4: guest-visible memory stays below 2 GB).
constexpr uintptr_t k2GB = 0x80000000u;

DWORD to_win32(int prot) {
    const bool r = prot & XPLAT_VM_READ, w = prot & XPLAT_VM_WRITE, x = prot & XPLAT_VM_EXEC;
    // Windows has no write-only pages, so write implies read.
    if (x) return w ? PAGE_EXECUTE_READWRITE : (r ? PAGE_EXECUTE_READ : PAGE_EXECUTE);
    if (w) return PAGE_READWRITE;
    if (r) return PAGE_READONLY;
    return PAGE_NOACCESS;
}

int from_win32(DWORD p) {
    switch (p & 0xFF) {   // the low byte is the access; higher bits are modifiers like PAGE_GUARD
        case PAGE_READONLY: return XPLAT_VM_READ;
        case PAGE_READWRITE:
        case PAGE_WRITECOPY: return XPLAT_VM_READ | XPLAT_VM_WRITE;
        case PAGE_EXECUTE: return XPLAT_VM_EXEC;
        case PAGE_EXECUTE_READ: return XPLAT_VM_READ | XPLAT_VM_EXEC;
        case PAGE_EXECUTE_READWRITE:
        case PAGE_EXECUTE_WRITECOPY: return XPLAT_VM_READ | XPLAT_VM_WRITE | XPLAT_VM_EXEC;
        default: return XPLAT_VM_NOACCESS;
    }
}

SYSTEM_INFO system_info() {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return si;
}

uintptr_t align_up(uintptr_t v, uintptr_t a) {
    return (v + a - 1) / a * a;
}

// Walks the address space from the bottom and reserves the first free gap below 2 GB that fits. Another
// thread can take a gap between VirtualQuery and VirtualAlloc, so a failed reservation just moves on.
void* reserve_below_2gb(size_t size) {
    const SYSTEM_INFO si = system_info();
    const uintptr_t granularity = si.dwAllocationGranularity;
    uintptr_t p = uintptr_t(si.lpMinimumApplicationAddress);
    while (p < k2GB && size <= k2GB - p) {
        MEMORY_BASIC_INFORMATION mbi;
        if (VirtualQuery(reinterpret_cast<void*>(p), &mbi, sizeof mbi) == 0) break;
        const uintptr_t region_end = uintptr_t(mbi.BaseAddress) + mbi.RegionSize;
        if (mbi.State == MEM_FREE) {
            const uintptr_t start = align_up(p, granularity);
            if (start + size <= region_end && start + size <= k2GB) {
                void* r = VirtualAlloc(reinterpret_cast<void*>(start), size, MEM_RESERVE, PAGE_NOACCESS);
                if (r) return r;
            }
        }
        p = region_end;
    }
    return nullptr;
}

}  // namespace

extern "C" void* xplat_vm_reserve(void* address, size_t size, int below_2gb) {
    if (address) {
        if (below_2gb && (uintptr_t(address) >= k2GB || size > k2GB - uintptr_t(address))) return nullptr;
        return VirtualAlloc(address, size, MEM_RESERVE, PAGE_NOACCESS);
    }
    if (below_2gb) return reserve_below_2gb(size);
    return VirtualAlloc(nullptr, size, MEM_RESERVE, PAGE_NOACCESS);
}

extern "C" int xplat_vm_commit(void* address, size_t size, int prot) {
    return VirtualAlloc(address, size, MEM_COMMIT, to_win32(prot)) ? 1 : 0;
}

extern "C" int xplat_vm_decommit(void* address, size_t size) {
    return VirtualFree(address, size, MEM_DECOMMIT) ? 1 : 0;
}

extern "C" int xplat_vm_release(void* address) {
    return VirtualFree(address, 0, MEM_RELEASE) ? 1 : 0;
}

extern "C" int xplat_vm_protect(void* address, size_t size, int prot, int* old_prot) {
    DWORD old = 0;
    if (!VirtualProtect(address, size, to_win32(prot), &old)) return 0;
    if (old_prot) *old_prot = from_win32(old);
    return 1;
}

extern "C" int xplat_vm_query(const void* address, xplat_vm_region* out) {
    MEMORY_BASIC_INFORMATION mbi;
    if (VirtualQuery(address, &mbi, sizeof mbi) == 0) return 0;
    out->base = mbi.BaseAddress;
    out->allocation_base = mbi.State == MEM_FREE ? nullptr : mbi.AllocationBase;
    out->size = mbi.RegionSize;
    out->state = mbi.State == MEM_COMMIT ? XPLAT_VM_COMMITTED : mbi.State == MEM_RESERVE ? XPLAT_VM_RESERVED : XPLAT_VM_FREE;
    out->prot = mbi.State == MEM_COMMIT ? from_win32(mbi.Protect) : XPLAT_VM_NOACCESS;
    out->allocation_prot = mbi.State == MEM_FREE ? XPLAT_VM_NOACCESS : from_win32(mbi.AllocationProtect);
    return 1;
}

extern "C" size_t xplat_vm_page_size(void) {
    return system_info().dwPageSize;
}

extern "C" size_t xplat_vm_granularity(void) {
    return system_info().dwAllocationGranularity;
}
```

- [ ] **Step 7: Wire up CMake**

`libs/xplat/CMakeLists.txt`:

```cmake
# Platform layer (spec M2 §6): a C API over SDL3, plus per-OS files for what SDL3 cannot do.
add_library(xplat STATIC
  src/sdl/thread.cpp
  src/sdl/sync.cpp
  src/sdl/time.cpp
  src/sdl/file.cpp)
if(WIN32)
  target_sources(xplat PRIVATE
    src/win32/thread_exit.cpp
    src/win32/file_size.cpp
    src/win32/vm.cpp)
endif()
target_include_directories(xplat PUBLIC include PRIVATE src)
target_compile_features(xplat PUBLIC cxx_std_17)
target_link_libraries(xplat PRIVATE SDL3::SDL3-static)
```

In the root `CMakeLists.txt`, insert this block **after** the `set(CMAKE_MSVC_RUNTIME_LIBRARY ...)` line and **before** `add_compile_options(...)`:

```cmake
# SDL3 (external/SDL, pinned at tag release-3.4.16; spec M2 §6). It is added before the project-wide warning
# options below on purpose: a subdirectory inherits the directory's compile options as they are when it is
# added, so SDL's own sources keep SDL's warning level instead of our /W4. It is added after
# CMAKE_MSVC_RUNTIME_LIBRARY so it uses the same static CRT as everything else. Only the static library is built.
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(external/SDL EXCLUDE_FROM_ALL SYSTEM)
```

`SYSTEM` makes SDL's headers system headers for our targets, so `/external:W0` keeps their warnings out of our build.

- [ ] **Step 8: Build and run the tests**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```
Expected: all tests pass, including the 8 new `xplat` cases. The build output has no warnings: no SDL warnings, and no `LNK4098` (mixed CRT) linker warning. If SDL emits warnings at its own level, add `SDL_WERROR OFF` and look for the specific cause; do not lower our `/W4`. Then, in a separate PowerShell call:

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug
```
Expected: builds and passes on x64 too.

- [ ] **Step 9: Update the docs**

`README.md`, Requirements list: replace the line
```
- **Git**. The repo uses a submodule (doctest).
```
with
```
- **Git**. The repo uses submodules (doctest and SDL3), so clone with `--recurse-submodules`, or run `git submodule update --init` after cloning.
```
In the Repository layout table, change the `libs/` row to:
```
| `libs/` | Platform-agnostic libraries: `xplat` (platform layer over SDL3), `xkrnl` (the Xbox kernel) |
```

`AGENTS.md`, Repository layout block: change the `external/` line to:
```
external/    pinned git submodules (doctest, SDL3 at release-3.4.16)
```
and the `libs/` line to:
```
libs/        platform-agnostic libraries (C++17): xplat (platform layer, SDL3 + per-OS files), xkrnl (kernel), later xapi, xd3d8, rhi, xdsound, xgraphics
```

Spec (ruling R1), in `docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md`:
- In M2-D5, replace `virtual memory, setting a file's size, precise sleeps.` with `virtual memory, setting a file's size, ending a thread from inside code that never returns. (Precise sleeps turned out to be covered by SDL3's SDL_DelayPrecise.)`.
- In the §6 table:
  - Threads row: replace ``xplat_thread_create(fn, arg, stack_size)``, `_join`, `_current_id`, `_set_priority`` with ``xplat_thread_create(fn, arg, stack_size, name)``, `_join`, `_detach`, `_current_id`, `_set_priority`, `_exit``, and its backend cell `SDL3` with `SDL3; `_exit` per-OS`.
  - Virtual memory row: replace ``xplat_vm_reserve(size, below_2gb)`` with ``xplat_vm_reserve(address, size, below_2gb)``, and add `, `_page_size`, `_granularity`` after `_query`.

- [ ] **Step 10: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add .gitmodules external/SDL CMakeLists.txt libs/xplat tests/CMakeLists.txt tests/xplat README.md AGENTS.md docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md
git -c user.email="jaylon@kobo.io" commit -m "Add SDL3 (release-3.4.16) and the xplat platform layer

xplat is a C API over SDL3 with Win32 files for virtual memory, file length
and thread exit. Spec M2-D5/§6 amended: vm_reserve takes an address,
thread_detach/thread_exit added, precise sleeps come from SDL3.

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---

## Task 2: Kernel object, low-address pool, thread contexts and the process-exit signal

Spec: M2 §3.1 (lifetime and exit), §4.3 step 1 (TLS layout), §4.4 (low-address pool). Ruling R2.

The fake KPCR/KTHREAD code moves from `host/runtime/xthread.*` into `xkrnl`, with the Xbox TLS layout the spec now describes, so the separate `slots[]` array goes away. The host keeps only the hook that installs a KPCR for the rewritten `fs:` stubs (`host/runtime/fs_tls.*`). `boot()` no longer waits for the entry thread; it waits for the kernel's exit signal. At the end of this task behavior is unchanged: the first trap is still `CreateThread`.

**Files:**
- Create: `libs/xkrnl/include/xkrnl/callconv.h`, `libs/xkrnl/include/xkrnl/kpcr.h`, `libs/xkrnl/include/xkrnl/kernel.h`, `libs/xkrnl/src/kernel_state.h`, `libs/xkrnl/src/kernel.cpp`, `libs/xkrnl/src/low_pool.h`, `libs/xkrnl/src/low_pool.cpp`, `libs/xkrnl/src/thread_context.h`, `libs/xkrnl/src/thread_context.cpp`, `tests/xkrnl/test_low_pool.cpp`, `tests/xkrnl/test_thread_context.cpp`, `tests/xkrnl/test_kernel_lifetime.cpp`, `tests/host/test_kernel_fs.cpp`
- Modify: `libs/xkrnl/CMakeLists.txt`, `host/CMakeLists.txt`, `host/runtime/host_runtime.h`, `host/runtime/host_runtime.cpp`, `host/boot.cpp`, `tests/CMakeLists.txt`, `docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md`
- Delete: `host/runtime/xthread.h`, `host/runtime/xthread.cpp`, `tests/host/test_xthread.cpp`

**Interfaces:**
- Consumes: `xplat` (Task 1); `host::runtime::set_current_fake_kpcr(void*)` and `fake_kpcr_tls_slot()` (M1, `host/runtime/fs_tls.h`).
- Produces:
  - `xkrnl/callconv.h`: `XBOXAPI`, `XFASTCALL`, `XCDECL`.
  - `xkrnl/kpcr.h`: `xkrnl::kpcr_off::{StackBase, StackLimit, Self, SelfPcr, Prcb, Irql, PrcbData, CurrentThread}`, `xkrnl::kthread_off::{TlsData, UniqueThread}`, `kKpcrSize`, `kKthreadSize`.
  - `xkrnl/kernel.h`:
    - types: `LogLevel`, `HostHooks{install_kpcr, log}`, `TlsTemplate{raw, zero_fill}`, `Config{data_dir, userdata_dir, tls}`, `ExitReason{AllThreadsExited, ReturnToFirmware, Shutdown}`, `EntryPoint`;
    - `describe(ExitReason)`;
    - `class Kernel` with `make_current()`, `start_entry_thread(EntryPoint, uint32_t, std::string&)`, `wait_for_exit()`.
  - Internal (`libs/xkrnl/src/`):
    - `detail::KernelState{generation, config, hooks, pool, exit, threads}`, `detail::ExitSignal`;
    - `detail::state()`, `detail::state_or_null()`, `detail::log(LogLevel, const char* fmt, ...)`;
    - `detail::LowPool{alloc, free, size_of, contains, bytes_in_use}`;
    - `detail::ThreadContext`, `detail::ThreadManager{create, destroy}`;
    - `detail::init_kpcr`, `detail::init_tls_like_xapi`, `detail::xapi_tls_size`;
    - `detail::bind_current_thread`, `detail::unbind_current_thread`, `detail::current_thread_or_null`, `detail::kMinStack`.
  - Host: `HostRuntime::create_kernel(xkrnl::Config, xkrnl::HostHooks)`, `HostRuntime::kernel()`.

- [ ] **Step 1: Write the failing tests**

`tests/xkrnl/test_low_pool.cpp`:

```cpp
#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <cstring>

#include "low_pool.h"

using xkrnl::detail::LowPool;

TEST_CASE("LowPool hands out zeroed, 16-byte aligned blocks below 2 GB") {
    LowPool pool(1 << 20);
    auto* a = static_cast<uint8_t*>(pool.alloc(10));
    REQUIRE(a != nullptr);
    CHECK(uintptr_t(a) % 16 == 0);
    CHECK(uintptr_t(a) + 10 <= 0x80000000u);
    CHECK(std::all_of(a, a + 10, [](uint8_t b) { return b == 0; }));
    CHECK(pool.size_of(a) == 10);
    CHECK(pool.contains(a));
    CHECK(pool.bytes_in_use() == 16);   // 10 rounded up to the 16-byte alignment

    std::memset(a, 0xFF, 10);
    pool.free(a);
    CHECK(pool.bytes_in_use() == 0);
    auto* b = static_cast<uint8_t*>(pool.alloc(10));
    CHECK(b == a);       // first fit reuses the freed block
    CHECK(b[0] == 0);    // and zeroes it again
    CHECK(pool.alloc(0) == nullptr);
    pool.free(nullptr);  // ignored
}

TEST_CASE("LowPool merges freed neighbours and reports exhaustion") {
    LowPool pool(1 << 16);   // rounded up to the allocation granularity (64 KB on Windows)
    void* a = pool.alloc(1000);
    void* b = pool.alloc(1000);
    void* c = pool.alloc(1000);
    REQUIRE(a != nullptr);
    REQUIRE(b != nullptr);
    REQUIRE(c != nullptr);
    pool.free(a);
    pool.free(b);
    // a and b are 1008 bytes each after rounding; merged, the 2016-byte block at a fits 2000 bytes.
    CHECK(pool.alloc(2000) == a);
    CHECK(pool.alloc(1 << 20) == nullptr);
    CHECK(pool.size_of(c) == 1000);
    CHECK(pool.size_of(static_cast<uint8_t*>(c) + 16) == 0);   // not the start of a block
    CHECK_FALSE(pool.contains(&pool));
}
```

`tests/xkrnl/test_thread_context.cpp`:

```cpp
#include <doctest/doctest.h>
#include <xkrnl/kernel.h>
#include <xkrnl/kpcr.h>

#include <algorithm>
#include <cstring>

#include "kernel_state.h"
#include "thread_context.h"

using namespace xkrnl;
using namespace xkrnl::detail;

namespace {
uint32_t rd(const uint8_t* base, uint32_t off) {
    uint32_t v = 0;
    std::memcpy(&v, base + off, 4);
    return v;
}
uint32_t addr32(const void* p) {
    return uint32_t(reinterpret_cast<uintptr_t>(p));
}
}  // namespace

TEST_CASE("xapi_tls_size follows the XBE entry's formula (0x00148023)") {
    TlsTemplate jsrf;
    jsrf.zero_fill = 0x0C;                     // JSRF: no initialized data, 12 bytes of zero fill (spec §4)
    CHECK(xapi_tls_size(jsrf) == 0x14);        // so _tls_index = 0x14 / -4 = -5
    const uint8_t raw[17] = {};
    CHECK(xapi_tls_size(TlsTemplate{raw, 0}) == 36);   // align16(17) = 32, plus the 4-byte pointer slot
}

TEST_CASE("init_kpcr and init_tls_like_xapi lay out an Xbox thread") {
    Kernel kernel(Config{}, HostHooks{});
    kernel.make_current();
    KernelState& k = state();
    const uint8_t raw[4] = {0xDE, 0xAD, 0xBE, 0xEF};
    const TlsTemplate tls{raw, 0x0C};
    ThreadContext* t = k.threads.create(xapi_tls_size(tls));   // 0x14 bytes
    REQUIRE(t != nullptr);
    init_tls_like_xapi(*t, tls);

    CHECK(rd(t->kpcr, kpcr_off::StackBase) == addr32(t->tls_data) + 0x14);
    CHECK(rd(t->kpcr, kpcr_off::Self) == addr32(t->kpcr));
    CHECK(rd(t->kpcr, kpcr_off::SelfPcr) == addr32(t->kpcr));
    CHECK(rd(t->kpcr, kpcr_off::Prcb) == addr32(t->kpcr + kpcr_off::PrcbData));
    CHECK(t->kpcr[kpcr_off::Irql] == 0);
    CHECK(rd(t->kpcr, kpcr_off::CurrentThread) == addr32(t->kthread));
    CHECK(rd(t->kthread, kthread_off::TlsData) == addr32(t->tls_data));
    CHECK(rd(t->kthread, kthread_off::UniqueThread) == t->unique_id);
    CHECK(t->unique_id != 0);
    CHECK(t->unique_id % 4 == 0);

    // [StackBase + _tls_index*4] (index -5) is the first dword, which points at the template copy right after it.
    CHECK(rd(t->tls_data, 0) == addr32(t->tls_data + 4));
    CHECK(std::memcmp(t->tls_data + 4, raw, 4) == 0);
    CHECK(std::all_of(t->tls_data + 8, t->tls_data + 0x14, [](uint8_t b) { return b == 0; }));
    CHECK((reinterpret_cast<uintptr_t>(t->tls_data) + 4) % 16 == 0);
    CHECK(reinterpret_cast<uintptr_t>(t->kpcr) < 0x80000000u);

    ThreadContext* u = k.threads.create(0x14);
    REQUIRE(u != nullptr);
    CHECK(u->unique_id != t->unique_id);
    k.threads.destroy(u);
    k.threads.destroy(t);
}
```

`tests/xkrnl/test_kernel_lifetime.cpp`:

```cpp
#include <doctest/doctest.h>
#include <xkrnl/kernel.h>
#include <xkrnl/kpcr.h>

#include <atomic>
#include <cstring>
#include <string>

using namespace xkrnl;

namespace {

uint32_t rd(const uint8_t* base, uint32_t off) {
    uint32_t v = 0;
    std::memcpy(&v, base + off, 4);
    return v;
}

// The install hook remembers each thread's KPCR, standing in for the host's TLS slot.
thread_local uint8_t* t_installed_kpcr = nullptr;
void remember_kpcr(void* kpcr) {
    t_installed_kpcr = static_cast<uint8_t*>(kpcr);
}

// The entry function checks the layout on its own thread; its context is gone once it returns.
std::atomic<bool> g_entry_ran{false};
std::atomic<bool> g_layout_ok{false};

void XCDECL entry() {
    g_entry_ran = true;
    const uint8_t* kpcr = t_installed_kpcr;
    if (!kpcr) return;
    const auto* kthread = reinterpret_cast<const uint8_t*>(uintptr_t(rd(kpcr, kpcr_off::CurrentThread)));
    const uint32_t tls_data = rd(kthread, kthread_off::TlsData);
    const auto* tls = reinterpret_cast<const uint8_t*>(uintptr_t(tls_data));
    const uint8_t expected_template[4] = {1, 2, 3, 4};
    g_layout_ok = rd(kpcr, kpcr_off::StackBase) == tls_data + 0x14 &&   // align16(4 + 12) + 4
                  rd(tls, 0) == tls_data + 4 && std::memcmp(tls + 4, expected_template, 4) == 0;
}

}  // namespace

TEST_CASE("Kernel runs the XBE entry on an Xbox thread and reports when every guest thread has exited") {
    static const uint8_t raw[4] = {1, 2, 3, 4};
    Config config;
    config.tls = TlsTemplate{raw, 0x0C};
    Kernel kernel(config, HostHooks{&remember_kpcr, nullptr});
    kernel.make_current();
    std::string err;
    REQUIRE_MESSAGE(kernel.start_entry_thread(&entry, 0x10000, err), err);
    CHECK(kernel.wait_for_exit() == ExitReason::AllThreadsExited);
    CHECK(g_entry_ran);
    CHECK(g_layout_ok);
    CHECK(std::string(describe(ExitReason::AllThreadsExited)) == "every guest thread exited");
}
```

`tests/host/test_kernel_fs.cpp`:

```cpp
#include <doctest/doctest.h>
#include <xkrnl/kernel.h>

#include <atomic>
#include <cstring>
#include <string>

#include "patch/exec_arena.h"
#include "patch/fs_rewrite.h"
#include "runtime/fs_tls.h"

namespace {

// Two guest-style snippets, rewritten at run time exactly like the XBE's fs: sites (spec §6.2 step 5):
//   data reader: mov eax, fs:[0x28] ; mov eax, [eax+0x28] ; ret   -> KTHREAD.TlsData (as the CRT at 0x17E3F8 reads it)
//   slot reader: mov ecx, fs:[0x04] ; mov eax, [ecx-0x14] ; ret   -> [StackBase + _tls_index*4] with index -5
uint8_t* g_data_reader = nullptr;
uint8_t* g_slot_reader = nullptr;
std::atomic<uint32_t> g_tls_data{0};
std::atomic<uint32_t> g_first_dword{0};

void XCDECL entry() {
    g_tls_data = reinterpret_cast<uint32_t(__cdecl*)()>(g_data_reader)();
    g_first_dword = reinterpret_cast<uint32_t(__cdecl*)()>(g_slot_reader)();
}

uint8_t* copy_code(host::patch::ExecArena& arena, const uint8_t* bytes, size_t n) {
    uint8_t* p = arena.alloc(n);
    std::memcpy(p, bytes, n);
    return p;
}

}  // namespace

TEST_CASE("rewritten fs: code on a kernel entry thread reads the Xbox TLS layout") {
    host::patch::ExecArena arena;
    std::string err;
    const uint8_t data_reader[] = {0x64, 0xA1, 0x28, 0, 0, 0, 0x8B, 0x40, 0x28, 0xC3};
    const uint8_t slot_reader[] = {0x64, 0x8B, 0x0D, 0x04, 0, 0, 0, 0x8B, 0x41, 0xEC, 0xC3};
    g_data_reader = copy_code(arena, data_reader, sizeof data_reader);
    g_slot_reader = copy_code(arena, slot_reader, sizeof slot_reader);
    REQUIRE(host::patch::rewrite_fs_site(g_data_reader, 6, arena, host::runtime::fake_kpcr_tls_slot(), err));
    REQUIRE(host::patch::rewrite_fs_site(g_slot_reader, 7, arena, host::runtime::fake_kpcr_tls_slot(), err));

    xkrnl::Config config;
    config.tls.zero_fill = 0x0C;   // JSRF's template (spec §4): a 0x14-byte TLS area, index -5
    xkrnl::Kernel kernel(config, xkrnl::HostHooks{&host::runtime::set_current_fake_kpcr, nullptr});
    kernel.make_current();
    REQUIRE_MESSAGE(kernel.start_entry_thread(&entry, 0x10000, err), err);
    CHECK(kernel.wait_for_exit() == xkrnl::ExitReason::AllThreadsExited);
    CHECK(g_tls_data != 0);
    CHECK(g_first_dword == g_tls_data + 4);
}
```

Delete `tests/host/test_xthread.cpp`. Its checks move into `test_thread_context.cpp` and `test_kernel_fs.cpp`. In `tests/CMakeLists.txt`:
- replace `target_sources(jsrf_tests PRIVATE host/test_xthread.cpp)` with `target_sources(jsrf_tests PRIVATE host/test_kernel_fs.cpp)`;
- after the xplat lines from Task 1, add:
```cmake
# Kernel tests may look at internal state (libs/xkrnl/src) to check what the guest would see.
target_sources(jsrf_tests PRIVATE xkrnl/test_low_pool.cpp xkrnl/test_thread_context.cpp xkrnl/test_kernel_lifetime.cpp)
target_include_directories(jsrf_tests PRIVATE ${CMAKE_SOURCE_DIR}/libs/xkrnl/src)
```

- [ ] **Step 2: Run the build to see it fail**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```
Expected: compile errors saying `low_pool.h`, `xkrnl/kernel.h` and `xkrnl/kpcr.h` are not found.

- [ ] **Step 3: Write the public headers**

`libs/xkrnl/include/xkrnl/callconv.h`:

```cpp
#pragma once
// Calling-convention keywords for functions the guest calls (spec M2 §3.3). On 32-bit x86 the Xbox ABI applies:
// kernel functions are __stdcall (NTAPI) unless libs/xkrnl/src/exports.cpp says otherwise. Other targets have a
// single calling convention, so the keywords expand to nothing there.
#if defined(_M_IX86)
#define XBOXAPI __stdcall
#define XFASTCALL __fastcall
#define XCDECL __cdecl
#else
#define XBOXAPI
#define XFASTCALL
#define XCDECL
#endif
```

`libs/xkrnl/include/xkrnl/kpcr.h`:

```cpp
#pragma once
// Field offsets of the per-thread structures Xbox code reads through fs: (spec §6.2 step 6, M2 §4.3). On the
// Xbox, fs: points at the KPCR; the host rewrites every "mov reg, fs:[off]" into a call that reads our copy.
#include <cstdint>

namespace xkrnl {

// The fake KPCR (XDK KPCR, which starts with an NT_TIB).
namespace kpcr_off {
constexpr uint32_t StackBase = 0x04;      // NT_TIB.StackBase: the CRT and XAPI index TLS pointers below it
constexpr uint32_t StackLimit = 0x08;     // NT_TIB.StackLimit (no fs:[0x08] site in symbols/fs_accesses.csv)
constexpr uint32_t Self = 0x18;           // NT_TIB.Self
constexpr uint32_t SelfPcr = 0x1C;        // KPCR.SelfPcr
constexpr uint32_t Prcb = 0x20;           // KPCR.Prcb: points at PrcbData below
constexpr uint32_t Irql = 0x24;           // byte; GetLastError (0x00146401) reads it before touching CurrentThread
constexpr uint32_t PrcbData = 0x28;       // KPCR.PrcbData, whose first field is CurrentThread
constexpr uint32_t CurrentThread = 0x28;  // PrcbData.CurrentThread: the running KTHREAD
}  // namespace kpcr_off

// The thread object body (XDK KTHREAD, followed by the ETHREAD fields XAPI reads).
namespace kthread_off {
// TLS area pointer. Read by XAPI's thread startup at 0x00147ECB (fs:[0x28], then [eax+0x28]) and by the CRT.
constexpr uint32_t TlsData = 0x28;
constexpr uint32_t UniqueThread = 0x12C;  // ETHREAD.UniqueThread, read by XAPI's thread-id helper at 0x00147FA7
}  // namespace kthread_off

// Both are zero-filled at these sizes, so fields we do not model read as 0 instead of garbage. For example the
// main thread's start (0x00147FB9) reads Prcb + 0x250 and skips its debugger TLS fix-up when that is 0.
constexpr uint32_t kKpcrSize = 0x1000;
constexpr uint32_t kKthreadSize = 0x1000;
static_assert(kpcr_off::PrcbData + 0x250 + 4 <= kKpcrSize, "the Prcb read at 0x00147FB9 must stay inside the KPCR");
static_assert(kthread_off::UniqueThread + 4 <= kKthreadSize, "UniqueThread must stay inside the KTHREAD");

}  // namespace xkrnl
```

`libs/xkrnl/include/xkrnl/kernel.h`:

```cpp
#pragma once
// The Xbox kernel (xboxkrnl.exe) reimplemented as a C++ object (spec M2 §4). This is the host-facing API; the
// functions the guest calls are declared in xkrnl/functions.h.
#include <cstdint>
#include <memory>
#include <span>
#include <string>

#include "xkrnl/callconv.h"

namespace xkrnl {

namespace detail {
struct KernelState;
}

enum class LogLevel : uint8_t { Info, Warn, Error };

// What only the host can do, handed to the kernel when it is created.
struct HostHooks {
    // Makes `kpcr` the calling thread's fake KPCR, so rewritten fs: instructions read it (the host keeps it in a
    // TLS slot, spec §6.2 step 5); nullptr clears it. May itself be null where no patched guest code runs (tests).
    void (*install_kpcr)(void* kpcr) = nullptr;
    // Receives every kernel log line, without a trailing newline. Null drops them.
    void (*log)(LogLevel level, const char* message) = nullptr;
};

// The XBE's TLS template (spec §4: TLS directory at 0x001E0C2C), which the entry thread's TLS is built from.
struct TlsTemplate {
    std::span<const uint8_t> raw;   // initialized TLS data; must outlive the kernel
    uint32_t zero_fill = 0;         // bytes of zeros that follow it
};

struct Config {
    std::string data_dir;       // host folder behind \Device\CdRom0 (the Xbox D: drive), UTF-8
    std::string userdata_dir;   // host folder holding the hard-disk partitions, UTF-8
    TlsTemplate tls;
};

// Why the guest stopped (spec M2 §3.1).
enum class ExitReason : uint8_t { AllThreadsExited, ReturnToFirmware, Shutdown };
const char* describe(ExitReason reason);

// The XBE entry point: a plain function that takes nothing and ends in RET (0x00148023, spec §4).
using EntryPoint = void(XCDECL*)();

class Kernel {
public:
    Kernel(Config config, HostHooks hooks);
    ~Kernel();
    Kernel(const Kernel&) = delete;
    Kernel& operator=(const Kernel&) = delete;

    // Makes this the kernel the guest-callable functions use. One kernel is current at a time; destroying the
    // current kernel leaves none current.
    void make_current();

    // Runs `entry` on a new Xbox thread. Its TLS is set up the way XAPI's thread startup (0x00147EBB) sets up the
    // threads XAPI creates (spec M2 §4.3), and its host stack is at least detail::kMinStack bytes.
    bool start_entry_thread(EntryPoint entry, uint32_t stack_size, std::string& err);

    // Blocks until every guest thread has exited or the guest asked to stop (spec M2 §3.1).
    ExitReason wait_for_exit();

private:
    std::unique_ptr<detail::KernelState> state_;
};

}  // namespace xkrnl
```

- [ ] **Step 4: Write the low-address pool**

`libs/xkrnl/src/low_pool.h`:

```cpp
#pragma once
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <utility>

namespace xkrnl::detail {

// Memory below 2 GB for everything the guest can hold a pointer to: fake KPCRs, TLS areas, kernel objects, data
// exports and pool allocations (spec M2 §4.4). Xbox code may treat addresses with the top bit set as kernel
// addresses, and the fake KPCR keeps pointers in 32-bit fields, so these must stay below 0x80000000.
//
// One region of `capacity` bytes is reserved and committed up front. Blocks are handed out first-fit from a free
// list kept outside the region, and merged with free neighbours when released. Every block is 16-byte aligned and
// zero-filled. Thread-safe.
class LowPool {
public:
    // Aborts the process if the region cannot be reserved: nothing works without it.
    explicit LowPool(size_t capacity);
    ~LowPool();
    LowPool(const LowPool&) = delete;
    LowPool& operator=(const LowPool&) = delete;

    void* alloc(size_t size);               // nullptr if size is 0 or no free block is big enough
    void free(void* p);                     // p must be a live block from alloc(); nullptr is ignored
    size_t size_of(const void* p) const;    // the size passed to alloc(), or 0 if p is not a live block's start
    bool contains(const void* p) const;     // p lies inside the pool's region
    size_t bytes_in_use() const;            // sum of live blocks, after rounding

private:
    static constexpr size_t kAlign = 16;

    uint8_t* base_ = nullptr;
    size_t capacity_ = 0;
    mutable std::mutex lock_;
    std::map<size_t, size_t> free_;                       // offset -> length; sorted, so neighbours are adjacent
    std::map<size_t, std::pair<size_t, size_t>> used_;    // offset -> (length, size the caller asked for)
    size_t in_use_ = 0;
};

}  // namespace xkrnl::detail
```

`libs/xkrnl/src/low_pool.cpp`:

```cpp
#include "low_pool.h"

#include <xplat/xplat.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace xkrnl::detail {
namespace {
size_t round_up(size_t v, size_t a) {
    return (v + a - 1) / a * a;
}
}  // namespace

LowPool::LowPool(size_t capacity) : capacity_(round_up(capacity, xplat_vm_granularity())) {
    base_ = static_cast<uint8_t*>(xplat_vm_reserve(nullptr, capacity_, 1));
    // Read, write and execute: the Xbox CPU has no no-execute bit, and ExAllocatePool memory comes from here.
    if (!base_ || !xplat_vm_commit(base_, capacity_, XPLAT_VM_READ | XPLAT_VM_WRITE | XPLAT_VM_EXEC)) {
        std::fprintf(stderr, "xkrnl: cannot reserve %zu bytes below 2 GB for the kernel pool\n", capacity_);
        std::abort();
    }
    free_[0] = capacity_;
}

LowPool::~LowPool() {
    if (base_) xplat_vm_release(base_);
}

void* LowPool::alloc(size_t size) {
    if (size == 0) return nullptr;
    const size_t length = round_up(size, kAlign);
    std::lock_guard<std::mutex> guard(lock_);
    for (auto it = free_.begin(); it != free_.end(); ++it) {
        if (it->second < length) continue;
        const size_t offset = it->first;
        const size_t available = it->second;
        free_.erase(it);
        if (available > length) free_[offset + length] = available - length;
        used_[offset] = {length, size};
        in_use_ += length;
        std::memset(base_ + offset, 0, length);
        return base_ + offset;
    }
    return nullptr;
}

void LowPool::free(void* p) {
    if (!p) return;
    std::lock_guard<std::mutex> guard(lock_);
    const auto* bytes = static_cast<const uint8_t*>(p);
    const auto block = contains(p) ? used_.find(size_t(bytes - base_)) : used_.end();
    if (block == used_.end()) {
        // Freeing something we did not hand out means kernel state is already corrupt; stop loudly.
        std::fprintf(stderr, "xkrnl: LowPool::free(%p): not a live block\n", p);
        std::abort();
    }
    size_t start = block->first;
    size_t length = block->second.first;
    in_use_ -= length;
    used_.erase(block);
    // Merge with the free block right after this one...
    const auto next = free_.find(start + length);
    if (next != free_.end()) {
        length += next->second;
        free_.erase(next);
    }
    // ...and with the one right before it.
    auto prev = free_.lower_bound(start);
    if (prev != free_.begin()) {
        --prev;
        if (prev->first + prev->second == start) {
            start = prev->first;
            length += prev->second;
            free_.erase(prev);
        }
    }
    free_[start] = length;
}

size_t LowPool::size_of(const void* p) const {
    if (!contains(p)) return 0;
    std::lock_guard<std::mutex> guard(lock_);
    const auto block = used_.find(size_t(static_cast<const uint8_t*>(p) - base_));
    return block == used_.end() ? 0 : block->second.second;
}

bool LowPool::contains(const void* p) const {
    const auto* bytes = static_cast<const uint8_t*>(p);
    return bytes >= base_ && bytes < base_ + capacity_;
}

size_t LowPool::bytes_in_use() const {
    std::lock_guard<std::mutex> guard(lock_);
    return in_use_;
}

}  // namespace xkrnl::detail
```

- [ ] **Step 5: Write the thread contexts**

`libs/xkrnl/src/thread_context.h`:

```cpp
#pragma once
#include <atomic>
#include <cstdint>

#include "low_pool.h"
#include "xkrnl/kernel.h"
#include "xkrnl/kpcr.h"

namespace xkrnl::detail {

struct KernelState;

// Host threads also run host code (logging, the crash filter, the trap handler), so every guest thread gets at
// least this much stack, whatever the guest asked for (spec M2 §4.3; M1 used the same minimum).
constexpr uint32_t kMinStack = 0x40000;

// One Xbox thread as the kernel sees it (spec M2 §4.3). The context lives in the low pool, so every address the
// guest can read out of its fake KPCR is below 2 GB.
//
// TLS layout (the Xbox one, verified in Ghidra):
//   tls_data -> [dword: tls_data + 4][template copy, then zero fill ...]          tls_size bytes in all
//   KPCR.StackBase = tls_data + tls_size. The XBE entry (0x00148023) sets _tls_index = -tls_size / 4, so
//   the CRT's [StackBase + _tls_index * 4] reads the first dword.
// The kernel only allocates the zeroed area. XAPI's thread startup (0x00147EBB) fills in the first dword and the
// template for every thread XAPI creates. The entry thread has no XAPI startup, so init_tls_like_xapi() does the
// same for it.
struct ThreadContext {
    KernelState* owner = nullptr;         // the kernel that created this context
    alignas(16) uint8_t kpcr[kKpcrSize] = {};
    uint8_t* kthread = nullptr;           // kKthreadSize zeroed bytes (the KTHREAD/ETHREAD)
    uint8_t* tls_area = nullptr;          // the pool block that holds the TLS area
    uint8_t* tls_data = nullptr;          // KTHREAD.TlsData, inside tls_area
    uint32_t tls_size = 0;
    uint32_t unique_id = 0;               // ETHREAD.UniqueThread, which is also the Xbox thread id
    EntryPoint host_entry = nullptr;      // the XBE entry point (entry thread only)
};

// TLS area size the XBE entry computes for a template (0x00148023): align16(raw size + zero fill) + 4.
uint32_t xapi_tls_size(const TlsTemplate& tls);
// Fills the fake KPCR and the KTHREAD fields of `t` (spec M2 §4.3 step 1). kthread and tls_data must be set.
void init_kpcr(ThreadContext& t);
// What 0x00147EBB does for the threads XAPI creates: first dword = tls_data + 4, then the template there.
void init_tls_like_xapi(ThreadContext& t, const TlsTemplate& tls);

// Makes `t` the calling thread's Xbox thread and installs its fake KPCR through the host hook.
void bind_current_thread(ThreadContext& t);
// Forgets the calling thread's Xbox thread and clears its fake KPCR.
void unbind_current_thread();
// The calling thread's context, or nullptr if it is not an Xbox thread of the current kernel.
ThreadContext* current_thread_or_null();

// Creates and destroys thread contexts. Thread-safe.
class ThreadManager {
public:
    ThreadManager(KernelState& owner, LowPool& pool) : owner_(owner), pool_(pool) {}
    // A context with its fake KPCR filled in (init_kpcr), a zeroed KTHREAD and a zeroed TLS area of tls_size
    // bytes; nullptr if the pool is full.
    ThreadContext* create(uint32_t tls_size);
    void destroy(ThreadContext* t);

private:
    KernelState& owner_;
    LowPool& pool_;
    // Xbox thread ids look like handles: multiples of 4, never 0.
    std::atomic<uint32_t> next_id_{4};
};

}  // namespace xkrnl::detail
```

`libs/xkrnl/src/thread_context.cpp`:

```cpp
#include "thread_context.h"

#include <algorithm>
#include <cstring>
#include <new>

#include "kernel_state.h"

namespace xkrnl::detail {
namespace {

// The calling thread's Xbox thread. The generation tells a context of the current kernel from one left behind by
// a kernel that has since been destroyed (tests create one kernel per case); a stale pointer is never read.
thread_local ThreadContext* t_current = nullptr;
thread_local uint64_t t_current_generation = 0;

// Every pointer stored here comes from the low pool, which is below 2 GB, so it fits the 32-bit Xbox fields.
uint32_t addr32(const void* p) {
    return uint32_t(reinterpret_cast<uintptr_t>(p));
}

void put32(uint8_t* base, uint32_t offset, uint32_t value) {
    std::memcpy(base + offset, &value, 4);
}

uint32_t align16(uint32_t v) {
    return (v + 15u) & ~15u;
}

}  // namespace

uint32_t xapi_tls_size(const TlsTemplate& tls) {
    return align16(uint32_t(tls.raw.size()) + tls.zero_fill) + 4;
}

void init_kpcr(ThreadContext& t) {
    std::memset(t.kpcr, 0, sizeof t.kpcr);
    put32(t.kpcr, kpcr_off::StackBase, addr32(t.tls_data + t.tls_size));   // TLS indexing base, see ThreadContext
    put32(t.kpcr, kpcr_off::StackLimit, addr32(t.tls_data));               // unread; kept below StackBase
    put32(t.kpcr, kpcr_off::Self, addr32(t.kpcr));
    put32(t.kpcr, kpcr_off::SelfPcr, addr32(t.kpcr));
    put32(t.kpcr, kpcr_off::Prcb, addr32(t.kpcr + kpcr_off::PrcbData));
    t.kpcr[kpcr_off::Irql] = 0;   // PASSIVE_LEVEL
    put32(t.kpcr, kpcr_off::CurrentThread, addr32(t.kthread));
    put32(t.kthread, kthread_off::TlsData, addr32(t.tls_data));
    put32(t.kthread, kthread_off::UniqueThread, t.unique_id);
}

void init_tls_like_xapi(ThreadContext& t, const TlsTemplate& tls) {
    if (t.tls_size < 4) return;   // no room even for the pointer slot
    uint8_t* block = t.tls_data + 4;
    put32(t.tls_data, 0, addr32(block));
    const size_t n = std::min<size_t>(tls.raw.size(), t.tls_size - 4);
    if (n) std::memcpy(block, tls.raw.data(), n);
    // The zero fill needs nothing: the area came zeroed from the pool.
}

void bind_current_thread(ThreadContext& t) {
    t_current = &t;
    t_current_generation = t.owner->generation;
    if (t.owner->hooks.install_kpcr) t.owner->hooks.install_kpcr(t.kpcr);
}

void unbind_current_thread() {
    if (current_thread_or_null()) {
        KernelState& k = state();
        if (k.hooks.install_kpcr) k.hooks.install_kpcr(nullptr);
    }
    t_current = nullptr;
    t_current_generation = 0;
}

ThreadContext* current_thread_or_null() {
    const KernelState* k = state_or_null();
    return (k && t_current && t_current_generation == k->generation) ? t_current : nullptr;
}

ThreadContext* ThreadManager::create(uint32_t tls_size) {
    void* memory = pool_.alloc(sizeof(ThreadContext));
    if (!memory) return nullptr;
    auto* t = new (memory) ThreadContext();
    t->owner = &owner_;
    t->kthread = static_cast<uint8_t*>(pool_.alloc(kKthreadSize));
    // 16 spare bytes let tls_data sit 4 bytes below a 16-byte boundary, so the block XAPI copies the template into
    // (tls_data + 4) is 16-byte aligned. Pool blocks are 16-aligned, so tls_area + 12 does that.
    t->tls_area = static_cast<uint8_t*>(pool_.alloc(size_t(tls_size) + 16));
    if (!t->kthread || !t->tls_area) {
        destroy(t);
        return nullptr;
    }
    t->tls_data = t->tls_area + 12;
    t->tls_size = tls_size;
    t->unique_id = next_id_.fetch_add(4);
    init_kpcr(*t);
    return t;
}

void ThreadManager::destroy(ThreadContext* t) {
    if (!t) return;
    pool_.free(t->kthread);
    pool_.free(t->tls_area);
    t->~ThreadContext();
    pool_.free(t);
}

}  // namespace xkrnl::detail
```

- [ ] **Step 6: Write the kernel state and the `Kernel` class**

`libs/xkrnl/src/kernel_state.h`:

```cpp
#pragma once
// Everything one kernel instance owns (spec M2 §3.1, §4). Guest-callable functions reach it through state().
#include <xplat/xplat.h>

#include <cstdint>

#include "low_pool.h"
#include "thread_context.h"
#include "xkrnl/kernel.h"

namespace xkrnl::detail {

// The process-exit signal (spec M2 §3.1) that Kernel::wait_for_exit() blocks on. It is raised by the first exit
// request, or when the last guest thread exits.
class ExitSignal {
public:
    ExitSignal();
    ~ExitSignal();
    ExitSignal(const ExitSignal&) = delete;
    ExitSignal& operator=(const ExitSignal&) = delete;

    void request(ExitReason reason);    // the first request wins; later ones are ignored
    // Counted before the host thread is started, so the count cannot reach zero while a thread is being created.
    void guest_thread_starting();
    void guest_thread_start_failed();   // undoes guest_thread_starting() without counting an exit
    void guest_thread_exited();         // the last one requests AllThreadsExited
    ExitReason wait();

private:
    xplat_mutex* lock_;
    xplat_cond* changed_;
    bool requested_ = false;
    ExitReason reason_ = ExitReason::AllThreadsExited;
    int live_threads_ = 0;
};

struct KernelState {
    KernelState(Config config, HostHooks hooks);
    KernelState(const KernelState&) = delete;
    KernelState& operator=(const KernelState&) = delete;

    // Tells this kernel apart from earlier ones that lived at the same address (see current_thread_or_null).
    const uint64_t generation;
    const Config config;
    const HostHooks hooks;
    // Members are constructed in this order, and everything after the pool allocates from it.
    LowPool pool;
    ExitSignal exit;
    ThreadManager threads;
};

KernelState& state();           // the current kernel; aborts the process if there is none
KernelState* state_or_null();
// printf-style; one line to the host's log hook.
void log(LogLevel level, const char* format, ...);

}  // namespace xkrnl::detail
```

`libs/xkrnl/src/kernel.cpp`:

```cpp
#include <xplat/xplat.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

#include "kernel_state.h"
#include "xkrnl/kernel.h"

namespace xkrnl {
namespace detail {
namespace {

std::atomic<KernelState*> g_current{nullptr};
std::atomic<uint64_t> g_next_generation{1};

// Room for the fake KPCRs, kernel objects, data exports and ExAllocatePool blocks of one game (spec M2 §4.4).
constexpr size_t kLowPoolCapacity = size_t(32) << 20;

}  // namespace

ExitSignal::ExitSignal() : lock_(xplat_mutex_create()), changed_(xplat_cond_create()) {}

ExitSignal::~ExitSignal() {
    xplat_cond_destroy(changed_);
    xplat_mutex_destroy(lock_);
}

void ExitSignal::request(ExitReason reason) {
    xplat_mutex_lock(lock_);
    if (!requested_) {
        requested_ = true;
        reason_ = reason;
        xplat_cond_broadcast(changed_);
    }
    xplat_mutex_unlock(lock_);
}

void ExitSignal::guest_thread_starting() {
    xplat_mutex_lock(lock_);
    ++live_threads_;
    xplat_mutex_unlock(lock_);
}

void ExitSignal::guest_thread_start_failed() {
    xplat_mutex_lock(lock_);
    --live_threads_;
    xplat_mutex_unlock(lock_);
}

void ExitSignal::guest_thread_exited() {
    xplat_mutex_lock(lock_);
    const bool last = --live_threads_ == 0;
    xplat_mutex_unlock(lock_);
    if (last) request(ExitReason::AllThreadsExited);
}

ExitReason ExitSignal::wait() {
    xplat_mutex_lock(lock_);
    while (!requested_) xplat_cond_wait(changed_, lock_);
    const ExitReason reason = reason_;
    xplat_mutex_unlock(lock_);
    return reason;
}

KernelState::KernelState(Config c, HostHooks h)
    : generation(g_next_generation.fetch_add(1)),
      config(std::move(c)),
      hooks(h),
      pool(kLowPoolCapacity),
      threads(*this, pool) {}

KernelState& state() {
    KernelState* s = g_current.load();
    if (!s) {
        std::fprintf(stderr, "xkrnl: a kernel function was called with no current kernel\n");
        std::abort();
    }
    return *s;
}

KernelState* state_or_null() {
    return g_current.load();
}

void log(LogLevel level, const char* format, ...) {
    KernelState* s = state_or_null();
    if (!s || !s->hooks.log) return;
    char line[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof line, format, args);
    va_end(args);
    s->hooks.log(level, line);
}

namespace {

// Host thread function of the entry thread: run the XBE entry, then count the thread as exited. The XBE entry
// creates the main game thread and returns (spec §4), so the guest normally keeps running after this.
int entry_thread_main(void* arg) {
    auto* t = static_cast<ThreadContext*>(arg);
    KernelState& k = *t->owner;
    bind_current_thread(*t);
    log(LogLevel::Info, "calling XBE entry point 0x%08X", unsigned(reinterpret_cast<uintptr_t>(t->host_entry)));
    t->host_entry();
    log(LogLevel::Info, "XBE entry point returned");
    unbind_current_thread();
    k.threads.destroy(t);
    k.exit.guest_thread_exited();
    return 0;
}

}  // namespace
}  // namespace detail

const char* describe(ExitReason reason) {
    switch (reason) {
        case ExitReason::AllThreadsExited: return "every guest thread exited";
        case ExitReason::ReturnToFirmware: return "the guest returned to the firmware (reboot or dashboard)";
        case ExitReason::Shutdown: return "the guest shut the console down";
    }
    return "unknown";
}

Kernel::Kernel(Config config, HostHooks hooks)
    : state_(std::make_unique<detail::KernelState>(std::move(config), hooks)) {}

Kernel::~Kernel() {
    detail::KernelState* self = state_.get();
    detail::g_current.compare_exchange_strong(self, nullptr);
}

void Kernel::make_current() {
    detail::g_current = state_.get();
}

bool Kernel::start_entry_thread(EntryPoint entry, uint32_t stack_size, std::string& err) {
    detail::KernelState& k = *state_;
    detail::ThreadContext* t = k.threads.create(detail::xapi_tls_size(k.config.tls));
    if (!t) {
        err = "the kernel pool is full";
        return false;
    }
    detail::init_tls_like_xapi(*t, k.config.tls);
    t->host_entry = entry;
    k.exit.guest_thread_starting();
    xplat_thread* host_thread =
        xplat_thread_create(&detail::entry_thread_main, t, std::max(stack_size, detail::kMinStack), "xbe entry");
    if (!host_thread) {
        k.exit.guest_thread_start_failed();
        k.threads.destroy(t);
        err = "cannot create the entry thread";
        return false;
    }
    // Detached: the kernel tracks the thread's end itself (ExitSignal), and guest threads may end through
    // xplat_thread_exit, after which joining is not supported.
    xplat_thread_detach(host_thread);
    return true;
}

ExitReason Kernel::wait_for_exit() {
    return state_->exit.wait();
}

}  // namespace xkrnl
```

`libs/xkrnl/CMakeLists.txt`:

```cmake
# The Xbox kernel (spec M2 §4): portable C++17 on top of xplat.
add_library(xkrnl STATIC
  src/exports.cpp
  src/kernel.cpp
  src/low_pool.cpp
  src/thread_context.cpp)
target_include_directories(xkrnl PUBLIC include PRIVATE src)
target_compile_features(xkrnl PUBLIC cxx_std_17)
target_link_libraries(xkrnl PRIVATE xplat)
```

- [ ] **Step 7: Move the host onto the kernel**

Delete `host/runtime/xthread.h` and `host/runtime/xthread.cpp`, and remove `target_sources(jsrf_host_core PRIVATE runtime/xthread.cpp)` from `host/CMakeLists.txt`.

`host/runtime/host_runtime.h`:
- Replace `#include "runtime/xthread.h"` with `#include <xkrnl/kernel.h>`, and add `#include <memory>`.
- In the class comment:
  - replace `and of the entry thread's fake KPCR (XboxThread)` with `and of the kernel's objects and fake KPCRs (xkrnl::Kernel)`;
  - replace `and entry_thread_ is self-referential (see XboxThread).` with `and the kernel's guest threads hold pointers into it.`
- Replace `XboxThread& entry_thread() { return entry_thread_; }` with:
```cpp
    // The Xbox kernel (spec M2 §3.1). boot() creates it once the XBE is loaded, because it needs the XBE's TLS
    // template and the user's folders. Like everything else here it is never destroyed.
    void create_kernel(xkrnl::Config config, xkrnl::HostHooks hooks);
    xkrnl::Kernel& kernel() { return *kernel_; }
```
- Replace the member `XboxThread entry_thread_;` with `std::unique_ptr<xkrnl::Kernel> kernel_;`.

`host/runtime/host_runtime.cpp`, add:
```cpp
void HostRuntime::create_kernel(xkrnl::Config config, xkrnl::HostHooks hooks) {
    kernel_ = std::make_unique<xkrnl::Kernel>(std::move(config), hooks);
}
```

`host/boot.cpp` changes:
1. Includes: remove `#include "runtime/xthread.h"` and `#include <algorithm>`; add `#include <filesystem>`, `#include <string>` and `#include <xkrnl/kernel.h>`.
2. Delete `kMinEntryStack` (the kernel applies its own minimum), `struct EntryContext` and `entry_thread()`.
3. In the anonymous namespace, after `on_trap`, add:
```cpp
// The kernel's log lines go to the host log at the same level.
void kernel_log(xkrnl::LogLevel level, const char* message) {
    log::Level l = log::Level::Info;
    if (level == xkrnl::LogLevel::Warn) l = log::Level::Warn;
    if (level == xkrnl::LogLevel::Error) l = log::Level::Error;
    log::write(l, "%s", message);
}

// The kernel takes UTF-8 paths (xplat's convention).
std::string utf8(const std::filesystem::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}
```
4. Right after the Step 6 `map_sections` call, insert:
```cpp
    // The kernel (spec M2 §4) is part of the runtime too: guest threads call into it until the process ends.
    // Its log lines go to our log, and its fake KPCRs are installed in the TLS slot the fs: stubs read.
    xkrnl::Config kernel_config;
    kernel_config.data_dir = utf8(o.data);
    kernel_config.userdata_dir = utf8(o.userdata);
    if (img.tls) {
        // The span points into the runtime's copy of the XBE file, which lives as long as the kernel.
        kernel_config.tls.raw = img.bytes_at(img.tls->raw_start, img.tls->raw_end - img.tls->raw_start);
        kernel_config.tls.zero_fill = img.tls->zero_fill;
    }
    rt.create_kernel(std::move(kernel_config), xkrnl::HostHooks{&runtime::set_current_fake_kpcr, &kernel_log});
    rt.kernel().make_current();
```
5. Replace everything from the `// Step 11:` comment to the end of `boot()` with:
```cpp
    // Step 11: run the original entry point on an Xbox thread (spec §6.2 step 7), then wait until the guest stops
    // (spec M2 §3.1): every guest thread has exited, or the guest asked to return to the firmware or shut down. A
    // trap or a crash ends the process directly instead.
    const auto entry = reinterpret_cast<xkrnl::EntryPoint>(uintptr_t(img.entry_point));
    if (!rt.kernel().start_entry_thread(entry, img.stack_size, err)) return fail("entry thread: " + err);
    const xkrnl::ExitReason reason = rt.kernel().wait_for_exit();
    log::write(log::Level::Info, "guest stopped: %s", xkrnl::describe(reason));
    log::flush();
    return 0;
}
```

- [ ] **Step 8: Build and run everything**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```
Expected: all tests pass, including the 6 new ones. The integration test still sees `TRAP xdk CreateThread (0x00147F53) called from 0x00148064 [xapi__FUN_00148023+0x41]`. Then, in a separate call:
```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug
```
Expected: passes. On x64 the `host/` tests are not built; the `xkrnl` tests are.

- [ ] **Step 9: Amend the spec (ruling R2)**

In `docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md` §8, replace item 2:
```
2. Lifetime: `HostRuntime` owns threads and kernel state, and `boot()` waits for the process-exit signal.
```
with
```
2. Lifetime: `HostRuntime` owns threads and kernel state, and `boot()` waits for the process-exit signal. The low-address pool (§4.4) arrives here, because thread contexts need it; task 7 adds the memory functions.
```

- [ ] **Step 10: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git rm host/runtime/xthread.h host/runtime/xthread.cpp tests/host/test_xthread.cpp
git add libs/xkrnl host/CMakeLists.txt host/runtime/host_runtime.h host/runtime/host_runtime.cpp host/boot.cpp tests/CMakeLists.txt tests/xkrnl tests/host/test_kernel_fs.cpp docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md
git -c user.email="jaylon@kobo.io" commit -m "Move threads into xkrnl: Kernel object, low pool, Xbox TLS layout, exit signal

boot() now runs the entry on a kernel thread and waits for the kernel's
exit signal instead of the entry thread. The fake KPCR uses the Xbox TLS
layout (StackBase = TlsData + TlsDataSize). Spec §8 item 2 amended: the
low-address pool arrives with this task.

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---


## Task 3: Spike — the XBE header at `0x10000`

Spec: M2-D3, §3.2, risk M2-R1. **This is a spike with a stop condition.** If any check in Step 5 fails, stop and report. Do not work around the failure. The controller rules on the fallback in spec §3.2: patch the absolute header reads, and relocate a copy of the header with rebased pointers.

Native XAPI reads the XBE header at its original address:
- `XapiInitProcess` (`0x0014AE08`) reads `[0x00010118]` (certificate pointer), `[0x00010124]` (init flags) and `[0x00010134]` / `[0x00010138]` (heap sizes);
- `CreateThread` reads `[0x00010130]` (default stack size).

That page is where Windows put `jsrf.exe`'s own PE header. After loading the exe, Windows no longer needs it. The spike proves that with a separate test executable linked exactly like `jsrf.exe`, and keeps the proof as a permanent test.

**Files:**
- Create: `host/loader/xbe_header.h`, `host/loader/xbe_header.cpp`, `tests/host/test_xbe_header.cpp`, `tests/spike/header_overwrite.cpp`
- Modify: `host/CMakeLists.txt`, `host/runtime/host_runtime.h`, `host/boot.cpp`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `HostRuntime::xbe_header_copy()` (M1), `XbeBuilder` (`tests/host/xbe_builder.h`), `host::exe_dir()` (`host/cli.h`).
- Produces:
  - `host::loader::kHeaderPageSize`;
  - `bool host::loader::install_xbe_header(uint8_t* page, std::span<const uint8_t> xbe_header, std::vector<uint8_t>& saved_page, std::string& err)`;
  - `HostRuntime::pe_header_backup()`;
  - ctest `header_overwrite`.

- [ ] **Step 1: Write the failing unit test**

`tests/host/test_xbe_header.cpp`:

```cpp
#include <doctest/doctest.h>
#include <windows.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include "loader/xbe_header.h"

TEST_CASE("install_xbe_header copies the header over a read-only page and saves what was there") {
    // A stand-in for jsrf.exe's PE header page: one read-only page full of 0xCC.
    auto* page = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    REQUIRE(page != nullptr);
    std::memset(page, 0xCC, 0x1000);
    DWORD old = 0;
    REQUIRE(VirtualProtect(page, 0x1000, PAGE_READONLY, &old));

    std::vector<uint8_t> header(0x988, 0x11);   // JSRF's size_of_headers (spec §4)
    header[0] = 'X';
    std::vector<uint8_t> saved;
    std::string err;
    REQUIRE_MESSAGE(host::loader::install_xbe_header(page, header, saved, err), err);
    CHECK(std::memcmp(page, header.data(), header.size()) == 0);
    CHECK(std::all_of(page + 0x988, page + 0x1000, [](uint8_t b) { return b == 0; }));   // rest of the page zeroed
    REQUIRE(saved.size() == 0x1000);
    CHECK(std::all_of(saved.begin(), saved.end(), [](uint8_t b) { return b == 0xCC; }));
    MEMORY_BASIC_INFORMATION mbi{};
    REQUIRE(VirtualQuery(page, &mbi, sizeof mbi) != 0);
    CHECK(mbi.Protect == PAGE_READWRITE);   // left writable: XAPI writes nothing there, but Xbox code may

    std::vector<uint8_t> too_big(0x1001, 0);
    CHECK_FALSE(host::loader::install_xbe_header(page, too_big, saved, err));
    CHECK(err.find("does not fit") != std::string::npos);
    VirtualFree(page, 0, MEM_RELEASE);
}
```

`tests/spike/header_overwrite.cpp`:

```cpp
// Spec M2 §3.2 spike, kept as a permanent test (ctest "header_overwrite"). This executable is linked like
// jsrf.exe (base 0x10000, fixed, no SafeSEH table). It overwrites its own PE header page with an XBE header
// (M2-D3), then checks that what Windows might still need from that page keeps working. Each check prints
// PASS or FAIL, and the exit code is the number of failures.
#include <windows.h>
#include <dbghelp.h>
#include <intrin.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "cli.h"
#include "loader/xbe_header.h"
#include "xbe_builder.h"

namespace {

int g_failures = 0;

void report(const char* what, bool ok) {
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_failures;
}

// --- SEH through a frame registered by hand on the fs:[0] chain, the way the XBE's own code builds them.
struct SehRegistration {
    SehRegistration* next;
    void* handler;
};

constexpr DWORD kTestException = 0xE0001234;   // an application-defined, continuable exception code
volatile LONG g_handler_calls = 0;

EXCEPTION_DISPOSITION __cdecl raw_handler(EXCEPTION_RECORD* record, void*, CONTEXT*, void*) {
    if (record->ExceptionCode != kTestException) return ExceptionContinueSearch;
    InterlockedIncrement(&g_handler_calls);
    // RaiseException raises continuable exceptions, so execution resumes after the RaiseException call.
    return ExceptionContinueExecution;
}

bool raw_seh_dispatches() {
    SehRegistration registration{reinterpret_cast<SehRegistration*>(uintptr_t(__readfsdword(0))),
                                 reinterpret_cast<void*>(&raw_handler)};
    __writefsdword(0, DWORD(uintptr_t(&registration)));       // push our frame onto the chain
    RaiseException(kTestException, 0, 0, nullptr);
    __writefsdword(0, DWORD(uintptr_t(registration.next)));   // and pop it again
    return g_handler_calls == 1;
}

// --- C++ exceptions use the same SEH machinery, through the compiler's frame handler.
bool cxx_exceptions_work() {
    try {
        throw std::runtime_error("spike");
    } catch (const std::runtime_error& e) {
        return std::string(e.what()) == "spike";
    }
}

// --- MiniDumpWriteDump reads the module list, including our module's header.
bool minidump_is_readable() {
    const auto path = std::filesystem::temp_directory_path() /
                      ("jsrf_header_spike_" + std::to_string(GetCurrentProcessId()) + ".dmp");
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    bool ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f, MiniDumpNormal, nullptr, nullptr,
                                nullptr) != FALSE;
    // "Readable" means DbgHelp can parse the dump back: its module list must be present and non-empty.
    HANDLE mapping = ok ? CreateFileMappingW(f, nullptr, PAGE_READONLY, 0, 0, nullptr) : nullptr;
    void* view = mapping ? MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0) : nullptr;
    MINIDUMP_DIRECTORY* directory = nullptr;
    void* stream = nullptr;
    ULONG stream_size = 0;
    ok = view && MiniDumpReadDumpStream(view, ModuleListStream, &directory, &stream, &stream_size) &&
         stream_size >= sizeof(ULONG32) && static_cast<MINIDUMP_MODULE_LIST*>(stream)->NumberOfModules > 0;
    if (view) UnmapViewOfFile(view);
    if (mapping) CloseHandle(mapping);
    CloseHandle(f);
    std::error_code ec;
    std::filesystem::remove(path, ec);
    return ok;
}

// --- Static TLS (thread_local) is set up for every new thread from data the loader read at load time.
thread_local int t_static_value = 1234;                             // from the image's TLS template
thread_local std::string t_dynamic_value = std::to_string(5678);    // from a TLS initializer at first use

bool tls_works_in_new_threads() {
    bool ok = false;
    const DWORD slot = TlsAlloc();
    std::thread worker([&] {
        const bool fresh = t_static_value == 1234 && t_dynamic_value == "5678";
        t_static_value = 1;
        t_dynamic_value = "changed";
        TlsSetValue(slot, reinterpret_cast<void*>(uintptr_t(0x1234)));
        bool caught = false;
        try {
            throw 7;   // a C++ exception on a thread created after the overwrite
        } catch (int) {
            caught = true;
        }
        ok = fresh && caught && TlsGetValue(slot) == reinterpret_cast<void*>(uintptr_t(0x1234));
    });
    worker.join();
    TlsFree(slot);
    // The other thread's writes stayed on that thread.
    return ok && t_static_value == 1234 && t_dynamic_value == "5678";
}

// --- Module queries that the host uses (exe_dir() for default paths).
bool module_queries_work() {
    wchar_t name[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameW(nullptr, name, MAX_PATH);
    const std::filesystem::path exe(name);
    return GetModuleHandleW(nullptr) == reinterpret_cast<HMODULE>(uintptr_t(0x10000)) && n > 0 &&
           exe.filename() == L"jsrf_header_spike.exe" && std::filesystem::is_directory(host::exe_dir());
}

}  // namespace

int main() {
    // Overwrite our own header with a synthetic XBE header. Only the first 0x988 bytes are used, JSRF's
    // size_of_headers (spec §4); the rest of the page is zeroed, exactly as boot() does in jsrf.exe.
    const std::vector<uint8_t> xbe = XbeBuilder{}.build();
    auto* base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    std::vector<uint8_t> saved;
    std::string err;
    if (!host::loader::install_xbe_header(base, std::span<const uint8_t>(xbe.data(), 0x988), saved, err)) {
        std::printf("FAIL: install_xbe_header: %s\n", err.c_str());
        return 100;
    }
    report("the header page now starts with XBEH", std::memcmp(base, "XBEH", 4) == 0);
    report("SEH through a hand-registered fs:[0] frame", raw_seh_dispatches());
    report("C++ exceptions", cxx_exceptions_work());
    report("MiniDumpWriteDump writes a dump DbgHelp can read back", minidump_is_readable());
    report("thread_local, TlsAlloc and C++ exceptions in a new thread", tls_works_in_new_threads());
    report("GetModuleHandle, GetModuleFileName and exe_dir", module_queries_work());
    return g_failures;
}
```

In `tests/CMakeLists.txt`, inside the first `if(JSRF_BUILD_HOST)` block, add `target_sources(jsrf_tests PRIVATE host/test_xbe_header.cpp)`. At the end of the file, add:

```cmake
if(JSRF_BUILD_HOST)
  # Spec M2 §3.2 spike, kept as a permanent test: a process linked like jsrf.exe (same base and SEH flags)
  # overwrites its own PE header page with an XBE header, then checks SEH, minidumps, TLS and module queries.
  add_executable(jsrf_header_spike spike/header_overwrite.cpp)
  target_link_libraries(jsrf_header_spike PRIVATE jsrf_host_core)
  target_include_directories(jsrf_header_spike PRIVATE host)
  target_compile_features(jsrf_header_spike PRIVATE cxx_std_20)
  target_link_options(jsrf_header_spike PRIVATE
    /BASE:0x10000 /FIXED /DYNAMICBASE:NO /LARGEADDRESSAWARE /SAFESEH:NO /INCREMENTAL:NO)
  add_test(NAME header_overwrite COMMAND jsrf_header_spike)
endif()
```

The `target_include_directories(... PRIVATE host)` line is relative to `tests/`, so it means `tests/host`, where `xbe_builder.h` lives. The repository's `host/` directory comes from `jsrf_host_core`, which exports it publicly.

- [ ] **Step 2: Run the build to see it fail**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```
Expected: `loader/xbe_header.h` not found.

- [ ] **Step 3: Implement `install_xbe_header`**

`host/loader/xbe_header.h`:

```cpp
#pragma once
// Puts the XBE header where native XAPI expects it (spec M2-D3, §3.2).
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace host::loader {

// The header page: jsrf.exe's PE header page at 0x10000, where the XBE header belongs.
constexpr uint32_t kHeaderPageSize = 0x1000;

// Makes `page` writable, saves its current bytes in `saved_page`, copies `xbe_header` to its start and zeroes the
// rest. The page stays read-write. Windows reads a module's PE header while loading it, and the spike
// (tests/spike/header_overwrite.cpp) shows nothing later depends on it. Fails, changing nothing, if the header
// does not fit in the page or the page cannot be made writable.
bool install_xbe_header(uint8_t* page, std::span<const uint8_t> xbe_header, std::vector<uint8_t>& saved_page,
                        std::string& err);

}  // namespace host::loader
```

`host/loader/xbe_header.cpp`:

```cpp
#include "loader/xbe_header.h"

#include <windows.h>

#include <cstring>

namespace host::loader {

bool install_xbe_header(uint8_t* page, std::span<const uint8_t> xbe_header, std::vector<uint8_t>& saved_page,
                        std::string& err) {
    if (xbe_header.empty() || xbe_header.size() > kHeaderPageSize) {
        err = "an XBE header of " + std::to_string(xbe_header.size()) + " bytes does not fit the 0x1000-byte header page";
        return false;
    }
    DWORD old_protect = 0;
    if (!VirtualProtect(page, kHeaderPageSize, PAGE_READWRITE, &old_protect)) {
        err = "cannot make the header page writable (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    saved_page.assign(page, page + kHeaderPageSize);
    std::memcpy(page, xbe_header.data(), xbe_header.size());
    std::memset(page + xbe_header.size(), 0, kHeaderPageSize - xbe_header.size());
    return true;
}

}  // namespace host::loader
```

In `host/CMakeLists.txt`, add `target_sources(jsrf_host_core PRIVATE loader/xbe_header.cpp)`.

- [ ] **Step 4: Run the unit test**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```
```powershell
& "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_tests.exe" --test-case="install_xbe_header*"
```
Expected: PASS.

- [ ] **Step 5: Run the spike**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_header_spike.exe"; "exit=$LASTEXITCODE"
```
Expected: six `PASS` lines and `exit=0`.

**Stop condition:** if any line says `FAIL`, stop here. Report the output, and do not change the checks or skip them. The controller decides between investigating further and the §3.2 fallback.

- [ ] **Step 6: Install the header in `boot()`**

`host/runtime/host_runtime.h`, next to `xbe_header_copy()`, add:
```cpp
    // jsrf.exe's own PE header page as Windows loaded it, saved before boot() copies the XBE header over it
    // (spec M2 §3.2), so diagnostics can still read it.
    const std::vector<uint8_t>& pe_header_backup() const { return pe_header_backup_; }
    std::vector<uint8_t>& pe_header_backup() { return pe_header_backup_; }
```
and the member `std::vector<uint8_t> pe_header_backup_;` after `header_copy_`.

`host/boot.cpp`:
- add `#include "loader/xbe_header.h"`;
- after the `check_layout` line (Step 5), insert:

```cpp
    // Spec M2-D3: native XAPI follows pointers into the XBE header at its original address (the certificate
    // pointer at 0x10118, CreateThread's default stack size at 0x10130), so the header must really be at 0x10000.
    // That is jsrf.exe's own PE header page, which Windows only needs while loading the exe (proven by the
    // header_overwrite test). It must happen before guest code runs and after the layout check.
    auto* const module_base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    if (uintptr_t(module_base) != img.base) {
        return fail("jsrf.exe is loaded at " + symbols::hex8(uint32_t(uintptr_t(module_base))) +
                    ", not at the XBE base " + symbols::hex8(img.base));
    }
    if (!loader::install_xbe_header(module_base, rt.xbe_header_copy(), rt.pe_header_backup(), err))
        return fail("XBE header: " + err);
```

- [ ] **Step 7: Build and run everything**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```
Expected: all tests pass, including `header_overwrite`. The integration test still sees the `CreateThread` trap. The trap and crash paths now run with the XBE header in place, so the integration test also covers the spike's claims inside `jsrf.exe` itself. Then the x64 preset in a separate call (unaffected).

- [ ] **Step 8: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add host/loader/xbe_header.h host/loader/xbe_header.cpp host/CMakeLists.txt host/runtime/host_runtime.h host/boot.cpp tests/CMakeLists.txt tests/host/test_xbe_header.cpp tests/spike/header_overwrite.cpp
git -c user.email="jaylon@kobo.io" commit -m "Copy the XBE header over jsrf.exe's PE header page (spec M2-D3)

The header_overwrite spike (a process linked like jsrf.exe) shows SEH,
C++ exceptions, minidumps, TLS in new threads and module queries all keep
working after the overwrite; it stays as a permanent test.

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---


## Task 4: Replacement registry, patch policy, the `fs:` skip fix and the startup counts line

Spec: M2-D2, §3.3, §3.4. Ruling R7.

After this task, unregistered XAPILIB functions outside XPP run natively. The entry's `CreateThread` call therefore runs XAPI's real `CreateThread`, and the first trap moves to the kernel: `PsCreateSystemThreadEx`.

**Files:**
- Create: `host/patch/registry.h`, `host/patch/registry.cpp`, `host/patch/policy.h`, `host/patch/policy.cpp`, `libs/xkrnl/src/implementation_entry.h`, `libs/xkrnl/src/implementations.cpp`, `tests/host/test_registry_policy.cpp`, `tests/xkrnl/test_implementations.cpp`
- Modify: `libs/xkrnl/include/xkrnl/kernel.h`, `libs/xkrnl/CMakeLists.txt`, `host/patch/redirect.h`, `host/patch/redirect.cpp`, `host/loader/kernel_thunks.h`, `host/loader/kernel_thunks.cpp`, `host/CMakeLists.txt`, `host/boot.cpp`, `tests/host/test_patching.cpp`, `tests/CMakeLists.txt`, `symbols/gap_notes.md`, `README.md`
- Rename: `tests/integration/test_m1_boot.cpp` → `tests/integration/test_boot.cpp`, `tests/golden/m1_first_trap.txt` → `tests/golden/boot_frontier.txt`

**Interfaces:**
- Consumes: `symbols::SymbolDb`, `XdkSym`, `FsAccess` (M1); `TrapTable`, `encode_rel32`, `write_with_nops`, `flush_icache` (M1); `xkrnl::CallConv`, `find_kernel_export` (M1).
- Produces:
  - `xkrnl::Implementation{ordinal, function, conv}` and `const std::vector<xkrnl::Implementation>& xkrnl::implementations()` (in `xkrnl/kernel.h`; Tasks 5–10 add entries).
  - Internal `xkrnl::detail::implementation_entry(uint16_t, fn)`, which reads the calling convention from the function's type.
  - `host::patch::Replacement`, `callconv_name(CallConv)`, `class Registry{add_kernel, add_xdk, kernel, xdk, kernel_size, xdk_size}`.
  - `host::patch::XdkOutcome{Untouched, Registered, Native, Trapped}`, `XdkDecision{sym, outcome}`, `kXppSection`, `decide_xdk`, `plan_xdk`, `patched_functions`, `XdkCounts{registered, trapped, native}`.
  - `host::patch::apply_xdk_plan(plan, registry, mem, traps, counts, err, log)` (replaces `apply_xdk_redirects` and `redirect_targets`, which are deleted).
  - `apply_fs_rewrites(sites, patched, ...)` (same signature; the set's meaning changes).
  - `host::loader::DataExportStorage`, `KernelThunkCounts{implemented, trapped, data}`, `patch_kernel_thunks(mem, thunk_va, registry, traps, data_storage, counts, err)`.

- [ ] **Step 1: Write the failing tests**

`tests/xkrnl/test_implementations.cpp`:

```cpp
#include <doctest/doctest.h>
#include <xkrnl/exports.h>
#include <xkrnl/kernel.h>

#include <set>

#include "implementation_entry.h"

using namespace xkrnl;

namespace {
long XBOXAPI stdcall_function(long a) { return a; }
long XFASTCALL fastcall_function(long a) { return a; }
long XCDECL cdecl_function(long a) { return a; }
}  // namespace

TEST_CASE("implementation_entry reads the calling convention from the function's type") {
    const Implementation s = detail::implementation_entry(187, &stdcall_function);    // NtClose: stdcall
    CHECK(s.ordinal == 187);
    CHECK(s.function == reinterpret_cast<const void*>(&stdcall_function));
    CHECK(s.conv == CallConv::Stdcall);
#if defined(_M_IX86)
    CHECK(detail::implementation_entry(160, &fastcall_function).conv == CallConv::Fastcall);
    CHECK(detail::implementation_entry(8, &cdecl_function).conv == CallConv::Cdecl);
#else
    // One calling convention on this target: the entry takes the export table's.
    CHECK(detail::implementation_entry(160, &fastcall_function).conv == CallConv::Fastcall);   // KfRaiseIrql
    CHECK(detail::implementation_entry(8, &cdecl_function).conv == CallConv::Cdecl);           // DbgPrint
#endif
}

TEST_CASE("every kernel implementation is a function JSRF imports, with the export table's convention") {
    std::set<uint16_t> seen;
    for (const Implementation& impl : implementations()) {
        INFO("ordinal ", impl.ordinal);
        const KernelExport* e = find_kernel_export(impl.ordinal);
        REQUIRE(e != nullptr);
        CHECK(e->kind == ExportKind::Function);
        CHECK(impl.function != nullptr);
        CHECK(impl.conv == e->conv);
        CHECK(seen.insert(impl.ordinal).second);   // each ordinal once
    }
}
```

`tests/host/test_registry_policy.cpp`:

```cpp
#include <doctest/doctest.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "patch/exec_arena.h"
#include "patch/policy.h"
#include "patch/redirect.h"
#include "patch/registry.h"
#include "patch/trap.h"
#include "symbols/symbol_db.h"

using namespace host;
using xkrnl::CallConv;

namespace {

int XBOXAPI replacement_function() { return 0x5EED; }
// C++ has no implicit conversion from a function pointer to const void*, so the tests convert once here.
const void* const kReplacement = reinterpret_cast<const void*>(&replacement_function);

symbols::XdkSym row(uint32_t address, const char* name, const char* library, const char* callconv, bool redirect) {
    return {address, name, library, callconv, redirect, {0x55, 0x8B, 0xEC, 0x83, 0xEC}};
}

}  // namespace

TEST_CASE("Registry checks kernel ordinals and calling conventions against the export table") {
    patch::Registry reg;
    std::string err;
    CHECK(reg.add_kernel(187, kReplacement, CallConv::Stdcall, err));        // NtClose
    CHECK_FALSE(reg.add_kernel(187, kReplacement, CallConv::Stdcall, err));  // twice
    CHECK(err.find("already") != std::string::npos);
    CHECK_FALSE(reg.add_kernel(156, kReplacement, CallConv::None, err));     // KeTickCount is data
    CHECK_FALSE(reg.add_kernel(5, kReplacement, CallConv::Stdcall, err));    // not imported by JSRF
    CHECK_FALSE(reg.add_kernel(160, kReplacement, CallConv::Stdcall, err));  // KfRaiseIrql is fastcall
    CHECK(err.find("fastcall") != std::string::npos);
    REQUIRE(reg.kernel(187) != nullptr);
    CHECK(reg.kernel(187)->name == "NtClose");
    CHECK(reg.kernel(187)->target == uint32_t(uintptr_t(kReplacement)));
    CHECK(reg.kernel(160) == nullptr);

    CHECK(reg.add_xdk("XInitDevices", kReplacement, CallConv::Stdcall, err));
    CHECK_FALSE(reg.add_xdk("XInitDevices", kReplacement, CallConv::Stdcall, err));
    REQUIRE(reg.xdk("XInitDevices") != nullptr);
    CHECK(reg.xdk("XGetDevices") == nullptr);
    CHECK(reg.kernel_size() == 1);
    CHECK(reg.xdk_size() == 1);
    CHECK(std::string(patch::callconv_name(CallConv::Fastcall)) == "fastcall");
}

TEST_CASE("decide_xdk: registered, native XAPI, trapped hardware libraries, untouched internals (spec M2 §3.3)") {
    patch::Registry reg;
    std::string err;
    REQUIRE(reg.add_xdk("XInitDevices", kReplacement, CallConv::Stdcall, err));
    REQUIRE(reg.add_xdk("D3DDevice_Swap", kReplacement, CallConv::Stdcall, err));
    using patch::XdkOutcome;
    CHECK(patch::decide_xdk(row(1, "Internal", "XAPILIB", "unknown", false), ".text", reg) == XdkOutcome::Untouched);
    CHECK(patch::decide_xdk(row(1, "XInitDevices", "XAPILIB", "stdcall", true), "XPP", reg) == XdkOutcome::Registered);
    CHECK(patch::decide_xdk(row(1, "CreateThread", "XAPILIB", "unknown", true), ".text", reg) == XdkOutcome::Native);
    CHECK(patch::decide_xdk(row(1, "XInputOpen", "XAPILIB", "unknown", true), "XPP", reg) == XdkOutcome::Trapped);
    CHECK(patch::decide_xdk(row(1, "Direct3D_CreateDevice", "D3D8", "unknown", true), "D3D", reg) == XdkOutcome::Trapped);
    CHECK(patch::decide_xdk(row(1, "DirectSoundCreate", "DSOUND", "unknown", true), "DSOUND", reg) == XdkOutcome::Trapped);
    CHECK(patch::decide_xdk(row(1, "XGWriteSurfaceOrTextureToXPR", "XGRAPHC", "unknown", true), ".text", reg) == XdkOutcome::Trapped);
    CHECK(patch::decide_xdk(row(1, "D3DDevice_Swap", "D3D8", "stdcall", true), "D3D", reg) == XdkOutcome::Registered);
}

TEST_CASE("plan_xdk takes each row's section from functions.csv, and patched_functions lists what gets a JMP") {
    const auto dir = std::filesystem::temp_directory_path() / "jsrf_policy_test";
    std::filesystem::create_directories(dir);
    auto write = [&](const char* name, const std::string& text) { std::ofstream(dir / name, std::ios::binary) << text; };
    write("functions.csv",
          "address,size,name,section,origin\n"
          "0x00147F53,82,CreateThread,.text,xdk\n"
          "0x001BD5FA,5,XInitDevices,XPP,xdk\n"
          "0x0018E460,64,Direct3D_CreateDevice,D3D,xdk\n");
    write("xdk.csv",
          "address,name,library,callconv,redirect,prologue\n"
          "0x00147F53,CreateThread,XAPILIB,unknown,yes,558BEC8B45\n"
          "0x001BD5FA,XInitDevices,XAPILIB,unknown,yes,558BEC83EC\n"
          "0x0018E460,Direct3D_CreateDevice,D3D8,unknown,yes,558BEC83EC\n");
    write("fs_accesses.csv", "address,length,bytes,disasm,fs_offset,function_address,function,class\n");
    write("kernel_imports.csv", "slot,thunk_address,ordinal,name\n");
    symbols::SymbolDb db;
    std::string err;
    REQUIRE_MESSAGE(db.load(dir, err), err);

    const auto plan = patch::plan_xdk(db, patch::Registry{});
    REQUIRE(plan.size() == 3);
    CHECK(plan[0].outcome == patch::XdkOutcome::Native);    // CreateThread: XAPILIB in .text
    CHECK(plan[1].outcome == patch::XdkOutcome::Trapped);   // XInitDevices: XPP, not registered
    CHECK(plan[2].outcome == patch::XdkOutcome::Trapped);   // D3D8
    CHECK(patch::patched_functions(plan) == std::set<uint32_t>{0x001BD5FA, 0x0018E460});
    std::filesystem::remove_all(dir);
}

TEST_CASE("apply_xdk_plan leaves native code alone, traps or jumps to the replacement, and checks callconv") {
    patch::ExecArena arena;
    patch::TrapTable traps(arena);
    uint8_t* code = arena.alloc(0x30);
    const uint32_t va = uint32_t(uintptr_t(code));
    const uint8_t prologue[5] = {0x55, 0x8B, 0xEC, 0x83, 0xEC};
    for (uint32_t off : {0x00u, 0x10u, 0x20u}) std::memcpy(code + off, prologue, 5);
    const loader::VaSpan span{code, va, 0x30};
    std::vector<symbols::XdkSym> rows = {
        row(va, "CreateThread", "XAPILIB", "unknown", true),
        row(va + 0x10, "XInputOpen", "XAPILIB", "unknown", true),
        row(va + 0x20, "XInitDevices", "XAPILIB", "stdcall", true),
    };
    patch::Registry reg;
    std::string err;
    REQUIRE(reg.add_xdk("XInitDevices", kReplacement, CallConv::Stdcall, err));
    const std::vector<patch::XdkDecision> plan = {
        {&rows[0], patch::XdkOutcome::Native},
        {&rows[1], patch::XdkOutcome::Trapped},
        {&rows[2], patch::XdkOutcome::Registered},
    };
    patch::XdkCounts counts;
    std::vector<patch::PatchRecord> log;
    REQUIRE_MESSAGE(patch::apply_xdk_plan(plan, reg, span, traps, counts, err, &log), err);
    CHECK(counts.native == 1);
    CHECK(counts.trapped == 1);
    CHECK(counts.registered == 1);
    CHECK(std::memcmp(code, prologue, 5) == 0);   // native: untouched
    CHECK(code[0x10] == 0xE9);
    CHECK(code[0x20] == 0xE9);
    REQUIRE(traps.size() == 1);
    CHECK(traps.info(0).name == "XInputOpen");
    REQUIRE(log.size() == 2);
    // The registered JMP lands on the replacement: calling the patched function runs it.
    CHECK(reinterpret_cast<int(XBOXAPI*)()>(code + 0x20)() == 0x5EED);

    // A registered function whose xdk.csv callconv was never checked in Ghidra is refused.
    std::memcpy(code + 0x20, prologue, 5);
    rows[2].callconv = "unknown";
    CHECK_FALSE(patch::apply_xdk_plan({{&rows[2], patch::XdkOutcome::Registered}}, reg, span, traps, counts, err));
    CHECK(err.find("callconv") != std::string::npos);
}
```

`tests/host/test_patching.cpp` changes:
- In `TEST_CASE("patch_kernel_thunks swaps ordinals for trap stubs and data storage")`, replace the `loader::KernelData data;` line and the two `patch_kernel_thunks` calls with the registry and storage callback form, and add a registered-ordinal check:

```cpp
    loader::KernelData data;
    const loader::DataExportStorage storage = [&data](const xkrnl::KernelExport& e) -> void* {
        data.blocks.push_back(std::make_unique<uint8_t[]>(e.data_size));
        return data.blocks.back().get();
    };
    patch::Registry registry;
    loader::KernelThunkCounts counts;
    std::string err;
    REQUIRE_MESSAGE(loader::patch_kernel_thunks(span, 0x11040, registry, traps, storage, counts, err), err);
    CHECK(counts.trapped == 1);
    CHECK(counts.data == 1);
    CHECK(counts.implemented == 0);
```
  (keep the existing checks on `traps`, `mem[0x40]` and the tick storage). In the two failing calls at the end, pass `registry, traps, storage, counts, err`. Then append:

```cpp
    // A registered ordinal points straight at the implementation instead of a trap stub.
    REQUIRE(registry.add_kernel(187, reinterpret_cast<const void*>(&registered_close), xkrnl::CallConv::Stdcall, err));
    wr(&mem[0x40], 0x800000BB);
    wr(&mem[0x44], 0x8000009C);
    REQUIRE_MESSAGE(loader::patch_kernel_thunks(span, 0x11040, registry, traps, storage, counts, err), err);
    CHECK(counts.implemented == 1);
    CHECK(counts.trapped == 0);
    CHECK(rd(&mem[0x40]) == uint32_t(uintptr_t(&registered_close)));
```
  with `long XBOXAPI registered_close(void*) { return 0; }` added to the anonymous namespace, and `#include <memory>`, `#include "patch/registry.h"` added at the top.
- Replace `TEST_CASE("apply_xdk_redirects verifies prologues and jumps into traps")` by the same test written against `apply_xdk_plan`:
  - build `const std::vector<patch::XdkDecision> plan = {{&xdk[0], patch::XdkOutcome::Trapped}, {&xdk[1], patch::XdkOutcome::Untouched}};`;
  - call `patch::apply_xdk_plan(plan, patch::Registry{}, span, traps, counts, err, &log)`;
  - delete the `redirect_targets` check;
  - keep every other check, including the second pass refusing with `prologue mismatch`.
- In the `apply_fs_rewrites` test, rename the local `redirected` to `patched`, and change the test name's "redirected" to "patched".

Rename the integration test and golden file:
```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git mv tests/integration/test_m1_boot.cpp tests/integration/test_boot.cpp
git mv tests/golden/m1_first_trap.txt tests/golden/boot_frontier.txt
```
In `tests/integration/test_boot.cpp`:
- Rename the test cases to `"boot: jsrf.exe reaches the same frontier trap on 5 consecutive runs"` and `"boot: jsrf.exe refuses to run when a patch site does not match symbols/ (spec §12.2 acceptance)"`.
- Change `"m1_first_trap.txt"` to `"boot_frontier.txt"` (also in the `REQUIRE_MESSAGE` text).
- Change the temp names `jsrf_m1_boot`, `jsrf_m1_refusal_symbols` and `jsrf_m1_refusal` to `jsrf_boot`, `jsrf_refusal_symbols` and `jsrf_refusal`.
- Replace the block that flips the prologue of "the first redirect=yes row" (ruling R7) with:

```cpp
    // Flip the first hex digit of the prologue of the first D3D8 redirect=yes row. D3D8 functions are still
    // patched (trapped) under the M2 policy, so the patcher must see the prologue differ from the XBE's bytes.
    // (XAPILIB rows now run natively and are not checked.) Columns: address,name,library,callconv,redirect,prologue.
    const fs::path xdk_csv = symbols_copy / "xdk.csv";
    std::string csv = read_all(xdk_csv);
    size_t prologue_at = std::string::npos;
    for (size_t line = 0; line < csv.size() && prologue_at == std::string::npos;) {
        const size_t end = csv.find('\n', line);
        const std::string text = csv.substr(line, end - line);
        if (text.find(",D3D8,") != std::string::npos && text.find(",yes,") != std::string::npos)
            prologue_at = line + text.rfind(',') + 1;
        line = end == std::string::npos ? csv.size() : end + 1;
    }
    REQUIRE_MESSAGE(prologue_at != std::string::npos, "no D3D8 redirect=yes row in xdk.csv");
    char& digit = csv[prologue_at];
    digit = (digit == '0') ? '1' : '0';
    std::ofstream(xdk_csv, std::ios::binary) << csv;
```
In `tests/CMakeLists.txt`:
- replace `integration/test_m1_boot.cpp` with `integration/test_boot.cpp`;
- add `target_sources(jsrf_tests PRIVATE host/test_registry_policy.cpp)` to the host block;
- add `xkrnl/test_implementations.cpp` to the xkrnl `target_sources` line.

- [ ] **Step 2: Run the build to see it fail**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```
Expected: compile errors for `patch/registry.h`, `patch/policy.h` and `implementation_entry.h`.

- [ ] **Step 3: Add the implementation table to `xkrnl`**

In `libs/xkrnl/include/xkrnl/kernel.h`, add `#include <vector>` and `#include "xkrnl/exports.h"`, and before `class Kernel` add:

```cpp
// One kernel function xkrnl implements: the host points the XBE's thunk slot for `ordinal` at `function`
// (spec M2 §3.3). `conv` comes from the function's own type (see implementation_entry.h).
struct Implementation {
    uint16_t ordinal;
    const void* function;
    CallConv conv;
};

// Every implemented kernel function, in ordinal order.
const std::vector<Implementation>& implementations();
```

`libs/xkrnl/src/implementation_entry.h`:

```cpp
#pragma once
// implementation_entry(ordinal, &Function) builds a table row and records the function's calling convention from
// its type, so the registry can check it against the export table (spec M2 §3.3). On 32-bit x86, __stdcall,
// __fastcall and __cdecl function pointers are different types, so overloading tells them apart. Other targets have
// one convention; there the row takes the export table's value.
#include "xkrnl/exports.h"
#include "xkrnl/kernel.h"

namespace xkrnl::detail {

#if defined(_M_IX86)
template <typename R, typename... A>
Implementation implementation_entry(uint16_t ordinal, R(__stdcall* f)(A...)) {
    return {ordinal, reinterpret_cast<const void*>(f), CallConv::Stdcall};
}
template <typename R, typename... A>
Implementation implementation_entry(uint16_t ordinal, R(__fastcall* f)(A...)) {
    return {ordinal, reinterpret_cast<const void*>(f), CallConv::Fastcall};
}
template <typename R, typename... A>
Implementation implementation_entry(uint16_t ordinal, R(__cdecl* f)(A...)) {
    return {ordinal, reinterpret_cast<const void*>(f), CallConv::Cdecl};
}
template <typename R, typename... A>
Implementation implementation_entry(uint16_t ordinal, R(__cdecl* f)(A..., ...)) {   // varargs (DbgPrint)
    return {ordinal, reinterpret_cast<const void*>(f), CallConv::Cdecl};
}
#else
template <typename R, typename... A>
Implementation implementation_entry(uint16_t ordinal, R (*f)(A...)) {
    const KernelExport* e = find_kernel_export(ordinal);
    return {ordinal, reinterpret_cast<const void*>(f), e ? e->conv : CallConv::None};
}
template <typename R, typename... A>
Implementation implementation_entry(uint16_t ordinal, R (*f)(A..., ...)) {
    const KernelExport* e = find_kernel_export(ordinal);
    return {ordinal, reinterpret_cast<const void*>(f), e ? e->conv : CallConv::None};
}
#endif

}  // namespace xkrnl::detail
```

`libs/xkrnl/src/implementations.cpp`:

```cpp
// The kernel functions xkrnl implements (spec M2 §3.3). The host registers each row; every other function import
// keeps its trap stub. Rows are grouped by the task that added them and kept in ordinal order within a group.
#include "implementation_entry.h"
#include "xkrnl/kernel.h"

namespace xkrnl {

const std::vector<Implementation>& implementations() {
    static const std::vector<Implementation> table = {
    };
    return table;
}

}  // namespace xkrnl
```

Add `src/implementations.cpp` to `add_library(xkrnl ...)` in `libs/xkrnl/CMakeLists.txt`. Tasks 5–10 add rows to `table` and write `#include "xkrnl/functions.h"` at the top when the first row arrives.

- [ ] **Step 4: Write the registry and the policy**

`host/patch/registry.h`:

```cpp
#pragma once
// The replacement registry (spec M2 §3.3): host functions that stand in for kernel exports or XDK functions.
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

#include <xkrnl/exports.h>

namespace host::patch {

struct Replacement {
    std::string name;      // the export name (kernel) or the xdk.csv name (XDK), for logs and errors
    uint32_t target = 0;   // address of the host implementation
    xkrnl::CallConv conv = xkrnl::CallConv::None;
};

// "stdcall", "fastcall", "cdecl" or "none": the spelling xdk.csv's callconv column uses
// (tools/ghidra/ExportSymbols.java, callconv()).
const char* callconv_name(xkrnl::CallConv conv);

class Registry {
public:
    // Fails if the ordinal is not a function JSRF imports, is already registered, or `conv` differs from the
    // export table's convention for it (libs/xkrnl/src/exports.cpp).
    bool add_kernel(uint32_t ordinal, const void* function, xkrnl::CallConv conv, std::string& err);
    // Fails if the name is already registered. The convention is checked against xdk.csv when the patch is
    // applied (apply_xdk_plan), because only symbols/ records the one verified in Ghidra.
    bool add_xdk(const std::string& name, const void* function, xkrnl::CallConv conv, std::string& err);

    const Replacement* kernel(uint32_t ordinal) const;
    const Replacement* xdk(const std::string& name) const;
    size_t kernel_size() const { return kernel_.size(); }
    size_t xdk_size() const { return xdk_.size(); }

private:
    std::map<uint32_t, Replacement> kernel_;
    std::map<std::string, Replacement> xdk_;
};

}  // namespace host::patch
```

`host/patch/registry.cpp`:

```cpp
#include "patch/registry.h"

namespace host::patch {

const char* callconv_name(xkrnl::CallConv conv) {
    switch (conv) {
        case xkrnl::CallConv::Stdcall: return "stdcall";
        case xkrnl::CallConv::Fastcall: return "fastcall";
        case xkrnl::CallConv::Cdecl: return "cdecl";
        case xkrnl::CallConv::None: return "none";
    }
    return "none";
}

bool Registry::add_kernel(uint32_t ordinal, const void* function, xkrnl::CallConv conv, std::string& err) {
    const xkrnl::KernelExport* e = xkrnl::find_kernel_export(ordinal);
    if (!e || e->kind != xkrnl::ExportKind::Function) {
        err = "kernel ordinal " + std::to_string(ordinal) + " is not a function JSRF imports";
        return false;
    }
    if (kernel_.count(ordinal)) {
        err = std::string("kernel function ") + e->name + " is already registered";
        return false;
    }
    // The thunk slot is called with the export's convention, so the implementation must use the same one.
    if (conv != e->conv) {
        err = std::string("kernel function ") + e->name + " is " + callconv_name(e->conv) + ", the implementation is " +
              callconv_name(conv);
        return false;
    }
    kernel_[ordinal] = Replacement{e->name, uint32_t(reinterpret_cast<uintptr_t>(function)), conv};
    return true;
}

bool Registry::add_xdk(const std::string& name, const void* function, xkrnl::CallConv conv, std::string& err) {
    if (xdk_.count(name)) {
        err = "XDK function " + name + " is already registered";
        return false;
    }
    xdk_[name] = Replacement{name, uint32_t(reinterpret_cast<uintptr_t>(function)), conv};
    return true;
}

const Replacement* Registry::kernel(uint32_t ordinal) const {
    const auto it = kernel_.find(ordinal);
    return it == kernel_.end() ? nullptr : &it->second;
}

const Replacement* Registry::xdk(const std::string& name) const {
    const auto it = xdk_.find(name);
    return it == xdk_.end() ? nullptr : &it->second;
}

}  // namespace host::patch
```

`host/patch/policy.h`:

```cpp
#pragma once
// Which XDK functions the host patches, and how (spec M2-D2, §3.3). redirect=yes in xdk.csv means "may be
// redirected": the game reaches the function from outside the XDK. Whether it is redirected depends on the
// registry and on the library.
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "patch/registry.h"
#include "symbols/symbol_db.h"

namespace host::patch {

enum class XdkOutcome : uint8_t {
    Untouched,    // redirect=no: only reached from inside the XDK
    Registered,   // a host replacement exists: JMP to it
    Native,       // XAPILIB outside the XPP section: the original code runs (spec M2-D1)
    Trapped,      // XPP, D3D8, DSOUND, XGRAPHC (or any other library): JMP to a trap stub until replaced
};

struct XdkDecision {
    const symbols::XdkSym* sym = nullptr;
    XdkOutcome outcome = XdkOutcome::Untouched;
};

// The functions.csv section of XAPI's USB, input and memory-unit stack (0x001BC7C0-0x001C3F57). It drives hardware
// the host does not have, so its entry points are stubbed instead of run natively (spec M2 §5).
constexpr const char* kXppSection = "XPP";

XdkOutcome decide_xdk(const symbols::XdkSym& x, const std::string& section, const Registry& registry);
// One decision per xdk.csv row, in file order. A row's section is the one of the functions.csv function containing
// its address ("" if none).
std::vector<XdkDecision> plan_xdk(const symbols::SymbolDb& syms, const Registry& registry);
// Entry addresses whose first bytes get a JMP (Registered or Trapped). Their fs: sites disappear behind it, so the
// fs: pass skips exactly these functions and rewrites the ones that run natively (spec M2 §3.3).
std::set<uint32_t> patched_functions(const std::vector<XdkDecision>& plan);

struct XdkCounts {
    size_t registered = 0;
    size_t trapped = 0;
    size_t native = 0;
};

}  // namespace host::patch
```

`host/patch/policy.cpp`:

```cpp
#include "patch/policy.h"

namespace host::patch {

XdkOutcome decide_xdk(const symbols::XdkSym& x, const std::string& section, const Registry& registry) {
    if (!x.redirect) return XdkOutcome::Untouched;
    if (registry.xdk(x.name)) return XdkOutcome::Registered;
    if (x.library == "XAPILIB" && section != kXppSection) return XdkOutcome::Native;
    return XdkOutcome::Trapped;
}

std::vector<XdkDecision> plan_xdk(const symbols::SymbolDb& syms, const Registry& registry) {
    std::vector<XdkDecision> plan;
    plan.reserve(syms.xdk().size());
    for (const symbols::XdkSym& x : syms.xdk()) {
        const symbols::FunctionSym* f = syms.function_containing(x.address);
        plan.push_back({&x, decide_xdk(x, f ? f->section : std::string(), registry)});
    }
    return plan;
}

std::set<uint32_t> patched_functions(const std::vector<XdkDecision>& plan) {
    std::set<uint32_t> out;
    for (const XdkDecision& d : plan) {
        if (d.outcome == XdkOutcome::Registered || d.outcome == XdkOutcome::Trapped) out.insert(d.sym->address);
    }
    return out;
}

}  // namespace host::patch
```

- [ ] **Step 5: Replace `apply_xdk_redirects` with `apply_xdk_plan`**

`host/patch/redirect.h`:
- Add `#include "patch/policy.h"` and `#include "patch/registry.h"`.
- Delete the declarations of `redirect_targets` and `apply_xdk_redirects`.
- Change the `apply_fs_rewrites` comment and parameter name: `redirected` becomes `patched`, and the comment says "Rewrites every class=kpcr site whose function is not in `patched` (the functions apply_xdk_plan puts a JMP on; spec §6.2 step 5, M2 §3.3)".
- Add:

```cpp
// Applies the policy decisions (spec M2 §3.3). For each Registered or Trapped row: verifies the prologue bytes,
// then writes JMP rel32 to the registered host function or to a new Xdk trap stub. Native and Untouched rows are
// left alone. A Registered row's xdk.csv callconv must equal its registry entry's convention, because the JMP
// hands the caller's stack to the replacement unchanged. If `log` is not null, appends the 5 original bytes of
// each JMP. `counts` receives the number of rows of each outcome.
bool apply_xdk_plan(const std::vector<XdkDecision>& plan, const Registry& registry, loader::VaSpan mem,
                    TrapTable& traps, XdkCounts& counts, std::string& err, std::vector<PatchRecord>* log = nullptr);
```

`host/patch/redirect.cpp`:
- Delete `redirect_targets` and `apply_xdk_redirects`.
- In `apply_fs_rewrites`, rename the parameter `redirected` to `patched`. Change the skip comment to: "Sites inside patched functions disappear behind the JMP that apply_xdk_plan writes, so rewriting them would just clobber bytes that pass owns. Natively-run XAPI functions are not in `patched`, so their sites are rewritten (spec M2 §3.3)."
- Rename the dynamic-site error text to `"register-relative (dynamic) fs: accesses outside patched functions:"`.
- Add:

```cpp
bool apply_xdk_plan(const std::vector<XdkDecision>& plan, const Registry& registry, loader::VaSpan mem,
                    TrapTable& traps, XdkCounts& counts, std::string& err, std::vector<PatchRecord>* log) {
    counts = {};
    for (const XdkDecision& d : plan) {
        const symbols::XdkSym& x = *d.sym;
        if (d.outcome == XdkOutcome::Untouched) continue;
        if (d.outcome == XdkOutcome::Native) {
            ++counts.native;
            continue;
        }
        uint8_t* p = mem.ptr(x.address, uint32_t(x.prologue.size()));
        if (!p || x.prologue.size() < kJmpRel32Length) {
            err = "XDK function " + x.name + " at " + symbols::hex8(x.address) + " cannot be patched";
            return false;
        }
        // Also what rejects a second application: the entry then starts with E9, not the prologue.
        if (std::memcmp(p, x.prologue.data(), x.prologue.size()) != 0) {
            err = "prologue mismatch at " + symbols::hex8(x.address) + " (" + x.name + "): expected " +
                  hex_bytes(x.prologue.data(), x.prologue.size()) + ", found " + hex_bytes(p, x.prologue.size());
            return false;
        }
        uint32_t target = 0;
        if (d.outcome == XdkOutcome::Registered) {
            const Replacement* r = registry.xdk(x.name);
            if (!r || x.callconv != callconv_name(r->conv)) {
                err = "XDK function " + x.name + ": xdk.csv callconv is '" + x.callconv + "' but the registry entry is " +
                      (r ? callconv_name(r->conv) : "missing") +
                      "; check the convention in Ghidra, set it on the function and re-export symbols/";
                return false;
            }
            target = r->target;
            ++counts.registered;
        } else {
            target = traps.make_stub({TrapKind::Xdk, x.name, x.address});
            ++counts.trapped;
        }
        // `jmp target` rather than `call`: the caller's return address and stack arguments stay exactly as the
        // original function would have seen them (see TrapHandler's "called from" in trap.h).
        const auto jmp = encode_rel32(kOpJmpRel32, uintptr_t(p), target);
        // Only the JMP's 5 bytes are overwritten, so only those need backing up (the prologue was just verified).
        if (log) log->push_back({x.address, std::vector<uint8_t>(p, p + jmp.size())});
        write_with_nops(p, jmp, jmp.size());
        flush_icache(p, jmp.size());
    }
    return true;
}
```

In `host/CMakeLists.txt`, add `target_sources(jsrf_host_core PRIVATE patch/registry.cpp patch/policy.cpp)`.

- [ ] **Step 6: Point kernel thunks at registered implementations**

`host/loader/kernel_thunks.h`:
- Add `#include <functional>`, `#include <xkrnl/exports.h>` and `#include "patch/registry.h"`.
- Replace the `patch_kernel_thunks` declaration and its comment with:

```cpp
// Gives the storage a data export's thunk slot points at (KeTickCount, ...). It must stay valid for the life of
// the process. Returns nullptr if there is none.
using DataExportStorage = std::function<void*(const xkrnl::KernelExport&)>;

struct KernelThunkCounts {
    size_t implemented = 0;   // function slots pointing at a registered implementation
    size_t trapped = 0;       // function slots pointing at a trap stub
    size_t data = 0;          // data slots pointing at storage
};

// Walks the thunk table at thunk_va until a zero entry. Each `0x80000000 | ordinal` entry becomes the address of:
//   - the registered implementation (spec M2 §3.3), for a function the registry has;
//   - a kernel trap stub, for any other function;
//   - storage from `data_storage`, for a data export.
// Fails on ordinals missing from the xkrnl table, on entries without the high bit, and on data exports without
// storage.
bool patch_kernel_thunks(VaSpan mem, uint32_t thunk_va, const patch::Registry& registry, patch::TrapTable& traps,
                         const DataExportStorage& data_storage, KernelThunkCounts& counts, std::string& err);
```
  Keep `struct KernelData`; Task 5 removes it.

`host/loader/kernel_thunks.cpp`:
- Change the definition's signature to match.
- Replace `patched = 0;` with `counts = {};`.
- Replace the target selection and `++patched;` with:

```cpp
        // Function imports are called through the thunk, so they point at code: the registered implementation,
        // or a trap stub. Data imports (KeTickCount etc.) are read through the thunk, so they point at storage.
        uint32_t target = 0;
        if (e->kind == xkrnl::ExportKind::Function) {
            if (const patch::Replacement* r = registry.kernel(ordinal)) {
                target = r->target;
                ++counts.implemented;
            } else {
                target = traps.make_stub({patch::TrapKind::Kernel, e->name, ordinal});
                ++counts.trapped;
            }
        } else {
            void* storage = data_storage(*e);
            if (!storage) {
                err = std::string("no storage for kernel data export ") + e->name;
                return false;
            }
            target = uint32_t(uintptr_t(storage));
            ++counts.data;
        }
        std::memcpy(p, &target, 4);
```

- [ ] **Step 7: Use the registry and the policy in `boot()`**

In `host/boot.cpp`:
- Add `#include <memory>`, `#include "patch/policy.h"` and `#include "patch/registry.h"`.
- Replace everything from the `// Steps 7-9: patch the code.` comment through the `log::write(... "patched %zu fs: sites, ..." ...);` statement with:

```cpp
    // The replacement registry (spec M2 §3.3): every kernel function xkrnl implements. (XDK replacements are
    // added in Task 11.)
    patch::Registry registry;
    for (const xkrnl::Implementation& impl : xkrnl::implementations()) {
        if (!registry.add_kernel(impl.ordinal, impl.function, impl.conv, err)) return fail("registry: " + err);
    }

    // Steps 7-9: patch the code. The policy decides each XDK function first (spec M2 §3.3); then fs: rewrites run,
    // then XDK patches, then kernel thunks.
    //  - The fs: pass skips the functions that get a JMP (registered or trapped): their bodies are replaced, so
    //    rewriting inside them would be pointless. Natively-run XAPI functions (GetLastError, SetLastError, ...)
    //    keep their bodies, so their fs: sites are rewritten.
    //  - The two code passes verify the original bytes at their patch sites before writing. A site that overlaps
    //    a JMP's 5 bytes can only come from a misattributed fs: site (recorded under the wrong function). With
    //    fs: first, the XDK pass then fails its prologue check, so the problem is reported loudly instead of
    //    silently corrupting code.
    //  - The kernel-thunk pass is not order-sensitive: it rewrites entries of the thunk data table
    //    (spec §4: 0x001C3F60), which no code patch overlaps.
    //  - Both code passes record the bytes they overwrite in the runtime's patch log (spec §12.2 item 5).
    const std::vector<patch::XdkDecision> plan = patch::plan_xdk(syms, registry);
    size_t fs_sites = 0;
    if (!patch::apply_fs_rewrites(syms.fs_accesses(), patch::patched_functions(plan), mem, rt.arena(),
                                  runtime::fake_kpcr_tls_slot(), fs_sites, err, &rt.patch_log()))
        return fail(err + " (" + cert + ")");
    patch::XdkCounts xdk_counts;
    if (!patch::apply_xdk_plan(plan, registry, mem, rt.traps(), xdk_counts, err, &rt.patch_log()))
        return fail(err + " (" + cert + ")");
    // Data exports point at zeroed host storage for now (Task 5 moves them into the kernel).
    const loader::DataExportStorage data_storage = [&rt](const xkrnl::KernelExport& e) -> void* {
        rt.kernel_data().blocks.push_back(std::make_unique<uint8_t[]>(e.data_size));
        return rt.kernel_data().blocks.back().get();
    };
    loader::KernelThunkCounts kernel_counts;
    if (!loader::patch_kernel_thunks(mem, img.kernel_thunk_address, registry, rt.traps(), data_storage, kernel_counts,
                                     err))
        return fail(err + " (" + cert + ")");
    // The startup counts line (spec M2 §3.3). Data exports count as implemented: they point at real storage.
    log::write(log::Level::Info, "patched %zu fs: sites; XDK: %zu registered, %zu trapped, %zu native; kernel: %zu "
               "implemented, %zu trapped", fs_sites, xdk_counts.registered, xdk_counts.trapped, xdk_counts.native,
               kernel_counts.implemented + kernel_counts.data, kernel_counts.trapped);
```

- [ ] **Step 8: Build, run, and record the new frontier**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```
```powershell
& "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\host\jsrf.exe" --xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe" --log "$env:TEMP\jsrf_t4.log"; "exit=$LASTEXITCODE"; Get-Content "$env:TEMP\jsrf_t4.log"
```
Expected: `exit=122`, and the log contains:
```
patched 24 fs: sites; XDK: 0 registered, 187 trapped, 66 native; kernel: 10 implemented, 110 trapped
TRAP kernel PsCreateSystemThreadEx (ordinal 255) called from 0x00147F92 [CreateThread+0x3F]
```
If either line differs, stop and find out why before going on: the counts come from the facts at the top of this plan. Then write the trap line (and nothing else) into `tests/golden/boot_frontier.txt`, with a trailing newline, and run the full suite:
```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```
Expected: all pass, including both integration cases. Then the x64 preset in a separate call.

- [ ] **Step 9: Update the docs**

`symbols/gap_notes.md`, at the end of the native-root section, add this paragraph:
```
**M2 policy (spec M2-D2, §3.3, §3.4).** Since M2, `redirect=yes` means "may be redirected", not "is redirected". The host patches a `redirect=yes` function only when the replacement registry has it, or when it is in the XPP section or in D3D8, DSOUND or XGRAPHC (then it traps). Every other `redirect=yes` XAPILIB function, including the two overrides above, runs natively. The native-root rule still holds as stated; no override changes are needed.
```

`README.md`:
- Status paragraph: replace it with:
```
**Status: milestone M2 in progress.** The host loads and patches the XBE, runs the original startup code (native XAPI on our own Xbox kernel) and stops at the first call that isn't implemented yet. M2 ends when that call is `Direct3D_CreateDevice`. Nothing is playable yet. The roadmap is in the [architecture spec](docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md) (§11, milestones) and the [M2 spec](docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md).
```
- Replace the "**What you'll see at milestone M1.**" paragraph, its trap line block and the sentence after it, up to (not including) "If the host crashes instead", with:
```
**What you'll see.** The log shows the XBE being identified, then a line counting what was patched. For example (the numbers move as M2 progresses):

    patched 24 fs: sites; XDK: 0 registered, 187 trapped, 66 native; kernel: 10 implemented, 110 trapped

- *registered*: XDK functions replaced by our code;
- *trapped*: functions that stop the game with a trap until they are implemented;
- *native*: original XAPI functions that run unmodified;
- *kernel ... implemented*: kernel functions and variables we provide.

The run ends with a `TRAP` line naming the first missing function and where the game called it from. The current one is in `tests/golden/boot_frontier.txt`. The next implementation step starts from there.
```
- In the Tests table, change the `integration` row's text to: `Needs -Xbe. Boots the real XBE five times and checks that each run stops at the frontier trap in tests/golden/boot_frontier.txt, plus that the host refuses a corrupted patch table`.

- [ ] **Step 10: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add host/patch/registry.h host/patch/registry.cpp host/patch/policy.h host/patch/policy.cpp host/patch/redirect.h host/patch/redirect.cpp host/loader/kernel_thunks.h host/loader/kernel_thunks.cpp host/CMakeLists.txt host/boot.cpp libs/xkrnl tests/CMakeLists.txt tests/host/test_patching.cpp tests/host/test_registry_policy.cpp tests/xkrnl/test_implementations.cpp tests/integration/test_boot.cpp tests/golden/boot_frontier.txt symbols/gap_notes.md README.md
git -c user.email="jaylon@kobo.io" commit -m "Add the replacement registry and per-library patch policy (spec M2-D2)

Unregistered XAPILIB outside XPP now runs natively; XPP/D3D8/DSOUND/XGRAPHC
trap. fs: rewrites skip only patched functions. New frontier:
TRAP kernel PsCreateSystemThreadEx (ordinal 255) called from 0x00147F92.
Integration test renamed to boot/boot_frontier.txt; the refusal test now
corrupts a D3D8 row.

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---


## Task 5: Kernel core — types, objects and handles, the dispatcher, IRQL, data exports

Spec: M2 §4 (structures), §4.1, §4.2, M2-D7, risk M2-R6. Rulings R3 and R4.

**Files:**
- Create:
  - headers: `libs/xkrnl/include/xkrnl/xbox_types.h`, `libs/xkrnl/include/xkrnl/status.h`, `libs/xkrnl/include/xkrnl/functions.h`;
  - sources: `libs/xkrnl/src/time_util.h`, `libs/xkrnl/src/ob.h`, `libs/xkrnl/src/ob.cpp`, `libs/xkrnl/src/data_exports.h`, `libs/xkrnl/src/data_exports.cpp`, `libs/xkrnl/src/ke_dispatcher.h`, `libs/xkrnl/src/ke_dispatcher.cpp`, `libs/xkrnl/src/ke_irql.cpp`;
  - tests: `tests/xkrnl/kernel_fixture.h`, `tests/xkrnl/test_types.cpp`, `tests/xkrnl/test_ob.cpp`, `tests/xkrnl/test_dispatcher.cpp`, `tests/xkrnl/test_irql.cpp`.
- Modify: `libs/xkrnl/include/xkrnl/kernel.h`, `libs/xkrnl/src/kernel_state.h`, `libs/xkrnl/src/kernel.cpp`, `libs/xkrnl/src/thread_context.h`, `libs/xkrnl/src/thread_context.cpp`, `libs/xkrnl/src/implementations.cpp`, `libs/xkrnl/CMakeLists.txt`, `host/loader/kernel_thunks.h`, `host/runtime/host_runtime.h`, `host/boot.cpp`, `tests/host/test_patching.cpp`, `tests/CMakeLists.txt`, `docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md`

**Interfaces:**
- Consumes: Task 2 (`KernelState`, `ThreadContext`, `ThreadManager`, `LowPool`), Task 4 (`implementations()`, `implementation_entry`).
- Produces:
  - `xkrnl/xbox_types.h`:
    - scalar types: `NTSTATUS`, `BOOLEAN`, `UCHAR`, `CCHAR`, `CSHORT`, `USHORT`, `LONG`, `ULONG`, `ULONG_PTR`, `SIZE_T`, `ACCESS_MASK`, `KIRQL`, `KPROCESSOR_MODE`, `HANDLE`, `PVOID`;
    - `PASSIVE_LEVEL`, `APC_LEVEL`, `DISPATCH_LEVEL`;
    - structures: `LARGE_INTEGER{QuadPart}`, `LIST_ENTRY`, `STRING`/`ANSI_STRING`/`OBJECT_STRING`, `OBJECT_ATTRIBUTES`, `IO_STATUS_BLOCK`, `DISPATCHER_HEADER`, `KEVENT`, `KDPC`, `KTIMER`, `RTL_CRITICAL_SECTION`, `OBJECT_TYPE`, `OBJECT_HEADER`;
    - callbacks: `PIO_APC_ROUTINE`, `PKDEFERRED_ROUTINE`, `PKSTART_ROUTINE`, `PKSYSTEM_ROUTINE`;
    - enums: `KOBJECTS`, `EVENT_TYPE`, `WAIT_TYPE`, `TIMER_TYPE`;
    - constants: `OBJ_CASE_INSENSITIVE`, `kMaximumWaitObjects`.
  - `xkrnl/status.h`: the `STATUS_*` constants used by Tasks 5–10, and `nt_success(NTSTATUS)`.
  - `xkrnl/functions.h`: the guest-callable functions; this task adds `NtClose`, `ObReferenceObjectByHandle`, `ObfDereferenceObject`, `NtCreateEvent`, `NtSetEvent`, `NtClearEvent`, `KeSetEvent`, `KeWaitForSingleObject`, `NtWaitForSingleObject`, `NtWaitForSingleObjectEx`, `NtWaitForMultipleObjectsEx`, `KfRaiseIrql`, `KfLowerIrql`, `KeRaiseIrqlToDpcLevel`.
  - `Kernel::data_export(uint32_t ordinal)`.
  - Internal:
    - `detail::ObjectManager` (types `event_type`, `thread_type`, `file_type`, `symbolic_link_type`; `create`, `insert_handle`, `reference_by_handle`, `reference`, `dereference`, `close`, `type_of`, `header_of`, `open_handles`) and `detail::ObjectType{guest, name, destroy}`;
    - `detail::DataExports{get}`, `detail::data_ordinal::*`;
    - `detail::Dispatcher` (`lock`, `unlock`, `held_by_current_thread`, `sleep_locked`, `wake_waiters`, `wait`, `queue_user_apc`, `set_event`, `reset_event`, `signal`), `detail::UserApc{routine, context, iosb}`;
    - `detail::init_dispatcher_header`, `detail::is_waitable`, `detail::waitable_header`;
    - `detail::current_thread()`, `detail::warn_once(const char* function, uint32_t value, const char* what)`;
    - `detail::raise_irql`, `detail::lower_irql`;
    - `detail::system_time_100ns()`, `detail::kUnixEpochIn100ns`;
    - `KernelState` gains `ob`, `dispatcher`, `dispatch_lock`, `data`.

- [ ] **Step 1: Check the signatures in Ghidra**

For each function below, find one call site in XAPI and confirm the argument count and order. Use `mcp__ghidra__get_xrefs_to` on its thunk slot address from `symbols/kernel_imports.csv`, then `mcp__ghidra__disassemble_function` on the caller. The arguments are the `PUSH`es before `CALL dword ptr [slot]`; fastcall ones load ECX/EDX instead. Expected:

| Function | Conv | Arguments (first to last) |
|---|---|---|
| NtClose | stdcall | Handle |
| ObReferenceObjectByHandle | stdcall | Handle, ObjectType, ReturnedObject |
| ObfDereferenceObject | fastcall | Object (ECX) |
| NtCreateEvent | stdcall | EventHandle*, ObjectAttributes*, EventType, InitialState |
| NtSetEvent | stdcall | EventHandle, PreviousState* |
| NtClearEvent | stdcall | EventHandle |
| KeSetEvent | stdcall | Event*, Increment, Wait |
| KeWaitForSingleObject | stdcall | Object, WaitReason, WaitMode, Alertable, Timeout* |
| NtWaitForSingleObject | stdcall | Handle, Alertable, Timeout* |
| NtWaitForSingleObjectEx | stdcall | Handle, WaitMode, Alertable, Timeout* |
| NtWaitForMultipleObjectsEx | stdcall | Count, Handles*, WaitType, WaitMode, Alertable, Timeout* |
| KfRaiseIrql | fastcall | NewIrql (CL); returns the old IRQL in AL |
| KfLowerIrql | fastcall | NewIrql (CL) |
| KeRaiseIrqlToDpcLevel | stdcall | none; returns the old IRQL in AL |

If a function has no caller in the XBE, say so in the comment above its declaration ("no caller in default.xbe; XDK prototype"). If Ghidra disagrees with the table, Ghidra wins: change the declaration, and note it in the commit message.

- [ ] **Step 2: Write the failing tests**

`tests/xkrnl/kernel_fixture.h`:

```cpp
#pragma once
// One fresh kernel per test case, current while the fixture lives, with its own temporary data and userdata
// folders (spec M2 §7: kernel tests call the kernel functions directly, with Xbox-layout structures).
#include <xkrnl/kernel.h>
#include <xkrnl/xbox_types.h>

#include <filesystem>
#include <memory>
#include <random>
#include <string>
#include <system_error>

struct KernelFixture {
    std::filesystem::path root;
    std::unique_ptr<xkrnl::Kernel> kernel;

    explicit KernelFixture(xkrnl::HostHooks hooks = {}) {
        root = std::filesystem::temp_directory_path() / ("xkrnl_test_" + std::to_string(std::random_device{}()));
        std::filesystem::create_directories(root / "data");
        std::filesystem::create_directories(root / "userdata");
        xkrnl::Config config;
        config.data_dir = utf8(root / "data");
        config.userdata_dir = utf8(root / "userdata");
        kernel = std::make_unique<xkrnl::Kernel>(std::move(config), hooks);
        kernel->make_current();
    }
    ~KernelFixture() {
        kernel.reset();
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    }
    KernelFixture(const KernelFixture&) = delete;
    KernelFixture& operator=(const KernelFixture&) = delete;

    static std::string utf8(const std::filesystem::path& p) {
        const auto s = p.u8string();
        return std::string(s.begin(), s.end());
    }
};

// An OBJECT_STRING over its own copy of `text`, for passing Xbox names to kernel functions.
struct XString {
    std::string text;
    xkrnl::OBJECT_STRING str{};
    explicit XString(std::string t) : text(std::move(t)) {
        str.Length = xkrnl::USHORT(text.size());
        str.MaximumLength = xkrnl::USHORT(text.size());
        str.Buffer = text.data();
    }
    XString(const XString&) = delete;
    XString& operator=(const XString&) = delete;
    xkrnl::OBJECT_STRING* get() { return &str; }
};

// Relative timeouts are negative counts of 100 ns.
inline xkrnl::LARGE_INTEGER relative_ms(int64_t ms) {
    return xkrnl::LARGE_INTEGER{-ms * 10000};
}
```

`tests/xkrnl/test_types.cpp`:

```cpp
#include <doctest/doctest.h>
#include <xkrnl/xbox_types.h>

#include "ke_dispatcher.h"

using namespace xkrnl;

TEST_CASE("Xbox structures have their XDK sizes") {
#if XKRNL_XBOX_LAYOUT
    // The static_asserts in xbox_types.h are the real check; these document the sizes in test output.
    CHECK(sizeof(OBJECT_ATTRIBUTES) == 12);
    CHECK(sizeof(IO_STATUS_BLOCK) == 8);
    CHECK(sizeof(DISPATCHER_HEADER) == 16);
    CHECK(sizeof(KDPC) == 28);
    CHECK(sizeof(KTIMER) == 40);
    CHECK(sizeof(RTL_CRITICAL_SECTION) == 28);
    CHECK(sizeof(OBJECT_TYPE) == 0x1C);
    CHECK(sizeof(OBJECT_HEADER) == 0x10);
#else
    MESSAGE("Xbox layouts need 32-bit pointers; only the x86 build checks them");
#endif
}

TEST_CASE("init_dispatcher_header makes an empty, self-linked wait list") {
    KEVENT e{};
    detail::init_dispatcher_header(e.Header, EventSynchronizationObject, sizeof(KEVENT) / 4, 1);
    CHECK(e.Header.Type == EventSynchronizationObject);
    CHECK(e.Header.Size == 4);
    CHECK(e.Header.SignalState == 1);
    CHECK(e.Header.WaitListHead.Flink == &e.Header.WaitListHead);
    CHECK(e.Header.WaitListHead.Blink == &e.Header.WaitListHead);
    CHECK(detail::is_waitable(e.Header));
    DISPATCHER_HEADER mutant{};
    mutant.Type = 2;   // MutantObject: nothing in JSRF's imports creates one (ruling R4)
    CHECK_FALSE(detail::is_waitable(mutant));
}
```

`tests/xkrnl/test_ob.cpp`:

```cpp
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>

#include "kernel_fixture.h"
#include "kernel_state.h"

using namespace xkrnl;

TEST_CASE("handles are multiples of 4, carry the object's type, and closing frees the object") {
    KernelFixture f;
    detail::KernelState& k = detail::state();
    auto* event_type = static_cast<OBJECT_TYPE*>(f.kernel->data_export(16));    // ExEventObjectType
    auto* thread_type = static_cast<OBJECT_TYPE*>(f.kernel->data_export(259));  // PsThreadObjectType
    REQUIRE(event_type != nullptr);
    REQUIRE(thread_type != nullptr);
    const size_t pool_before = k.pool.bytes_in_use();

    HANDLE h = nullptr;
    REQUIRE(NtCreateEvent(&h, nullptr, NotificationEvent, TRUE) == STATUS_SUCCESS);
    CHECK(h != nullptr);
    CHECK(uintptr_t(h) % 4 == 0);
    CHECK(k.ob.open_handles() == 1);

    PVOID body = nullptr;
    REQUIRE(ObReferenceObjectByHandle(h, event_type, &body) == STATUS_SUCCESS);
    const OBJECT_HEADER* header = detail::ObjectManager::header_of(body);
    CHECK(header->PointerCount == 2);   // the handle's reference and ours
    CHECK(header->HandleCount == 1);
    CHECK(header->Type == event_type);
    CHECK(reinterpret_cast<const uint8_t*>(body) - reinterpret_cast<const uint8_t*>(header) == sizeof(OBJECT_HEADER));
    CHECK(static_cast<KEVENT*>(body)->Header.SignalState == 1);
    CHECK(uintptr_t(body) < 0x80000000u);

    PVOID wrong = &h;
    CHECK(ObReferenceObjectByHandle(h, thread_type, &wrong) == STATUS_OBJECT_TYPE_MISMATCH);
    CHECK(wrong == nullptr);
    ObfDereferenceObject(body);
    CHECK(header->PointerCount == 1);

    CHECK(NtClose(h) == STATUS_SUCCESS);
    CHECK(NtClose(h) == STATUS_INVALID_HANDLE);
    CHECK(ObReferenceObjectByHandle(h, nullptr, &body) == STATUS_INVALID_HANDLE);
    CHECK(ObReferenceObjectByHandle(reinterpret_cast<HANDLE>(uintptr_t(6)), nullptr, &body) == STATUS_INVALID_HANDLE);
    CHECK(k.ob.open_handles() == 0);
    CHECK(k.pool.bytes_in_use() == pool_before);   // the object's memory went back to the pool
}

TEST_CASE("an object stays alive after its handle is closed while a reference remains") {
    KernelFixture f;
    HANDLE h = nullptr;
    REQUIRE(NtCreateEvent(&h, nullptr, SynchronizationEvent, FALSE) == STATUS_SUCCESS);
    PVOID body = nullptr;
    REQUIRE(ObReferenceObjectByHandle(h, nullptr, &body) == STATUS_SUCCESS);
    REQUIRE(NtClose(h) == STATUS_SUCCESS);
    // Still usable through the pointer: signal it and wait on it.
    CHECK(KeSetEvent(static_cast<KEVENT*>(body), 0, FALSE) == 0);
    LARGE_INTEGER zero{0};
    CHECK(KeWaitForSingleObject(body, 0, 0, FALSE, &zero) == STATUS_WAIT_0);
    ObfDereferenceObject(body);
}

TEST_CASE("named events are not supported yet (ruling R6)") {
    KernelFixture f;
    XString name("\\BaseNamedObjects\\test");
    OBJECT_ATTRIBUTES attributes{nullptr, name.get(), OBJ_CASE_INSENSITIVE};
    HANDLE h = nullptr;
    CHECK(NtCreateEvent(&h, &attributes, NotificationEvent, FALSE) == STATUS_NOT_IMPLEMENTED);
    CHECK(h == nullptr);
}

TEST_CASE("data exports are kernel-owned storage below 2 GB (rulings R3, M2 §4.4)") {
    KernelFixture f;
    void* event_type = f.kernel->data_export(16);
    void* thread_type = f.kernel->data_export(259);
    void* tick = f.kernel->data_export(156);   // KeTickCount
    CHECK(event_type != thread_type);
    REQUIRE(tick != nullptr);
    CHECK(*static_cast<uint32_t*>(tick) == 0);
    CHECK(f.kernel->data_export(156) == tick);   // the same storage every time
    CHECK(uintptr_t(tick) < 0x80000000u);
    CHECK(f.kernel->data_export(187) == nullptr);   // NtClose is a function
    CHECK(f.kernel->data_export(5) == nullptr);     // not imported
}
```

`tests/xkrnl/test_dispatcher.cpp`:

```cpp
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>
#include <xplat/xplat.h>

#include <atomic>
#include <thread>
#include <vector>

#include "kernel_fixture.h"
#include "kernel_state.h"

using namespace xkrnl;

namespace {

KEVENT make_event(EVENT_TYPE type, bool signaled) {
    KEVENT e{};
    detail::init_dispatcher_header(e.Header, UCHAR(type), sizeof(KEVENT) / 4, signaled ? 1 : 0);
    return e;
}

int g_apc_calls = 0;
PVOID g_apc_context = nullptr;
IO_STATUS_BLOCK* g_apc_iosb = nullptr;
void XBOXAPI record_apc(PVOID context, IO_STATUS_BLOCK* iosb, ULONG) {
    ++g_apc_calls;
    g_apc_context = context;
    g_apc_iosb = iosb;
}

}  // namespace

TEST_CASE("KeWaitForSingleObject: poll, relative timeout, and a signal from another thread") {
    KernelFixture f;
    KEVENT e = make_event(SynchronizationEvent, false);
    LARGE_INTEGER zero{0};
    CHECK(KeWaitForSingleObject(&e, 0, 0, FALSE, &zero) == STATUS_TIMEOUT);
    LARGE_INTEGER twenty_ms = relative_ms(20);
    const uint64_t before = xplat_monotonic_ns();
    CHECK(KeWaitForSingleObject(&e, 0, 0, FALSE, &twenty_ms) == STATUS_TIMEOUT);
    CHECK(xplat_monotonic_ns() - before >= 19'000'000);

    std::thread setter([&] {
        xplat_sleep_ns(20'000'000);
        KeSetEvent(&e, 0, FALSE);
    });
    CHECK(KeWaitForSingleObject(&e, 0, 0, FALSE, nullptr) == STATUS_WAIT_0);   // null timeout: forever
    setter.join();
    CHECK(e.Header.SignalState == 0);   // a synchronization event resets when it satisfies a wait
}

TEST_CASE("an absolute timeout in the past returns at once") {
    KernelFixture f;
    KEVENT e = make_event(NotificationEvent, false);
    LARGE_INTEGER past{detail::system_time_100ns() - 10'000'000};   // one second ago
    CHECK(KeWaitForSingleObject(&e, 0, 0, FALSE, &past) == STATUS_TIMEOUT);
}

TEST_CASE("a notification event releases every waiter and stays signaled until cleared") {
    KernelFixture f;
    HANDLE h = nullptr;
    REQUIRE(NtCreateEvent(&h, nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    std::atomic<int> woke{0};
    std::vector<std::thread> waiters;
    for (int i = 0; i < 3; ++i) {
        waiters.emplace_back([&] {
            if (NtWaitForSingleObject(h, FALSE, nullptr) == STATUS_WAIT_0) ++woke;
        });
    }
    xplat_sleep_ns(30'000'000);
    CHECK(woke == 0);
    LONG previous = -1;
    CHECK(NtSetEvent(h, &previous) == STATUS_SUCCESS);
    CHECK(previous == 0);
    for (auto& w : waiters) w.join();
    CHECK(woke == 3);
    LARGE_INTEGER zero{0};
    CHECK(NtWaitForSingleObject(h, FALSE, &zero) == STATUS_WAIT_0);    // still signaled
    CHECK(NtClearEvent(h) == STATUS_SUCCESS);
    CHECK(NtWaitForSingleObjectEx(h, 1, FALSE, &zero) == STATUS_TIMEOUT);
    CHECK(NtClose(h) == STATUS_SUCCESS);
}

TEST_CASE("a synchronization event releases exactly one waiter per signal") {
    KernelFixture f;
    HANDLE h = nullptr;
    REQUIRE(NtCreateEvent(&h, nullptr, SynchronizationEvent, FALSE) == STATUS_SUCCESS);
    std::atomic<int> woke{0};
    auto waiter = [&] {
        LARGE_INTEGER timeout = relative_ms(300);
        if (NtWaitForSingleObject(h, FALSE, &timeout) == STATUS_WAIT_0) ++woke;
    };
    std::thread a(waiter), b(waiter);
    xplat_sleep_ns(30'000'000);
    CHECK(NtSetEvent(h, nullptr) == STATUS_SUCCESS);
    a.join();
    b.join();
    CHECK(woke == 1);
    NtClose(h);
}

TEST_CASE("NtWaitForMultipleObjectsEx: WaitAny returns the index, WaitAll needs every object at once") {
    KernelFixture f;
    HANDLE a = nullptr, b = nullptr;
    REQUIRE(NtCreateEvent(&a, nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    REQUIRE(NtCreateEvent(&b, nullptr, NotificationEvent, TRUE) == STATUS_SUCCESS);
    HANDLE both[2] = {a, b};
    LARGE_INTEGER zero{0};
    CHECK(NtWaitForMultipleObjectsEx(2, both, WaitAny, 1, FALSE, &zero) == STATUS_WAIT_0 + 1);
    CHECK(NtWaitForMultipleObjectsEx(2, both, WaitAll, 1, FALSE, &zero) == STATUS_TIMEOUT);
    REQUIRE(NtSetEvent(a, nullptr) == STATUS_SUCCESS);
    CHECK(NtWaitForMultipleObjectsEx(2, both, WaitAll, 1, FALSE, &zero) == STATUS_WAIT_0);
    // MAXIMUM_WAIT_OBJECTS is 64; the count is checked before the array is read.
    CHECK(NtWaitForMultipleObjectsEx(65, both, WaitAny, 1, FALSE, &zero) == STATUS_INVALID_PARAMETER);
    HANDLE bad[2] = {a, reinterpret_cast<HANDLE>(uintptr_t(0x7FF0))};
    CHECK(NtWaitForMultipleObjectsEx(2, bad, WaitAny, 1, FALSE, &zero) == STATUS_INVALID_HANDLE);
    NtClose(a);
    NtClose(b);
}

TEST_CASE("an alertable wait delivers queued user APCs and returns STATUS_USER_APC") {
    KernelFixture f;
    detail::ThreadContext& self = detail::current_thread();
    int marker = 0;
    IO_STATUS_BLOCK iosb{};
    detail::state().dispatcher.queue_user_apc(self, detail::UserApc{&record_apc, &marker, &iosb});
    KEVENT e = make_event(NotificationEvent, false);
    LARGE_INTEGER zero{0};
    g_apc_calls = 0;
    CHECK(KeWaitForSingleObject(&e, 0, 1, FALSE, &zero) == STATUS_TIMEOUT);   // not alertable: the APC waits
    CHECK(g_apc_calls == 0);
    LARGE_INTEGER one_second = relative_ms(1000);
    CHECK(KeWaitForSingleObject(&e, 0, 1, TRUE, &one_second) == STATUS_USER_APC);
    CHECK(g_apc_calls == 1);
    CHECK(g_apc_context == &marker);
    CHECK(g_apc_iosb == &iosb);
}
```

`tests/xkrnl/test_irql.cpp`:

```cpp
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/kpcr.h>
#include <xplat/xplat.h>

#include <atomic>
#include <thread>

#include "kernel_fixture.h"
#include "kernel_state.h"

using namespace xkrnl;

TEST_CASE("KfRaiseIrql and KfLowerIrql keep the KPCR's Irql byte up to date") {
    KernelFixture f;
    detail::ThreadContext& t = detail::current_thread();
    CHECK(KfRaiseIrql(DISPATCH_LEVEL) == PASSIVE_LEVEL);
    CHECK(t.kpcr[kpcr_off::Irql] == DISPATCH_LEVEL);
    CHECK(KeRaiseIrqlToDpcLevel() == DISPATCH_LEVEL);   // already there: nothing changes
    KfLowerIrql(PASSIVE_LEVEL);
    CHECK(t.kpcr[kpcr_off::Irql] == PASSIVE_LEVEL);
}

TEST_CASE("only one thread at a time runs at DISPATCH_LEVEL (spec M2 §4.2)") {
    KernelFixture f;
    std::atomic<bool> other_got_there{false};
    REQUIRE(KfRaiseIrql(DISPATCH_LEVEL) == PASSIVE_LEVEL);
    std::thread other([&] {
        const KIRQL old = KfRaiseIrql(DISPATCH_LEVEL);
        other_got_there = true;
        KfLowerIrql(old);
    });
    xplat_sleep_ns(50'000'000);
    CHECK_FALSE(other_got_there);   // blocked: this thread holds the dispatch lock
    KfLowerIrql(PASSIVE_LEVEL);
    other.join();
    CHECK(other_got_there);
}
```

In `tests/CMakeLists.txt`, add `xkrnl/test_types.cpp xkrnl/test_ob.cpp xkrnl/test_dispatcher.cpp xkrnl/test_irql.cpp` to the xkrnl `target_sources` line.

- [ ] **Step 3: Run the build to see it fail**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```
Expected: `xkrnl/xbox_types.h` (and the other new headers) not found.

- [ ] **Step 4: Write the type headers**

`libs/xkrnl/include/xkrnl/xbox_types.h`:

```cpp
#pragma once
// Xbox kernel types and structures, laid out exactly as in the XDK 4134 kernel headers (spec M2 §4). Each structure
// has static_asserts on its size and field offsets. They only hold where pointers are 32 bits, like on the Xbox
// (XKRNL_XBOX_LAYOUT); elsewhere the same declarations use native pointers and serve the kernel internally.
#include <cstddef>
#include <cstdint>

#include "xkrnl/callconv.h"

#if INTPTR_MAX == INT32_MAX
#define XKRNL_XBOX_LAYOUT 1
#else
#define XKRNL_XBOX_LAYOUT 0
#endif

namespace xkrnl {

// ---- Scalar types --------------------------------------------------------------------------------------------
using NTSTATUS = int32_t;
using BOOLEAN = uint8_t;
using UCHAR = uint8_t;
using CCHAR = int8_t;
using CSHORT = int16_t;
using USHORT = uint16_t;
using LONG = int32_t;
using ULONG = uint32_t;
using ULONG_PTR = uintptr_t;
using SIZE_T = uintptr_t;
using ACCESS_MASK = uint32_t;
using KIRQL = uint8_t;
using KPROCESSOR_MODE = int8_t;   // KernelMode = 0, UserMode = 1
using HANDLE = void*;
using PVOID = void*;

// TRUE and FALSE as the XDK spells them. <windows.h> defines both as macros with the same values; when it is
// included first, these are skipped.
#ifndef FALSE
constexpr BOOLEAN FALSE = 0;
#endif
#ifndef TRUE
constexpr BOOLEAN TRUE = 1;
#endif
constexpr KIRQL PASSIVE_LEVEL = 0;
constexpr KIRQL APC_LEVEL = 1;
constexpr KIRQL DISPATCH_LEVEL = 2;

// ---- Basic structures ----------------------------------------------------------------------------------------

// LARGE_INTEGER: a signed 64-bit value. The XDK declares a union with LowPart/HighPart; only QuadPart is used here,
// and the layout (8 bytes, 8-byte aligned) is the same.
struct LARGE_INTEGER {
    int64_t QuadPart;
};

struct LIST_ENTRY {
    LIST_ENTRY* Flink;
    LIST_ENTRY* Blink;
};

// STRING, also called ANSI_STRING and OBJECT_STRING: counted 8-bit characters, not necessarily NUL-terminated.
struct STRING {
    USHORT Length;          // bytes in use
    USHORT MaximumLength;   // bytes in Buffer
    char* Buffer;
};
using ANSI_STRING = STRING;
using OBJECT_STRING = STRING;

// OBJECT_ATTRIBUTES (Xbox version): unlike NT, there is no Length, SecurityDescriptor or SecurityQualityOfService.
struct OBJECT_ATTRIBUTES {
    HANDLE RootDirectory;
    OBJECT_STRING* ObjectName;
    ULONG Attributes;
};
constexpr ULONG OBJ_CASE_INSENSITIVE = 0x40;

// IO_STATUS_BLOCK. The XDK's first member is a union of NTSTATUS Status and PVOID Pointer; only Status is used.
struct IO_STATUS_BLOCK {
    NTSTATUS Status;
    ULONG_PTR Information;
};

// ---- Callbacks the guest hands to the kernel ------------------------------------------------------------------
struct KDPC;
using PIO_APC_ROUTINE = void(XBOXAPI*)(PVOID ApcContext, IO_STATUS_BLOCK* IoStatusBlock, ULONG Reserved);
using PKDEFERRED_ROUTINE = void(XBOXAPI*)(KDPC* Dpc, PVOID DeferredContext, PVOID SystemArgument1,
                                          PVOID SystemArgument2);
using PKSTART_ROUTINE = void(XBOXAPI*)(PVOID StartContext);
using PKSYSTEM_ROUTINE = void(XBOXAPI*)(PKSTART_ROUTINE StartRoutine, PVOID StartContext);

// ---- Dispatcher objects ---------------------------------------------------------------------------------------

// DISPATCHER_HEADER: the start of every object a thread can wait on.
struct DISPATCHER_HEADER {
    UCHAR Type;          // a KOBJECTS value
    UCHAR Absolute;
    UCHAR Size;          // object size in dwords
    UCHAR Inserted;
    LONG SignalState;    // > 0 means signaled
    LIST_ENTRY WaitListHead;
};

// XDK KOBJECTS values JSRF's imports can create or initialize (ruling R4).
enum KOBJECTS : UCHAR {
    EventNotificationObject = 0,
    EventSynchronizationObject = 1,
    ThreadObject = 6,
    TimerNotificationObject = 8,
    TimerSynchronizationObject = 9,
    DpcObject = 19,
};

// NtCreateEvent's EventType. The values equal the event KOBJECTS above.
enum EVENT_TYPE : ULONG { NotificationEvent = 0, SynchronizationEvent = 1 };
// NtWaitForMultipleObjectsEx's WaitType.
enum WAIT_TYPE : ULONG { WaitAll = 0, WaitAny = 1 };
// KeInitializeTimerEx's Type: added to TimerNotificationObject to give the KOBJECTS value.
enum TIMER_TYPE : ULONG { NotificationTimer = 0, SynchronizationTimer = 1 };
// MAXIMUM_WAIT_OBJECTS in the XDK; renamed because <windows.h> defines that name as a macro.
constexpr ULONG kMaximumWaitObjects = 64;

struct KEVENT {
    DISPATCHER_HEADER Header;
};

struct KDPC {
    CSHORT Type;                // DpcObject
    BOOLEAN Inserted;           // queued and not yet run
    UCHAR Padding;
    LIST_ENTRY DpcListEntry;
    PKDEFERRED_ROUTINE DeferredRoutine;
    PVOID DeferredContext;
    PVOID SystemArgument1;
    PVOID SystemArgument2;
};

struct KTIMER {
    DISPATCHER_HEADER Header;
    uint64_t DueTime;           // interrupt time (100 ns, monotonic) at which it expires
    LIST_ENTRY TimerListEntry;
    KDPC* Dpc;                  // queued when it expires; may be null
    LONG Period;                // milliseconds between expiries; 0 = once
};

// RTL_CRITICAL_SECTION (Xbox version): a synchronization event followed by NT-style counters.
struct RTL_CRITICAL_SECTION {
    DISPATCHER_HEADER Synchronization;   // a synchronization event; waiters block on it
    LONG LockCount;                      // -1 when free; otherwise threads holding or waiting, minus 1
    LONG RecursionCount;
    HANDLE OwningThread;                 // the owner's KTHREAD
};

// ---- Objects --------------------------------------------------------------------------------------------------

// OBJECT_TYPE. Only the address matters here: it is the type's identity. The guest never calls the procedures.
struct OBJECT_TYPE {
    PVOID AllocateProcedure;
    PVOID FreeProcedure;
    PVOID CloseProcedure;
    PVOID DeleteProcedure;
    PVOID ParseProcedure;
    PVOID DefaultObject;
    ULONG PoolTag;
};

// OBJECT_HEADER: sits right before every object body.
struct OBJECT_HEADER {
    LONG PointerCount;
    LONG HandleCount;
    OBJECT_TYPE* Type;
    ULONG Flags;
};

#if XKRNL_XBOX_LAYOUT
static_assert(sizeof(LARGE_INTEGER) == 8 && alignof(LARGE_INTEGER) == 8, "LARGE_INTEGER");
static_assert(sizeof(LIST_ENTRY) == 8, "LIST_ENTRY");
static_assert(sizeof(STRING) == 8 && offsetof(STRING, Buffer) == 4, "STRING");
static_assert(sizeof(OBJECT_ATTRIBUTES) == 12 && offsetof(OBJECT_ATTRIBUTES, ObjectName) == 4 &&
                  offsetof(OBJECT_ATTRIBUTES, Attributes) == 8, "OBJECT_ATTRIBUTES");
static_assert(sizeof(IO_STATUS_BLOCK) == 8 && offsetof(IO_STATUS_BLOCK, Information) == 4, "IO_STATUS_BLOCK");
static_assert(sizeof(DISPATCHER_HEADER) == 16 && offsetof(DISPATCHER_HEADER, SignalState) == 4 &&
                  offsetof(DISPATCHER_HEADER, WaitListHead) == 8, "DISPATCHER_HEADER");
static_assert(sizeof(KEVENT) == 16, "KEVENT");
static_assert(sizeof(KDPC) == 28 && offsetof(KDPC, DpcListEntry) == 4 && offsetof(KDPC, DeferredRoutine) == 0x0C &&
                  offsetof(KDPC, SystemArgument2) == 0x18, "KDPC");
static_assert(sizeof(KTIMER) == 40 && offsetof(KTIMER, DueTime) == 0x10 && offsetof(KTIMER, TimerListEntry) == 0x18 &&
                  offsetof(KTIMER, Dpc) == 0x20 && offsetof(KTIMER, Period) == 0x24, "KTIMER");
static_assert(sizeof(RTL_CRITICAL_SECTION) == 28 && offsetof(RTL_CRITICAL_SECTION, LockCount) == 0x10 &&
                  offsetof(RTL_CRITICAL_SECTION, RecursionCount) == 0x14 &&
                  offsetof(RTL_CRITICAL_SECTION, OwningThread) == 0x18, "RTL_CRITICAL_SECTION");
static_assert(sizeof(OBJECT_TYPE) == 0x1C && offsetof(OBJECT_TYPE, PoolTag) == 0x18, "OBJECT_TYPE");
static_assert(sizeof(OBJECT_HEADER) == 0x10 && offsetof(OBJECT_HEADER, Type) == 8, "OBJECT_HEADER: body at +0x10");
#endif

}  // namespace xkrnl
```

`libs/xkrnl/include/xkrnl/status.h`:

```cpp
#pragma once
// NTSTATUS values the kernel returns. The Xbox kernel uses the standard NT values. Do not include this together with
// <windows.h>: it defines some of the same names (STATUS_TIMEOUT, ...) as macros.
#include "xkrnl/xbox_types.h"

namespace xkrnl {

// NT_SUCCESS: success and informational codes are >= 0; warnings (0x8...) and errors (0xC...) are negative.
constexpr bool nt_success(NTSTATUS s) {
    return s >= 0;
}

constexpr NTSTATUS STATUS_SUCCESS = 0x00000000;
constexpr NTSTATUS STATUS_WAIT_0 = 0x00000000;
constexpr NTSTATUS STATUS_USER_APC = 0x000000C0;
constexpr NTSTATUS STATUS_TIMEOUT = 0x00000102;
constexpr NTSTATUS STATUS_PENDING = 0x00000103;
constexpr NTSTATUS STATUS_OBJECT_NAME_EXISTS = 0x40000000;
constexpr NTSTATUS STATUS_BUFFER_OVERFLOW = NTSTATUS(0x80000005);
constexpr NTSTATUS STATUS_NO_MORE_FILES = NTSTATUS(0x80000006);
constexpr NTSTATUS STATUS_UNSUCCESSFUL = NTSTATUS(0xC0000001);
constexpr NTSTATUS STATUS_NOT_IMPLEMENTED = NTSTATUS(0xC0000002);
constexpr NTSTATUS STATUS_INVALID_INFO_CLASS = NTSTATUS(0xC0000003);
constexpr NTSTATUS STATUS_INFO_LENGTH_MISMATCH = NTSTATUS(0xC0000004);
constexpr NTSTATUS STATUS_INVALID_HANDLE = NTSTATUS(0xC0000008);
constexpr NTSTATUS STATUS_INVALID_PARAMETER = NTSTATUS(0xC000000D);
constexpr NTSTATUS STATUS_NO_SUCH_FILE = NTSTATUS(0xC000000F);
constexpr NTSTATUS STATUS_INVALID_DEVICE_REQUEST = NTSTATUS(0xC0000010);
constexpr NTSTATUS STATUS_END_OF_FILE = NTSTATUS(0xC0000011);
constexpr NTSTATUS STATUS_NO_MEMORY = NTSTATUS(0xC0000017);
constexpr NTSTATUS STATUS_CONFLICTING_ADDRESSES = NTSTATUS(0xC0000018);
constexpr NTSTATUS STATUS_ACCESS_DENIED = NTSTATUS(0xC0000022);
constexpr NTSTATUS STATUS_BUFFER_TOO_SMALL = NTSTATUS(0xC0000023);
constexpr NTSTATUS STATUS_OBJECT_TYPE_MISMATCH = NTSTATUS(0xC0000024);
constexpr NTSTATUS STATUS_NOT_COMMITTED = NTSTATUS(0xC000002D);
constexpr NTSTATUS STATUS_OBJECT_NAME_INVALID = NTSTATUS(0xC0000033);
constexpr NTSTATUS STATUS_OBJECT_NAME_NOT_FOUND = NTSTATUS(0xC0000034);
constexpr NTSTATUS STATUS_OBJECT_NAME_COLLISION = NTSTATUS(0xC0000035);
constexpr NTSTATUS STATUS_OBJECT_PATH_NOT_FOUND = NTSTATUS(0xC000003A);
constexpr NTSTATUS STATUS_SHARING_VIOLATION = NTSTATUS(0xC0000043);
constexpr NTSTATUS STATUS_INVALID_PAGE_PROTECTION = NTSTATUS(0xC0000045);
constexpr NTSTATUS STATUS_DELETE_PENDING = NTSTATUS(0xC0000056);
constexpr NTSTATUS STATUS_INSUFFICIENT_RESOURCES = NTSTATUS(0xC000009A);
constexpr NTSTATUS STATUS_DEVICE_NOT_CONNECTED = NTSTATUS(0xC000009D);
constexpr NTSTATUS STATUS_FREE_VM_NOT_AT_BASE = NTSTATUS(0xC000009F);
constexpr NTSTATUS STATUS_MEMORY_NOT_ALLOCATED = NTSTATUS(0xC00000A0);
constexpr NTSTATUS STATUS_MEDIA_WRITE_PROTECTED = NTSTATUS(0xC00000A2);
constexpr NTSTATUS STATUS_FILE_IS_A_DIRECTORY = NTSTATUS(0xC00000BA);
constexpr NTSTATUS STATUS_NOT_SAME_DEVICE = NTSTATUS(0xC00000D4);
constexpr NTSTATUS STATUS_DIRECTORY_NOT_EMPTY = NTSTATUS(0xC0000101);
constexpr NTSTATUS STATUS_NOT_A_DIRECTORY = NTSTATUS(0xC0000103);

}  // namespace xkrnl
```

`libs/xkrnl/include/xkrnl/functions.h`:

```cpp
#pragma once
// The guest-callable xboxkrnl.exe functions xkrnl implements (spec M2 §4), grouped by family. Every declaration was
// checked in Ghidra against a call site in default.xbe (arguments pushed, callee convention); the comment above
// each group says where. Ordinals are in libs/xkrnl/src/implementations.cpp.
#include "xkrnl/xbox_types.h"

namespace xkrnl {

// ---- Objects and handles (src/ob.cpp) ----
NTSTATUS XBOXAPI NtClose(HANDLE Handle);
NTSTATUS XBOXAPI ObReferenceObjectByHandle(HANDLE Handle, OBJECT_TYPE* ObjectType, PVOID* ReturnedObject);
void XFASTCALL ObfDereferenceObject(PVOID Object);   // Object in ECX

// ---- Events and waits (src/ke_dispatcher.cpp) ----
NTSTATUS XBOXAPI NtCreateEvent(HANDLE* EventHandle, OBJECT_ATTRIBUTES* ObjectAttributes, ULONG EventType,
                               BOOLEAN InitialState);
NTSTATUS XBOXAPI NtSetEvent(HANDLE EventHandle, LONG* PreviousState);
NTSTATUS XBOXAPI NtClearEvent(HANDLE EventHandle);
LONG XBOXAPI KeSetEvent(KEVENT* Event, LONG Increment, BOOLEAN Wait);
NTSTATUS XBOXAPI KeWaitForSingleObject(PVOID Object, ULONG WaitReason, KPROCESSOR_MODE WaitMode, BOOLEAN Alertable,
                                       LARGE_INTEGER* Timeout);
NTSTATUS XBOXAPI NtWaitForSingleObject(HANDLE Handle, BOOLEAN Alertable, LARGE_INTEGER* Timeout);
NTSTATUS XBOXAPI NtWaitForSingleObjectEx(HANDLE Handle, KPROCESSOR_MODE WaitMode, BOOLEAN Alertable,
                                         LARGE_INTEGER* Timeout);
NTSTATUS XBOXAPI NtWaitForMultipleObjectsEx(ULONG Count, HANDLE* Handles, ULONG WaitType, KPROCESSOR_MODE WaitMode,
                                            BOOLEAN Alertable, LARGE_INTEGER* Timeout);

// ---- IRQL (src/ke_irql.cpp) ----
KIRQL XFASTCALL KfRaiseIrql(KIRQL NewIrql);   // NewIrql in CL, the old IRQL returned in AL
void XFASTCALL KfLowerIrql(KIRQL NewIrql);    // NewIrql in CL
KIRQL XBOXAPI KeRaiseIrqlToDpcLevel();

}  // namespace xkrnl
```
Write the Ghidra evidence from Step 1 as a comment above each group (for example `// Checked at XAPI's CloseHandle (0x00145585): push handle; call [NtClose]`).

`libs/xkrnl/src/time_util.h`:

```cpp
#pragma once
// Conversions between host time and the Xbox's 100 ns units.
#include <xplat/xplat.h>

#include <cstdint>

namespace xkrnl::detail {

// 100 ns intervals from 1601-01-01 (the Xbox/NT epoch) to 1970-01-01 (xplat's epoch).
constexpr int64_t kUnixEpochIn100ns = 116444736000000000;

// The system time in Xbox units: 100 ns intervals since 1601-01-01 UTC (what KeQuerySystemTime returns).
inline int64_t system_time_100ns() {
    return xplat_utc_ns() / 100 + kUnixEpochIn100ns;
}

}  // namespace xkrnl::detail
```

- [ ] **Step 5: Write the object manager and the data exports**

`libs/xkrnl/src/ob.h`:

```cpp
#pragma once
#include <cstddef>
#include <mutex>
#include <vector>

#include "low_pool.h"
#include "xkrnl/xbox_types.h"

namespace xkrnl::detail {

// Host-side description of an object type (spec M2 §4.1). `guest` is the OBJECT_TYPE the guest sees; its address
// is the type's identity, which ObReferenceObjectByHandle compares.
struct ObjectType {
    OBJECT_TYPE* guest = nullptr;
    const char* name = "";
    // Runs when the last pointer reference goes away, before the memory is freed. May be null.
    void (*destroy)(void* body) = nullptr;
};

// The pseudo-handle NtCurrentThread() returns: (HANDLE)-2 in the XDK.
inline HANDLE current_thread_handle() {
    return reinterpret_cast<HANDLE>(intptr_t(-2));
}

// Objects and handles (spec M2 §4.1). Every object is an OBJECT_HEADER followed by its body, allocated in the low
// pool. Callers deal in body pointers, as the Xbox kernel does. Handles are multiples of 4: handle / 4 - 1 indexes
// the table. Each handle holds one pointer reference. Thread-safe.
class ObjectManager {
public:
    explicit ObjectManager(LowPool& pool);
    ObjectManager(const ObjectManager&) = delete;
    ObjectManager& operator=(const ObjectManager&) = delete;

    // The built-in types (ruling R4). The guest sees event_type and thread_type through the ExEventObjectType and
    // PsThreadObjectType data exports.
    ObjectType event_type, thread_type, file_type, symbolic_link_type;

    // A new object with `body_size` zeroed body bytes and one pointer reference, which the caller owns. nullptr if
    // the pool is full.
    void* create(const ObjectType& type, size_t body_size);
    // Adds a handle for `body`: one more handle and one more pointer reference.
    NTSTATUS insert_handle(void* body, HANDLE* out);
    // On success adds a pointer reference the caller must drop with dereference(). A null `type` accepts any type.
    NTSTATUS reference_by_handle(HANDLE handle, const OBJECT_TYPE* type, void** body);
    void reference(void* body);
    // Drops a pointer reference; dropping the last one destroys the object.
    void dereference(void* body);
    NTSTATUS close(HANDLE handle);
    // The ObjectType of `body`, or nullptr if its OBJECT_TYPE is not one of ours.
    const ObjectType* type_of(const void* body) const;
    static OBJECT_HEADER* header_of(const void* body);
    size_t open_handles() const;

private:
    // The slot for `handle`, or SIZE_MAX if it cannot be one of ours. Call with lock_ held.
    size_t slot_of(HANDLE handle) const;

    LowPool& pool_;
    mutable std::mutex lock_;
    std::vector<void*> handles_;   // body per slot; nullptr = free slot
};

}  // namespace xkrnl::detail
```

`libs/xkrnl/src/ob.cpp`:

```cpp
#include "ob.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "kernel_state.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {

ObjectManager::ObjectManager(LowPool& pool) : pool_(pool) {
    // The pool tags are the Xbox kernel's ('Even', 'Thre', ...), stored little-endian. Only the addresses matter to
    // the guest, but the tags make the type objects easy to spot in a memory dump.
    auto make_type = [this](ObjectType& t, const char* name, ULONG tag) {
        t.guest = static_cast<OBJECT_TYPE*>(pool_.alloc(sizeof(OBJECT_TYPE)));
        if (!t.guest) {
            std::fprintf(stderr, "xkrnl: no pool memory for the %s type object\n", name);
            std::abort();
        }
        t.guest->PoolTag = tag;
        t.name = name;
    };
    make_type(event_type, "Event", 0x6E657645);                // 'Even'
    make_type(thread_type, "Thread", 0x65726854);              // 'Thre'
    make_type(file_type, "File", 0x656C6946);                  // 'File'
    make_type(symbolic_link_type, "SymbolicLink", 0x626D7953); // 'Symb'
}

OBJECT_HEADER* ObjectManager::header_of(const void* body) {
    auto* bytes = const_cast<uint8_t*>(static_cast<const uint8_t*>(body));
    return reinterpret_cast<OBJECT_HEADER*>(bytes - sizeof(OBJECT_HEADER));
}

void* ObjectManager::create(const ObjectType& type, size_t body_size) {
    auto* memory = static_cast<uint8_t*>(pool_.alloc(sizeof(OBJECT_HEADER) + body_size));
    if (!memory) return nullptr;
    auto* header = reinterpret_cast<OBJECT_HEADER*>(memory);
    header->PointerCount = 1;
    header->HandleCount = 0;
    header->Type = type.guest;
    header->Flags = 0;
    return memory + sizeof(OBJECT_HEADER);
}

size_t ObjectManager::slot_of(HANDLE handle) const {
    const uintptr_t value = reinterpret_cast<uintptr_t>(handle);
    if (value == 0 || value % 4 != 0) return SIZE_MAX;
    const size_t slot = value / 4 - 1;
    return slot < handles_.size() ? slot : SIZE_MAX;
}

NTSTATUS ObjectManager::insert_handle(void* body, HANDLE* out) {
    if (!out) return STATUS_INVALID_PARAMETER;
    std::lock_guard<std::mutex> guard(lock_);
    size_t slot = 0;
    while (slot < handles_.size() && handles_[slot]) ++slot;
    if (slot == handles_.size()) handles_.push_back(nullptr);
    handles_[slot] = body;
    OBJECT_HEADER* header = header_of(body);
    ++header->HandleCount;
    ++header->PointerCount;
    *out = reinterpret_cast<HANDLE>(uintptr_t((slot + 1) * 4));
    return STATUS_SUCCESS;
}

NTSTATUS ObjectManager::reference_by_handle(HANDLE handle, const OBJECT_TYPE* type, void** body) {
    *body = nullptr;
    std::lock_guard<std::mutex> guard(lock_);
    const size_t slot = slot_of(handle);
    if (slot == SIZE_MAX || !handles_[slot]) return STATUS_INVALID_HANDLE;
    void* found = handles_[slot];
    OBJECT_HEADER* header = header_of(found);
    if (type && header->Type != type) return STATUS_OBJECT_TYPE_MISMATCH;
    ++header->PointerCount;
    *body = found;
    return STATUS_SUCCESS;
}

void ObjectManager::reference(void* body) {
    std::lock_guard<std::mutex> guard(lock_);
    ++header_of(body)->PointerCount;
}

void ObjectManager::dereference(void* body) {
    OBJECT_HEADER* header = header_of(body);
    {
        std::lock_guard<std::mutex> guard(lock_);
        if (--header->PointerCount > 0) return;
    }
    // That was the last reference, so nothing else can reach the object. It is destroyed outside the lock, because
    // a destroy procedure may drop references to other objects.
    const ObjectType* type = type_of(body);
    if (type && type->destroy) type->destroy(body);
    pool_.free(header);
}

NTSTATUS ObjectManager::close(HANDLE handle) {
    void* body = nullptr;
    {
        std::lock_guard<std::mutex> guard(lock_);
        const size_t slot = slot_of(handle);
        if (slot == SIZE_MAX || !handles_[slot]) return STATUS_INVALID_HANDLE;
        body = handles_[slot];
        handles_[slot] = nullptr;
        --header_of(body)->HandleCount;
    }
    dereference(body);   // the reference the handle held
    return STATUS_SUCCESS;
}

const ObjectType* ObjectManager::type_of(const void* body) const {
    const OBJECT_TYPE* t = header_of(body)->Type;
    for (const ObjectType* known : {&event_type, &thread_type, &file_type, &symbolic_link_type}) {
        if (known->guest == t) return known;
    }
    return nullptr;
}

size_t ObjectManager::open_handles() const {
    std::lock_guard<std::mutex> guard(lock_);
    size_t n = 0;
    for (const void* body : handles_) n += body != nullptr;
    return n;
}

}  // namespace detail

NTSTATUS XBOXAPI NtClose(HANDLE Handle) {
    return detail::state().ob.close(Handle);
}

NTSTATUS XBOXAPI ObReferenceObjectByHandle(HANDLE Handle, OBJECT_TYPE* ObjectType, PVOID* ReturnedObject) {
    void* body = nullptr;
    const NTSTATUS status = detail::state().ob.reference_by_handle(Handle, ObjectType, &body);
    *ReturnedObject = body;   // null on failure, like the Xbox kernel
    return status;
}

void XFASTCALL ObfDereferenceObject(PVOID Object) {
    detail::state().ob.dereference(Object);
}

}  // namespace xkrnl
```

`libs/xkrnl/src/data_exports.h`:

```cpp
#pragma once
#include <cstdint>
#include <map>
#include <mutex>

#include "low_pool.h"
#include "ob.h"

namespace xkrnl::detail {

// Ordinals of the kernel's data exports (libs/xkrnl/src/exports.cpp), for the code that reads or writes them.
namespace data_ordinal {
constexpr uint32_t ExEventObjectType = 16;
constexpr uint32_t HalDiskCachePartitionCount = 40;
constexpr uint32_t KeTickCount = 156;
constexpr uint32_t LaunchDataPage = 164;
constexpr uint32_t PsThreadObjectType = 259;
constexpr uint32_t XboxHardwareInfo = 322;
constexpr uint32_t XboxHDKey = 323;
constexpr uint32_t XboxSignatureKey = 325;
constexpr uint32_t XboxAlternateSignatureKeys = 354;
constexpr uint32_t HalBootSMCVideoMode = 356;
}  // namespace data_ordinal

// The kernel's exported variables (ruling R3). The host points the XBE's data thunk slots at this storage, which is
// in the low pool and created on first use. Thread-safe.
class DataExports {
public:
    DataExports(LowPool& pool, ObjectManager& ob) : pool_(pool), ob_(ob) {}
    // Storage for data export `ordinal`, or nullptr if `ordinal` is not a data export JSRF imports.
    void* get(uint32_t ordinal);

private:
    LowPool& pool_;
    ObjectManager& ob_;
    std::mutex lock_;
    std::map<uint32_t, void*> storage_;
};

}  // namespace xkrnl::detail
```

`libs/xkrnl/src/data_exports.cpp`:

```cpp
#include "data_exports.h"

#include "xkrnl/exports.h"

namespace xkrnl::detail {

void* DataExports::get(uint32_t ordinal) {
    const KernelExport* e = find_kernel_export(ordinal);
    if (!e || e->kind != ExportKind::Data) return nullptr;
    // The two object types are the object manager's own type objects: their address is the type's identity.
    if (ordinal == data_ordinal::ExEventObjectType) return ob_.event_type.guest;
    if (ordinal == data_ordinal::PsThreadObjectType) return ob_.thread_type.guest;
    std::lock_guard<std::mutex> guard(lock_);
    const auto it = storage_.find(ordinal);
    if (it != storage_.end()) return it->second;
    void* storage = pool_.alloc(e->data_size);   // zeroed, like the Xbox kernel's variables at boot
    storage_[ordinal] = storage;
    return storage;
}

}  // namespace xkrnl::detail
```

- [ ] **Step 6: Write the dispatcher**

In `libs/xkrnl/src/thread_context.h`:
- add `#include <vector>`, `#include <xplat/xplat.h>` and `#include "xkrnl/xbox_types.h"`;
- before `struct ThreadContext`, add:

```cpp
// An I/O completion routine queued for a thread. It runs during that thread's next alertable wait (spec M2 §4.2).
struct UserApc {
    PIO_APC_ROUTINE routine = nullptr;
    PVOID context = nullptr;
    IO_STATUS_BLOCK* iosb = nullptr;
};
```
- add these members at the end of `ThreadContext`:

```cpp
    // Signaled when something this thread may be waiting for changes. Guarded by the dispatcher lock, like `apcs`.
    xplat_cond* wake = nullptr;
    std::vector<UserApc> apcs;
    bool adopted = false;                 // a host thread the kernel did not create (see current_thread)
```
- after `current_thread_or_null()`, declare:

```cpp
// The calling thread's context. A host thread the kernel did not create (a test's main thread, a kernel service
// thread) gets one on first use, so it can wait and own critical sections like any Xbox thread. Its fake KPCR is not
// installed, because no patched guest code runs on it.
ThreadContext& current_thread();
```
- in `ThreadManager`:
  - add a destructor `~ThreadManager();`;
  - add a method `ThreadContext* adopt();`, which creates a context for a host thread and remembers it;
  - add members `std::mutex adopted_lock_; std::vector<ThreadContext*> adopted_;` (add `#include <mutex>`);
  - give `create` a second parameter: `ThreadContext* create(uint32_t tls_size, bool guest_thread = true);`. Comment it: `guest_thread = false (adopted host threads): the context gets no Xbox thread id (UniqueThread 0), so the ids guest threads get stay the same on every run, whatever the service threads do.`

In `libs/xkrnl/src/thread_context.cpp`:
- In `ThreadManager::create`, take the new parameter and replace `t->unique_id = next_id_.fetch_add(4);` with `t->unique_id = guest_thread ? next_id_.fetch_add(4) : 0;`. After it, add `t->wake = xplat_cond_create();`.
- In `ThreadManager::destroy`, before `t->~ThreadContext();`, add `if (t->wake) xplat_cond_destroy(t->wake);`.
- Add:

```cpp
ThreadManager::~ThreadManager() {
    // Adopted contexts belong to host threads that never exit through the kernel, so they are freed here.
    for (ThreadContext* t : adopted_) destroy(t);
}

ThreadContext* ThreadManager::adopt() {
    ThreadContext* t = create(0, /*guest_thread=*/false);
    if (!t) return nullptr;
    t->adopted = true;
    std::lock_guard<std::mutex> guard(adopted_lock_);
    adopted_.push_back(t);
    return t;
}

ThreadContext& current_thread() {
    if (ThreadContext* t = current_thread_or_null()) return *t;
    KernelState& k = state();
    ThreadContext* t = k.threads.adopt();
    if (!t) {
        std::fprintf(stderr, "xkrnl: the kernel pool is full\n");
        std::abort();
    }
    // Not bind_current_thread(): that would install the fake KPCR over the host thread's own fs: slot.
    t_current = t;
    t_current_generation = k.generation;
    return *t;
}
```
  (add `#include <cstdio>` and `#include <cstdlib>`).

`libs/xkrnl/src/ke_dispatcher.h`:

```cpp
#pragma once
#include <xplat/xplat.h>

#include <cstdint>
#include <vector>

#include "thread_context.h"
#include "xkrnl/xbox_types.h"

namespace xkrnl::detail {

struct KernelState;

// Fills a dispatcher header: no waiters (the wait list points at itself), the given type, size and state.
void init_dispatcher_header(DISPATCHER_HEADER& header, UCHAR type, UCHAR size_in_dwords, LONG signal_state);
// Whether a thread can wait on this header: events, threads and timers (ruling R4).
bool is_waitable(const DISPATCHER_HEADER& header);
// The header a thread waits on for the object `body`, or nullptr if the object cannot be waited on. File objects
// count as always signaled, because their I/O completes before the call that started it returns (M2-D4).
DISPATCHER_HEADER* waitable_header(KernelState& k, void* body);

// Waits and signals for dispatcher objects (spec M2 §4.2). The guest-visible DISPATCHER_HEADER is the only state:
// guest code may read SignalState directly, so it is always up to date.
//
// One global dispatcher lock guards every SignalState change, the list of waiting threads and every thread's APC
// queue. A waiting thread sleeps on its own condition variable (ThreadContext::wake); every signal wakes all waiting
// threads, and each re-checks its own objects. Rules for the lock:
//   - never call guest code while holding it;
//   - never take it recursively (xplat_cond_wait requires a single lock);
//   - never raise to DISPATCH_LEVEL while holding it: the dispatch lock always comes first (spec M2-R6).
class Dispatcher {
public:
    Dispatcher();
    ~Dispatcher();
    Dispatcher(const Dispatcher&) = delete;
    Dispatcher& operator=(const Dispatcher&) = delete;

    void lock();
    void unlock();
    bool held_by_current_thread() const;
    // With the lock held: sleeps until `self` is woken (by wake_waiters or a signal of self.wake). The lock is let go
    // while asleep and held again on return. Wake-ups can be spurious, so callers loop on their own condition.
    void sleep_locked(ThreadContext& self);
    // Wakes every waiting thread so it re-checks its objects. Call with the lock held, after changing any state.
    void wake_waiters();

    // Waits until the objects are signaled (WaitAny: one of them; WaitAll: all at the same time), the timeout
    // passes, or, if alertable, a user APC is queued for `self` (then runs the APCs). Zero objects is a plain delay.
    // A satisfied wait consumes synchronization events and timers. Returns STATUS_WAIT_0 + index (WaitAll:
    // STATUS_WAIT_0), STATUS_TIMEOUT or STATUS_USER_APC. Takes the lock itself.
    // Timeout: null waits forever; negative is relative, positive absolute (both in 100 ns); 0 only polls.
    NTSTATUS wait(ThreadContext& self, DISPATCHER_HEADER* const* objects, uint32_t count, WAIT_TYPE type,
                  bool alertable, const LARGE_INTEGER* timeout);

    // Queues an I/O completion routine for `thread`; it runs during the thread's next alertable wait.
    void queue_user_apc(ThreadContext& thread, const UserApc& apc);

    // Each of these takes the lock, changes the state, and wakes the waiters.
    LONG set_event(KEVENT& event);       // returns the previous SignalState
    LONG reset_event(KEVENT& event);     // returns the previous SignalState
    void signal(DISPATCHER_HEADER& header);   // SignalState = 1 (a thread on exit, a timer on expiry)

private:
    xplat_mutex* lock_;
    std::vector<ThreadContext*> waiters_;
};

}  // namespace xkrnl::detail
```

`libs/xkrnl/src/ke_dispatcher.cpp`:

```cpp
#include "ke_dispatcher.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <optional>

#include "kernel_state.h"
#include "time_util.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {
namespace {

// Whether the calling thread holds the dispatcher lock (for the lock rules in ke_dispatcher.h).
thread_local bool t_holds_dispatcher_lock = false;

// When a wait with this timeout gives up, in xplat_monotonic_ns() time; nullopt waits forever.
std::optional<uint64_t> deadline_for(const LARGE_INTEGER* timeout) {
    if (!timeout) return std::nullopt;
    const uint64_t now = xplat_monotonic_ns();
    const int64_t t = timeout->QuadPart;
    if (t < 0) return now + uint64_t(-t) * 100;   // relative
    if (t == 0) return now;                       // poll
    const int64_t remaining = t - system_time_100ns();   // absolute system time
    return remaining <= 0 ? now : now + uint64_t(remaining) * 100;
}

// A satisfied wait consumes synchronization objects: they go back to non-signaled.
void consume(DISPATCHER_HEADER& h) {
    if (h.Type == EventSynchronizationObject || h.Type == TimerSynchronizationObject) h.SignalState = 0;
}

DISPATCHER_HEADER& always_signaled() {
    static DISPATCHER_HEADER header = [] {
        DISPATCHER_HEADER h{};
        init_dispatcher_header(h, EventNotificationObject, sizeof(KEVENT) / 4, 1);
        return h;
    }();
    return header;
}

}  // namespace

void init_dispatcher_header(DISPATCHER_HEADER& header, UCHAR type, UCHAR size_in_dwords, LONG signal_state) {
    header.Type = type;
    header.Absolute = 0;
    header.Size = size_in_dwords;
    header.Inserted = 0;
    header.SignalState = signal_state;
    header.WaitListHead.Flink = &header.WaitListHead;
    header.WaitListHead.Blink = &header.WaitListHead;
}

bool is_waitable(const DISPATCHER_HEADER& header) {
    switch (header.Type) {
        case EventNotificationObject:
        case EventSynchronizationObject:
        case ThreadObject:
        case TimerNotificationObject:
        case TimerSynchronizationObject: return true;
        default: return false;
    }
}

DISPATCHER_HEADER* waitable_header(KernelState& k, void* body) {
    const ObjectType* type = k.ob.type_of(body);
    if (type == &k.ob.file_type) return &always_signaled();
    if (type == &k.ob.event_type || type == &k.ob.thread_type) return static_cast<DISPATCHER_HEADER*>(body);
    return nullptr;
}

Dispatcher::Dispatcher() : lock_(xplat_mutex_create()) {}

Dispatcher::~Dispatcher() {
    xplat_mutex_destroy(lock_);
}

void Dispatcher::lock() {
    if (t_holds_dispatcher_lock) {
        std::fprintf(stderr, "xkrnl: the dispatcher lock was taken recursively\n");
        std::abort();
    }
    xplat_mutex_lock(lock_);
    t_holds_dispatcher_lock = true;
}

void Dispatcher::unlock() {
    t_holds_dispatcher_lock = false;
    xplat_mutex_unlock(lock_);
}

bool Dispatcher::held_by_current_thread() const {
    return t_holds_dispatcher_lock;
}

void Dispatcher::wake_waiters() {
    for (ThreadContext* t : waiters_) xplat_cond_signal(t->wake);
}

void Dispatcher::sleep_locked(ThreadContext& self) {
    waiters_.push_back(&self);
    t_holds_dispatcher_lock = false;   // released while asleep
    xplat_cond_wait(self.wake, lock_);
    t_holds_dispatcher_lock = true;
    waiters_.erase(std::find(waiters_.begin(), waiters_.end(), &self));
}

NTSTATUS Dispatcher::wait(ThreadContext& self, DISPATCHER_HEADER* const* objects, uint32_t count, WAIT_TYPE type,
                          bool alertable, const LARGE_INTEGER* timeout) {
    const std::optional<uint64_t> deadline = deadline_for(timeout);
    lock();
    for (;;) {
        if (count > 0 && type == WaitAny) {
            for (uint32_t i = 0; i < count; ++i) {
                if (objects[i]->SignalState > 0) {
                    consume(*objects[i]);
                    unlock();
                    return STATUS_WAIT_0 + NTSTATUS(i);
                }
            }
        } else if (count > 0) {
            const bool all = std::all_of(objects, objects + count, [](const DISPATCHER_HEADER* h) {
                return h->SignalState > 0;
            });
            if (all) {
                for (uint32_t i = 0; i < count; ++i) consume(*objects[i]);
                unlock();
                return STATUS_WAIT_0;
            }
        }
        if (alertable && !self.apcs.empty()) {
            std::vector<UserApc> apcs;
            apcs.swap(self.apcs);
            unlock();
            for (const UserApc& apc : apcs) apc.routine(apc.context, apc.iosb, 0);   // guest code: never under the lock
            return STATUS_USER_APC;
        }
        const uint64_t now = xplat_monotonic_ns();
        if (deadline && now >= *deadline) {
            unlock();
            return STATUS_TIMEOUT;
        }
        // Sleep until a signal (or the deadline), then check everything again: wake-ups can be spurious, and
        // another waiter may have consumed the object first.
        waiters_.push_back(&self);
        t_holds_dispatcher_lock = false;   // released while asleep
        if (deadline) {
            xplat_cond_wait_timeout_ns(self.wake, lock_, *deadline - now);
        } else {
            xplat_cond_wait(self.wake, lock_);
        }
        t_holds_dispatcher_lock = true;
        waiters_.erase(std::find(waiters_.begin(), waiters_.end(), &self));
    }
}

void Dispatcher::queue_user_apc(ThreadContext& thread, const UserApc& apc) {
    lock();
    thread.apcs.push_back(apc);
    xplat_cond_signal(thread.wake);
    unlock();
}

LONG Dispatcher::set_event(KEVENT& event) {
    lock();
    const LONG previous = event.Header.SignalState;
    event.Header.SignalState = 1;
    wake_waiters();
    unlock();
    return previous;
}

LONG Dispatcher::reset_event(KEVENT& event) {
    lock();
    const LONG previous = event.Header.SignalState;
    event.Header.SignalState = 0;
    unlock();
    return previous;
}

void Dispatcher::signal(DISPATCHER_HEADER& header) {
    lock();
    header.SignalState = 1;
    wake_waiters();
    unlock();
}

}  // namespace detail

LONG XBOXAPI KeSetEvent(KEVENT* Event, LONG /*Increment*/, BOOLEAN /*Wait*/) {
    // Increment is a priority boost and Wait an optimization hint for the caller's next wait; neither changes what
    // the event does.
    return detail::state().dispatcher.set_event(*Event);
}

NTSTATUS XBOXAPI NtCreateEvent(HANDLE* EventHandle, OBJECT_ATTRIBUTES* ObjectAttributes, ULONG EventType,
                               BOOLEAN InitialState) {
    *EventHandle = nullptr;
    if (ObjectAttributes && ObjectAttributes->ObjectName) {
        detail::warn_once("NtCreateEvent", 0, "named events are not supported (ruling R6); returning STATUS_NOT_IMPLEMENTED");
        return STATUS_NOT_IMPLEMENTED;
    }
    if (EventType != NotificationEvent && EventType != SynchronizationEvent) return STATUS_INVALID_PARAMETER;
    detail::KernelState& k = detail::state();
    auto* event = static_cast<KEVENT*>(k.ob.create(k.ob.event_type, sizeof(KEVENT)));
    if (!event) return STATUS_INSUFFICIENT_RESOURCES;
    detail::init_dispatcher_header(event->Header, UCHAR(EventType), sizeof(KEVENT) / 4, InitialState ? 1 : 0);
    const NTSTATUS status = k.ob.insert_handle(event, EventHandle);
    k.ob.dereference(event);   // from now on the handle holds the only reference
    return status;
}

NTSTATUS XBOXAPI NtSetEvent(HANDLE EventHandle, LONG* PreviousState) {
    detail::KernelState& k = detail::state();
    void* body = nullptr;
    const NTSTATUS status = k.ob.reference_by_handle(EventHandle, k.ob.event_type.guest, &body);
    if (!nt_success(status)) return status;
    const LONG previous = k.dispatcher.set_event(*static_cast<KEVENT*>(body));
    if (PreviousState) *PreviousState = previous;
    k.ob.dereference(body);
    return STATUS_SUCCESS;
}

NTSTATUS XBOXAPI NtClearEvent(HANDLE EventHandle) {
    detail::KernelState& k = detail::state();
    void* body = nullptr;
    const NTSTATUS status = k.ob.reference_by_handle(EventHandle, k.ob.event_type.guest, &body);
    if (!nt_success(status)) return status;
    k.dispatcher.reset_event(*static_cast<KEVENT*>(body));
    k.ob.dereference(body);
    return STATUS_SUCCESS;
}

NTSTATUS XBOXAPI KeWaitForSingleObject(PVOID Object, ULONG /*WaitReason*/, KPROCESSOR_MODE /*WaitMode*/,
                                       BOOLEAN Alertable, LARGE_INTEGER* Timeout) {
    auto* header = static_cast<DISPATCHER_HEADER*>(Object);
    if (!detail::is_waitable(*header)) {
        detail::warn_once("KeWaitForSingleObject", header->Type, "cannot wait on this dispatcher object type; returning STATUS_NOT_IMPLEMENTED");
        return STATUS_NOT_IMPLEMENTED;
    }
    return detail::state().dispatcher.wait(detail::current_thread(), &header, 1, WaitAny, Alertable != 0, Timeout);
}

NTSTATUS XBOXAPI NtWaitForMultipleObjectsEx(ULONG Count, HANDLE* Handles, ULONG WaitType, KPROCESSOR_MODE /*WaitMode*/,
                                            BOOLEAN Alertable, LARGE_INTEGER* Timeout) {
    if (Count == 0 || Count > kMaximumWaitObjects || (WaitType != WaitAll && WaitType != WaitAny))
        return STATUS_INVALID_PARAMETER;
    detail::KernelState& k = detail::state();
    void* bodies[kMaximumWaitObjects] = {};
    DISPATCHER_HEADER* headers[kMaximumWaitObjects] = {};
    NTSTATUS status = STATUS_SUCCESS;
    ULONG referenced = 0;
    // Hold a reference to every object for the whole wait, so none can be destroyed under it.
    for (; referenced < Count; ++referenced) {
        status = k.ob.reference_by_handle(Handles[referenced], nullptr, &bodies[referenced]);
        if (!nt_success(status)) break;
        headers[referenced] = detail::waitable_header(k, bodies[referenced]);
        if (!headers[referenced]) {
            k.ob.dereference(bodies[referenced]);
            detail::warn_once("NtWaitForMultipleObjectsEx", 0, "cannot wait on this object type; returning STATUS_NOT_IMPLEMENTED");
            status = STATUS_NOT_IMPLEMENTED;
            break;
        }
    }
    if (nt_success(status)) {
        status = k.dispatcher.wait(detail::current_thread(), headers, Count, WAIT_TYPE(WaitType), Alertable != 0,
                                   Timeout);
    }
    for (ULONG i = 0; i < referenced; ++i) k.ob.dereference(bodies[i]);
    return status;
}

NTSTATUS XBOXAPI NtWaitForSingleObjectEx(HANDLE Handle, KPROCESSOR_MODE WaitMode, BOOLEAN Alertable,
                                         LARGE_INTEGER* Timeout) {
    return NtWaitForMultipleObjectsEx(1, &Handle, WaitAny, WaitMode, Alertable, Timeout);
}

NTSTATUS XBOXAPI NtWaitForSingleObject(HANDLE Handle, BOOLEAN Alertable, LARGE_INTEGER* Timeout) {
    return NtWaitForMultipleObjectsEx(1, &Handle, WaitAny, 1 /* UserMode */, Alertable, Timeout);
}

}  // namespace xkrnl
```

- [ ] **Step 7: Write IRQL and the dispatch lock**

`libs/xkrnl/src/ke_irql.cpp`:

```cpp
// IRQL (spec M2 §4.2). The current IRQL is the Irql byte of the thread's fake KPCR (fs:[0x24]), which guest code
// reads directly (GetLastError at 0x00146401). The Xbox has one CPU, so a thread at DISPATCH_LEVEL or above cannot be
// preempted by another thread, and XAPI relies on that as a lock. The host reproduces it with one global recursive
// "dispatch lock", held from the moment a thread raises to DISPATCH_LEVEL until it drops below it again.
#include <cstdio>
#include <cstdlib>

#include "kernel_state.h"
#include "xkrnl/functions.h"
#include "xkrnl/kpcr.h"

namespace xkrnl {
namespace detail {

KIRQL raise_irql(ThreadContext& t, KIRQL new_irql) {
    KernelState& k = state();
    const KIRQL old = t.kpcr[kpcr_off::Irql];
    if (new_irql < old) log(LogLevel::Error, "KfRaiseIrql to %u from the higher IRQL %u", new_irql, old);
    if (old < DISPATCH_LEVEL && new_irql >= DISPATCH_LEVEL) {
        // Lock order (spec M2-R6): the dispatch lock is always taken before the dispatcher lock, never after.
        if (k.dispatcher.held_by_current_thread()) {
            std::fprintf(stderr, "xkrnl: raising to DISPATCH_LEVEL while holding the dispatcher lock\n");
            std::abort();
        }
        k.dispatch_lock.lock();
    }
    t.kpcr[kpcr_off::Irql] = new_irql;
    return old;
}

void lower_irql(ThreadContext& t, KIRQL new_irql) {
    const KIRQL old = t.kpcr[kpcr_off::Irql];
    if (new_irql > old) log(LogLevel::Error, "KfLowerIrql to %u from the lower IRQL %u", new_irql, old);
    t.kpcr[kpcr_off::Irql] = new_irql;
    if (old >= DISPATCH_LEVEL && new_irql < DISPATCH_LEVEL) state().dispatch_lock.unlock();
}

}  // namespace detail

KIRQL XFASTCALL KfRaiseIrql(KIRQL NewIrql) {
    return detail::raise_irql(detail::current_thread(), NewIrql);
}

void XFASTCALL KfLowerIrql(KIRQL NewIrql) {
    detail::lower_irql(detail::current_thread(), NewIrql);
}

KIRQL XBOXAPI KeRaiseIrqlToDpcLevel() {
    return detail::raise_irql(detail::current_thread(), DISPATCH_LEVEL);
}

}  // namespace xkrnl
```

- [ ] **Step 8: Extend the kernel state, `warn_once` and `data_export`**

`libs/xkrnl/src/kernel_state.h`:
- add includes `<mutex>`, `<set>`, `<string>`, `<utility>`, `"data_exports.h"`, `"ke_dispatcher.h"`, `"ob.h"`;
- replace `struct KernelState` with:

```cpp
struct KernelState {
    KernelState(Config config, HostHooks hooks);
    KernelState(const KernelState&) = delete;
    KernelState& operator=(const KernelState&) = delete;

    // Tells this kernel apart from earlier ones that lived at the same address (see current_thread_or_null).
    const uint64_t generation;
    const Config config;
    const HostHooks hooks;
    // Members are constructed in this order, and everything after the pool allocates from it. The thread manager
    // comes after the object manager because thread objects are objects (Task 6); it is destroyed first.
    LowPool pool;
    ObjectManager ob;
    Dispatcher dispatcher;
    // Held by whichever thread is at DISPATCH_LEVEL or above (src/ke_irql.cpp).
    std::recursive_mutex dispatch_lock;
    DataExports data;
    ExitSignal exit;
    ThreadManager threads;
    // (function, value) pairs warn_once has already logged.
    std::mutex warned_lock;
    std::set<std::pair<std::string, uint32_t>> warned;
};
```
- after `log(...)`, declare:

```cpp
// Raise or lower `t`'s IRQL, taking or releasing the dispatch lock when crossing DISPATCH_LEVEL (src/ke_irql.cpp).
KIRQL raise_irql(ThreadContext& t, KIRQL new_irql);
void lower_irql(ThreadContext& t, KIRQL new_irql);

// An implemented function met something it does not support (M2-D7: a flag or information class, which then
// returns STATUS_NOT_IMPLEMENTED; or a request it can only partly honor). Logs a warning once per (function, value),
// so the log shows every gap without repeating it. `what` says what was not supported and what happens instead.
void warn_once(const char* function, uint32_t value, const char* what);
```

`libs/xkrnl/src/kernel.cpp`:
- change the `KernelState` constructor's initializer list to
  `generation(...), config(std::move(c)), hooks(h), pool(kLowPoolCapacity), ob(pool), data(pool, ob), threads(*this, pool)`;
- add:

```cpp
void warn_once(const char* function, uint32_t value, const char* what) {
    KernelState& k = state();
    {
        std::lock_guard<std::mutex> guard(k.warned_lock);
        if (!k.warned.insert({function, value}).second) return;
    }
    log(LogLevel::Warn, "%s: %s (value 0x%X)", function, what, value);
}
```
- add to `Kernel`:

```cpp
void* Kernel::data_export(uint32_t ordinal) {
    return state_->data.get(ordinal);
}
```

`libs/xkrnl/include/xkrnl/kernel.h`, in `class Kernel`, add:

```cpp
    // Storage for kernel data export `ordinal` (KeTickCount, ExEventObjectType, ...), in the low pool and valid for
    // the kernel's life; nullptr if `ordinal` is not a data export JSRF imports (spec M2 §4.4, ruling R3).
    void* data_export(uint32_t ordinal);
```

`libs/xkrnl/src/implementations.cpp`: add `#include "xkrnl/functions.h"`, and fill the table:

```cpp
    static const std::vector<Implementation> table = {
        // Task 5: objects, events, waits, IRQL
        detail::implementation_entry(129, &KeRaiseIrqlToDpcLevel),
        detail::implementation_entry(145, &KeSetEvent),
        detail::implementation_entry(159, &KeWaitForSingleObject),
        detail::implementation_entry(160, &KfRaiseIrql),
        detail::implementation_entry(161, &KfLowerIrql),
        detail::implementation_entry(186, &NtClearEvent),
        detail::implementation_entry(187, &NtClose),
        detail::implementation_entry(189, &NtCreateEvent),
        detail::implementation_entry(225, &NtSetEvent),
        detail::implementation_entry(233, &NtWaitForSingleObject),
        detail::implementation_entry(234, &NtWaitForSingleObjectEx),
        detail::implementation_entry(235, &NtWaitForMultipleObjectsEx),
        detail::implementation_entry(246, &ObReferenceObjectByHandle),
        detail::implementation_entry(250, &ObfDereferenceObject),
    };
```

`libs/xkrnl/CMakeLists.txt`: add `src/ob.cpp src/data_exports.cpp src/ke_dispatcher.cpp src/ke_irql.cpp` to the sources.

- [ ] **Step 9: Point the data thunks at the kernel**

- `host/loader/kernel_thunks.h`: delete `struct KernelData` and its comment, and the now-unused `<memory>` / `<vector>` includes if nothing else needs them.
- `host/runtime/host_runtime.h`: delete `kernel_data()`, the `kernel_data_` member and the `KernelData` mention in the class comment.
- `host/boot.cpp`: replace the `data_storage` lambda and its comment with:

```cpp
    // Data exports point at the kernel's own storage (spec M2 §4.4, ruling R3): ExEventObjectType and
    // PsThreadObjectType are its type objects, the rest are variables in its low pool.
    const loader::DataExportStorage data_storage = [&rt](const xkrnl::KernelExport& e) -> void* {
        return rt.kernel().data_export(e.ordinal);
    };
```
  and remove `#include <memory>` if nothing else uses it.
- `tests/host/test_patching.cpp`: in the thunk test, replace `loader::KernelData data;` and the storage lambda with:

```cpp
    std::vector<std::unique_ptr<uint8_t[]>> blocks;   // the test's own storage for data exports
    const loader::DataExportStorage storage = [&blocks](const xkrnl::KernelExport& e) -> void* {
        blocks.push_back(std::make_unique<uint8_t[]>(e.data_size));
        return blocks.back().get();
    };
```
  and change `data.blocks` to `blocks` in its checks.

- [ ] **Step 10: Build and run everything**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```
Expected: all tests pass, and `test_implementations` now checks 14 rows. The frontier is unchanged (`PsCreateSystemThreadEx`). The startup line now reads `kernel: 24 implemented, 96 trapped`. Then the x64 preset in a separate call.

- [ ] **Step 11: Amend the spec (rulings R3, R4)**

In `docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md`:
- §4.1 "Types" bullet: replace `Event, Semaphore, Mutant, Timer, Thread, File, SymbolicLink and Device.` with `Event, Thread, File and SymbolicLink. No import JSRF uses can create, initialize or release a semaphore or mutant, and timers exist only as guest-memory KTIMERs; devices are internal to the namespace (§4.5).`
- §4.2 "Objects and signals": delete the `Semaphores` and `Mutants` bullets.
- §4.2 "Waits": add the sentence `File objects are always signaled (M2-D4).`
- §4 structure list: delete `KSEMAPHORE`, `KMUTANT`.
- §4.4 "Low-address pool": append `Data exports are created and owned by the kernel from task 5 on, because ExEventObjectType and PsThreadObjectType must be its own type objects.`

- [ ] **Step 12: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xkrnl host/loader/kernel_thunks.h host/runtime/host_runtime.h host/boot.cpp tests/CMakeLists.txt tests/host/test_patching.cpp tests/xkrnl docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md
git -c user.email="jaylon@kobo.io" commit -m "xkrnl core: Xbox types, objects and handles, dispatcher, IRQL, data exports

Implements NtClose, ObReferenceObjectByHandle, ObfDereferenceObject,
NtCreateEvent/NtSetEvent/NtClearEvent, KeSetEvent, the four wait calls and
the three IRQL calls. Data thunks now point at kernel storage. Spec §4.1/4.2
amended: no semaphores or mutants (nothing in JSRF's imports makes one).

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---


## Task 6: Threads, the guest-thread crash test, and the `0x00147EBB` Ghidra cleanup

Spec: M2 §4.3, §7 ("Crash filter on a guest thread"). Ruling R5. M1 carry-over: game threads must reach the host crash filter. Ghidra shows they do: the filter `0x00147F39` returns `EXCEPTION_CONTINUE_SEARCH` unless the game registered its own top-level filter (see the facts at the top of this plan).

**Files:**
- Create: `libs/xkrnl/src/ps_thread.cpp`, `tests/xkrnl/test_threads.cpp`, `tests/probes/guest_thread_crash.cpp`
- Modify:
  - kernel: `libs/xkrnl/include/xkrnl/functions.h`, `libs/xkrnl/src/thread_context.h`, `libs/xkrnl/src/thread_context.cpp`, `libs/xkrnl/src/ob.cpp`, `libs/xkrnl/src/kernel.cpp`, `libs/xkrnl/src/implementations.cpp`, `libs/xkrnl/CMakeLists.txt`;
  - tests: `tests/CMakeLists.txt`, `tests/integration/test_boot.cpp`, `tests/golden/boot_frontier.txt`;
  - symbols: `symbols/gap_notes.md` and the generated `symbols/*.csv`, `symbols/xdk_coverage.md`;
  - spec: `docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md`.

**Interfaces:**
- Consumes: Task 5 (`ObjectManager`, `Dispatcher`, `current_thread`, `warn_once`), Task 2 (`ThreadManager`, `ExitSignal`, `bind_current_thread`).
- Produces:
  - guest-callable `PsCreateSystemThreadEx`, `PsTerminateSystemThread`, `NtSuspendThread`, `NtResumeThread`, `KeSetBasePriorityThread`, `KeQueryBasePriorityThread`, `KeSetDisableBoostThread`;
  - internal `detail::finish_guest_thread(ThreadContext&, NTSTATUS)` and `ThreadManager::find(const void* kthread)`;
  - the thread object: the context's `kthread` is now the body of a Thread object;
  - `NtCurrentThread()` (`(HANDLE)-2`) is accepted by `reference_by_handle`.

- [ ] **Step 1: Check the signatures in Ghidra**

Two call sites are already verified (facts at the top of this plan):
- `PsCreateSystemThreadEx`: 10 arguments, called from `CreateThread` at `0x00147F8C`;
- `PsTerminateSystemThread`: 1 argument, called from `0x00147EBB`.

Check the other five the same way as in Task 5 Step 1. Expected (all stdcall):

| Function | Arguments |
|---|---|
| NtSuspendThread | ThreadHandle, PreviousSuspendCount* |
| NtResumeThread | ThreadHandle, PreviousSuspendCount* |
| KeSetBasePriorityThread | Thread (KTHREAD*), Increment; returns the old increment |
| KeQueryBasePriorityThread | Thread; returns the increment |
| KeSetDisableBoostThread | Thread, Disable; returns the old value |

XAPI's `SetThreadPriority` (`0x00147CC0`), `GetThreadPriority` (`0x00147D12`) and `SetThreadPriorityBoost` (`0x00147D66`) are the expected callers of the last three.

- [ ] **Step 2: Write the failing tests**

`tests/xkrnl/test_threads.cpp`:

```cpp
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/kpcr.h>
#include <xkrnl/status.h>
#include <xplat/xplat.h>

#include <atomic>
#include <cstring>

#include "kernel_fixture.h"
#include "kernel_state.h"

using namespace xkrnl;

namespace {

std::atomic<int> g_runs{0};
std::atomic<uintptr_t> g_context{0};
std::atomic<uint32_t> g_unique_thread{0};

void XBOXAPI record_run(PVOID context) {
    g_context = uintptr_t(context);
    uint32_t id = 0;
    std::memcpy(&id, detail::current_thread().kthread + kthread_off::UniqueThread, 4);
    g_unique_thread = id;
    ++g_runs;
}

// Stands in for XAPI's thread startup (0x00147EBB): calls the routine, then ends the thread with
// PsTerminateSystemThread, which never returns.
void XBOXAPI fake_xapi_startup(PKSTART_ROUTINE routine, PVOID context) {
    routine(context);
    PsTerminateSystemThread(0x1234);
}

OBJECT_TYPE* thread_type(KernelFixture& f) {
    return static_cast<OBJECT_TYPE*>(f.kernel->data_export(259));   // PsThreadObjectType
}

}  // namespace

TEST_CASE("PsCreateSystemThreadEx runs StartRoutine through SystemRoutine, and the thread object signals on exit") {
    KernelFixture f;
    g_runs = 0;
    HANDLE thread = nullptr;
    HANDLE id = nullptr;
    int marker = 0;
    REQUIRE(PsCreateSystemThreadEx(&thread, 0, 0x10000, 0x14, &id, &record_run, &marker, FALSE, FALSE,
                                   &fake_xapi_startup) == STATUS_SUCCESS);
    CHECK(id != nullptr);
    CHECK(uintptr_t(id) % 4 == 0);
    LARGE_INTEGER five_seconds = relative_ms(5000);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, &five_seconds) == STATUS_WAIT_0);
    CHECK(g_runs == 1);
    CHECK(g_context == uintptr_t(&marker));
    CHECK(g_unique_thread == uint32_t(uintptr_t(id)));   // ETHREAD.UniqueThread is the id the caller got back

    // The thread is gone, but its object lives on while the handle is open.
    PVOID body = nullptr;
    REQUIRE(ObReferenceObjectByHandle(thread, thread_type(f), &body) == STATUS_SUCCESS);
    CHECK(static_cast<DISPATCHER_HEADER*>(body)->Type == ThreadObject);
    CHECK(static_cast<DISPATCHER_HEADER*>(body)->SignalState == 1);
    ObfDereferenceObject(body);
    CHECK(NtClose(thread) == STATUS_SUCCESS);
}

TEST_CASE("without a SystemRoutine the StartRoutine runs directly, and returning ends the thread") {
    KernelFixture f;
    g_runs = 0;
    HANDLE thread = nullptr;
    REQUIRE(PsCreateSystemThreadEx(&thread, 0, 0, 0, nullptr, &record_run, nullptr, FALSE, FALSE, nullptr) ==
            STATUS_SUCCESS);
    LARGE_INTEGER five_seconds = relative_ms(5000);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, &five_seconds) == STATUS_WAIT_0);
    CHECK(g_runs == 1);
    NtClose(thread);
}

TEST_CASE("a suspended thread starts when its suspend count reaches zero (ruling R5)") {
    KernelFixture f;
    g_runs = 0;
    HANDLE thread = nullptr;
    REQUIRE(PsCreateSystemThreadEx(&thread, 0, 0, 0, nullptr, &record_run, nullptr, TRUE, FALSE, nullptr) ==
            STATUS_SUCCESS);
    xplat_sleep_ns(50'000'000);
    CHECK(g_runs == 0);
    ULONG previous = 99;
    CHECK(NtSuspendThread(thread, &previous) == STATUS_SUCCESS);   // not started yet: the count goes up
    CHECK(previous == 1);
    CHECK(NtResumeThread(thread, &previous) == STATUS_SUCCESS);
    CHECK(previous == 2);
    xplat_sleep_ns(50'000'000);
    CHECK(g_runs == 0);   // still suspended once
    CHECK(NtResumeThread(thread, &previous) == STATUS_SUCCESS);
    CHECK(previous == 1);
    LARGE_INTEGER five_seconds = relative_ms(5000);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, &five_seconds) == STATUS_WAIT_0);
    CHECK(g_runs == 1);
    NtClose(thread);
}

TEST_CASE("NtCurrentThread and the priority calls work on the calling thread") {
    KernelFixture f;
    PVOID self = nullptr;
    REQUIRE(ObReferenceObjectByHandle(detail::current_thread_handle(), thread_type(f), &self) == STATUS_SUCCESS);
    CHECK(self == detail::current_thread().kthread);
    CHECK(KeSetBasePriorityThread(self, 2) == 0);   // THREAD_PRIORITY_HIGHEST
    CHECK(KeQueryBasePriorityThread(self) == 2);
    CHECK(KeSetBasePriorityThread(self, 0) == 2);
    CHECK(KeSetDisableBoostThread(self, 1) == 0);
    CHECK(KeSetDisableBoostThread(self, 0) == 1);
    ObfDereferenceObject(self);
}
```

`tests/probes/guest_thread_crash.cpp`:

```cpp
// Test helper for spec M2 §7 "Crash filter on a guest thread": proves the host's crash filter sees a crash on a
// thread created through PsCreateSystemThreadEx. Usage: jsrf_crash_probe <log file>. It installs the crash handler,
// starts a guest thread that writes to address 0, and waits. The crash ends the process; the integration test
// checks the CRASH block in the log and the exit code.
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>

#include <filesystem>
#include <string>

#include "log.h"
#include "runtime/crash.h"

namespace {

void XBOXAPI crash_now(xkrnl::PVOID) {
    volatile int* null_pointer = nullptr;
    *null_pointer = 1;   // an access violation on the guest thread
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const std::filesystem::path log_file = argv[1];
    std::string err;
    if (!host::log::init(log_file, err)) return 3;
    host::runtime::install_crash_handler(nullptr, log_file.parent_path() / "jsrf_crash_probe.dmp");
    xkrnl::Kernel kernel(xkrnl::Config{}, xkrnl::HostHooks{});
    kernel.make_current();
    xkrnl::HANDLE thread = nullptr;
    if (xkrnl::PsCreateSystemThreadEx(&thread, 0, 0, 0, nullptr, &crash_now, nullptr, xkrnl::FALSE, xkrnl::FALSE,
                                      nullptr) != 0)
        return 4;
    kernel.wait_for_exit();   // the crash ends the process before this returns
    return 5;
}
```

In `tests/integration/test_boot.cpp`, append (the helpers `run`, `read_all` and `unique_temp_path` are already in the file):

```cpp
// Spec M2 §7: a crash on a thread created through PsCreateSystemThreadEx must reach the host's crash filter (an M1
// carry-over). Needs no game files, so it always runs.
TEST_CASE("boot: a crash on a guest thread produces a CRASH block") {
    const fs::path log = unique_temp_path("jsrf_crash_probe").replace_extension(".log");
    std::error_code ec;
    fs::remove(log, ec);
    const DWORD code = run(L"\"" + fs::path(JSRF_CRASH_PROBE_EXE).wstring() + L"\" \"" + log.wstring() + L"\"");
    const std::string text = read_all(log);
    INFO("exit code ", code, ", log:\n", text);
    CHECK(code == 0xC0000005);   // EXCEPTION_ACCESS_VIOLATION: the filter lets the process die with the code
    CHECK(text.find("CRASH") != std::string::npos);
    fs::remove(log, ec);
    fs::remove(log.parent_path() / "jsrf_crash_probe.dmp", ec);
}
```

In `tests/CMakeLists.txt`:
- add `xkrnl/test_threads.cpp` to the xkrnl sources;
- in the integration block, before `add_executable(jsrf_integration_tests ...)`, add:
```cmake
  # Spec M2 §7: a tiny program that crashes on a guest thread, run by the integration tests.
  add_executable(jsrf_crash_probe probes/guest_thread_crash.cpp)
  target_link_libraries(jsrf_crash_probe PRIVATE jsrf_host_core)
  target_compile_features(jsrf_crash_probe PRIVATE cxx_std_20)
```
- add `JSRF_CRASH_PROBE_EXE="$<TARGET_FILE:jsrf_crash_probe>"` to the integration target's `target_compile_definitions`, and `add_dependencies(jsrf_integration_tests jsrf jsrf_crash_probe)`.

- [ ] **Step 3: Run the build to see it fail**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```
Expected: `PsCreateSystemThreadEx` (and the other new functions) not declared.

- [ ] **Step 4: Make the KTHREAD a thread object**

In `libs/xkrnl/src/thread_context.h`:
- Add these members at the end of `ThreadContext`:

```cpp
    // Set by PsCreateSystemThreadEx (null for the entry thread and adopted threads).
    PKSTART_ROUTINE start_routine = nullptr;
    PVOID start_context = nullptr;
    PKSYSTEM_ROUTINE system_routine = nullptr;
    // CreateSuspended: the thread waits at its start gate while this is above 0 (ruling R5). This and `started`
    // are guarded by the dispatcher lock.
    ULONG suspend_count = 0;
    bool started = false;
    // KeSetBasePriorityThread's increment, kept here (ruling R5). `priority_pending`: set before the thread
    // started, so the thread applies it to itself at its start gate.
    LONG base_priority = 0;
    bool priority_pending = false;
    ULONG disable_boost = 0;   // KeSetDisableBoostThread; the host has no equivalent, so it is only remembered
```
- Change the `kthread` comment to `// the body of the thread object: KTHREAD/ETHREAD, kKthreadSize bytes`.
- Declare after `current_thread()`:

```cpp
// The end of a guest thread (spec M2 §4.3): signals its thread object, frees the context and counts the thread as
// exited. The host thread must end right after (return from its thread function, or xplat_thread_exit).
void finish_guest_thread(ThreadContext& t, NTSTATUS exit_status);
```
- In `ThreadManager`, add `ThreadContext* find(const void* kthread) const;` (the context whose thread object body is `kthread`, or nullptr once that thread has ended), and members `mutable std::mutex by_object_lock_; std::map<const void*, ThreadContext*> by_object_;` (add `#include <map>`).

In `libs/xkrnl/src/thread_context.cpp` (add `#include "ke_dispatcher.h"`):
- In `ThreadManager::create`, replace `t->kthread = static_cast<uint8_t*>(pool_.alloc(kKthreadSize));` with:

```cpp
    // The KTHREAD is the body of the thread object (spec M2 §4.1). The context owns the object's first pointer
    // reference until the thread ends; handles add their own.
    t->kthread = static_cast<uint8_t*>(owner_.ob.create(owner_.ob.thread_type, kKthreadSize));
```
  and after `init_kpcr(*t);` add:

```cpp
    // The thread object is waitable: signaled once the thread has ended. (Size is the XDK's object size in dwords;
    // nothing reads it.)
    init_dispatcher_header(*reinterpret_cast<DISPATCHER_HEADER*>(t->kthread), ThreadObject, 0, 0);
    std::lock_guard<std::mutex> guard(by_object_lock_);
    by_object_[t->kthread] = t;
```
- In `ThreadManager::destroy`, replace `pool_.free(t->kthread);` with:

```cpp
    if (t->kthread) {
        {
            std::lock_guard<std::mutex> guard(by_object_lock_);
            by_object_.erase(t->kthread);
        }
        owner_.ob.dereference(t->kthread);   // open handles keep the object alive after this
    }
```
- Add:

```cpp
ThreadContext* ThreadManager::find(const void* kthread) const {
    std::lock_guard<std::mutex> guard(by_object_lock_);
    const auto it = by_object_.find(kthread);
    return it == by_object_.end() ? nullptr : it->second;
}
```

In `libs/xkrnl/src/ob.cpp`, at the start of `ObjectManager::reference_by_handle` (after `*body = nullptr;`, before taking the lock), add:

```cpp
    if (handle == current_thread_handle()) {
        // NtCurrentThread(): the calling thread's own object. It is not in the handle table.
        void* self = current_thread().kthread;
        if (type && type != thread_type.guest) return STATUS_OBJECT_TYPE_MISMATCH;
        reference(self);
        *body = self;
        return STATUS_SUCCESS;
    }
```

In `libs/xkrnl/src/kernel.cpp`, in `entry_thread_main`, replace the last four statements (`unbind_current_thread(); k.threads.destroy(t); k.exit.guest_thread_exited(); return 0;`) with `finish_guest_thread(*t, 0); return 0;`, and delete the now-unused local `k`.

- [ ] **Step 5: Implement the thread functions**

Append to `libs/xkrnl/include/xkrnl/functions.h`:

```cpp
// ---- Threads (src/ps_thread.cpp) ----
// Checked at CreateThread (0x00147F53): 10 arguments pushed before call [0x001C4088] at 0x00147F8C.
NTSTATUS XBOXAPI PsCreateSystemThreadEx(HANDLE* ThreadHandle, ULONG ThreadExtensionSize, ULONG KernelStackSize,
                                        ULONG TlsDataSize, HANDLE* ThreadId, PKSTART_ROUTINE StartRoutine,
                                        PVOID StartContext, BOOLEAN CreateSuspended, BOOLEAN DebuggerThread,
                                        PKSYSTEM_ROUTINE SystemRoutine);
// Checked at the end of XAPI's thread startup (0x00147EBB): push exit code; call [0x001C4084]; int3.
void XBOXAPI PsTerminateSystemThread(NTSTATUS ExitStatus);
NTSTATUS XBOXAPI NtSuspendThread(HANDLE ThreadHandle, ULONG* PreviousSuspendCount);
NTSTATUS XBOXAPI NtResumeThread(HANDLE ThreadHandle, ULONG* PreviousSuspendCount);
LONG XBOXAPI KeSetBasePriorityThread(PVOID Thread, LONG Increment);
LONG XBOXAPI KeQueryBasePriorityThread(PVOID Thread);
ULONG XBOXAPI KeSetDisableBoostThread(PVOID Thread, ULONG Disable);
```
(Replace the two `Checked at` lines for the other five with the call sites found in Step 1.)

`libs/xkrnl/src/ps_thread.cpp`:

```cpp
// Guest threads (spec M2 §4.3). Each Xbox thread is a host thread from xplat with its own fake KPCR, TLS area and
// thread object (ThreadContext). It runs SystemRoutine(StartRoutine, StartContext), which for XAPI's CreateThread
// is XAPI's own thread startup at 0x00147EBB, or StartRoutine(StartContext) when there is no SystemRoutine.
#include <xplat/xplat.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "kernel_state.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {
namespace {

// Xbox base-priority increments (XDK THREAD_PRIORITY_*: IDLE -15, LOWEST -2, BELOW_NORMAL -1, NORMAL 0,
// ABOVE_NORMAL 1, HIGHEST 2, TIME_CRITICAL 15) mapped onto the host's four levels.
xplat_priority host_priority(LONG increment) {
    if (increment >= 15) return XPLAT_PRIORITY_TIME_CRITICAL;
    if (increment >= 2) return XPLAT_PRIORITY_HIGH;
    if (increment <= -2) return XPLAT_PRIORITY_LOW;
    return XPLAT_PRIORITY_NORMAL;
}

// CreateSuspended (ruling R5): wait here until NtResumeThread brings the suspend count to 0. Then apply a priority
// that was set before the thread started; the host can only change the calling thread's priority.
void pass_start_gate(ThreadContext& t) {
    KernelState& k = *t.owner;
    k.dispatcher.lock();
    while (t.suspend_count > 0) k.dispatcher.sleep_locked(t);
    t.started = true;
    const bool apply = t.priority_pending;
    t.priority_pending = false;
    k.dispatcher.unlock();
    if (apply) xplat_thread_set_priority(host_priority(t.base_priority));
}

// Host thread function of every thread PsCreateSystemThreadEx makes.
int guest_thread_main(void* arg) {
    auto* t = static_cast<ThreadContext*>(arg);
    bind_current_thread(*t);
    pass_start_gate(*t);
    if (t->system_routine) {
        t->system_routine(t->start_routine, t->start_context);   // XAPI's 0x00147EBB never returns from here
    } else {
        t->start_routine(t->start_context);
    }
    finish_guest_thread(*t, STATUS_SUCCESS);
    return 0;
}

// The context of the thread object behind `handle`, with a reference on the object the caller must drop.
NTSTATUS thread_by_handle(KernelState& k, HANDLE handle, void** body, ThreadContext** t) {
    const NTSTATUS status = k.ob.reference_by_handle(handle, k.ob.thread_type.guest, body);
    if (!nt_success(status)) return status;
    *t = k.threads.find(*body);
    return STATUS_SUCCESS;
}

}  // namespace

void finish_guest_thread(ThreadContext& t, NTSTATUS exit_status) {
    KernelState& k = *t.owner;
    log(LogLevel::Info, "thread %u exited with status 0x%08X", t.unique_id, unsigned(exit_status));
    k.dispatcher.signal(*reinterpret_cast<DISPATCHER_HEADER*>(t.kthread));
    unbind_current_thread();
    k.threads.destroy(&t);
    k.exit.guest_thread_exited();   // last: it may let boot() return and the process end
}

}  // namespace detail

NTSTATUS XBOXAPI PsCreateSystemThreadEx(HANDLE* ThreadHandle, ULONG ThreadExtensionSize, ULONG KernelStackSize,
                                        ULONG TlsDataSize, HANDLE* ThreadId, PKSTART_ROUTINE StartRoutine,
                                        PVOID StartContext, BOOLEAN CreateSuspended, BOOLEAN /*DebuggerThread*/,
                                        PKSYSTEM_ROUTINE SystemRoutine) {
    detail::KernelState& k = detail::state();
    if (ThreadExtensionSize != 0) {
        // Debugger-only data after the ETHREAD; nothing in a retail game reads it.
        detail::warn_once("PsCreateSystemThreadEx", ThreadExtensionSize, "ThreadExtensionSize is ignored");
    }
    detail::ThreadContext* t = k.threads.create(TlsDataSize);
    if (!t) return STATUS_INSUFFICIENT_RESOURCES;
    t->start_routine = StartRoutine;
    t->start_context = StartContext;
    t->system_routine = SystemRoutine;
    t->suspend_count = CreateSuspended ? 1 : 0;
    if (ThreadHandle) {
        const NTSTATUS status = k.ob.insert_handle(t->kthread, ThreadHandle);
        if (!nt_success(status)) {
            k.threads.destroy(t);
            return status;
        }
    }
    if (ThreadId) *ThreadId = reinterpret_cast<HANDLE>(uintptr_t(t->unique_id));
    const unsigned id = t->unique_id;
    k.exit.guest_thread_starting();
    xplat_thread* host_thread = xplat_thread_create(&detail::guest_thread_main, t,
                                                    std::max(KernelStackSize, detail::kMinStack), "xbox thread");
    if (!host_thread) {
        k.exit.guest_thread_start_failed();
        if (ThreadHandle) k.ob.close(*ThreadHandle);
        k.threads.destroy(t);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    // Detached: the thread object is what tells the guest the thread ended, and the thread may end through
    // xplat_thread_exit, after which joining is not supported.
    xplat_thread_detach(host_thread);
    detail::log(LogLevel::Info, "thread %u created: start 0x%08X, system routine 0x%08X%s", id,
                unsigned(reinterpret_cast<uintptr_t>(StartRoutine)), unsigned(reinterpret_cast<uintptr_t>(SystemRoutine)),
                CreateSuspended ? ", suspended" : "");
    return STATUS_SUCCESS;
}

void XBOXAPI PsTerminateSystemThread(NTSTATUS ExitStatus) {
    detail::ThreadContext* t = detail::current_thread_or_null();
    if (!t || t->adopted) {
        std::fprintf(stderr, "xkrnl: PsTerminateSystemThread on a thread the kernel did not start\n");
        std::abort();
    }
    detail::finish_guest_thread(*t, ExitStatus);
    xplat_thread_exit(0);
}

NTSTATUS XBOXAPI NtResumeThread(HANDLE ThreadHandle, ULONG* PreviousSuspendCount) {
    detail::KernelState& k = detail::state();
    void* body = nullptr;
    detail::ThreadContext* t = nullptr;
    const NTSTATUS status = detail::thread_by_handle(k, ThreadHandle, &body, &t);
    if (!nt_success(status)) return status;
    ULONG previous = 0;
    if (t) {
        k.dispatcher.lock();
        previous = t->suspend_count;
        if (t->suspend_count > 0 && --t->suspend_count == 0) xplat_cond_signal(t->wake);   // open the start gate
        k.dispatcher.unlock();
    }
    if (PreviousSuspendCount) *PreviousSuspendCount = previous;
    k.ob.dereference(body);
    return STATUS_SUCCESS;
}

NTSTATUS XBOXAPI NtSuspendThread(HANDLE ThreadHandle, ULONG* PreviousSuspendCount) {
    detail::KernelState& k = detail::state();
    void* body = nullptr;
    detail::ThreadContext* t = nullptr;
    NTSTATUS status = detail::thread_by_handle(k, ThreadHandle, &body, &t);
    if (!nt_success(status)) return status;
    status = STATUS_NOT_IMPLEMENTED;
    if (t) {
        k.dispatcher.lock();
        // Only a thread still at its start gate can be held (ruling R5): the host cannot stop a running thread.
        if (!t->started) {
            if (PreviousSuspendCount) *PreviousSuspendCount = t->suspend_count;
            ++t->suspend_count;
            status = STATUS_SUCCESS;
        }
        k.dispatcher.unlock();
    }
    if (status == STATUS_NOT_IMPLEMENTED) {
        detail::warn_once("NtSuspendThread", 0, "cannot suspend a running thread (ruling R5); returning STATUS_NOT_IMPLEMENTED");
    }
    k.ob.dereference(body);
    return status;
}

LONG XBOXAPI KeSetBasePriorityThread(PVOID Thread, LONG Increment) {
    detail::KernelState& k = detail::state();
    detail::ThreadContext* t = k.threads.find(Thread);
    if (!t) return 0;   // the thread has ended
    k.dispatcher.lock();
    const LONG previous = t->base_priority;
    t->base_priority = Increment;
    const bool self = t == detail::current_thread_or_null();
    const bool before_start = !t->started;
    if (!self && before_start) t->priority_pending = true;
    k.dispatcher.unlock();
    if (self) {
        xplat_thread_set_priority(detail::host_priority(Increment));
    } else if (!before_start) {
        detail::warn_once("KeSetBasePriorityThread", uint32_t(Increment),
                          "cannot change another running thread's host priority; the value is only stored");
    }
    return previous;
}

LONG XBOXAPI KeQueryBasePriorityThread(PVOID Thread) {
    detail::ThreadContext* t = detail::state().threads.find(Thread);
    return t ? t->base_priority : 0;
}

ULONG XBOXAPI KeSetDisableBoostThread(PVOID Thread, ULONG Disable) {
    detail::ThreadContext* t = detail::state().threads.find(Thread);
    if (!t) return 0;
    const ULONG previous = t->disable_boost;
    t->disable_boost = Disable;
    return previous;
}

}  // namespace xkrnl
```

(`detail::host_priority` and `detail::thread_by_handle` resolve to the helpers in the unnamed namespace inside `detail`: an unnamed namespace's members are visible through its enclosing namespace.)

`libs/xkrnl/src/implementations.cpp`, add a group:

```cpp
        // Task 6: threads
        detail::implementation_entry(124, &KeQueryBasePriorityThread),
        detail::implementation_entry(143, &KeSetBasePriorityThread),
        detail::implementation_entry(144, &KeSetDisableBoostThread),
        detail::implementation_entry(224, &NtResumeThread),
        detail::implementation_entry(231, &NtSuspendThread),
        detail::implementation_entry(255, &PsCreateSystemThreadEx),
        detail::implementation_entry(258, &PsTerminateSystemThread),
```

Add `src/ps_thread.cpp` to `libs/xkrnl/CMakeLists.txt`.

- [ ] **Step 6: Run the tests**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```
```powershell
& "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_tests.exe" --test-case="PsCreateSystemThreadEx*,without a SystemRoutine*,a suspended thread*,NtCurrentThread*,Kernel runs*,rewritten fs:*"
```
Expected: all pass.

- [ ] **Step 7: Ghidra cleanup of `0x00147EBB`**

1. Create the function: `mcp__ghidra__create_function` at `0x00147EBB` (program `default.xbe`). Its body must end at `0x00147F52`, the `INT3` right before `CreateThread`. Check with `mcp__ghidra__get_function_by_address`.
2. Rename it to `xapi__FUN_00147EBB` (`mcp__ghidra__rename_function_by_address`), then `mcp__ghidra__save_program`.
3. Add a row to the table in `symbols/gap_notes.md`:
```
| 0x00147EBB | (no function; undefined bytes) | xapi__FUN_00147EBB | function created here (152 bytes, 0x147EBB-0x147F52); XAPI's thread startup: CreateThread (0x00147F53) passes it as PsCreateSystemThreadEx's SystemRoutine (push 0x147ebb at 0x00147F65). Builds an SEH frame (scope table 0x001E0B88), reads fs:[0x28] at 0x00147ECB, sets up TLS from the XBE template, calls the notify routines and StartRoutine, ends with PsTerminateSystemThread. Runs natively (spec M2 §4.3) |
```
4. Re-export (the Ghidra workflow in Global Constraints) and validate:
```bash
cd "/c/Users/jaylo/JSRF Decompilation" && python tools/validate_symbols.py symbols; echo "exit=$?"; git diff --stat symbols
```
Expected: `symbols OK`, `exit=0`. The changes are a new `functions.csv` row, a new `xdk.csv` row for `xapi__FUN_00147EBB` (XAPILIB), the `0x00147ECB` row of `fs_accesses.csv` now naming that function, and `xdk_coverage.md`. Anything else changing means the Ghidra project drifted: stop and report.

- [ ] **Step 8: Run the boot and record the frontier**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```
```powershell
& "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\host\jsrf.exe" --xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe" --log "$env:TEMP\jsrf_t6.log"; "exit=$LASTEXITCODE"; Get-Content "$env:TEMP\jsrf_t6.log"
```
Expected: `exit=122`. The log shows:
- `thread 8 created: start 0x00147FB4, system routine 0x00147EBB` (the entry thread is id 4);
- the entry thread returning;
- a new `TRAP` line from the main thread.

Run it 5 times: the TRAP line must be identical every time (risk M2-R4). If it is not, stop and investigate the race. Otherwise write the TRAP line into `tests/golden/boot_frontier.txt`. If the trap is a `CRASH` instead, debug it (superpowers:systematic-debugging) before going on.

- [ ] **Step 9: Run everything**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```
Expected: all pass, including `boot: a crash on a guest thread produces a CRASH block`. Then the x64 preset in a separate call.

- [ ] **Step 10: Amend the spec (ruling R5)**

In `docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md` §4.3:
- Replace the "Suspend and resume" bullet with: `**Suspend and resume.** A thread created suspended waits at a start gate until NtResumeThread brings its suspend count to 0. Suspending a thread that is already running returns STATUS_NOT_IMPLEMENTED (M2-D7): SDL3 cannot stop another thread.`
- Replace the "Priorities" bullet with: `**Priorities.** KeSetBasePriorityThread, KeQueryBasePriorityThread and KeSetDisableBoostThread keep their values in the kernel's thread context (the KTHREAD offsets are not modeled). A priority is applied to the host thread when it is set on the calling thread, or when a thread that has not started yet starts.`
- Add a bullet: `**Thread ids.** UniqueThread, and the id PsCreateSystemThreadEx returns, are kernel-assigned multiples of 4 (the entry thread is 4), so they are the same on every run.`
- In the Ghidra-cleanup bullet, append `Done in task 6.`

- [ ] **Step 11: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xkrnl tests/CMakeLists.txt tests/xkrnl/test_threads.cpp tests/probes/guest_thread_crash.cpp tests/integration/test_boot.cpp tests/golden/boot_frontier.txt symbols docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md
git -c user.email="jaylon@kobo.io" commit -m "xkrnl threads: PsCreateSystemThreadEx, PsTerminateSystemThread, suspend/resume, priorities

Thread objects signal on exit; CreateSuspended threads wait at a start gate.
A guest-thread crash reaches the host crash filter (new probe test).
Ghidra: created xapi__FUN_00147EBB (XAPI thread startup) and re-exported.
New frontier: <the TRAP line from Step 8>

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---


## Task 7: Memory — virtual, contiguous and system memory, and the pool

Spec: M2 §4.4. The low-address pool already exists (Task 2, ruling R2).

**Files:**
- Create: `libs/xkrnl/src/mm_constants.h`, `libs/xkrnl/src/mm.h`, `libs/xkrnl/src/mm.cpp`, `libs/xkrnl/src/ex_pool.cpp`, `tests/xkrnl/test_memory.cpp`
- Modify: `libs/xkrnl/include/xkrnl/xbox_types.h`, `libs/xkrnl/include/xkrnl/functions.h`, `libs/xkrnl/src/kernel_state.h`, `libs/xkrnl/src/implementations.cpp`, `libs/xkrnl/CMakeLists.txt`, `tests/CMakeLists.txt`, `tests/golden/boot_frontier.txt` (if the frontier moves)

**Interfaces:**
- Consumes: `xplat_vm_*` (Task 1), `LowPool` (Task 2), `warn_once` (Task 5).
- Produces:
  - guest-callable:
    - virtual memory: `NtAllocateVirtualMemory`, `NtFreeVirtualMemory`, `NtProtectVirtualMemory`, `NtQueryVirtualMemory`;
    - contiguous memory: `MmAllocateContiguousMemory`, `MmAllocateContiguousMemoryEx`, `MmFreeContiguousMemory`, `MmGetPhysicalAddress`, `MmQueryAllocationSize`, `MmLockUnlockBufferPages`, `MmLockUnlockPhysicalPage`, `MmPersistContiguousMemory`;
    - system memory: `MmAllocateSystemMemory`, `MmFreeSystemMemory`, `MmSetAddressProtect`, `MmQueryAddressProtect`;
    - pool: `ExAllocatePool`, `ExAllocatePoolWithTag`, `ExFreePool`, `ExQueryPoolBlockSize`.
  - `xkrnl::MEMORY_BASIC_INFORMATION`.
  - Internal: the `MEM_*` / `PAGE_*` constants (`mm_constants.h`); `detail::PageAllocations{allocate, free, size_of}`; `KernelState::pages`.

- [ ] **Step 1: Check the signatures in Ghidra**

As in Task 5 Step 1. Expected (all stdcall; XAPI's `VirtualAlloc` / `VirtualFree` / `VirtualProtect` wrappers at `0x00145A2F` / `0x00145A5D` / `0x00145A99`, and the heap code around `0x001493B8`, are likely callers):

| Function | Arguments → result |
|---|---|
| NtAllocateVirtualMemory | BaseAddress* (in/out), ZeroBits, RegionSize* (in/out), AllocationType, Protect → NTSTATUS |
| NtFreeVirtualMemory | BaseAddress* (in/out), RegionSize* (in/out), FreeType → NTSTATUS |
| NtProtectVirtualMemory | BaseAddress* (in/out), RegionSize* (in/out), NewProtect, OldProtect* → NTSTATUS |
| NtQueryVirtualMemory | BaseAddress, MEMORY_BASIC_INFORMATION* → NTSTATUS (the Xbox has no class or length arguments) |
| MmAllocateContiguousMemory | NumberOfBytes → PVOID |
| MmAllocateContiguousMemoryEx | NumberOfBytes, LowestAcceptableAddress, HighestAcceptableAddress, Alignment, ProtectionType → PVOID |
| MmFreeContiguousMemory | BaseAddress |
| MmGetPhysicalAddress | BaseAddress → physical address |
| MmQueryAllocationSize | BaseAddress → bytes |
| MmLockUnlockBufferPages | BaseAddress, NumberOfBytes, UnlockPages |
| MmLockUnlockPhysicalPage | PhysicalAddress, UnlockPage |
| MmPersistContiguousMemory | BaseAddress, NumberOfBytes, Persist |
| MmAllocateSystemMemory | NumberOfBytes, Protect → PVOID |
| MmFreeSystemMemory | BaseAddress, NumberOfBytes → pages freed |
| MmSetAddressProtect | BaseAddress, NumberOfBytes, NewProtect |
| MmQueryAddressProtect | VirtualAddress → protection |
| ExAllocatePool | NumberOfBytes → PVOID |
| ExAllocatePoolWithTag | NumberOfBytes, Tag → PVOID |
| ExFreePool | P |
| ExQueryPoolBlockSize | PoolBlock → bytes |

Most Mm* functions are used by D3D/DSOUND only (trapped), so many will show no XAPI caller. Note "no caller in default.xbe outside D3D/DSOUND; XDK prototype" for those.

- [ ] **Step 2: Write the failing tests**

`tests/xkrnl/test_memory.cpp`:

```cpp
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>
#include <xplat/xplat.h>

#include <cstring>

#include "kernel_fixture.h"
#include "mm_constants.h"

using namespace xkrnl;

namespace {
bool below_2gb(const void* p, size_t size) {
    return uintptr_t(p) + size <= 0x80000000u;
}
}  // namespace

TEST_CASE("NtAllocateVirtualMemory reserves and commits below 2 GB, and NtFreeVirtualMemory releases it") {
    KernelFixture f;
    PVOID base = nullptr;
    SIZE_T size = 100000;
    REQUIRE(NtAllocateVirtualMemory(&base, 0, &size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    REQUIRE(base != nullptr);
    CHECK(size == 102400);   // rounded up to whole 4 KB pages
    CHECK(below_2gb(base, size));
    std::memset(base, 0xAB, size);   // committed and writable

    MEMORY_BASIC_INFORMATION info{};
    REQUIRE(NtQueryVirtualMemory(base, &info) == STATUS_SUCCESS);
    CHECK(info.BaseAddress == base);
    CHECK(info.AllocationBase == base);
    CHECK(info.State == MEM_COMMIT);
    CHECK(info.Protect == PAGE_READWRITE);
    CHECK(info.Type == MEM_PRIVATE);
    CHECK(info.RegionSize == 102400);

    PVOID release = base;
    SIZE_T release_size = 0;
    REQUIRE(NtFreeVirtualMemory(&release, &release_size, MEM_RELEASE) == STATUS_SUCCESS);
    CHECK(release_size == 102400);
    REQUIRE(NtQueryVirtualMemory(base, &info) == STATUS_SUCCESS);
    CHECK(info.State == MEM_FREE);
}

TEST_CASE("pages are committed inside a reservation and decommitted again") {
    KernelFixture f;
    PVOID base = nullptr;
    SIZE_T size = 0x100000;
    REQUIRE(NtAllocateVirtualMemory(&base, 0, &size, MEM_RESERVE, PAGE_NOACCESS) == STATUS_SUCCESS);
    PVOID commit = static_cast<uint8_t*>(base) + 0x3456;
    SIZE_T commit_size = 0x1000;
    REQUIRE(NtAllocateVirtualMemory(&commit, 0, &commit_size, MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    CHECK(commit == static_cast<uint8_t*>(base) + 0x3000);   // rounded down to its page
    CHECK(commit_size == 0x2000);                            // 0x3456 + 0x1000 ends inside the second page
    static_cast<uint8_t*>(commit)[0] = 1;

    PVOID decommit = commit;
    SIZE_T decommit_size = commit_size;
    REQUIRE(NtFreeVirtualMemory(&decommit, &decommit_size, MEM_DECOMMIT) == STATUS_SUCCESS);
    MEMORY_BASIC_INFORMATION info{};
    REQUIRE(NtQueryVirtualMemory(commit, &info) == STATUS_SUCCESS);
    CHECK(info.State == MEM_RESERVE);

    PVOID middle = static_cast<uint8_t*>(base) + 0x10000;
    SIZE_T zero = 0;
    CHECK(NtFreeVirtualMemory(&middle, &zero, MEM_RELEASE) == STATUS_FREE_VM_NOT_AT_BASE);
    PVOID start = base;
    SIZE_T nonzero = 0x1000;
    CHECK(NtFreeVirtualMemory(&start, &nonzero, MEM_RELEASE) == STATUS_INVALID_PARAMETER);
    CHECK(NtFreeVirtualMemory(&start, &zero, MEM_RELEASE) == STATUS_SUCCESS);
}

TEST_CASE("NtProtectVirtualMemory returns the old protection; unsupported protections are refused") {
    KernelFixture f;
    PVOID base = nullptr;
    SIZE_T size = 0x2000;
    REQUIRE(NtAllocateVirtualMemory(&base, 0, &size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    PVOID at = base;
    SIZE_T length = 0x1000;
    ULONG old = 0;
    REQUIRE(NtProtectVirtualMemory(&at, &length, PAGE_READONLY, &old) == STATUS_SUCCESS);
    CHECK(old == PAGE_READWRITE);
    MEMORY_BASIC_INFORMATION info{};
    REQUIRE(NtQueryVirtualMemory(base, &info) == STATUS_SUCCESS);
    CHECK(info.Protect == PAGE_READONLY);
    CHECK(info.RegionSize == 0x1000);   // only the first page changed

    PVOID more = nullptr;
    SIZE_T more_size = 0x1000;
    CHECK(NtAllocateVirtualMemory(&more, 0, &more_size, MEM_RESERVE | MEM_COMMIT, 0x08 /* PAGE_WRITECOPY */) ==
          STATUS_INVALID_PAGE_PROTECTION);
    PVOID release = base;
    SIZE_T zero = 0;
    NtFreeVirtualMemory(&release, &zero, MEM_RELEASE);
}

TEST_CASE("contiguous memory is aligned, sized in pages, identity-mapped and freed") {
    KernelFixture f;
    void* p = MmAllocateContiguousMemoryEx(5000, 0, 0xFFFFFFFF, 0x1000, PAGE_READWRITE | PAGE_WRITECOMBINE);
    REQUIRE(p != nullptr);
    CHECK(uintptr_t(p) % 0x1000 == 0);
    CHECK(below_2gb(p, 5000));
    CHECK(MmQueryAllocationSize(p) == 0x2000);
    CHECK(MmGetPhysicalAddress(p) == uintptr_t(p));
    std::memset(p, 1, 5000);
    MmLockUnlockBufferPages(p, 5000, FALSE);   // no-ops: the host never pages memory out
    MmPersistContiguousMemory(p, 5000, TRUE);
    MmFreeContiguousMemory(p);
    CHECK(MmQueryAllocationSize(p) == 0);

    void* q = MmAllocateContiguousMemory(100);
    REQUIRE(q != nullptr);
    CHECK(MmQueryAllocationSize(q) == 0x1000);
    MmFreeContiguousMemory(q);
}

TEST_CASE("system memory and address protection") {
    KernelFixture f;
    void* p = MmAllocateSystemMemory(0x3000, PAGE_READWRITE);
    REQUIRE(p != nullptr);
    CHECK(below_2gb(p, 0x3000));
    CHECK(MmQueryAddressProtect(p) == PAGE_READWRITE);
    MmSetAddressProtect(p, 0x3000, PAGE_READONLY);
    CHECK(MmQueryAddressProtect(p) == PAGE_READONLY);
    CHECK(MmFreeSystemMemory(p, 0x3000) == 3);   // pages freed
}

TEST_CASE("pool blocks come from the low pool and remember their size") {
    KernelFixture f;
    void* p = ExAllocatePoolWithTag(100, 0x74736574);   // 'test'
    REQUIRE(p != nullptr);
    CHECK(below_2gb(p, 100));
    CHECK(ExQueryPoolBlockSize(p) == 100);
    void* q = ExAllocatePool(32);
    REQUIRE(q != nullptr);
    CHECK(q != p);
    ExFreePool(p);
    ExFreePool(q);
}
```

Add `xkrnl/test_memory.cpp` to the xkrnl sources in `tests/CMakeLists.txt`.

- [ ] **Step 3: Run the build to see it fail**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```
Expected: `mm_constants.h` not found.

- [ ] **Step 4: Write the declarations and constants**

Append to `libs/xkrnl/include/xkrnl/xbox_types.h`, before the closing namespace (with its static_assert inside the `#if XKRNL_XBOX_LAYOUT` block):

```cpp
// MEMORY_BASIC_INFORMATION: what NtQueryVirtualMemory reports about a run of pages.
struct MEMORY_BASIC_INFORMATION {
    PVOID BaseAddress;
    PVOID AllocationBase;
    ULONG AllocationProtect;
    SIZE_T RegionSize;
    ULONG State;     // MEM_COMMIT, MEM_RESERVE or MEM_FREE
    ULONG Protect;   // PAGE_* (committed pages only)
    ULONG Type;      // MEM_PRIVATE, or 0 for free memory
};
```
```cpp
static_assert(sizeof(MEMORY_BASIC_INFORMATION) == 28 && offsetof(MEMORY_BASIC_INFORMATION, RegionSize) == 0x0C &&
                  offsetof(MEMORY_BASIC_INFORMATION, State) == 0x10 && offsetof(MEMORY_BASIC_INFORMATION, Type) == 0x18,
              "MEMORY_BASIC_INFORMATION");
```

`libs/xkrnl/src/mm_constants.h`:

```cpp
#pragma once
// Memory constants of the Xbox kernel's Nt*VirtualMemory and Mm* functions. They have the NT names and values, which
// <windows.h> also defines as macros, so this header (and every file that includes it) must not meet <windows.h>.
#include "xkrnl/xbox_types.h"

namespace xkrnl {

// AllocationType / FreeType / MEMORY_BASIC_INFORMATION.State and Type.
constexpr ULONG MEM_COMMIT = 0x1000;
constexpr ULONG MEM_RESERVE = 0x2000;
constexpr ULONG MEM_DECOMMIT = 0x4000;
constexpr ULONG MEM_RELEASE = 0x8000;
constexpr ULONG MEM_FREE = 0x10000;
constexpr ULONG MEM_PRIVATE = 0x20000;
constexpr ULONG MEM_TOP_DOWN = 0x100000;   // a placement hint
constexpr ULONG MEM_NOZERO = 0x800000;     // Xbox only: "do not zero the pages"

// Page protections. The low byte is the access; the bits above it are modifiers.
constexpr ULONG PAGE_NOACCESS = 0x01;
constexpr ULONG PAGE_READONLY = 0x02;
constexpr ULONG PAGE_READWRITE = 0x04;
constexpr ULONG PAGE_EXECUTE = 0x10;
constexpr ULONG PAGE_EXECUTE_READ = 0x20;
constexpr ULONG PAGE_EXECUTE_READWRITE = 0x40;
constexpr ULONG PAGE_GUARD = 0x100;
constexpr ULONG PAGE_NOCACHE = 0x200;
constexpr ULONG PAGE_WRITECOMBINE = 0x400;

}  // namespace xkrnl
```

Append to `libs/xkrnl/include/xkrnl/functions.h` (replace each "checked at" with what Step 1 found):

```cpp
// ---- Virtual memory (src/mm.cpp) ----
NTSTATUS XBOXAPI NtAllocateVirtualMemory(PVOID* BaseAddress, ULONG_PTR ZeroBits, SIZE_T* RegionSize,
                                         ULONG AllocationType, ULONG Protect);
NTSTATUS XBOXAPI NtFreeVirtualMemory(PVOID* BaseAddress, SIZE_T* RegionSize, ULONG FreeType);
NTSTATUS XBOXAPI NtProtectVirtualMemory(PVOID* BaseAddress, SIZE_T* RegionSize, ULONG NewProtect, ULONG* OldProtect);
NTSTATUS XBOXAPI NtQueryVirtualMemory(PVOID BaseAddress, MEMORY_BASIC_INFORMATION* MemoryInformation);

// ---- Contiguous and system memory (src/mm.cpp) ----
PVOID XBOXAPI MmAllocateContiguousMemory(ULONG NumberOfBytes);
PVOID XBOXAPI MmAllocateContiguousMemoryEx(ULONG NumberOfBytes, ULONG_PTR LowestAcceptableAddress,
                                           ULONG_PTR HighestAcceptableAddress, ULONG Alignment, ULONG ProtectionType);
void XBOXAPI MmFreeContiguousMemory(PVOID BaseAddress);
ULONG_PTR XBOXAPI MmGetPhysicalAddress(PVOID BaseAddress);
ULONG XBOXAPI MmQueryAllocationSize(PVOID BaseAddress);
void XBOXAPI MmLockUnlockBufferPages(PVOID BaseAddress, ULONG NumberOfBytes, BOOLEAN UnlockPages);
void XBOXAPI MmLockUnlockPhysicalPage(ULONG_PTR PhysicalAddress, BOOLEAN UnlockPage);
void XBOXAPI MmPersistContiguousMemory(PVOID BaseAddress, ULONG NumberOfBytes, BOOLEAN Persist);
PVOID XBOXAPI MmAllocateSystemMemory(ULONG NumberOfBytes, ULONG Protect);
ULONG XBOXAPI MmFreeSystemMemory(PVOID BaseAddress, ULONG NumberOfBytes);
void XBOXAPI MmSetAddressProtect(PVOID BaseAddress, ULONG NumberOfBytes, ULONG NewProtect);
ULONG XBOXAPI MmQueryAddressProtect(PVOID VirtualAddress);

// ---- Pool (src/ex_pool.cpp) ----
PVOID XBOXAPI ExAllocatePool(ULONG NumberOfBytes);
PVOID XBOXAPI ExAllocatePoolWithTag(ULONG NumberOfBytes, ULONG Tag);
void XBOXAPI ExFreePool(PVOID P);
ULONG XBOXAPI ExQueryPoolBlockSize(PVOID PoolBlock);
```

- [ ] **Step 5: Implement the memory functions**

`libs/xkrnl/src/mm.h`:

```cpp
#pragma once
#include <cstddef>
#include <map>
#include <mutex>

namespace xkrnl::detail {

// Page allocations made by MmAllocateContiguousMemory(Ex) and MmAllocateSystemMemory. Each is its own reservation
// below 2 GB. The table remembers their page-rounded sizes, for MmQueryAllocationSize and the free calls
// (spec M2 §4.4). Thread-safe.
class PageAllocations {
public:
    PageAllocations() = default;
    ~PageAllocations();   // releases whatever the guest never freed
    PageAllocations(const PageAllocations&) = delete;
    PageAllocations& operator=(const PageAllocations&) = delete;

    void* allocate(size_t bytes, int xplat_prot);   // nullptr on failure
    bool free(void* p, size_t* length);             // false if p is not the start of one of ours
    size_t size_of(const void* p) const;            // 0 if p is not the start of one of ours

private:
    mutable std::mutex lock_;
    std::map<const void*, size_t> sizes_;
};

}  // namespace xkrnl::detail
```

In `libs/xkrnl/src/kernel_state.h`, include `"mm.h"` and add the member `PageAllocations pages;` after `DataExports data;`.

`libs/xkrnl/src/mm.cpp`:

```cpp
// Virtual, contiguous and system memory (spec M2 §4.4). Everything comes from xplat reservations below 2 GB.
//
// Protections: the Xbox's Pentium III has no no-execute bit, so every readable page is executable, and the host
// grants execute access with every readable protection. The cache modifiers (PAGE_NOCACHE, PAGE_WRITECOMBINE) only
// matter to the GPU and are dropped. PAGE_GUARD and the copy-on-write protections are not supported.
#include <xplat/xplat.h>

#include "kernel_state.h"
#include "mm_constants.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {
namespace {

uintptr_t round_down(uintptr_t v, size_t a) {
    return v / a * a;
}
uintptr_t round_up(uintptr_t v, size_t a) {
    return (v + a - 1) / a * a;
}

// Xbox PAGE_* to xplat. Returns false for protections the host does not support.
bool to_xplat_prot(ULONG protect, int& prot) {
    switch (protect & 0xFF) {
        case PAGE_NOACCESS: prot = XPLAT_VM_NOACCESS; return true;
        case PAGE_READONLY:
        case PAGE_EXECUTE:
        case PAGE_EXECUTE_READ: prot = XPLAT_VM_READ | XPLAT_VM_EXEC; return true;
        case PAGE_READWRITE:
        case PAGE_EXECUTE_READWRITE: prot = XPLAT_VM_READ | XPLAT_VM_WRITE | XPLAT_VM_EXEC; return true;
        default: return false;
    }
}

// xplat back to Xbox PAGE_*. Execute access is implied on the Xbox, so it does not show.
ULONG to_xbox_prot(int prot) {
    if (prot & XPLAT_VM_WRITE) return PAGE_READWRITE;
    if (prot & XPLAT_VM_READ) return PAGE_READONLY;
    return PAGE_NOACCESS;
}

// The total size of the reservation that starts at `base`: its runs of pages all share that allocation base.
size_t reservation_size(void* base) {
    size_t total = 0;
    xplat_vm_region r{};
    auto* p = static_cast<uint8_t*>(base);
    while (xplat_vm_query(p + total, &r) && r.state != XPLAT_VM_FREE && r.allocation_base == base) total += r.size;
    return total;
}

}  // namespace

PageAllocations::~PageAllocations() {
    for (const auto& [p, length] : sizes_) xplat_vm_release(const_cast<void*>(p));
}

void* PageAllocations::allocate(size_t bytes, int xplat_prot) {
    if (bytes == 0) return nullptr;
    const size_t length = round_up(bytes, xplat_vm_page_size());
    void* p = xplat_vm_reserve(nullptr, length, 1);
    if (!p) return nullptr;
    if (!xplat_vm_commit(p, length, xplat_prot)) {
        xplat_vm_release(p);
        return nullptr;
    }
    std::lock_guard<std::mutex> guard(lock_);
    sizes_[p] = length;
    return p;
}

bool PageAllocations::free(void* p, size_t* length) {
    {
        std::lock_guard<std::mutex> guard(lock_);
        const auto it = sizes_.find(p);
        if (it == sizes_.end()) return false;
        if (length) *length = it->second;
        sizes_.erase(it);
    }
    xplat_vm_release(p);
    return true;
}

size_t PageAllocations::size_of(const void* p) const {
    std::lock_guard<std::mutex> guard(lock_);
    const auto it = sizes_.find(p);
    return it == sizes_.end() ? 0 : it->second;
}

}  // namespace detail

NTSTATUS XBOXAPI NtAllocateVirtualMemory(PVOID* BaseAddress, ULONG_PTR /*ZeroBits*/, SIZE_T* RegionSize,
                                         ULONG AllocationType, ULONG Protect) {
    // ZeroBits asks for an address with that many high bits clear; everything here is below 2 GB already.
    int prot = 0;
    if (!detail::to_xplat_prot(Protect, prot)) return STATUS_INVALID_PAGE_PROTECTION;
    // MEM_TOP_DOWN and MEM_NOZERO are hints: placement is ours to choose, and fresh pages are always zero.
    const ULONG type = AllocationType & ~(MEM_TOP_DOWN | MEM_NOZERO);
    if (*RegionSize == 0 || type == 0 || (type & ~(MEM_RESERVE | MEM_COMMIT)) != 0) return STATUS_INVALID_PARAMETER;
    const size_t page = xplat_vm_page_size();
    uintptr_t base = uintptr_t(*BaseAddress);
    size_t size = *RegionSize;
    if (type & MEM_RESERVE) {
        // NT rules: a reservation starts on an allocation-granularity boundary and covers whole pages.
        const uintptr_t start = base ? detail::round_down(base, xplat_vm_granularity()) : 0;
        const size_t length = base ? detail::round_up(base + size, page) - start : detail::round_up(size, page);
        void* reserved = xplat_vm_reserve(base ? reinterpret_cast<void*>(start) : nullptr, length, 1);
        if (!reserved) return base ? STATUS_CONFLICTING_ADDRESSES : STATUS_NO_MEMORY;
        if ((type & MEM_COMMIT) && !xplat_vm_commit(reserved, length, prot)) {
            xplat_vm_release(reserved);
            return STATUS_NO_MEMORY;
        }
        base = uintptr_t(reserved);
        size = length;
    } else {
        // MEM_COMMIT alone: whole pages inside an existing reservation.
        if (!base) return STATUS_INVALID_PARAMETER;
        const uintptr_t start = detail::round_down(base, page);
        const size_t length = detail::round_up(base + size, page) - start;
        if (!xplat_vm_commit(reinterpret_cast<void*>(start), length, prot)) return STATUS_CONFLICTING_ADDRESSES;
        base = start;
        size = length;
    }
    *BaseAddress = reinterpret_cast<PVOID>(base);
    *RegionSize = size;
    return STATUS_SUCCESS;
}

NTSTATUS XBOXAPI NtFreeVirtualMemory(PVOID* BaseAddress, SIZE_T* RegionSize, ULONG FreeType) {
    if (FreeType == MEM_RELEASE) {
        // NT rules: releasing frees a whole reservation, so the base must be its start and the size 0.
        xplat_vm_region r{};
        if (!xplat_vm_query(*BaseAddress, &r) || r.state == XPLAT_VM_FREE) return STATUS_MEMORY_NOT_ALLOCATED;
        if (r.allocation_base != *BaseAddress) return STATUS_FREE_VM_NOT_AT_BASE;
        if (*RegionSize != 0) return STATUS_INVALID_PARAMETER;
        const size_t total = detail::reservation_size(*BaseAddress);
        if (!xplat_vm_release(*BaseAddress)) return STATUS_MEMORY_NOT_ALLOCATED;
        *RegionSize = total;
        return STATUS_SUCCESS;
    }
    if (FreeType == MEM_DECOMMIT) {
        const size_t page = xplat_vm_page_size();
        const uintptr_t start = detail::round_down(uintptr_t(*BaseAddress), page);
        const size_t length = detail::round_up(uintptr_t(*BaseAddress) + *RegionSize, page) - start;
        if (!xplat_vm_decommit(reinterpret_cast<void*>(start), length)) return STATUS_MEMORY_NOT_ALLOCATED;
        *BaseAddress = reinterpret_cast<PVOID>(start);
        *RegionSize = length;
        return STATUS_SUCCESS;
    }
    return STATUS_INVALID_PARAMETER;
}

NTSTATUS XBOXAPI NtProtectVirtualMemory(PVOID* BaseAddress, SIZE_T* RegionSize, ULONG NewProtect, ULONG* OldProtect) {
    int prot = 0;
    if (!detail::to_xplat_prot(NewProtect, prot)) return STATUS_INVALID_PAGE_PROTECTION;
    const size_t page = xplat_vm_page_size();
    const uintptr_t start = detail::round_down(uintptr_t(*BaseAddress), page);
    const size_t length = detail::round_up(uintptr_t(*BaseAddress) + *RegionSize, page) - start;
    int old = 0;
    if (!xplat_vm_protect(reinterpret_cast<void*>(start), length, prot, &old)) return STATUS_NOT_COMMITTED;
    if (OldProtect) *OldProtect = detail::to_xbox_prot(old);
    *BaseAddress = reinterpret_cast<PVOID>(start);
    *RegionSize = length;
    return STATUS_SUCCESS;
}

NTSTATUS XBOXAPI NtQueryVirtualMemory(PVOID BaseAddress, MEMORY_BASIC_INFORMATION* MemoryInformation) {
    xplat_vm_region r{};
    if (!xplat_vm_query(BaseAddress, &r)) return STATUS_INVALID_PARAMETER;
    MEMORY_BASIC_INFORMATION& m = *MemoryInformation;
    m.BaseAddress = r.base;
    m.AllocationBase = r.allocation_base;
    m.AllocationProtect = r.state == XPLAT_VM_FREE ? 0 : detail::to_xbox_prot(r.allocation_prot);
    m.RegionSize = r.size;
    m.State = r.state == XPLAT_VM_COMMITTED ? MEM_COMMIT : r.state == XPLAT_VM_RESERVED ? MEM_RESERVE : MEM_FREE;
    m.Protect = r.state == XPLAT_VM_COMMITTED ? detail::to_xbox_prot(r.prot) : 0;
    m.Type = r.state == XPLAT_VM_FREE ? 0 : MEM_PRIVATE;
    return STATUS_SUCCESS;
}

PVOID XBOXAPI MmAllocateContiguousMemoryEx(ULONG NumberOfBytes, ULONG_PTR /*LowestAcceptableAddress*/,
                                           ULONG_PTR /*HighestAcceptableAddress*/, ULONG Alignment,
                                           ULONG ProtectionType) {
    // The address limits are physical-memory limits for the GPU; physical addresses are identity-mapped here
    // (MmGetPhysicalAddress), and only D3D, which the host replaces, cares about them.
    if (Alignment > xplat_vm_granularity()) {
        detail::warn_once("MmAllocateContiguousMemoryEx", Alignment,
                          "alignment above the allocation granularity is not supported; returning NULL");
        return nullptr;
    }
    int prot = 0;
    if (!detail::to_xplat_prot(ProtectionType, prot)) return nullptr;
    // Reservations start on the allocation granularity (64 KB on Windows), which satisfies any smaller alignment.
    return detail::state().pages.allocate(NumberOfBytes, prot);
}

PVOID XBOXAPI MmAllocateContiguousMemory(ULONG NumberOfBytes) {
    return MmAllocateContiguousMemoryEx(NumberOfBytes, 0, 0xFFFFFFFF, 0, PAGE_READWRITE);
}

void XBOXAPI MmFreeContiguousMemory(PVOID BaseAddress) {
    if (!detail::state().pages.free(BaseAddress, nullptr)) {
        detail::log(LogLevel::Error, "MmFreeContiguousMemory(%p): not an allocation of ours", BaseAddress);
    }
}

ULONG_PTR XBOXAPI MmGetPhysicalAddress(PVOID BaseAddress) {
    return reinterpret_cast<ULONG_PTR>(BaseAddress);   // identity: there is no separate physical address space
}

ULONG XBOXAPI MmQueryAllocationSize(PVOID BaseAddress) {
    return ULONG(detail::state().pages.size_of(BaseAddress));
}

// The host never pages memory out and does not survive a reboot, so locking pages and keeping contiguous memory
// across a reboot need nothing.
void XBOXAPI MmLockUnlockBufferPages(PVOID, ULONG, BOOLEAN) {}
void XBOXAPI MmLockUnlockPhysicalPage(ULONG_PTR, BOOLEAN) {}
void XBOXAPI MmPersistContiguousMemory(PVOID, ULONG, BOOLEAN) {}

PVOID XBOXAPI MmAllocateSystemMemory(ULONG NumberOfBytes, ULONG Protect) {
    int prot = 0;
    if (!detail::to_xplat_prot(Protect, prot)) return nullptr;
    return detail::state().pages.allocate(NumberOfBytes, prot);
}

ULONG XBOXAPI MmFreeSystemMemory(PVOID BaseAddress, ULONG /*NumberOfBytes*/) {
    size_t length = 0;
    if (!detail::state().pages.free(BaseAddress, &length)) return 0;
    return ULONG(length / xplat_vm_page_size());   // the number of pages freed
}

void XBOXAPI MmSetAddressProtect(PVOID BaseAddress, ULONG NumberOfBytes, ULONG NewProtect) {
    int prot = 0;
    if (!detail::to_xplat_prot(NewProtect, prot) || !xplat_vm_protect(BaseAddress, NumberOfBytes, prot, nullptr)) {
        detail::warn_once("MmSetAddressProtect", NewProtect, "could not change the protection; left as it was");
    }
}

ULONG XBOXAPI MmQueryAddressProtect(PVOID VirtualAddress) {
    xplat_vm_region r{};
    if (!xplat_vm_query(VirtualAddress, &r) || r.state != XPLAT_VM_COMMITTED) return 0;
    return detail::to_xbox_prot(r.prot);
}

}  // namespace xkrnl
```

`libs/xkrnl/src/ex_pool.cpp`:

```cpp
// The kernel pool (spec M2 §4.4): ExAllocatePool blocks come from the low pool, which keeps each block's size.
#include "kernel_state.h"
#include "xkrnl/functions.h"

namespace xkrnl {

PVOID XBOXAPI ExAllocatePoolWithTag(ULONG NumberOfBytes, ULONG /*Tag*/) {
    // The tag only labels the block for debugging tools.
    return detail::state().pool.alloc(NumberOfBytes);
}

PVOID XBOXAPI ExAllocatePool(ULONG NumberOfBytes) {
    return ExAllocatePoolWithTag(NumberOfBytes, 0x656E6F4E);   // 'None', the tag the Xbox kernel uses here
}

void XBOXAPI ExFreePool(PVOID P) {
    detail::state().pool.free(P);
}

ULONG XBOXAPI ExQueryPoolBlockSize(PVOID PoolBlock) {
    return ULONG(detail::state().pool.size_of(PoolBlock));
}

}  // namespace xkrnl
```

`libs/xkrnl/src/implementations.cpp`, add a group:

```cpp
        // Task 7: memory
        detail::implementation_entry(14, &ExAllocatePool),
        detail::implementation_entry(15, &ExAllocatePoolWithTag),
        detail::implementation_entry(17, &ExFreePool),
        detail::implementation_entry(23, &ExQueryPoolBlockSize),
        detail::implementation_entry(165, &MmAllocateContiguousMemory),
        detail::implementation_entry(166, &MmAllocateContiguousMemoryEx),
        detail::implementation_entry(167, &MmAllocateSystemMemory),
        detail::implementation_entry(171, &MmFreeContiguousMemory),
        detail::implementation_entry(172, &MmFreeSystemMemory),
        detail::implementation_entry(173, &MmGetPhysicalAddress),
        detail::implementation_entry(175, &MmLockUnlockBufferPages),
        detail::implementation_entry(176, &MmLockUnlockPhysicalPage),
        detail::implementation_entry(178, &MmPersistContiguousMemory),
        detail::implementation_entry(179, &MmQueryAddressProtect),
        detail::implementation_entry(180, &MmQueryAllocationSize),
        detail::implementation_entry(182, &MmSetAddressProtect),
        detail::implementation_entry(184, &NtAllocateVirtualMemory),
        detail::implementation_entry(199, &NtFreeVirtualMemory),
        detail::implementation_entry(204, &NtProtectVirtualMemory),
        detail::implementation_entry(217, &NtQueryVirtualMemory),
```

Add `src/mm.cpp src/ex_pool.cpp` to `libs/xkrnl/CMakeLists.txt`.

- [ ] **Step 6: Run the tests, then the boot**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```
```powershell
& "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_tests.exe" --test-case="NtAllocateVirtualMemory*,pages are committed*,NtProtectVirtualMemory*,contiguous memory*,system memory*,pool blocks*"
```
Expected: all pass. Then run `jsrf.exe` five times as in Task 6 Step 8. If the TRAP line changed, check that it is identical on all five runs, and update `tests/golden/boot_frontier.txt`.

- [ ] **Step 7: Run everything and commit**

Both presets, as in Global Constraints. Then:

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xkrnl tests/CMakeLists.txt tests/xkrnl/test_memory.cpp tests/golden/boot_frontier.txt
git -c user.email="jaylon@kobo.io" commit -m "xkrnl memory: Nt*VirtualMemory, contiguous and system memory, pool

All guest-visible memory stays below 2 GB; readable pages are executable,
as on the Xbox. Frontier: <the TRAP line, or 'unchanged'>

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---


## Task 8: Object namespace and file I/O

Spec: M2 §4.5, M2-D4, M2-D7. Ruling R6.

Verified in Ghidra while writing this plan:
- `XapiInitProcess` (`0x0014AE08`) creates the D: drive itself. At `0x0014AE77` it calls `IoCreateSymbolicLink(&"\??\D:", &"\Device\CdRom0")`, with the OBJECT_STRINGs at `0x0022DFE4` / `0x0022DFEC` and the text at `0x001E0B7C` / `0x001E0CBC`. It accepts `STATUS_OBJECT_NAME_COLLISION` (`0xC0000035`) as success.
- XAPI's other paths spell the partition in lower case: `\Device\Harddisk0\partition1\TDATA`, `\Device\Harddisk0\partition1\UDATA`, `\Device\Harddisk0\partition1\` (strings at `0x001E0C44`–`0x001E0CA0`). Name comparisons must therefore ignore case.
- So the kernel creates no links of its own. It only provides the devices.

**Files:**
- Create:
  - sources: `libs/xkrnl/src/io_constants.h`, `libs/xkrnl/src/io_namespace.h`, `libs/xkrnl/src/io_namespace.cpp`, `libs/xkrnl/src/io_file.h`, `libs/xkrnl/src/io_file.cpp`, `libs/xkrnl/src/io_info.cpp`, `libs/xkrnl/src/io_directory.cpp`;
  - tests: `tests/xkrnl/test_namespace.cpp`, `tests/xkrnl/test_files.cpp`, `tests/xkrnl/test_directory.cpp`.
- Modify: `libs/xkrnl/include/xkrnl/xbox_types.h`, `libs/xkrnl/include/xkrnl/functions.h`, `libs/xkrnl/src/kernel_state.h`, `libs/xkrnl/src/kernel.cpp`, `libs/xkrnl/src/data_exports.cpp`, `libs/xkrnl/src/implementations.cpp`, `libs/xkrnl/CMakeLists.txt`, `tests/xkrnl/kernel_fixture.h`, `tests/CMakeLists.txt`, `tests/golden/boot_frontier.txt` (if the frontier moves), `docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md`

**Interfaces:**
- Consumes: Task 5 (`ObjectManager`, `Dispatcher::queue_user_apc`, `NtSetEvent`, `warn_once`, `current_thread`), Task 1 (`xplat_file_*`, `xplat_stat`, `xplat_list_dir`, `xplat_mkdir`, `xplat_remove`, `xplat_rename`, `xplat_resolve_case`).
- Produces:
  - guest-callable:
    - links: `IoCreateSymbolicLink`, `IoDeleteSymbolicLink`, `NtOpenSymbolicLinkObject`, `NtQuerySymbolicLinkObject`;
    - files: `NtCreateFile`, `NtOpenFile`, `NtReadFile`, `NtWriteFile`, `NtFlushBuffersFile`;
    - information: `NtQueryInformationFile`, `NtSetInformationFile`, `NtQueryVolumeInformationFile`, `NtQueryDirectoryFile`.
  - Xbox structures `FILE_BASIC_INFORMATION`, `FILE_STANDARD_INFORMATION`, `FILE_POSITION_INFORMATION`, `FILE_END_OF_FILE_INFORMATION`, `FILE_ALLOCATION_INFORMATION`, `FILE_DISPOSITION_INFORMATION`, `FILE_RENAME_INFORMATION`, `FILE_NETWORK_OPEN_INFORMATION`, `FILE_DIRECTORY_INFORMATION`, `FILE_FS_SIZE_INFORMATION`, `FILE_FS_FULL_SIZE_INFORMATION`.
  - Internal:
    - `io_constants.h`;
    - `detail::Device{name, host_root, read_only, total_bytes, free_bytes}`, `detail::ResolvedPath{device, relative}`, `detail::Namespace{create_link, delete_link, link_target, resolve, host_path, xbox_path}`;
    - `detail::FileObject`, `detail::FileRef`, `detail::object_path`, `detail::complete_io`, `detail::wildcard_match`;
    - `KernelState::ns`.
  - The `HalDiskCachePartitionCount` data export now starts at 3.
  - Test helper `XPath` in `kernel_fixture.h`.

- [ ] **Step 1: Check the signatures in Ghidra**

As in Task 5 Step 1. The file-function callers are listed in `symbols/gap_notes.md`:
- `xapi__FUN_001455A3` (CreateFile-shaped);
- `xapi__FUN_00145F8B` (ReadFile);
- `xapi__FUN_00146078` (WriteFile);
- `xapi__FUN_00145E7E` (FindFirstFile);
- `xapi__FUN_0014614E` (SetFilePointer);
- `xapi__FUN_0014646E` (GetDiskFreeSpaceEx).

Expected (all stdcall):

| Function | Arguments |
|---|---|
| NtCreateFile | FileHandle*, DesiredAccess, ObjectAttributes*, IoStatusBlock*, AllocationSize*, FileAttributes, ShareAccess, CreateDisposition, CreateOptions |
| NtOpenFile | FileHandle*, DesiredAccess, ObjectAttributes*, IoStatusBlock*, ShareAccess, OpenOptions |
| NtReadFile / NtWriteFile | FileHandle, Event, ApcRoutine, ApcContext, IoStatusBlock*, Buffer, Length, ByteOffset* |
| NtFlushBuffersFile | FileHandle, IoStatusBlock* |
| NtQueryInformationFile / NtSetInformationFile | FileHandle, IoStatusBlock*, FileInformation, Length, FileInformationClass |
| NtQueryVolumeInformationFile | FileHandle, IoStatusBlock*, FsInformation, Length, FsInformationClass |
| NtQueryDirectoryFile | FileHandle, Event, ApcRoutine, ApcContext, IoStatusBlock*, FileInformation, Length, FileInformationClass, FileMask (OBJECT_STRING*), RestartScan |
| IoCreateSymbolicLink | SymbolicLinkName (OBJECT_STRING*), DeviceName (OBJECT_STRING*) |
| IoDeleteSymbolicLink | SymbolicLinkName (OBJECT_STRING*) |
| NtOpenSymbolicLinkObject | LinkHandle*, ObjectAttributes* |
| NtQuerySymbolicLinkObject | LinkHandle, LinkTarget (OBJECT_STRING*, in/out), ReturnedLength* |

Also confirm in `xapi__FUN_00145E7E` that `FILE_DIRECTORY_INFORMATION.FileName` holds 8-bit characters (the Xbox's OCHAR): the name is copied byte by byte, starting at offset `0x40` of the buffer. If it is 16-bit, stop and report: the structure below would be wrong.

- [ ] **Step 2: Write the failing tests**

Add to `tests/xkrnl/kernel_fixture.h`:

```cpp
// OBJECT_ATTRIBUTES for an absolute Xbox path, for the file functions.
struct XPath {
    XString name;
    xkrnl::OBJECT_ATTRIBUTES attributes;
    explicit XPath(std::string path)
        : name(std::move(path)), attributes{nullptr, name.get(), xkrnl::OBJ_CASE_INSENSITIVE} {}
    XPath(const XPath&) = delete;
    XPath& operator=(const XPath&) = delete;
    xkrnl::OBJECT_ATTRIBUTES* get() { return &attributes; }
};
```

`tests/xkrnl/test_namespace.cpp`:

```cpp
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>

#include <cstring>

#include "kernel_fixture.h"
#include "kernel_state.h"

using namespace xkrnl;

TEST_CASE("paths resolve through \\?? links to a device, without regard to case (spec M2 §4.5)") {
    KernelFixture f;
    XString d("\\??\\D:"), cdrom("\\Device\\CdRom0");
    REQUIRE(IoCreateSymbolicLink(d.get(), cdrom.get()) == STATUS_SUCCESS);
    CHECK(IoCreateSymbolicLink(d.get(), cdrom.get()) == STATUS_OBJECT_NAME_COLLISION);
    // XAPI writes the partition in lower case (string at 0x001E0C44).
    XString t("\\??\\T:"), tdata("\\Device\\Harddisk0\\partition1\\TDATA\\5345000A");
    REQUIRE(IoCreateSymbolicLink(t.get(), tdata.get()) == STATUS_SUCCESS);

    detail::Namespace& ns = detail::state().ns;
    detail::ResolvedPath r;
    REQUIRE(ns.resolve("\\??\\d:\\Media\\Sound.afs", r) == STATUS_SUCCESS);
    CHECK(r.device->name == "\\Device\\CdRom0");
    CHECK(r.relative == "Media\\Sound.afs");
    CHECK(ns.xbox_path(r) == "\\Device\\CdRom0\\Media\\Sound.afs");
    REQUIRE(ns.resolve("\\??\\T:\\save.dat", r) == STATUS_SUCCESS);
    CHECK(r.device->name == "\\Device\\Harddisk0\\Partition1");
    CHECK(r.relative == "TDATA\\5345000A\\save.dat");
    REQUIRE(ns.resolve("\\??\\D:", r) == STATUS_SUCCESS);   // the device root itself
    CHECK(r.relative.empty());

    CHECK(ns.resolve("\\??\\D:Media", r) == STATUS_OBJECT_PATH_NOT_FOUND);   // "D:Media" is not "D:" then "\Media"
    CHECK(ns.resolve("\\??\\D:\\..\\outside", r) == STATUS_OBJECT_NAME_INVALID);
    CHECK(ns.resolve("\\Device\\Harddisk0\\Partition2\\x", r) == STATUS_OBJECT_PATH_NOT_FOUND);   // ruling R6
    CHECK(ns.resolve("relative\\path", r) == STATUS_OBJECT_NAME_INVALID);

    CHECK(IoDeleteSymbolicLink(t.get()) == STATUS_SUCCESS);
    CHECK(ns.resolve("\\??\\T:\\save.dat", r) == STATUS_OBJECT_PATH_NOT_FOUND);
    CHECK(IoDeleteSymbolicLink(t.get()) == STATUS_OBJECT_NAME_NOT_FOUND);
}

TEST_CASE("NtOpenSymbolicLinkObject and NtQuerySymbolicLinkObject return a link's target") {
    KernelFixture f;
    XString d("\\??\\D:"), cdrom("\\Device\\CdRom0");
    REQUIRE(IoCreateSymbolicLink(d.get(), cdrom.get()) == STATUS_SUCCESS);
    XPath link("\\??\\d:");
    HANDLE h = nullptr;
    REQUIRE(NtOpenSymbolicLinkObject(&h, link.get()) == STATUS_SUCCESS);
    char buffer[64];
    OBJECT_STRING target{0, sizeof buffer, buffer};
    ULONG length = 0;
    REQUIRE(NtQuerySymbolicLinkObject(h, &target, &length) == STATUS_SUCCESS);
    CHECK(std::string(target.Buffer, target.Length) == "\\Device\\CdRom0");
    CHECK(length == 14);
    char tiny[4];
    OBJECT_STRING small{0, sizeof tiny, tiny};
    CHECK(NtQuerySymbolicLinkObject(h, &small, &length) == STATUS_BUFFER_TOO_SMALL);
    CHECK(NtClose(h) == STATUS_SUCCESS);
    XPath missing("\\??\\Q:");
    CHECK(NtOpenSymbolicLinkObject(&h, missing.get()) == STATUS_OBJECT_NAME_NOT_FOUND);
}

TEST_CASE("HalDiskCachePartitionCount starts at 3 (spec M2 §4.5)") {
    KernelFixture f;
    uint32_t count = 0;
    std::memcpy(&count, f.kernel->data_export(40), 4);
    CHECK(count == 3);
}
```

`tests/xkrnl/test_files.cpp`:

```cpp
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

#include "io_constants.h"
#include "kernel_fixture.h"
#include "kernel_state.h"

using namespace xkrnl;
namespace fs = std::filesystem;

namespace {

// The links XapiInitProcess makes for D:, plus an E: for the hard disk's partition 1.
void link_drives() {
    XString d("\\??\\D:"), cdrom("\\Device\\CdRom0"), e("\\??\\E:"), hdd("\\Device\\Harddisk0\\Partition1");
    REQUIRE(IoCreateSymbolicLink(d.get(), cdrom.get()) == STATUS_SUCCESS);
    REQUIRE(IoCreateSymbolicLink(e.get(), hdd.get()) == STATUS_SUCCESS);
}

void write_host_file(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

std::mutex g_log_lock;
std::vector<std::string> g_log;
void capture_log(LogLevel, const char* line) {
    std::lock_guard<std::mutex> guard(g_log_lock);
    g_log.push_back(line);
}

int g_apc_calls = 0;
void XBOXAPI count_apc(PVOID, IO_STATUS_BLOCK*, ULONG) {
    ++g_apc_calls;
}

}  // namespace

TEST_CASE("the disc reads like a disc: offsets, the file position, end of file, and no writes (spec M2 §4.5)") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "data" / "Media" / "Test.bin", "0123456789");
    XPath p("\\??\\D:\\media\\test.BIN");   // FATX is case-insensitive
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(&h, GENERIC_READ | SYNCHRONIZE, p.get(), &iosb, FILE_SHARE_READ,
                       FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE) == STATUS_SUCCESS);
    CHECK(iosb.Information == FILE_OPENED);
    char buf[8] = {};
    LARGE_INTEGER at{2};
    REQUIRE(NtReadFile(h, nullptr, nullptr, nullptr, &iosb, buf, 4, &at) == STATUS_SUCCESS);
    CHECK(iosb.Information == 4);
    CHECK(std::string(buf, 4) == "2345");
    // No offset: carry on from the file position, which the last read left at 6.
    REQUIRE(NtReadFile(h, nullptr, nullptr, nullptr, &iosb, buf, 8, nullptr) == STATUS_SUCCESS);
    CHECK(iosb.Information == 4);
    CHECK(std::string(buf, 4) == "6789");
    CHECK(NtReadFile(h, nullptr, nullptr, nullptr, &iosb, buf, 8, nullptr) == STATUS_END_OF_FILE);
    CHECK(iosb.Information == 0);
    CHECK(NtWriteFile(h, nullptr, nullptr, nullptr, &iosb, buf, 1, nullptr) == STATUS_MEDIA_WRITE_PROTECTED);
    CHECK(NtClose(h) == STATUS_SUCCESS);

    CHECK(NtCreateFile(&h, GENERIC_WRITE, p.get(), &iosb, nullptr, 0, 0, FILE_OPEN, 0) == STATUS_MEDIA_WRITE_PROTECTED);
    XPath fresh("\\??\\D:\\new.bin");
    CHECK(NtCreateFile(&h, GENERIC_WRITE, fresh.get(), &iosb, nullptr, 0, 0, FILE_CREATE, 0) ==
          STATUS_MEDIA_WRITE_PROTECTED);
    XPath missing("\\??\\D:\\nothere.bin");
    CHECK(NtOpenFile(&h, GENERIC_READ, missing.get(), &iosb, 0, 0) == STATUS_OBJECT_NAME_NOT_FOUND);
    XPath missing_dir("\\??\\D:\\nodir\\x.bin");
    CHECK(NtOpenFile(&h, GENERIC_READ, missing_dir.get(), &iosb, 0, 0) == STATUS_OBJECT_PATH_NOT_FOUND);
}

TEST_CASE("files on the hard disk: create, write, query, resize, rename and delete") {
    KernelFixture f;
    link_drives();
    XPath p("\\??\\E:\\save.dat");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtCreateFile(&h, GENERIC_READ | GENERIC_WRITE, p.get(), &iosb, nullptr, FILE_ATTRIBUTE_NORMAL, 0,
                         FILE_CREATE, FILE_SYNCHRONOUS_IO_NONALERT) == STATUS_SUCCESS);
    CHECK(iosb.Information == FILE_CREATED);
    CHECK(fs::exists(f.root / "userdata" / "hdd" / "save.dat"));   // partition 1 is <userdata>/hdd
    LARGE_INTEGER zero{0};
    REQUIRE(NtWriteFile(h, nullptr, nullptr, nullptr, &iosb, const_cast<char*>("hello"), 5, &zero) == STATUS_SUCCESS);
    CHECK(iosb.Information == 5);

    FILE_STANDARD_INFORMATION standard{};
    REQUIRE(NtQueryInformationFile(h, &iosb, &standard, sizeof standard, FileStandardInformation) == STATUS_SUCCESS);
    CHECK(standard.EndOfFile.QuadPart == 5);
    CHECK(standard.AllocationSize.QuadPart == 16384);   // one 16 KB FATX cluster
    CHECK(standard.Directory == 0);
    FILE_POSITION_INFORMATION position{};
    REQUIRE(NtQueryInformationFile(h, &iosb, &position, sizeof position, FilePositionInformation) == STATUS_SUCCESS);
    CHECK(position.CurrentByteOffset.QuadPart == 5);
    FILE_NETWORK_OPEN_INFORMATION open_info{};
    REQUIRE(NtQueryInformationFile(h, &iosb, &open_info, sizeof open_info, FileNetworkOpenInformation) ==
            STATUS_SUCCESS);
    CHECK(open_info.EndOfFile.QuadPart == 5);
    CHECK(open_info.FileAttributes == FILE_ATTRIBUTE_NORMAL);
    CHECK(open_info.LastWriteTime.QuadPart > 0);
    CHECK(NtQueryInformationFile(h, &iosb, &standard, 4, FileStandardInformation) == STATUS_INFO_LENGTH_MISMATCH);
    CHECK(NtQueryInformationFile(h, &iosb, &standard, sizeof standard, 9 /* FileNameInformation */) ==
          STATUS_NOT_IMPLEMENTED);

    FILE_END_OF_FILE_INFORMATION eof{{2}};
    REQUIRE(NtSetInformationFile(h, &iosb, &eof, sizeof eof, FileEndOfFileInformation) == STATUS_SUCCESS);
    REQUIRE(NtQueryInformationFile(h, &iosb, &standard, sizeof standard, FileStandardInformation) == STATUS_SUCCESS);
    CHECK(standard.EndOfFile.QuadPart == 2);

    XString new_name("\\??\\E:\\renamed.dat");
    FILE_RENAME_INFORMATION rename_info{FALSE, nullptr, *new_name.get()};
    REQUIRE(NtSetInformationFile(h, &iosb, &rename_info, sizeof rename_info, FileRenameInformation) == STATUS_SUCCESS);
    CHECK_FALSE(fs::exists(f.root / "userdata" / "hdd" / "save.dat"));
    CHECK(fs::exists(f.root / "userdata" / "hdd" / "renamed.dat"));
    char buf[4] = {};
    REQUIRE(NtReadFile(h, nullptr, nullptr, nullptr, &iosb, buf, 4, &zero) == STATUS_SUCCESS);   // still usable
    CHECK(std::string(buf, iosb.Information) == "he");

    FILE_DISPOSITION_INFORMATION disposition{TRUE};
    REQUIRE(NtSetInformationFile(h, &iosb, &disposition, sizeof disposition, FileDispositionInformation) ==
            STATUS_SUCCESS);
    REQUIRE(NtClose(h) == STATUS_SUCCESS);
    CHECK_FALSE(fs::exists(f.root / "userdata" / "hdd" / "renamed.dat"));   // deleted on close
}

TEST_CASE("create dispositions and directory options") {
    KernelFixture f;
    link_drives();
    XPath p("\\??\\E:\\a.bin");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtCreateFile(&h, GENERIC_WRITE, p.get(), &iosb, nullptr, 0, 0, FILE_OPEN_IF, 0) == STATUS_SUCCESS);
    CHECK(iosb.Information == FILE_CREATED);
    LARGE_INTEGER zero{0};
    NtWriteFile(h, nullptr, nullptr, nullptr, &iosb, const_cast<char*>("xyz"), 3, &zero);
    NtClose(h);
    CHECK(NtCreateFile(&h, GENERIC_WRITE, p.get(), &iosb, nullptr, 0, 0, FILE_CREATE, 0) == STATUS_OBJECT_NAME_COLLISION);
    REQUIRE(NtCreateFile(&h, GENERIC_WRITE, p.get(), &iosb, nullptr, 0, 0, FILE_OVERWRITE_IF, 0) == STATUS_SUCCESS);
    CHECK(iosb.Information == FILE_OVERWRITTEN);
    FILE_STANDARD_INFORMATION standard{};
    NtQueryInformationFile(h, &iosb, &standard, sizeof standard, FileStandardInformation);
    CHECK(standard.EndOfFile.QuadPart == 0);
    NtClose(h);

    XPath dir("\\??\\E:\\folder");
    REQUIRE(NtCreateFile(&h, GENERIC_READ, dir.get(), &iosb, nullptr, 0, 0, FILE_CREATE, FILE_DIRECTORY_FILE) ==
            STATUS_SUCCESS);
    CHECK(fs::is_directory(f.root / "userdata" / "hdd" / "folder"));
    NtClose(h);
    CHECK(NtOpenFile(&h, GENERIC_READ, dir.get(), &iosb, 0, FILE_NON_DIRECTORY_FILE) == STATUS_FILE_IS_A_DIRECTORY);
    CHECK(NtOpenFile(&h, GENERIC_READ, p.get(), &iosb, 0, FILE_DIRECTORY_FILE) == STATUS_NOT_A_DIRECTORY);
}

TEST_CASE("synchronous I/O signals the event and queues the completion routine (M2-D4)") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "data" / "x.bin", "abc");
    XPath p("\\??\\D:\\x.bin");
    HANDLE h = nullptr, event = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(&h, GENERIC_READ, p.get(), &iosb, FILE_SHARE_READ, 0) == STATUS_SUCCESS);
    REQUIRE(NtCreateEvent(&event, nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    char buf[3];
    LARGE_INTEGER zero{0};
    g_apc_calls = 0;
    REQUIRE(NtReadFile(h, event, &count_apc, nullptr, &iosb, buf, 3, &zero) == STATUS_SUCCESS);   // never PENDING
    CHECK(NtWaitForSingleObject(event, FALSE, &zero) == STATUS_WAIT_0);
    CHECK(g_apc_calls == 0);   // runs in the next alertable wait, not before
    CHECK(NtWaitForSingleObjectEx(h, 1, TRUE, &zero) == STATUS_WAIT_0);   // a file handle is always signaled
    LARGE_INTEGER one_second = relative_ms(1000);
    KEVENT never{};
    detail::init_dispatcher_header(never.Header, NotificationEvent, sizeof(KEVENT) / 4, 0);
    CHECK(KeWaitForSingleObject(&never, 0, 1, TRUE, &one_second) == STATUS_USER_APC);
    CHECK(g_apc_calls == 1);
    NtClose(event);
    NtClose(h);
}

TEST_CASE("NtQueryVolumeInformationFile reports each device's size") {
    KernelFixture f;
    link_drives();
    XPath cache("\\Device\\Harddisk0\\Partition3");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(&h, GENERIC_READ, cache.get(), &iosb, 0, FILE_DIRECTORY_FILE) == STATUS_SUCCESS);
    CHECK(fs::is_directory(f.root / "userdata" / "cache" / "3"));   // made on first use
    FILE_FS_SIZE_INFORMATION size{};
    REQUIRE(NtQueryVolumeInformationFile(h, &iosb, &size, sizeof size, FileFsSizeInformation) == STATUS_SUCCESS);
    CHECK(size.BytesPerSector == 512);
    CHECK(size.SectorsPerAllocationUnit == 32);                 // 16 KB clusters
    CHECK(size.TotalAllocationUnits.QuadPart == 4096);          // 64 MB / 16 KB (spec M2 §4.5)
    CHECK(size.AvailableAllocationUnits.QuadPart == 4096);
    FILE_FS_FULL_SIZE_INFORMATION full{};
    REQUIRE(NtQueryVolumeInformationFile(h, &iosb, &full, sizeof full, FileFsFullSizeInformation) == STATUS_SUCCESS);
    CHECK(full.TotalAllocationUnits.QuadPart == 4096);
    CHECK(NtQueryVolumeInformationFile(h, &iosb, &size, sizeof size, 1 /* FileFsVolumeInformation */) ==
          STATUS_NOT_IMPLEMENTED);
    NtClose(h);
}

TEST_CASE("every open is logged with the Xbox path, the host path and the status; so is a file's first read") {
    {
        std::lock_guard<std::mutex> guard(g_log_lock);
        g_log.clear();
    }
    KernelFixture f(HostHooks{nullptr, &capture_log});
    link_drives();
    write_host_file(f.root / "data" / "Media" / "a.bin", "data");
    XPath p("\\??\\D:\\Media\\a.bin");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(&h, GENERIC_READ, p.get(), &iosb, 0, 0) == STATUS_SUCCESS);
    char buf[4];
    LARGE_INTEGER zero{0};
    REQUIRE(NtReadFile(h, nullptr, nullptr, nullptr, &iosb, buf, 4, &zero) == STATUS_SUCCESS);
    REQUIRE(NtReadFile(h, nullptr, nullptr, nullptr, &iosb, buf, 4, &zero) == STATUS_SUCCESS);
    NtClose(h);
    std::lock_guard<std::mutex> guard(g_log_lock);
    int opens = 0, first_reads = 0;
    for (const std::string& line : g_log) {
        if (line.rfind("NtOpenFile \"\\??\\D:\\Media\\a.bin\" -> \"", 0) == 0 && line.find(": 0x00000000") != std::string::npos)
            ++opens;
        if (line.rfind("NtReadFile \"\\Device\\CdRom0\\Media\\a.bin\": first read of 4 bytes at offset 0", 0) == 0)
            ++first_reads;
    }
    CHECK(opens == 1);
    CHECK(first_reads == 1);   // only the first read is logged
}
```

`tests/xkrnl/test_directory.cpp`:

```cpp
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>

#include "io_constants.h"
#include "io_file.h"
#include "kernel_fixture.h"

using namespace xkrnl;
namespace fs = std::filesystem;

namespace {
std::string entry_name(const uint8_t* buffer) {
    const auto* e = reinterpret_cast<const FILE_DIRECTORY_INFORMATION*>(buffer);
    return std::string(e->FileName, e->FileNameLength);
}
}  // namespace

TEST_CASE("wildcard_match: '*' and '?' without regard to case") {
    CHECK(detail::wildcard_match("*.AFS", "a.afs"));
    CHECK(detail::wildcard_match("?.afs", "B.AFS"));
    CHECK_FALSE(detail::wildcard_match("??.afs", "a.afs"));
    CHECK(detail::wildcard_match("*", "anything"));
    CHECK(detail::wildcard_match("a*c", "abbbc"));
    CHECK_FALSE(detail::wildcard_match("a*c", "ab"));
    CHECK(detail::wildcard_match("*.*", "x.y"));
}

TEST_CASE("NtQueryDirectoryFile returns one matching entry per call, sorted, then no more files") {
    KernelFixture f;
    XString d("\\??\\D:"), cdrom("\\Device\\CdRom0");
    REQUIRE(IoCreateSymbolicLink(d.get(), cdrom.get()) == STATUS_SUCCESS);
    const fs::path media = f.root / "data" / "Media";
    fs::create_directories(media / "sub");
    std::ofstream(media / "a.afs", std::ios::binary) << "1234";
    std::ofstream(media / "B.AFS", std::ios::binary) << "5";
    std::ofstream(media / "c.txt", std::ios::binary) << "";

    XPath dir("\\??\\D:\\Media");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(&h, GENERIC_READ, dir.get(), &iosb, FILE_SHARE_READ, FILE_DIRECTORY_FILE) == STATUS_SUCCESS);
    alignas(8) uint8_t buffer[0x200];
    XString mask("*.afs");
    REQUIRE(NtQueryDirectoryFile(h, nullptr, nullptr, nullptr, &iosb, buffer, sizeof buffer, FileDirectoryInformation,
                                 mask.get(), FALSE) == STATUS_SUCCESS);
    const auto* e = reinterpret_cast<const FILE_DIRECTORY_INFORMATION*>(buffer);
    CHECK(entry_name(buffer) == "a.afs");
    CHECK(e->EndOfFile.QuadPart == 4);
    CHECK((e->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0);
    CHECK((e->FileAttributes & FILE_ATTRIBUTE_READONLY) != 0);   // the disc is read-only
    CHECK(iosb.Information == offsetof(FILE_DIRECTORY_INFORMATION, FileName) + 5);
    // Later calls keep the first call's mask.
    REQUIRE(NtQueryDirectoryFile(h, nullptr, nullptr, nullptr, &iosb, buffer, sizeof buffer, FileDirectoryInformation,
                                 nullptr, FALSE) == STATUS_SUCCESS);
    CHECK(entry_name(buffer) == "B.AFS");
    CHECK(NtQueryDirectoryFile(h, nullptr, nullptr, nullptr, &iosb, buffer, sizeof buffer, FileDirectoryInformation,
                               nullptr, FALSE) == STATUS_NO_MORE_FILES);

    // Restart with every name; a buffer too small for the next name does not consume the entry.
    XString all("*");
    const ULONG too_small = ULONG(offsetof(FILE_DIRECTORY_INFORMATION, FileName) + 2);
    CHECK(NtQueryDirectoryFile(h, nullptr, nullptr, nullptr, &iosb, buffer, too_small, FileDirectoryInformation,
                               all.get(), TRUE) == STATUS_BUFFER_OVERFLOW);
    REQUIRE(NtQueryDirectoryFile(h, nullptr, nullptr, nullptr, &iosb, buffer, sizeof buffer, FileDirectoryInformation,
                                 nullptr, FALSE) == STATUS_SUCCESS);
    CHECK(entry_name(buffer) == "a.afs");
    for (const char* expected : {"B.AFS", "c.txt", "sub"}) {
        REQUIRE(NtQueryDirectoryFile(h, nullptr, nullptr, nullptr, &iosb, buffer, sizeof buffer,
                                     FileDirectoryInformation, nullptr, FALSE) == STATUS_SUCCESS);
        CHECK(entry_name(buffer) == expected);
    }
    CHECK((e->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0);   // "sub"

    XString none("*.zzz");
    CHECK(NtQueryDirectoryFile(h, nullptr, nullptr, nullptr, &iosb, buffer, sizeof buffer, FileDirectoryInformation,
                               none.get(), TRUE) == STATUS_NO_SUCH_FILE);   // nothing matched at all
    NtClose(h);
}
```

Add the three test files to the xkrnl sources in `tests/CMakeLists.txt`.

- [ ] **Step 3: Run the build to see it fail**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```
Expected: `io_constants.h` and `io_file.h` not found.

- [ ] **Step 4: Write the structures, constants and declarations**

Append to `libs/xkrnl/include/xkrnl/xbox_types.h` (the static_asserts go in the `XKRNL_XBOX_LAYOUT` block):

```cpp
// ---- File information (NtQuery/SetInformationFile, NtQueryDirectoryFile, NtQueryVolumeInformationFile) ----
// Times are LARGE_INTEGERs in 100 ns since 1601-01-01 UTC. Names are 8-bit characters on the Xbox (OCHAR).

struct FILE_BASIC_INFORMATION {
    LARGE_INTEGER CreationTime, LastAccessTime, LastWriteTime, ChangeTime;
    ULONG FileAttributes;
};
struct FILE_STANDARD_INFORMATION {
    LARGE_INTEGER AllocationSize, EndOfFile;
    ULONG NumberOfLinks;
    BOOLEAN DeletePending, Directory;
};
struct FILE_POSITION_INFORMATION {
    LARGE_INTEGER CurrentByteOffset;
};
struct FILE_END_OF_FILE_INFORMATION {
    LARGE_INTEGER EndOfFile;
};
struct FILE_ALLOCATION_INFORMATION {
    LARGE_INTEGER AllocationSize;
};
struct FILE_DISPOSITION_INFORMATION {
    BOOLEAN DeleteFile;
};
// Xbox version: the new name is an OBJECT_STRING, not an inline wide-character array as on NT.
struct FILE_RENAME_INFORMATION {
    BOOLEAN ReplaceIfExists;
    HANDLE RootDirectory;
    OBJECT_STRING FileName;
};
struct FILE_NETWORK_OPEN_INFORMATION {
    LARGE_INTEGER CreationTime, LastAccessTime, LastWriteTime, ChangeTime, AllocationSize, EndOfFile;
    ULONG FileAttributes;
};
struct FILE_DIRECTORY_INFORMATION {
    ULONG NextEntryOffset;
    ULONG FileIndex;
    LARGE_INTEGER CreationTime, LastAccessTime, LastWriteTime, ChangeTime, EndOfFile, AllocationSize;
    ULONG FileAttributes;
    ULONG FileNameLength;   // bytes
    char FileName[1];       // FileNameLength characters, not NUL-terminated
};
struct FILE_FS_SIZE_INFORMATION {
    LARGE_INTEGER TotalAllocationUnits, AvailableAllocationUnits;
    ULONG SectorsPerAllocationUnit, BytesPerSector;
};
struct FILE_FS_FULL_SIZE_INFORMATION {
    LARGE_INTEGER TotalAllocationUnits, CallerAvailableAllocationUnits, ActualAvailableAllocationUnits;
    ULONG SectorsPerAllocationUnit, BytesPerSector;
};
```
```cpp
static_assert(sizeof(FILE_BASIC_INFORMATION) == 40 && offsetof(FILE_BASIC_INFORMATION, FileAttributes) == 0x20,
              "FILE_BASIC_INFORMATION");
static_assert(sizeof(FILE_STANDARD_INFORMATION) == 24 && offsetof(FILE_STANDARD_INFORMATION, NumberOfLinks) == 0x10 &&
                  offsetof(FILE_STANDARD_INFORMATION, Directory) == 0x15, "FILE_STANDARD_INFORMATION");
static_assert(sizeof(FILE_RENAME_INFORMATION) == 16 && offsetof(FILE_RENAME_INFORMATION, FileName) == 8,
              "FILE_RENAME_INFORMATION");
static_assert(sizeof(FILE_NETWORK_OPEN_INFORMATION) == 56 &&
                  offsetof(FILE_NETWORK_OPEN_INFORMATION, FileAttributes) == 0x30, "FILE_NETWORK_OPEN_INFORMATION");
static_assert(offsetof(FILE_DIRECTORY_INFORMATION, FileAttributes) == 0x38 &&
                  offsetof(FILE_DIRECTORY_INFORMATION, FileName) == 0x40, "FILE_DIRECTORY_INFORMATION");
static_assert(sizeof(FILE_FS_SIZE_INFORMATION) == 24, "FILE_FS_SIZE_INFORMATION");
static_assert(sizeof(FILE_FS_FULL_SIZE_INFORMATION) == 32, "FILE_FS_FULL_SIZE_INFORMATION");
```

`libs/xkrnl/src/io_constants.h`:

```cpp
#pragma once
// Constants of the Xbox I/O functions. They have the NT names and values, some of which <windows.h> also defines as
// macros, so this header must not meet <windows.h>.
#include "xkrnl/xbox_types.h"

namespace xkrnl {

// NtCreateFile CreateDisposition.
constexpr ULONG FILE_SUPERSEDE = 0;      // replace the file if it exists, else create it
constexpr ULONG FILE_OPEN = 1;           // open; fail if missing
constexpr ULONG FILE_CREATE = 2;         // create; fail if it exists
constexpr ULONG FILE_OPEN_IF = 3;        // open, or create if missing
constexpr ULONG FILE_OVERWRITE = 4;      // open and empty; fail if missing
constexpr ULONG FILE_OVERWRITE_IF = 5;   // open and empty, or create if missing

// IO_STATUS_BLOCK.Information after a successful NtCreateFile.
constexpr ULONG_PTR FILE_SUPERSEDED = 0;
constexpr ULONG_PTR FILE_OPENED = 1;
constexpr ULONG_PTR FILE_CREATED = 2;
constexpr ULONG_PTR FILE_OVERWRITTEN = 3;

// CreateOptions / OpenOptions.
constexpr ULONG FILE_DIRECTORY_FILE = 0x00000001;
constexpr ULONG FILE_SYNCHRONOUS_IO_ALERT = 0x00000010;
constexpr ULONG FILE_SYNCHRONOUS_IO_NONALERT = 0x00000020;
constexpr ULONG FILE_NON_DIRECTORY_FILE = 0x00000040;
constexpr ULONG FILE_DELETE_ON_CLOSE = 0x00001000;

// Access rights.
constexpr ACCESS_MASK FILE_READ_DATA = 0x0001;
constexpr ACCESS_MASK FILE_WRITE_DATA = 0x0002;
constexpr ACCESS_MASK FILE_APPEND_DATA = 0x0004;
constexpr ACCESS_MASK FILE_WRITE_EA = 0x0010;
constexpr ACCESS_MASK FILE_WRITE_ATTRIBUTES = 0x0100;
constexpr ACCESS_MASK DELETE = 0x00010000;
constexpr ACCESS_MASK SYNCHRONIZE = 0x00100000;
constexpr ACCESS_MASK GENERIC_ALL = 0x10000000;
constexpr ACCESS_MASK GENERIC_WRITE = 0x40000000;
constexpr ACCESS_MASK GENERIC_READ = 0x80000000;

constexpr ULONG FILE_SHARE_READ = 0x1;
constexpr ULONG FILE_SHARE_WRITE = 0x2;

constexpr ULONG FILE_ATTRIBUTE_READONLY = 0x01;
constexpr ULONG FILE_ATTRIBUTE_DIRECTORY = 0x10;
constexpr ULONG FILE_ATTRIBUTE_NORMAL = 0x80;

// FILE_INFORMATION_CLASS values used here (the NT numbering, which the Xbox shares).
constexpr ULONG FileDirectoryInformation = 1;
constexpr ULONG FileBasicInformation = 4;
constexpr ULONG FileStandardInformation = 5;
constexpr ULONG FileRenameInformation = 10;
constexpr ULONG FileDispositionInformation = 13;
constexpr ULONG FilePositionInformation = 14;
constexpr ULONG FileAllocationInformation = 19;
constexpr ULONG FileEndOfFileInformation = 20;
constexpr ULONG FileNetworkOpenInformation = 34;

// FS_INFORMATION_CLASS values used here.
constexpr ULONG FileFsSizeInformation = 3;
constexpr ULONG FileFsFullSizeInformation = 7;

// ByteOffset.QuadPart that means "use the file position" (LowPart FILE_USE_FILE_POINTER_POSITION = 0xFFFFFFFE,
// HighPart -1).
constexpr int64_t kUseFilePointerPosition = -2;

}  // namespace xkrnl
```

Append to `libs/xkrnl/include/xkrnl/functions.h` (with the Step 1 evidence as comments):

```cpp
// ---- Object namespace (src/io_namespace.cpp) ----
NTSTATUS XBOXAPI IoCreateSymbolicLink(OBJECT_STRING* SymbolicLinkName, OBJECT_STRING* DeviceName);
NTSTATUS XBOXAPI IoDeleteSymbolicLink(OBJECT_STRING* SymbolicLinkName);
NTSTATUS XBOXAPI NtOpenSymbolicLinkObject(HANDLE* LinkHandle, OBJECT_ATTRIBUTES* ObjectAttributes);
NTSTATUS XBOXAPI NtQuerySymbolicLinkObject(HANDLE LinkHandle, OBJECT_STRING* LinkTarget, ULONG* ReturnedLength);

// ---- Files (src/io_file.cpp, src/io_info.cpp, src/io_directory.cpp) ----
NTSTATUS XBOXAPI NtCreateFile(HANDLE* FileHandle, ACCESS_MASK DesiredAccess, OBJECT_ATTRIBUTES* ObjectAttributes,
                              IO_STATUS_BLOCK* IoStatusBlock, LARGE_INTEGER* AllocationSize, ULONG FileAttributes,
                              ULONG ShareAccess, ULONG CreateDisposition, ULONG CreateOptions);
NTSTATUS XBOXAPI NtOpenFile(HANDLE* FileHandle, ACCESS_MASK DesiredAccess, OBJECT_ATTRIBUTES* ObjectAttributes,
                            IO_STATUS_BLOCK* IoStatusBlock, ULONG ShareAccess, ULONG OpenOptions);
NTSTATUS XBOXAPI NtReadFile(HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
                            IO_STATUS_BLOCK* IoStatusBlock, PVOID Buffer, ULONG Length, LARGE_INTEGER* ByteOffset);
NTSTATUS XBOXAPI NtWriteFile(HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
                             IO_STATUS_BLOCK* IoStatusBlock, PVOID Buffer, ULONG Length, LARGE_INTEGER* ByteOffset);
NTSTATUS XBOXAPI NtFlushBuffersFile(HANDLE FileHandle, IO_STATUS_BLOCK* IoStatusBlock);
NTSTATUS XBOXAPI NtQueryInformationFile(HANDLE FileHandle, IO_STATUS_BLOCK* IoStatusBlock, PVOID FileInformation,
                                        ULONG Length, ULONG FileInformationClass);
NTSTATUS XBOXAPI NtSetInformationFile(HANDLE FileHandle, IO_STATUS_BLOCK* IoStatusBlock, PVOID FileInformation,
                                      ULONG Length, ULONG FileInformationClass);
NTSTATUS XBOXAPI NtQueryVolumeInformationFile(HANDLE FileHandle, IO_STATUS_BLOCK* IoStatusBlock, PVOID FsInformation,
                                              ULONG Length, ULONG FsInformationClass);
NTSTATUS XBOXAPI NtQueryDirectoryFile(HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
                                      IO_STATUS_BLOCK* IoStatusBlock, PVOID FileInformation, ULONG Length,
                                      ULONG FileInformationClass, OBJECT_STRING* FileMask, BOOLEAN RestartScan);
```

- [ ] **Step 5: Write the namespace**

`libs/xkrnl/src/io_namespace.h`:

```cpp
#pragma once
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "xkrnl/kernel.h"
#include "xkrnl/xbox_types.h"

namespace xkrnl::detail {

// One Xbox storage device and the host folder behind it (spec M2 §4.5).
struct Device {
    std::string name;        // "\Device\CdRom0"; compared without regard to case
    std::string host_root;   // UTF-8 host folder, '/' separators, no trailing '/'
    bool read_only = false;
    uint64_t total_bytes = 0;   // what NtQueryVolumeInformationFile reports
    uint64_t free_bytes = 0;
};

// Where an Xbox path ends up: a device and the path below it.
struct ResolvedPath {
    const Device* device = nullptr;
    std::string relative;    // '\' separators, no leading or trailing '\'; empty for the device root
};

// FATX allocation unit: 32 sectors of 512 bytes.
constexpr uint32_t kBytesPerSector = 512;
constexpr uint32_t kSectorsPerCluster = 32;
constexpr uint32_t kClusterSize = kBytesPerSector * kSectorsPerCluster;

// The object namespace (spec M2 §4.5): the devices, and the \??\ symbolic links the guest creates (XAPI makes
// \??\D: itself; see Task 8 notes). Names compare without regard to case, like the Xbox kernel's object names.
// Thread-safe.
class Namespace {
public:
    explicit Namespace(const Config& config);

    NTSTATUS create_link(const std::string& name, const std::string& target);   // COLLISION if it exists
    NTSTATUS delete_link(const std::string& name);                              // NAME_NOT_FOUND if missing
    bool link_target(const std::string& name, std::string& target) const;
    // Follows links (at most 8 deep) to a device. Fails with OBJECT_NAME_INVALID for relative paths and ".."
    // components, and OBJECT_PATH_NOT_FOUND for paths that reach no device.
    NTSTATUS resolve(const std::string& xbox_path, ResolvedPath& out) const;
    // The host path of a resolved path (case resolved through xplat_resolve_case).
    std::string host_path(const ResolvedPath& p) const;
    // The canonical Xbox path: the device's name, then the relative path.
    std::string xbox_path(const ResolvedPath& p) const;

private:
    std::vector<Device> devices_;
    std::map<std::string, std::string> links_;   // lower-case link name -> target as given
    mutable std::mutex lock_;
};

std::string lower_case(std::string s);

// The body of a SymbolicLink object (NtOpenSymbolicLinkObject): a copy of the link's target.
struct LinkObject {
    std::string target;
};
// The SymbolicLink type's destroy procedure (installed by the KernelState constructor).
void destroy_link_object(void* body);

}  // namespace xkrnl::detail
```

`libs/xkrnl/src/io_namespace.cpp`:

```cpp
#include "io_namespace.h"

#include <xplat/xplat.h>

#include <algorithm>
#include <cctype>
#include <new>
#include <vector>

#include "kernel_state.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {
namespace {

constexpr int kMaxLinkDepth = 8;

// Plausible sizes (spec M2 §4.5): a dual-layer DVD, a retail-sized partition 1, and 64 MB cache partitions.
constexpr uint64_t kDiscBytes = 7'825'162'240;
constexpr uint64_t kPartition1Bytes = 4'882'432'000;
constexpr uint64_t kCachePartitionBytes = 64ull << 20;

// `path` starts with `prefix` as whole components: equal, or followed by '\'. Both lower case.
bool has_component_prefix(const std::string& path, const std::string& prefix) {
    if (path.size() < prefix.size() || path.compare(0, prefix.size(), prefix) != 0) return false;
    return path.size() == prefix.size() || path[prefix.size()] == '\\';
}

// Splits on '\', dropping empty and "." components; fails on "..", which could leave the device's folder.
bool normalize(const std::string& path, std::string& out) {
    out.clear();
    size_t start = 0;
    while (start <= path.size()) {
        const size_t end = std::min(path.find('\\', start), path.size());
        const std::string part = path.substr(start, end - start);
        if (part == "..") return false;
        if (!part.empty() && part != ".") {
            if (!out.empty()) out += '\\';
            out += part;
        }
        start = end + 1;
    }
    return true;
}

std::string from_object_string(const OBJECT_STRING* s) {
    return s && s->Buffer ? std::string(s->Buffer, s->Length) : std::string();
}

}  // namespace

void destroy_link_object(void* body) {
    static_cast<LinkObject*>(body)->~LinkObject();
}

std::string lower_case(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

Namespace::Namespace(const Config& config) {
    devices_.push_back({"\\Device\\CdRom0", config.data_dir, true, kDiscBytes, 0});
    devices_.push_back({"\\Device\\Harddisk0\\Partition1", config.userdata_dir + "/hdd", false, kPartition1Bytes,
                        kPartition1Bytes / 2});
    // Partitions 3-5 are the cache partitions (HalDiskCachePartitionCount = 3). Partition 2, the Xbox system
    // partition, is not mapped (ruling R6).
    for (int n = 3; n <= 5; ++n) {
        devices_.push_back({"\\Device\\Harddisk0\\Partition" + std::to_string(n),
                            config.userdata_dir + "/cache/" + std::to_string(n), false, kCachePartitionBytes,
                            kCachePartitionBytes});
    }
}

NTSTATUS Namespace::create_link(const std::string& name, const std::string& target) {
    std::lock_guard<std::mutex> guard(lock_);
    const auto inserted = links_.emplace(lower_case(name), target);
    return inserted.second ? STATUS_SUCCESS : STATUS_OBJECT_NAME_COLLISION;
}

NTSTATUS Namespace::delete_link(const std::string& name) {
    std::lock_guard<std::mutex> guard(lock_);
    return links_.erase(lower_case(name)) ? STATUS_SUCCESS : STATUS_OBJECT_NAME_NOT_FOUND;
}

bool Namespace::link_target(const std::string& name, std::string& target) const {
    std::lock_guard<std::mutex> guard(lock_);
    const auto it = links_.find(lower_case(name));
    if (it == links_.end()) return false;
    target = it->second;
    return true;
}

NTSTATUS Namespace::resolve(const std::string& xbox_path, ResolvedPath& out) const {
    std::lock_guard<std::mutex> guard(lock_);
    std::string path = xbox_path;
    for (int depth = 0; depth < kMaxLinkDepth; ++depth) {
        if (path.empty() || path[0] != '\\') return STATUS_OBJECT_NAME_INVALID;
        const std::string low = lower_case(path);
        // The longest link that covers the start of the path: replace that part with the link's target.
        const std::pair<const std::string, std::string>* best = nullptr;
        for (const auto& link : links_) {
            if (has_component_prefix(low, link.first) && (!best || link.first.size() > best->first.size())) best = &link;
        }
        if (best) {
            path = best->second + path.substr(best->first.size());
            continue;
        }
        for (const Device& d : devices_) {
            const std::string name = lower_case(d.name);
            if (!has_component_prefix(low, name)) continue;
            std::string relative;
            if (!normalize(path.substr(name.size()), relative)) return STATUS_OBJECT_NAME_INVALID;
            out = ResolvedPath{&d, relative};
            return STATUS_SUCCESS;
        }
        return STATUS_OBJECT_PATH_NOT_FOUND;
    }
    return STATUS_OBJECT_PATH_NOT_FOUND;   // too many links: most likely a loop
}

std::string Namespace::host_path(const ResolvedPath& p) const {
    std::string path = p.device->host_root;
    if (!p.relative.empty()) {
        std::string relative = p.relative;
        std::replace(relative.begin(), relative.end(), '\\', '/');
        path += "/" + relative;
    }
    // FATX names are found without regard to case; on a case-sensitive host the real case must be looked up.
    std::vector<char> resolved(path.size() + 256);
    if (xplat_resolve_case(path.c_str(), resolved.data(), resolved.size())) path = resolved.data();
    return path;
}

std::string Namespace::xbox_path(const ResolvedPath& p) const {
    return p.relative.empty() ? p.device->name : p.device->name + "\\" + p.relative;
}

}  // namespace detail

NTSTATUS XBOXAPI IoCreateSymbolicLink(OBJECT_STRING* SymbolicLinkName, OBJECT_STRING* DeviceName) {
    const std::string name = detail::from_object_string(SymbolicLinkName);
    const std::string target = detail::from_object_string(DeviceName);
    const NTSTATUS status = detail::state().ns.create_link(name, target);
    detail::log(LogLevel::Info, "IoCreateSymbolicLink \"%s\" -> \"%s\": 0x%08X", name.c_str(), target.c_str(),
                unsigned(status));
    return status;
}

NTSTATUS XBOXAPI IoDeleteSymbolicLink(OBJECT_STRING* SymbolicLinkName) {
    return detail::state().ns.delete_link(detail::from_object_string(SymbolicLinkName));
}

NTSTATUS XBOXAPI NtOpenSymbolicLinkObject(HANDLE* LinkHandle, OBJECT_ATTRIBUTES* ObjectAttributes) {
    *LinkHandle = nullptr;
    detail::KernelState& k = detail::state();
    std::string target;
    if (!k.ns.link_target(detail::from_object_string(ObjectAttributes->ObjectName), target))
        return STATUS_OBJECT_NAME_NOT_FOUND;
    void* body = k.ob.create(k.ob.symbolic_link_type, sizeof(detail::LinkObject));
    if (!body) return STATUS_INSUFFICIENT_RESOURCES;
    new (body) detail::LinkObject{target};
    const NTSTATUS status = k.ob.insert_handle(body, LinkHandle);
    k.ob.dereference(body);   // the handle holds the object now
    return status;
}

NTSTATUS XBOXAPI NtQuerySymbolicLinkObject(HANDLE LinkHandle, OBJECT_STRING* LinkTarget, ULONG* ReturnedLength) {
    detail::KernelState& k = detail::state();
    void* body = nullptr;
    NTSTATUS status = k.ob.reference_by_handle(LinkHandle, k.ob.symbolic_link_type.guest, &body);
    if (!nt_success(status)) return status;
    const std::string& target = static_cast<detail::LinkObject*>(body)->target;
    if (ReturnedLength) *ReturnedLength = ULONG(target.size());
    if (target.size() > LinkTarget->MaximumLength) {
        status = STATUS_BUFFER_TOO_SMALL;
    } else {
        std::copy(target.begin(), target.end(), LinkTarget->Buffer);
        LinkTarget->Length = USHORT(target.size());
        status = STATUS_SUCCESS;
    }
    k.ob.dereference(body);
    return status;
}

}  // namespace xkrnl
```

- [ ] **Step 6: Write the file objects and the file functions**

`libs/xkrnl/src/io_file.h`:

```cpp
#pragma once
#include <xplat/xplat.h>

#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "io_namespace.h"
#include "xkrnl/xbox_types.h"

namespace xkrnl::detail {

struct KernelState;

// The host side of an open file or directory (spec M2 §4.5), living in the body of a File object. One I/O call at a
// time per object (`lock`).
struct FileObject {
    std::string xbox_path;       // canonical, e.g. "\Device\CdRom0\Media\x.afs" (Namespace::xbox_path)
    std::string host_path;
    const Device* device = nullptr;
    bool directory = false;
    bool writable = false;       // the host file is open for writing
    bool delete_on_close = false;
    bool first_read_logged = false;
    xplat_file* file = nullptr;  // null for directories
    uint64_t position = 0;       // FilePositionInformation, used when a call gives no offset
    // NtQueryDirectoryFile state: the matching names of the current scan, in order, and the next one to return.
    bool scanned = false;
    std::vector<std::string> entries;
    size_t next_entry = 0;
    std::mutex lock;
};

// The File object type's destroy procedure: closes the host file, deletes it if asked to, runs the destructor.
void destroy_file_object(void* body);

// A reference to the File object behind a handle, dropped when it goes out of scope.
class FileRef {
public:
    FileRef(KernelState& k, HANDLE handle);
    ~FileRef();
    FileRef(const FileRef&) = delete;
    FileRef& operator=(const FileRef&) = delete;
    explicit operator bool() const { return body_ != nullptr; }
    NTSTATUS status() const { return status_; }
    FileObject& operator*() const { return *static_cast<FileObject*>(body_); }
    FileObject* operator->() const { return static_cast<FileObject*>(body_); }

private:
    KernelState& k_;
    void* body_ = nullptr;
    NTSTATUS status_;
};

// The full Xbox path named by OBJECT_ATTRIBUTES: ObjectName alone, or appended to RootDirectory's path when that is
// set to an open directory.
NTSTATUS object_path(KernelState& k, const OBJECT_ATTRIBUTES* attributes, std::string& out);

// M2-D4: every request finishes before the call returns. Like a completed Xbox request this fills the status block
// and, on success, signals the event and queues the completion routine for the calling thread (it runs during the
// thread's next alertable wait). Returns `status`.
NTSTATUS complete_io(KernelState& k, HANDLE event, PIO_APC_ROUTINE apc, PVOID apc_context, IO_STATUS_BLOCK* iosb,
                     NTSTATUS status, ULONG_PTR information);

// '*' matches any run of characters, '?' any one character, and letters match without regard to case (FATX).
bool wildcard_match(std::string_view pattern, std::string_view name);

}  // namespace xkrnl::detail
```

`libs/xkrnl/src/io_file.cpp`:

```cpp
// NtCreateFile, NtOpenFile, NtReadFile, NtWriteFile, NtFlushBuffersFile (spec M2 §4.5, M2-D4).
#include "io_file.h"

#include <new>

#include "io_constants.h"
#include "kernel_state.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {
namespace {

bool wants_write(ACCESS_MASK access) {
    return (access & (GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA | FILE_APPEND_DATA | DELETE |
                      FILE_WRITE_ATTRIBUTES | FILE_WRITE_EA)) != 0;
}

bool parent_exists(const std::string& host_path) {
    const size_t slash = host_path.find_last_of('/');
    if (slash == std::string::npos) return false;
    xplat_path_info info{};
    return xplat_stat(host_path.substr(0, slash).c_str(), &info) && info.type == XPLAT_PATH_DIRECTORY;
}

// Opens or creates `f.host_path` according to the NtCreateFile rules (dispositions and directory options). Fills
// `f` and the IO_STATUS_BLOCK Information value.
NTSTATUS open_on_host(FileObject& f, ACCESS_MASK access, ULONG disposition, ULONG options, ULONG_PTR& information) {
    if (disposition > FILE_OVERWRITE_IF) return STATUS_INVALID_PARAMETER;
    const Device& device = *f.device;
    // A hard-disk folder is made on first use, so a fresh userdata folder works.
    if (!device.read_only) xplat_mkdir(device.host_root.c_str());
    const bool want_directory = options & FILE_DIRECTORY_FILE;
    const bool want_file = options & FILE_NON_DIRECTORY_FILE;
    const bool write = wants_write(access);
    xplat_path_info info{};
    const bool exists = xplat_stat(f.host_path.c_str(), &info) == 1;
    const bool is_directory = exists && info.type == XPLAT_PATH_DIRECTORY;

    if (exists) {
        if (disposition == FILE_CREATE) return STATUS_OBJECT_NAME_COLLISION;
        if (is_directory && want_file) return STATUS_FILE_IS_A_DIRECTORY;
        if (!is_directory && want_directory) return STATUS_NOT_A_DIRECTORY;
        const bool truncate =
            disposition == FILE_SUPERSEDE || disposition == FILE_OVERWRITE || disposition == FILE_OVERWRITE_IF;
        if ((write || truncate) && device.read_only) return STATUS_MEDIA_WRITE_PROTECTED;
        if (is_directory) {
            if (truncate) return STATUS_INVALID_PARAMETER;   // a directory cannot be emptied like a file
            f.directory = true;
            information = FILE_OPENED;
            return STATUS_SUCCESS;
        }
        const xplat_open_mode mode = truncate ? XPLAT_CREATE_READ_WRITE : write ? XPLAT_OPEN_READ_WRITE : XPLAT_OPEN_READ;
        f.file = xplat_file_open(f.host_path.c_str(), mode);
        if (!f.file) return STATUS_ACCESS_DENIED;   // e.g. another program holds it open
        f.writable = mode != XPLAT_OPEN_READ;
        information = !truncate ? FILE_OPENED : disposition == FILE_SUPERSEDE ? FILE_SUPERSEDED : FILE_OVERWRITTEN;
        return STATUS_SUCCESS;
    }

    if (disposition == FILE_OPEN || disposition == FILE_OVERWRITE) {
        return parent_exists(f.host_path) ? STATUS_OBJECT_NAME_NOT_FOUND : STATUS_OBJECT_PATH_NOT_FOUND;
    }
    if (device.read_only) return STATUS_MEDIA_WRITE_PROTECTED;
    if (!parent_exists(f.host_path)) return STATUS_OBJECT_PATH_NOT_FOUND;
    if (want_directory) {
        if (!xplat_mkdir(f.host_path.c_str())) return STATUS_ACCESS_DENIED;
        f.directory = true;
    } else {
        f.file = xplat_file_open(f.host_path.c_str(), XPLAT_CREATE_READ_WRITE);
        if (!f.file) return STATUS_ACCESS_DENIED;
        f.writable = true;
    }
    information = FILE_CREATED;
    return STATUS_SUCCESS;
}

// The shared body of NtCreateFile and NtOpenFile. ShareAccess, FileAttributes and AllocationSize are accepted and
// ignored: the guest's handles share freely, the host decides attributes, and files grow as written.
NTSTATUS create_file(const char* function, HANDLE* handle, ACCESS_MASK access, OBJECT_ATTRIBUTES* attributes,
                     IO_STATUS_BLOCK* iosb, ULONG disposition, ULONG options) {
    *handle = nullptr;
    KernelState& k = state();
    std::string requested;
    ResolvedPath where;
    NTSTATUS status = object_path(k, attributes, requested);
    if (nt_success(status)) status = k.ns.resolve(requested, where);
    std::string host = "(not resolved)";
    ULONG_PTR information = 0;
    if (nt_success(status)) {
        void* body = k.ob.create(k.ob.file_type, sizeof(FileObject));
        if (!body) {
            status = STATUS_INSUFFICIENT_RESOURCES;
        } else {
            auto* f = new (body) FileObject();
            f->device = where.device;
            f->xbox_path = k.ns.xbox_path(where);
            f->host_path = host = k.ns.host_path(where);
            f->delete_on_close = (options & FILE_DELETE_ON_CLOSE) != 0;
            status = open_on_host(*f, access, disposition, options, information);
            if (nt_success(status)) status = k.ob.insert_handle(body, handle);
            k.ob.dereference(body);   // success: the handle holds it; failure: this destroys it
        }
    }
    // One line per open (spec M2 §4.5): Xbox path as given, host path, status.
    log(LogLevel::Info, "%s \"%s\" -> \"%s\": 0x%08X", function, requested.c_str(), host.c_str(), unsigned(status));
    iosb->Status = status;
    iosb->Information = information;
    return status;
}

bool use_file_position(const LARGE_INTEGER* offset) {
    return !offset || offset->QuadPart == kUseFilePointerPosition;
}

}  // namespace

void destroy_file_object(void* body) {
    auto* f = static_cast<FileObject*>(body);
    if (f->file) xplat_file_close(f->file);
    if (f->delete_on_close) xplat_remove(f->host_path.c_str());
    f->~FileObject();
}

FileRef::FileRef(KernelState& k, HANDLE handle) : k_(k) {
    status_ = k.ob.reference_by_handle(handle, k.ob.file_type.guest, &body_);
}

FileRef::~FileRef() {
    if (body_) k_.ob.dereference(body_);
}

NTSTATUS object_path(KernelState& k, const OBJECT_ATTRIBUTES* attributes, std::string& out) {
    if (!attributes || !attributes->ObjectName || !attributes->ObjectName->Buffer) return STATUS_OBJECT_NAME_INVALID;
    const std::string name(attributes->ObjectName->Buffer, attributes->ObjectName->Length);
    if (!attributes->RootDirectory) {
        out = name;
        return STATUS_SUCCESS;
    }
    FileRef root(k, attributes->RootDirectory);
    if (!root) {
        warn_once("OBJECT_ATTRIBUTES", uint32_t(reinterpret_cast<uintptr_t>(attributes->RootDirectory)),
                  "RootDirectory is not an open directory (object directories are not supported); failing the call");
        return root.status();
    }
    if (!root->directory) return STATUS_NOT_A_DIRECTORY;
    out = root->xbox_path + "\\" + name;
    return STATUS_SUCCESS;
}

NTSTATUS complete_io(KernelState& k, HANDLE event, PIO_APC_ROUTINE apc, PVOID apc_context, IO_STATUS_BLOCK* iosb,
                     NTSTATUS status, ULONG_PTR information) {
    iosb->Status = status;
    iosb->Information = information;
    if (nt_success(status)) {
        if (event) NtSetEvent(event, nullptr);
        if (apc) k.dispatcher.queue_user_apc(current_thread(), UserApc{apc, apc_context, iosb});
    }
    return status;
}

}  // namespace detail

NTSTATUS XBOXAPI NtCreateFile(HANDLE* FileHandle, ACCESS_MASK DesiredAccess, OBJECT_ATTRIBUTES* ObjectAttributes,
                              IO_STATUS_BLOCK* IoStatusBlock, LARGE_INTEGER* /*AllocationSize*/,
                              ULONG /*FileAttributes*/, ULONG /*ShareAccess*/, ULONG CreateDisposition,
                              ULONG CreateOptions) {
    return detail::create_file("NtCreateFile", FileHandle, DesiredAccess, ObjectAttributes, IoStatusBlock,
                               CreateDisposition, CreateOptions);
}

NTSTATUS XBOXAPI NtOpenFile(HANDLE* FileHandle, ACCESS_MASK DesiredAccess, OBJECT_ATTRIBUTES* ObjectAttributes,
                            IO_STATUS_BLOCK* IoStatusBlock, ULONG /*ShareAccess*/, ULONG OpenOptions) {
    return detail::create_file("NtOpenFile", FileHandle, DesiredAccess, ObjectAttributes, IoStatusBlock, FILE_OPEN,
                               OpenOptions);
}

NTSTATUS XBOXAPI NtReadFile(HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
                            IO_STATUS_BLOCK* IoStatusBlock, PVOID Buffer, ULONG Length, LARGE_INTEGER* ByteOffset) {
    detail::KernelState& k = detail::state();
    detail::FileRef f(k, FileHandle);
    if (!f) return f.status();
    if (f->directory) return STATUS_INVALID_DEVICE_REQUEST;
    std::lock_guard<std::mutex> guard(f->lock);
    const uint64_t offset = detail::use_file_position(ByteOffset) ? f->position : uint64_t(ByteOffset->QuadPart);
    const int64_t n = xplat_file_read_at(f->file, offset, Buffer, Length);
    NTSTATUS status = STATUS_SUCCESS;
    ULONG_PTR information = 0;
    if (n < 0) {
        status = STATUS_UNSUCCESSFUL;
    } else if (n == 0 && Length > 0) {
        status = STATUS_END_OF_FILE;
    } else {
        information = ULONG_PTR(n);
        f->position = offset + uint64_t(n);
        if (!f->first_read_logged) {
            // One line per file: the evidence for spec M2 §1 exit criterion 2 without flooding the log.
            f->first_read_logged = true;
            detail::log(LogLevel::Info, "NtReadFile \"%s\": first read of %lld bytes at offset %llu",
                        f->xbox_path.c_str(), static_cast<long long>(n), static_cast<unsigned long long>(offset));
        }
    }
    return detail::complete_io(k, Event, ApcRoutine, ApcContext, IoStatusBlock, status, information);
}

NTSTATUS XBOXAPI NtWriteFile(HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
                             IO_STATUS_BLOCK* IoStatusBlock, PVOID Buffer, ULONG Length, LARGE_INTEGER* ByteOffset) {
    detail::KernelState& k = detail::state();
    detail::FileRef f(k, FileHandle);
    if (!f) return f.status();
    if (f->directory) return STATUS_INVALID_DEVICE_REQUEST;
    if (!f->writable) {
        const NTSTATUS refused = f->device->read_only ? STATUS_MEDIA_WRITE_PROTECTED : STATUS_ACCESS_DENIED;
        return detail::complete_io(k, nullptr, nullptr, nullptr, IoStatusBlock, refused, 0);
    }
    std::lock_guard<std::mutex> guard(f->lock);
    const uint64_t offset = detail::use_file_position(ByteOffset) ? f->position : uint64_t(ByteOffset->QuadPart);
    const int64_t n = xplat_file_write_at(f->file, offset, Buffer, Length);
    NTSTATUS status = STATUS_SUCCESS;
    ULONG_PTR information = 0;
    if (n < 0) {
        status = STATUS_UNSUCCESSFUL;
    } else {
        information = ULONG_PTR(n);
        f->position = offset + uint64_t(n);
    }
    return detail::complete_io(k, Event, ApcRoutine, ApcContext, IoStatusBlock, status, information);
}

NTSTATUS XBOXAPI NtFlushBuffersFile(HANDLE FileHandle, IO_STATUS_BLOCK* IoStatusBlock) {
    detail::KernelState& k = detail::state();
    detail::FileRef f(k, FileHandle);
    if (!f) return f.status();
    const NTSTATUS status = !f->file || xplat_file_flush(f->file) ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
    return detail::complete_io(k, nullptr, nullptr, nullptr, IoStatusBlock, status, 0);
}

}  // namespace xkrnl
```

`libs/xkrnl/src/io_info.cpp`:

```cpp
// NtQueryInformationFile, NtSetInformationFile and NtQueryVolumeInformationFile (spec M2 §4.5). Supported classes:
// position, standard, basic, network-open, end-of-file, allocation, disposition and rename; volume size and full
// size. Any other class returns STATUS_NOT_IMPLEMENTED with a warning (M2-D7).
#include <cstring>

#include "io_constants.h"
#include "io_file.h"
#include "kernel_state.h"
#include "time_util.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {
namespace {

// What the host file system knows about the file, in Xbox units.
struct FileFacts {
    LARGE_INTEGER creation{}, access{}, write{};
    uint64_t size = 0;
    ULONG attributes = 0;
};

LARGE_INTEGER xbox_time(int64_t unix_ns) {
    return LARGE_INTEGER{unix_ns / 100 + kUnixEpochIn100ns};
}

FileFacts facts_of(const FileObject& f) {
    FileFacts facts;
    xplat_path_info info{};
    if (xplat_stat(f.host_path.c_str(), &info)) {
        facts.creation = xbox_time(info.create_ns);
        facts.access = xbox_time(info.access_ns);
        facts.write = xbox_time(info.modify_ns);
        facts.size = info.size;
    }
    if (f.file) {
        const int64_t size = xplat_file_size(f.file);   // includes writes not yet seen by stat
        if (size >= 0) facts.size = uint64_t(size);
    }
    facts.attributes = f.directory ? FILE_ATTRIBUTE_DIRECTORY : 0;
    if (f.device->read_only) facts.attributes |= FILE_ATTRIBUTE_READONLY;
    if (facts.attributes == 0) facts.attributes = FILE_ATTRIBUTE_NORMAL;
    return facts;
}

// Files occupy whole clusters on FATX.
int64_t allocation_size(uint64_t size) {
    return int64_t((size + kClusterSize - 1) / kClusterSize * kClusterSize);
}

template <typename T>
T* info_as(PVOID buffer, ULONG length, NTSTATUS& status) {
    if (length < sizeof(T)) {
        status = STATUS_INFO_LENGTH_MISMATCH;
        return nullptr;
    }
    status = STATUS_SUCCESS;
    return static_cast<T*>(buffer);
}

NTSTATUS rename_file(KernelState& k, FileObject& f, const FILE_RENAME_INFORMATION& r) {
    OBJECT_ATTRIBUTES target{r.RootDirectory, const_cast<OBJECT_STRING*>(&r.FileName), OBJ_CASE_INSENSITIVE};
    std::string path;
    ResolvedPath where;
    NTSTATUS status = object_path(k, &target, path);
    if (nt_success(status)) status = k.ns.resolve(path, where);
    if (!nt_success(status)) return status;
    if (where.device != f.device) return STATUS_NOT_SAME_DEVICE;
    if (f.device->read_only) return STATUS_MEDIA_WRITE_PROTECTED;
    const std::string new_host = k.ns.host_path(where);
    xplat_path_info info{};
    if (xplat_stat(new_host.c_str(), &info) && !r.ReplaceIfExists) return STATUS_OBJECT_NAME_COLLISION;
    // Windows cannot rename a file that is open without delete sharing, so close the host file, rename it, and open
    // it again at the new name.
    if (f.file) {
        xplat_file_close(f.file);
        f.file = nullptr;
    }
    const bool renamed = xplat_rename(f.host_path.c_str(), new_host.c_str()) == 1;
    if (renamed) {
        f.host_path = new_host;
        f.xbox_path = k.ns.xbox_path(where);
    }
    if (!f.directory) {
        f.file = xplat_file_open(f.host_path.c_str(), f.writable ? XPLAT_OPEN_READ_WRITE : XPLAT_OPEN_READ);
    }
    return renamed ? STATUS_SUCCESS : STATUS_ACCESS_DENIED;
}

}  // namespace
}  // namespace detail

NTSTATUS XBOXAPI NtQueryInformationFile(HANDLE FileHandle, IO_STATUS_BLOCK* IoStatusBlock, PVOID FileInformation,
                                        ULONG Length, ULONG FileInformationClass) {
    detail::KernelState& k = detail::state();
    detail::FileRef f(k, FileHandle);
    if (!f) return f.status();
    std::lock_guard<std::mutex> guard(f->lock);
    const detail::FileFacts facts = detail::facts_of(*f);
    NTSTATUS status = STATUS_SUCCESS;
    ULONG_PTR written = 0;
    switch (FileInformationClass) {
        case FilePositionInformation:
            if (auto* p = detail::info_as<FILE_POSITION_INFORMATION>(FileInformation, Length, status)) {
                p->CurrentByteOffset.QuadPart = int64_t(f->position);
                written = sizeof *p;
            }
            break;
        case FileStandardInformation:
            if (auto* p = detail::info_as<FILE_STANDARD_INFORMATION>(FileInformation, Length, status)) {
                *p = FILE_STANDARD_INFORMATION{};
                p->AllocationSize.QuadPart = detail::allocation_size(facts.size);
                p->EndOfFile.QuadPart = int64_t(facts.size);
                p->NumberOfLinks = 1;
                p->DeletePending = f->delete_on_close;
                p->Directory = f->directory;
                written = sizeof *p;
            }
            break;
        case FileBasicInformation:
            if (auto* p = detail::info_as<FILE_BASIC_INFORMATION>(FileInformation, Length, status)) {
                *p = FILE_BASIC_INFORMATION{facts.creation, facts.access, facts.write, facts.write, facts.attributes};
                written = sizeof *p;
            }
            break;
        case FileNetworkOpenInformation:
            if (auto* p = detail::info_as<FILE_NETWORK_OPEN_INFORMATION>(FileInformation, Length, status)) {
                *p = FILE_NETWORK_OPEN_INFORMATION{facts.creation, facts.access, facts.write, facts.write,
                                                   {detail::allocation_size(facts.size)}, {int64_t(facts.size)},
                                                   facts.attributes};
                written = sizeof *p;
            }
            break;
        default:
            detail::warn_once("NtQueryInformationFile", FileInformationClass,
                              "unsupported information class; returning STATUS_NOT_IMPLEMENTED");
            status = STATUS_NOT_IMPLEMENTED;
    }
    return detail::complete_io(k, nullptr, nullptr, nullptr, IoStatusBlock, status, written);
}

NTSTATUS XBOXAPI NtSetInformationFile(HANDLE FileHandle, IO_STATUS_BLOCK* IoStatusBlock, PVOID FileInformation,
                                      ULONG Length, ULONG FileInformationClass) {
    detail::KernelState& k = detail::state();
    detail::FileRef f(k, FileHandle);
    if (!f) return f.status();
    std::lock_guard<std::mutex> guard(f->lock);
    NTSTATUS status = STATUS_SUCCESS;
    switch (FileInformationClass) {
        case FilePositionInformation:
            if (auto* p = detail::info_as<FILE_POSITION_INFORMATION>(FileInformation, Length, status))
                f->position = uint64_t(p->CurrentByteOffset.QuadPart);
            break;
        case FileEndOfFileInformation:
            if (auto* p = detail::info_as<FILE_END_OF_FILE_INFORMATION>(FileInformation, Length, status)) {
                if (!f->writable || !f->file) status = f->device->read_only ? STATUS_MEDIA_WRITE_PROTECTED : STATUS_ACCESS_DENIED;
                else if (!xplat_file_set_size(f->file, uint64_t(p->EndOfFile.QuadPart))) status = STATUS_UNSUCCESSFUL;
            }
            break;
        case FileAllocationInformation:
            // Preallocation is a hint: files grow as they are written.
            detail::info_as<FILE_ALLOCATION_INFORMATION>(FileInformation, Length, status);
            break;
        case FileBasicInformation:
            // Times and attributes are accepted and dropped: the host file system keeps its own, and nothing in a
            // game reads them back to check.
            detail::info_as<FILE_BASIC_INFORMATION>(FileInformation, Length, status);
            break;
        case FileDispositionInformation:
            if (auto* p = detail::info_as<FILE_DISPOSITION_INFORMATION>(FileInformation, Length, status)) {
                if (f->device->read_only) status = STATUS_MEDIA_WRITE_PROTECTED;
                else f->delete_on_close = p->DeleteFile != 0;
            }
            break;
        case FileRenameInformation:
            if (auto* p = detail::info_as<FILE_RENAME_INFORMATION>(FileInformation, Length, status))
                status = detail::rename_file(k, *f, *p);
            break;
        default:
            detail::warn_once("NtSetInformationFile", FileInformationClass,
                              "unsupported information class; returning STATUS_NOT_IMPLEMENTED");
            status = STATUS_NOT_IMPLEMENTED;
    }
    return detail::complete_io(k, nullptr, nullptr, nullptr, IoStatusBlock, status, 0);
}

NTSTATUS XBOXAPI NtQueryVolumeInformationFile(HANDLE FileHandle, IO_STATUS_BLOCK* IoStatusBlock, PVOID FsInformation,
                                              ULONG Length, ULONG FsInformationClass) {
    detail::KernelState& k = detail::state();
    detail::FileRef f(k, FileHandle);
    if (!f) return f.status();
    const int64_t total = int64_t(f->device->total_bytes / detail::kClusterSize);
    const int64_t available = int64_t(f->device->free_bytes / detail::kClusterSize);
    NTSTATUS status = STATUS_SUCCESS;
    ULONG_PTR written = 0;
    switch (FsInformationClass) {
        case FileFsSizeInformation:
            if (auto* p = detail::info_as<FILE_FS_SIZE_INFORMATION>(FsInformation, Length, status)) {
                *p = FILE_FS_SIZE_INFORMATION{{total}, {available}, detail::kSectorsPerCluster, detail::kBytesPerSector};
                written = sizeof *p;
            }
            break;
        case FileFsFullSizeInformation:
            if (auto* p = detail::info_as<FILE_FS_FULL_SIZE_INFORMATION>(FsInformation, Length, status)) {
                *p = FILE_FS_FULL_SIZE_INFORMATION{{total}, {available}, {available}, detail::kSectorsPerCluster,
                                                   detail::kBytesPerSector};
                written = sizeof *p;
            }
            break;
        default:
            detail::warn_once("NtQueryVolumeInformationFile", FsInformationClass,
                              "unsupported information class; returning STATUS_NOT_IMPLEMENTED");
            status = STATUS_NOT_IMPLEMENTED;
    }
    return detail::complete_io(k, nullptr, nullptr, nullptr, IoStatusBlock, status, written);
}

}  // namespace xkrnl
```

`libs/xkrnl/src/io_directory.cpp`:

```cpp
// NtQueryDirectoryFile (spec M2 §4.5): one FILE_DIRECTORY_INFORMATION entry per call, names matching the mask from
// the first call of a scan (or a restart), in case-insensitive name order so every run sees the same order.
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstring>

#include "io_constants.h"
#include "io_file.h"
#include "kernel_state.h"
#include "time_util.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {
namespace {

bool same_letter(char a, char b) {
    return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
}

int list_into(void* user, const char* name) {
    static_cast<std::vector<std::string>*>(user)->push_back(name);
    return 1;
}

// Lists the directory and keeps the names matching `mask`, sorted without regard to case.
std::vector<std::string> scan(const std::string& host_dir, const std::string& mask) {
    std::vector<std::string> names;
    xplat_list_dir(host_dir.c_str(), &list_into, &names);
    names.erase(std::remove_if(names.begin(), names.end(),
                               [&](const std::string& n) { return !wildcard_match(mask, n); }),
                names.end());
    std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) {
        return lower_case(a) < lower_case(b);
    });
    return names;
}

void fill_entry(const FileObject& dir, const std::string& name, FILE_DIRECTORY_INFORMATION& e) {
    xplat_path_info info{};
    xplat_stat((dir.host_path + "/" + name).c_str(), &info);
    const LARGE_INTEGER written{info.modify_ns / 100 + kUnixEpochIn100ns};
    e.NextEntryOffset = 0;   // one entry per call
    e.FileIndex = 0;
    e.CreationTime = LARGE_INTEGER{info.create_ns / 100 + kUnixEpochIn100ns};
    e.LastAccessTime = LARGE_INTEGER{info.access_ns / 100 + kUnixEpochIn100ns};
    e.LastWriteTime = written;
    e.ChangeTime = written;
    e.EndOfFile.QuadPart = int64_t(info.size);
    e.AllocationSize.QuadPart = int64_t((info.size + kClusterSize - 1) / kClusterSize * kClusterSize);
    ULONG attributes = info.type == XPLAT_PATH_DIRECTORY ? FILE_ATTRIBUTE_DIRECTORY : 0;
    if (dir.device->read_only) attributes |= FILE_ATTRIBUTE_READONLY;
    e.FileAttributes = attributes ? attributes : FILE_ATTRIBUTE_NORMAL;
    e.FileNameLength = ULONG(name.size());
    std::memcpy(e.FileName, name.data(), name.size());
}

}  // namespace

bool wildcard_match(std::string_view pattern, std::string_view name) {
    // Iterative matching with one backtrack point: the last '*' and where the name stood when it was seen.
    size_t p = 0, n = 0, star = std::string_view::npos, star_n = 0;
    while (n < name.size()) {
        if (p < pattern.size() && (pattern[p] == '?' || same_letter(pattern[p], name[n]))) {
            ++p;
            ++n;
        } else if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            star_n = n;
        } else if (star != std::string_view::npos) {
            p = star + 1;   // let the '*' swallow one more character
            n = ++star_n;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

}  // namespace detail

NTSTATUS XBOXAPI NtQueryDirectoryFile(HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
                                      IO_STATUS_BLOCK* IoStatusBlock, PVOID FileInformation, ULONG Length,
                                      ULONG FileInformationClass, OBJECT_STRING* FileMask, BOOLEAN RestartScan) {
    detail::KernelState& k = detail::state();
    detail::FileRef f(k, FileHandle);
    if (!f) return f.status();
    if (!f->directory) return STATUS_INVALID_PARAMETER;
    if (FileInformationClass != FileDirectoryInformation) {
        detail::warn_once("NtQueryDirectoryFile", FileInformationClass,
                          "unsupported information class; returning STATUS_NOT_IMPLEMENTED");
        return STATUS_NOT_IMPLEMENTED;
    }
    std::lock_guard<std::mutex> guard(f->lock);
    const bool new_scan = !f->scanned || RestartScan;
    if (new_scan) {
        // The mask counts only when a scan starts; later calls continue the same scan.
        const std::string mask = FileMask && FileMask->Buffer && FileMask->Length
                                     ? std::string(FileMask->Buffer, FileMask->Length)
                                     : std::string("*");
        f->entries = detail::scan(f->host_path, mask);
        f->next_entry = 0;
        f->scanned = true;
    }
    NTSTATUS status = STATUS_SUCCESS;
    ULONG_PTR written = 0;
    if (f->next_entry >= f->entries.size()) {
        status = new_scan ? STATUS_NO_SUCH_FILE : STATUS_NO_MORE_FILES;   // nothing matched / nothing left
    } else {
        const std::string& name = f->entries[f->next_entry];
        const size_t needed = offsetof(FILE_DIRECTORY_INFORMATION, FileName) + name.size();
        if (Length < needed) {
            status = STATUS_BUFFER_OVERFLOW;   // the entry stays for the next call
        } else {
            detail::fill_entry(*f, name, *static_cast<FILE_DIRECTORY_INFORMATION*>(FileInformation));
            ++f->next_entry;
            written = needed;
        }
    }
    return detail::complete_io(k, Event, ApcRoutine, ApcContext, IoStatusBlock, status, written);
}

}  // namespace xkrnl
```

- [ ] **Step 7: Wire the namespace into the kernel**

`libs/xkrnl/src/kernel_state.h`: include `"io_namespace.h"` and add the member `Namespace ns;` after `PageAllocations pages;`. Initialize it in the constructor's list as `ns(config)`. The list initializes members in declaration order, and `config` is declared first, so it is ready.

`libs/xkrnl/src/kernel.cpp`, in the `KernelState` constructor, give the body these lines (include `"io_file.h"`):

```cpp
    // Object types whose bodies hold host-side C++ objects need a destroy procedure to run their destructors.
    ob.file_type.destroy = &destroy_file_object;
    ob.symbolic_link_type.destroy = &destroy_link_object;
```

`libs/xkrnl/src/data_exports.cpp`: add `#include <cstring>`, and give each variable its initial value when its storage is created:

```cpp
namespace {

// The values the Xbox kernel's variables start with; anything not listed starts at zero.
void set_initial_value(uint32_t ordinal, void* storage) {
    switch (ordinal) {
        case data_ordinal::HalDiskCachePartitionCount: {
            const ULONG partitions = 3;   // \Device\Harddisk0\Partition3..5 (spec M2 §4.5)
            std::memcpy(storage, &partitions, sizeof partitions);
            break;
        }
        default: break;
    }
}

}  // namespace
```
In `DataExports::get`, after `void* storage = pool_.alloc(e->data_size);`, add `if (storage) set_initial_value(ordinal, storage);`.

`libs/xkrnl/src/implementations.cpp`, add a group:

```cpp
        // Task 8: object namespace and files
        detail::implementation_entry(67, &IoCreateSymbolicLink),
        detail::implementation_entry(69, &IoDeleteSymbolicLink),
        detail::implementation_entry(190, &NtCreateFile),
        detail::implementation_entry(198, &NtFlushBuffersFile),
        detail::implementation_entry(202, &NtOpenFile),
        detail::implementation_entry(203, &NtOpenSymbolicLinkObject),
        detail::implementation_entry(207, &NtQueryDirectoryFile),
        detail::implementation_entry(211, &NtQueryInformationFile),
        detail::implementation_entry(215, &NtQuerySymbolicLinkObject),
        detail::implementation_entry(218, &NtQueryVolumeInformationFile),
        detail::implementation_entry(219, &NtReadFile),
        detail::implementation_entry(226, &NtSetInformationFile),
        detail::implementation_entry(236, &NtWriteFile),
```

Add `src/io_namespace.cpp src/io_file.cpp src/io_info.cpp src/io_directory.cpp` to `libs/xkrnl/CMakeLists.txt`.

- [ ] **Step 8: Run the tests, then the boot**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```
```powershell
& "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_tests.exe" --test-case="paths resolve*,NtOpenSymbolicLinkObject*,HalDiskCachePartitionCount*,the disc reads*,files on the hard disk*,create dispositions*,synchronous I/O*,NtQueryVolumeInformationFile*,every open is logged*,wildcard_match*,NtQueryDirectoryFile*"
```
Expected: all pass. Then run `jsrf.exe` five times as in Task 6 Step 8 (it passes `--data`, which defaults to the XBE's folder). Expect `IoCreateSymbolicLink "\??\D:" -> "\Device\CdRom0": 0x00000000` and perhaps the first `NtOpenFile` / `NtCreateFile` lines. Update the golden file if the frontier moved.

- [ ] **Step 9: Amend the spec (ruling R6), run everything and commit**

In `docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md` §4.5:
- In the Namespace bullet, replace `\Device\Harddisk0\Partition{1..5}` with `\Device\Harddisk0\Partition1 and Partition3–5 (partition 2, the Xbox system partition, is not mapped)`. Add the sentence: `XapiInitProcess creates \??\D: -> \Device\CdRom0 itself (0x0014AE77); the kernel creates no links.`
- Add a bullet: `**Not supported in M2:** named objects (an ObjectName passed to NtCreateEvent) and OBJECT_ATTRIBUTES.RootDirectory values that are not open directories. Both return STATUS_NOT_IMPLEMENTED (M2-D7); the trap loop adds them if the boot path needs them.`
- In the Logging bullet, append: `The first successful NtReadFile of each file object is logged too ("NtReadFile "<device path>": first read of N bytes at offset X"), which is the evidence for exit criterion 2.`

Run both presets, then:
```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xkrnl tests/CMakeLists.txt tests/xkrnl tests/golden/boot_frontier.txt docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md
git -c user.email="jaylon@kobo.io" commit -m "xkrnl I/O: object namespace, symbolic links, files, information classes, directories

D: maps to --data read-only, partition 1 to userdata/hdd, partitions 3-5 to
userdata/cache/<n>. I/O completes synchronously (M2-D4). Every open and each
file's first read is logged. Spec §4.5 amended (partition 2, named objects).
Frontier: <the TRAP line, or 'unchanged'>

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---


## Task 9: Time, the tick thread, DPCs and timers

Spec: M2 §4.2 ("DPCs and timers"), §4.6 ("Time").

Two host service threads start with `Kernel::start_services()`:
- the **tick thread** updates the `KeTickCount` data export every millisecond;
- the **timer/DPC thread** expires `KTIMER`s and runs queued DPCs at `DISPATCH_LEVEL`.

Lock order (spec M2-R6): dispatch lock → timer-queue lock → dispatcher lock. The DPC thread raises to `DISPATCH_LEVEL` **before** it takes DPCs off the queue. So while any thread is at `DISPATCH_LEVEL`, queued DPCs stay queued, just as they would on the single-CPU Xbox.

**Files:**
- Create: `libs/xkrnl/src/ke_time.cpp`, `libs/xkrnl/src/ke_timer_dpc.h`, `libs/xkrnl/src/ke_timer_dpc.cpp`, `tests/xkrnl/test_time.cpp`, `tests/xkrnl/test_timer_dpc.cpp`
- Modify: `libs/xkrnl/include/xkrnl/kernel.h`, `libs/xkrnl/include/xkrnl/functions.h`, `libs/xkrnl/src/kernel_state.h`, `libs/xkrnl/src/kernel.cpp`, `libs/xkrnl/src/time_util.h`, `libs/xkrnl/src/implementations.cpp`, `libs/xkrnl/CMakeLists.txt`, `host/boot.cpp`, `tests/CMakeLists.txt`, `tests/golden/boot_frontier.txt` (if the frontier moves), `docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md`

**Interfaces:**
- Consumes: Task 5 (`Dispatcher`, `raise_irql`, `lower_irql`, `init_dispatcher_header`, `DataExports`), Task 2 (`ThreadManager::adopt`, `bind_current_thread`).
- Produces:
  - guest-callable:
    - time: `KeQuerySystemTime`, `KeQueryInterruptTime`, `KeDelayExecutionThread`, `KeStallExecutionProcessor`;
    - DPCs: `KeInitializeDpc`, `KeInsertQueueDpc`, `KeRemoveQueueDpc`;
    - timers: `KeInitializeTimerEx`, `KeSetTimer`, `KeCancelTimer`.
  - `Kernel::start_services()`.
  - Internal:
    - `detail::interrupt_time_100ns(const KernelState&)`, `KernelState::boot_ns`;
    - `detail::TimerQueue{start, stop, set_timer, cancel_timer, insert_dpc, remove_dpc}`, `detail::TickCounter{start, stop}`;
    - `KernelState::timers`, `KernelState::ticks`.

- [ ] **Step 1: Check the signatures in Ghidra**

As in Task 5 Step 1. Expected (all stdcall):

| Function | Arguments → result |
|---|---|
| KeQuerySystemTime | CurrentTime (LARGE_INTEGER*) |
| KeQueryInterruptTime | none → 64-bit value in EDX:EAX |
| KeDelayExecutionThread | WaitMode, Alertable, Interval (LARGE_INTEGER*) → NTSTATUS |
| KeStallExecutionProcessor | MicroSeconds |
| KeInitializeDpc | Dpc*, DeferredRoutine, DeferredContext |
| KeInsertQueueDpc | Dpc*, SystemArgument1, SystemArgument2 → BOOLEAN |
| KeRemoveQueueDpc | Dpc* → BOOLEAN |
| KeInitializeTimerEx | Timer*, Type |
| KeSetTimer | Timer*, DueTime (LARGE_INTEGER **by value**: two pushed dwords), Dpc* → BOOLEAN; the callee pops 16 bytes |
| KeCancelTimer | Timer* → BOOLEAN |

XAPI's `Sleep` (`xapi__FUN_00145C28`) calls `KeDelayExecutionThread`. For `KeSetTimer`, confirm the 16-byte `RET` size by finding a caller that pushes four dwords.

- [ ] **Step 2: Write the failing tests**

`tests/xkrnl/test_time.cpp`:

```cpp
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>
#include <xplat/xplat.h>

#include <cstdint>
#include <cstring>

#include "kernel_fixture.h"
#include "kernel_state.h"
#include "time_util.h"

using namespace xkrnl;

namespace {
int g_apc_calls = 0;
void XBOXAPI count_apc(PVOID, IO_STATUS_BLOCK*, ULONG) {
    ++g_apc_calls;
}
}  // namespace

TEST_CASE("KeQuerySystemTime is UTC in 100 ns units since 1601") {
    KernelFixture f;
    LARGE_INTEGER now{};
    KeQuerySystemTime(&now);
    const int64_t expected = detail::system_time_100ns();
    CHECK(now.QuadPart > 132223104000000000);   // later than 2020-01-01
    CHECK(now.QuadPart <= expected);
    CHECK(expected - now.QuadPart < 10'000'000);   // within a second of the host clock
}

TEST_CASE("KeQueryInterruptTime counts 100 ns from kernel start, and KeStallExecutionProcessor busy-waits") {
    KernelFixture f;
    const uint64_t a = KeQueryInterruptTime();
    KeStallExecutionProcessor(2000);   // 2 ms
    const uint64_t b = KeQueryInterruptTime();
    CHECK(b - a >= 19'000);   // at least ~1.9 ms in 100 ns units
}

TEST_CASE("KeDelayExecutionThread sleeps, and an alertable delay runs queued APCs") {
    KernelFixture f;
    LARGE_INTEGER twenty_ms = relative_ms(20);
    const uint64_t before = xplat_monotonic_ns();
    CHECK(KeDelayExecutionThread(1, FALSE, &twenty_ms) == STATUS_SUCCESS);
    CHECK(xplat_monotonic_ns() - before >= 19'000'000);

    g_apc_calls = 0;
    IO_STATUS_BLOCK iosb{};
    detail::state().dispatcher.queue_user_apc(detail::current_thread(), detail::UserApc{&count_apc, nullptr, &iosb});
    LARGE_INTEGER one_second = relative_ms(1000);
    CHECK(KeDelayExecutionThread(1, TRUE, &one_second) == STATUS_USER_APC);
    CHECK(g_apc_calls == 1);
}

TEST_CASE("KeTickCount advances once a millisecond after start_services") {
    KernelFixture f;
    auto* tick = static_cast<volatile uint32_t*>(f.kernel->data_export(156));
    REQUIRE(tick != nullptr);
    f.kernel->start_services();
    xplat_sleep_ns(20'000'000);
    const uint32_t a = *tick;
    xplat_sleep_ns(100'000'000);
    const uint32_t b = *tick;
    CHECK(b - a >= 80);
    CHECK(b - a <= 200);
}
```

`tests/xkrnl/test_timer_dpc.cpp`:

```cpp
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/kpcr.h>
#include <xkrnl/status.h>
#include <xplat/xplat.h>

#include <atomic>

#include "kernel_fixture.h"
#include "kernel_state.h"

using namespace xkrnl;

namespace {

std::atomic<int> g_dpc_runs{0};
std::atomic<KDPC*> g_dpc_seen{nullptr};
std::atomic<PVOID> g_context_seen{nullptr};
std::atomic<int> g_irql_seen{-1};

void XBOXAPI record_dpc(KDPC* dpc, PVOID context, PVOID, PVOID) {
    g_dpc_seen = dpc;
    g_context_seen = context;
    g_irql_seen = detail::current_thread().kpcr[kpcr_off::Irql];
    ++g_dpc_runs;
}

bool wait_for_runs(int n) {
    for (int i = 0; i < 2000 && g_dpc_runs < n; ++i) xplat_sleep_ns(1'000'000);
    return g_dpc_runs >= n;
}

}  // namespace

TEST_CASE("a notification timer signals at its due time and stays signaled") {
    KernelFixture f;
    f.kernel->start_services();
    KTIMER timer{};
    KeInitializeTimerEx(&timer, NotificationTimer);
    CHECK(timer.Header.Type == TimerNotificationObject);
    CHECK(timer.Header.SignalState == 0);
    const uint64_t before = xplat_monotonic_ns();
    CHECK(KeSetTimer(&timer, relative_ms(30), nullptr) == FALSE);   // was not set before
    LARGE_INTEGER two_seconds = relative_ms(2000);
    REQUIRE(KeWaitForSingleObject(&timer, 0, 0, FALSE, &two_seconds) == STATUS_WAIT_0);
    CHECK(xplat_monotonic_ns() - before >= 25'000'000);
    CHECK(timer.Header.SignalState == 1);   // notification timers are not consumed by waits
}

TEST_CASE("a timer with a DPC queues it on expiry; the DPC runs at DISPATCH_LEVEL with its context") {
    KernelFixture f;
    f.kernel->start_services();
    g_dpc_runs = 0;
    KDPC dpc{};
    int context = 0;
    KeInitializeDpc(&dpc, &record_dpc, &context);
    CHECK(dpc.Type == DpcObject);
    KTIMER timer{};
    KeInitializeTimerEx(&timer, SynchronizationTimer);
    KeSetTimer(&timer, relative_ms(10), &dpc);
    REQUIRE(wait_for_runs(1));
    CHECK(g_dpc_seen == &dpc);
    CHECK(g_context_seen == &context);
    CHECK(g_irql_seen == DISPATCH_LEVEL);
}

TEST_CASE("KeCancelTimer removes a pending timer") {
    KernelFixture f;
    f.kernel->start_services();
    KTIMER timer{};
    KeInitializeTimerEx(&timer, NotificationTimer);
    KeSetTimer(&timer, relative_ms(10'000), nullptr);
    CHECK(KeCancelTimer(&timer) == TRUE);
    CHECK(KeCancelTimer(&timer) == FALSE);
    CHECK(KeSetTimer(&timer, relative_ms(10'000), nullptr) == FALSE);
    CHECK(KeSetTimer(&timer, relative_ms(10'000), nullptr) == TRUE);   // re-setting a pending timer
    KeCancelTimer(&timer);
    CHECK(timer.Header.SignalState == 0);
}

TEST_CASE("queued DPCs wait while a thread is at DISPATCH_LEVEL, and can be removed (spec M2 §4.2)") {
    KernelFixture f;
    f.kernel->start_services();
    g_dpc_runs = 0;
    KDPC dpc{};
    KeInitializeDpc(&dpc, &record_dpc, nullptr);
    REQUIRE(KfRaiseIrql(DISPATCH_LEVEL) == PASSIVE_LEVEL);   // the DPC thread now cannot run DPCs
    CHECK(KeInsertQueueDpc(&dpc, nullptr, nullptr) == TRUE);
    CHECK(KeInsertQueueDpc(&dpc, nullptr, nullptr) == FALSE);   // already queued
    CHECK(KeRemoveQueueDpc(&dpc) == TRUE);
    CHECK(KeRemoveQueueDpc(&dpc) == FALSE);
    CHECK(KeInsertQueueDpc(&dpc, nullptr, nullptr) == TRUE);
    xplat_sleep_ns(30'000'000);
    CHECK(g_dpc_runs == 0);
    KfLowerIrql(PASSIVE_LEVEL);
    REQUIRE(wait_for_runs(1));
    CHECK(dpc.Inserted == FALSE);   // taken off the queue before it ran
}
```

Add both files to the xkrnl sources in `tests/CMakeLists.txt`.

- [ ] **Step 3: Run the build to see it fail**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```
Expected: `KeQuerySystemTime` / `start_services` not declared.

- [ ] **Step 4: Declarations**

Append to `libs/xkrnl/include/xkrnl/functions.h` (with the Step 1 evidence as comments):

```cpp
// ---- Time (src/ke_time.cpp) ----
void XBOXAPI KeQuerySystemTime(LARGE_INTEGER* CurrentTime);
uint64_t XBOXAPI KeQueryInterruptTime();   // 64-bit result in EDX:EAX
NTSTATUS XBOXAPI KeDelayExecutionThread(KPROCESSOR_MODE WaitMode, BOOLEAN Alertable, LARGE_INTEGER* Interval);
void XBOXAPI KeStallExecutionProcessor(ULONG MicroSeconds);

// ---- DPCs and timers (src/ke_timer_dpc.cpp) ----
void XBOXAPI KeInitializeDpc(KDPC* Dpc, PKDEFERRED_ROUTINE DeferredRoutine, PVOID DeferredContext);
BOOLEAN XBOXAPI KeInsertQueueDpc(KDPC* Dpc, PVOID SystemArgument1, PVOID SystemArgument2);
BOOLEAN XBOXAPI KeRemoveQueueDpc(KDPC* Dpc);
void XBOXAPI KeInitializeTimerEx(KTIMER* Timer, ULONG Type);
BOOLEAN XBOXAPI KeSetTimer(KTIMER* Timer, LARGE_INTEGER DueTime, KDPC* Dpc);   // DueTime by value: two dwords
BOOLEAN XBOXAPI KeCancelTimer(KTIMER* Timer);
```

In `libs/xkrnl/include/xkrnl/kernel.h`, in `class Kernel`, add:

```cpp
    // Starts the kernel's service threads: the 1 ms KeTickCount updater and the timer/DPC thread (spec M2 §4.2,
    // §4.6). The host calls it once before starting the entry thread. Calling it again does nothing.
    void start_services();
```

- [ ] **Step 5: Implement time and the tick thread**

Append to `libs/xkrnl/src/time_util.h`:

```cpp
struct KernelState;
// Interrupt time: 100 ns units since the kernel started, from the monotonic clock (KeQueryInterruptTime). KTIMER due
// times are kept in these units.
uint64_t interrupt_time_100ns(const KernelState& k);
```

`libs/xkrnl/src/ke_time.cpp`:

```cpp
// Time (spec M2 §4.6): system time, interrupt time, delays, busy-waits, and the KeTickCount thread.
#include <xplat/xplat.h>

#include "kernel_state.h"
#include "time_util.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {

uint64_t interrupt_time_100ns(const KernelState& k) {
    return (xplat_monotonic_ns() - k.boot_ns) / 100;
}

TickCounter::~TickCounter() {
    stop();
}

void TickCounter::start(KernelState& k) {
    if (thread_) return;
    k_ = &k;
    tick_ = static_cast<volatile uint32_t*>(k.data.get(data_ordinal::KeTickCount));
    stop_ = false;
    thread_ = xplat_thread_create(&TickCounter::run, this, 0, "xbox tick");
}

void TickCounter::stop() {
    if (!thread_) return;
    stop_ = true;
    xplat_thread_join(thread_);
    thread_ = nullptr;
}

int TickCounter::run(void* self) {
    auto* t = static_cast<TickCounter*>(self);
    while (!t->stop_) {
        // KeTickCount is milliseconds since boot. Guest code reads it directly through its data thunk; an aligned
        // 32-bit store is atomic on x86, so readers never see a torn value.
        *t->tick_ = uint32_t(interrupt_time_100ns(*t->k_) / 10'000);
        xplat_sleep_ns(1'000'000);
    }
    return 0;
}

}  // namespace detail

void XBOXAPI KeQuerySystemTime(LARGE_INTEGER* CurrentTime) {
    CurrentTime->QuadPart = detail::system_time_100ns();
}

uint64_t XBOXAPI KeQueryInterruptTime() {
    return detail::interrupt_time_100ns(detail::state());
}

NTSTATUS XBOXAPI KeDelayExecutionThread(KPROCESSOR_MODE /*WaitMode*/, BOOLEAN Alertable, LARGE_INTEGER* Interval) {
    // A wait on no objects: it ends at the timeout, or early for an APC when alertable. Running out the full
    // interval is success for a delay.
    const NTSTATUS status =
        detail::state().dispatcher.wait(detail::current_thread(), nullptr, 0, WaitAny, Alertable != 0, Interval);
    return status == STATUS_TIMEOUT ? STATUS_SUCCESS : status;
}

void XBOXAPI KeStallExecutionProcessor(ULONG MicroSeconds) {
    // A busy-wait, like the Xbox's: callers use it for short hardware delays and expect no reschedule.
    const uint64_t end = xplat_monotonic_ns() + uint64_t(MicroSeconds) * 1000;
    while (xplat_monotonic_ns() < end) {
    }
}

}  // namespace xkrnl
```

- [ ] **Step 6: Implement timers and DPCs**

`libs/xkrnl/src/ke_timer_dpc.h`:

```cpp
#pragma once
#include <xplat/xplat.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <vector>

#include "xkrnl/xbox_types.h"

namespace xkrnl::detail {

struct KernelState;
struct ThreadContext;

// Writes KeTickCount once a millisecond on its own host thread (spec M2 §4.6).
class TickCounter {
public:
    TickCounter() = default;
    ~TickCounter();
    TickCounter(const TickCounter&) = delete;
    TickCounter& operator=(const TickCounter&) = delete;
    void start(KernelState& k);   // does nothing if already running
    void stop();

private:
    static int run(void* self);
    KernelState* k_ = nullptr;
    volatile uint32_t* tick_ = nullptr;
    std::atomic<bool> stop_{false};
    xplat_thread* thread_ = nullptr;
};

// Armed KTIMERs and queued KDPCs, and the host thread that expires the one and runs the other (spec M2 §4.2). The
// guest's KTIMER and KDPC structures live in guest memory; this keeps pointers to them.
//
// Lock order: dispatch lock -> this queue's lock -> dispatcher lock. The thread raises to DISPATCH_LEVEL before
// taking DPCs off the queue, so DPCs never run while another thread is at DISPATCH_LEVEL.
class TimerQueue {
public:
    explicit TimerQueue(KernelState& k);
    ~TimerQueue();
    TimerQueue(const TimerQueue&) = delete;
    TimerQueue& operator=(const TimerQueue&) = delete;

    void start();   // does nothing if already running
    void stop();

    // KeSetTimer: arms the timer for `due` (interrupt time) and clears its signal. TRUE if it was already armed.
    BOOLEAN set_timer(KTIMER& timer, uint64_t due, KDPC* dpc);
    BOOLEAN cancel_timer(KTIMER& timer);   // TRUE if it was armed
    BOOLEAN insert_dpc(KDPC& dpc, PVOID argument1, PVOID argument2);   // FALSE if already queued
    BOOLEAN remove_dpc(KDPC& dpc);                                       // TRUE if it was queued

private:
    static int run(void* self);
    void expire_due_timers(uint64_t now);   // call with lock_ held
    void run_queued_dpcs(ThreadContext& self);

    KernelState& k_;
    xplat_mutex* lock_;
    xplat_cond* changed_;   // signaled when a timer is armed or a DPC queued, or on stop
    std::vector<KTIMER*> timers_;
    std::deque<KDPC*> dpcs_;
    bool stop_ = false;
    xplat_thread* thread_ = nullptr;
};

}  // namespace xkrnl::detail
```

`libs/xkrnl/src/ke_timer_dpc.cpp`:

```cpp
// Timers and DPCs (spec M2 §4.2). See ke_timer_dpc.h for the threading and lock order.
#include "ke_timer_dpc.h"

#include <algorithm>

#include "kernel_state.h"
#include "time_util.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {
namespace {

void insert_locked(std::deque<KDPC*>& queue, KDPC& dpc, PVOID argument1, PVOID argument2) {
    dpc.Inserted = TRUE;
    dpc.SystemArgument1 = argument1;
    dpc.SystemArgument2 = argument2;
    queue.push_back(&dpc);
}

// KeSetTimer's due time in interrupt-time units: negative is relative, positive is absolute system time.
uint64_t due_interrupt_time(const KernelState& k, int64_t due) {
    const uint64_t now = interrupt_time_100ns(k);
    if (due < 0) return now + uint64_t(-due);
    const int64_t remaining = due - system_time_100ns();
    return remaining <= 0 ? now : now + uint64_t(remaining);
}

}  // namespace

TimerQueue::TimerQueue(KernelState& k) : k_(k), lock_(xplat_mutex_create()), changed_(xplat_cond_create()) {}

TimerQueue::~TimerQueue() {
    stop();
    xplat_cond_destroy(changed_);
    xplat_mutex_destroy(lock_);
}

void TimerQueue::start() {
    xplat_mutex_lock(lock_);
    const bool start_now = !thread_;
    stop_ = false;
    xplat_mutex_unlock(lock_);
    if (start_now) thread_ = xplat_thread_create(&TimerQueue::run, this, 0, "xbox timers and DPCs");
}

void TimerQueue::stop() {
    if (!thread_) return;
    xplat_mutex_lock(lock_);
    stop_ = true;
    xplat_cond_signal(changed_);
    xplat_mutex_unlock(lock_);
    xplat_thread_join(thread_);
    thread_ = nullptr;
}

BOOLEAN TimerQueue::set_timer(KTIMER& timer, uint64_t due, KDPC* dpc) {
    xplat_mutex_lock(lock_);
    const BOOLEAN was_armed = timer.Header.Inserted;
    if (!was_armed) timers_.push_back(&timer);
    timer.Header.Inserted = TRUE;
    timer.DueTime = due;
    timer.Dpc = dpc;
    timer.Period = 0;   // only KeSetTimerEx sets a period, and JSRF does not import it
    k_.dispatcher.lock();
    timer.Header.SignalState = 0;
    k_.dispatcher.unlock();
    xplat_cond_signal(changed_);
    xplat_mutex_unlock(lock_);
    return was_armed;
}

BOOLEAN TimerQueue::cancel_timer(KTIMER& timer) {
    xplat_mutex_lock(lock_);
    const BOOLEAN was_armed = timer.Header.Inserted;
    if (was_armed) {
        timers_.erase(std::find(timers_.begin(), timers_.end(), &timer));
        timer.Header.Inserted = FALSE;
    }
    xplat_mutex_unlock(lock_);
    return was_armed;
}

BOOLEAN TimerQueue::insert_dpc(KDPC& dpc, PVOID argument1, PVOID argument2) {
    xplat_mutex_lock(lock_);
    const bool queued = dpc.Inserted;
    if (!queued) {
        insert_locked(dpcs_, dpc, argument1, argument2);
        xplat_cond_signal(changed_);
    }
    xplat_mutex_unlock(lock_);
    return queued ? FALSE : TRUE;
}

BOOLEAN TimerQueue::remove_dpc(KDPC& dpc) {
    xplat_mutex_lock(lock_);
    const bool queued = dpc.Inserted;
    if (queued) {
        dpcs_.erase(std::find(dpcs_.begin(), dpcs_.end(), &dpc));
        dpc.Inserted = FALSE;
    }
    xplat_mutex_unlock(lock_);
    return queued ? TRUE : FALSE;
}

void TimerQueue::expire_due_timers(uint64_t now) {
    for (size_t i = 0; i < timers_.size();) {
        KTIMER& timer = *timers_[i];
        if (timer.DueTime > now) {
            ++i;
            continue;
        }
        timers_.erase(timers_.begin() + ptrdiff_t(i));
        timer.Header.Inserted = FALSE;
        k_.dispatcher.signal(timer.Header);
        if (timer.Dpc && !timer.Dpc->Inserted) {
            // Like the Xbox kernel, the DPC gets the due time as its two system arguments (low part, high part).
            insert_locked(dpcs_, *timer.Dpc, reinterpret_cast<PVOID>(uintptr_t(uint32_t(timer.DueTime))),
                          reinterpret_cast<PVOID>(uintptr_t(uint32_t(timer.DueTime >> 32))));
        }
    }
}

void TimerQueue::run_queued_dpcs(ThreadContext& self) {
    // DISPATCH_LEVEL first (this waits for any other thread at DISPATCH_LEVEL), then take the queue.
    raise_irql(self, DISPATCH_LEVEL);
    xplat_mutex_lock(lock_);
    std::deque<KDPC*> ready;
    ready.swap(dpcs_);
    for (KDPC* dpc : ready) dpc->Inserted = FALSE;   // off the queue before it runs, so it can queue itself again
    xplat_mutex_unlock(lock_);
    for (KDPC* dpc : ready) dpc->DeferredRoutine(dpc, dpc->DeferredContext, dpc->SystemArgument1, dpc->SystemArgument2);
    lower_irql(self, PASSIVE_LEVEL);
}

int TimerQueue::run(void* arg) {
    auto* q = static_cast<TimerQueue*>(arg);
    // DPC routines are guest code and may read fs:, so this thread has its own Xbox thread context and fake KPCR.
    ThreadContext* self = q->k_.threads.adopt();
    bind_current_thread(*self);
    xplat_mutex_lock(q->lock_);
    while (!q->stop_) {
        const uint64_t now = interrupt_time_100ns(q->k_);
        q->expire_due_timers(now);
        if (!q->dpcs_.empty()) {
            xplat_mutex_unlock(q->lock_);
            q->run_queued_dpcs(*self);
            xplat_mutex_lock(q->lock_);
            continue;
        }
        if (q->timers_.empty()) {
            xplat_cond_wait(q->changed_, q->lock_);
        } else {
            uint64_t next = UINT64_MAX;
            for (const KTIMER* t : q->timers_) next = std::min<uint64_t>(next, t->DueTime);
            xplat_cond_wait_timeout_ns(q->changed_, q->lock_, (next - now) * 100);
        }
    }
    xplat_mutex_unlock(q->lock_);
    unbind_current_thread();
    return 0;
}

}  // namespace detail

void XBOXAPI KeInitializeDpc(KDPC* Dpc, PKDEFERRED_ROUTINE DeferredRoutine, PVOID DeferredContext) {
    *Dpc = KDPC{};
    Dpc->Type = DpcObject;
    Dpc->DeferredRoutine = DeferredRoutine;
    Dpc->DeferredContext = DeferredContext;
}

BOOLEAN XBOXAPI KeInsertQueueDpc(KDPC* Dpc, PVOID SystemArgument1, PVOID SystemArgument2) {
    return detail::state().timers.insert_dpc(*Dpc, SystemArgument1, SystemArgument2);
}

BOOLEAN XBOXAPI KeRemoveQueueDpc(KDPC* Dpc) {
    return detail::state().timers.remove_dpc(*Dpc);
}

void XBOXAPI KeInitializeTimerEx(KTIMER* Timer, ULONG Type) {
    *Timer = KTIMER{};
    // The KOBJECTS type: TimerNotificationObject (8) + Type, where Type is NotificationTimer (0) or
    // SynchronizationTimer (1).
    detail::init_dispatcher_header(Timer->Header, UCHAR(TimerNotificationObject + Type), sizeof(KTIMER) / 4, 0);
    Timer->TimerListEntry.Flink = &Timer->TimerListEntry;
    Timer->TimerListEntry.Blink = &Timer->TimerListEntry;
}

BOOLEAN XBOXAPI KeSetTimer(KTIMER* Timer, LARGE_INTEGER DueTime, KDPC* Dpc) {
    detail::KernelState& k = detail::state();
    return k.timers.set_timer(*Timer, detail::due_interrupt_time(k, DueTime.QuadPart), Dpc);
}

BOOLEAN XBOXAPI KeCancelTimer(KTIMER* Timer) {
    return detail::state().timers.cancel_timer(*Timer);
}

}  // namespace xkrnl
```

`libs/xkrnl/src/kernel_state.h`:
- include `"ke_timer_dpc.h"` and `"time_util.h"`;
- add `const uint64_t boot_ns;` right after `generation` (so it is set before anything else);
- add, after `ThreadManager threads;`, the members:

```cpp
    // Service threads (Kernel::start_services). Declared after `threads` so they are destroyed (stopped) first:
    // the timer/DPC thread uses a thread context.
    TimerQueue timers;
    TickCounter ticks;
```

`libs/xkrnl/src/kernel.cpp`:
- in the constructor's initializer list, add `boot_ns(xplat_monotonic_ns())` after `generation(...)`, and `timers(*this)` after `threads(*this, pool)`;
- add:

```cpp
void Kernel::start_services() {
    state_->ticks.start(*state_);
    state_->timers.start();
}
```

`libs/xkrnl/src/implementations.cpp`, add a group:

```cpp
        // Task 9: time, DPCs, timers
        detail::implementation_entry(97, &KeCancelTimer),
        detail::implementation_entry(99, &KeDelayExecutionThread),
        detail::implementation_entry(107, &KeInitializeDpc),
        detail::implementation_entry(113, &KeInitializeTimerEx),
        detail::implementation_entry(119, &KeInsertQueueDpc),
        detail::implementation_entry(125, &KeQueryInterruptTime),
        detail::implementation_entry(128, &KeQuerySystemTime),
        detail::implementation_entry(137, &KeRemoveQueueDpc),
        detail::implementation_entry(149, &KeSetTimer),
        detail::implementation_entry(151, &KeStallExecutionProcessor),
```

Add `src/ke_time.cpp src/ke_timer_dpc.cpp` to `libs/xkrnl/CMakeLists.txt`.

`host/boot.cpp`: right before `start_entry_thread`, add:

```cpp
    // The tick thread and the timer/DPC thread must run before any guest code reads KeTickCount or sets a timer.
    rt.kernel().start_services();
```

- [ ] **Step 7: Run the tests, then the boot**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```
```powershell
& "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_tests.exe" --test-case="KeQuerySystemTime*,KeQueryInterruptTime*,KeDelayExecutionThread*,KeTickCount*,a notification timer*,a timer with a DPC*,KeCancelTimer*,queued DPCs*"
```
Expected: all pass. Run the whole unit suite 3 times to shake out timing flakiness: `jsrf_tests.exe --test-case="*"` three times, all green. Then run `jsrf.exe` five times as in Task 6 Step 8, and update the golden file if the frontier moved.

- [ ] **Step 8: Amend the spec, run everything and commit**

In `docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md` §4.2 "DPCs and timers", append:
```
The DPC thread raises to DISPATCH_LEVEL before it takes DPCs off the queue (lock order: dispatch lock, then the timer-queue lock, then the dispatcher lock), so no DPC runs while another thread is at DISPATCH_LEVEL. Timers are one-shot: only KeSetTimerEx sets a period, and JSRF does not import it.
```

Run both presets, then:
```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xkrnl host/boot.cpp tests/CMakeLists.txt tests/xkrnl/test_time.cpp tests/xkrnl/test_timer_dpc.cpp tests/golden/boot_frontier.txt docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md
git -c user.email="jaylon@kobo.io" commit -m "xkrnl time, tick thread, timers and DPCs

KeTickCount is updated every 1 ms; timers expire and DPCs run on one service
thread at DISPATCH_LEVEL. Frontier: <the TRAP line, or 'unchanged'>

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---


## Task 10: Settings, `Hal*`, `Rtl*` and `Xc*`

Spec: M2 §4.6, §3.1 (exit on `HalReturnToFirmware` / `HalInitiateShutdown`).

**Files:**
- Create:
  - sources: `libs/xkrnl/src/ex_settings.cpp`, `libs/xkrnl/src/hal.cpp`, `libs/xkrnl/src/rtl.cpp`, `libs/xkrnl/src/rtl_critical_section.cpp`, `libs/xkrnl/src/xc_sha1.cpp`, `libs/xkrnl/src/x86/rtl_seh.cpp`;
  - tests: `tests/xkrnl/test_settings_hal.cpp`, `tests/xkrnl/test_rtl.cpp`, `tests/xkrnl/test_sha1.cpp`, `tests/xkrnl/test_rtl_seh.cpp`.
- Modify: `libs/xkrnl/include/xkrnl/xbox_types.h`, `libs/xkrnl/include/xkrnl/functions.h`, `libs/xkrnl/src/kernel_state.h`, `libs/xkrnl/src/data_exports.cpp`, `libs/xkrnl/src/implementations.cpp`, `libs/xkrnl/CMakeLists.txt`, `tests/CMakeLists.txt`, `tests/golden/boot_frontier.txt` (if the frontier moves)

**Interfaces:**
- Consumes: Task 5 (`Dispatcher`, `current_thread`, `warn_once`, `DataExports`), Task 2 (`ExitSignal::request`).
- Produces:
  - guest-callable:
    - settings and HAL: `ExQueryNonVolatileSetting`, `HalReturnToFirmware`, `HalInitiateShutdown`, `HalIsResetOrShutdownPending`, `HalRegisterShutdownNotification`;
    - strings, memory and time: `RtlInitAnsiString`, `RtlEqualString`, `RtlCompareMemoryUlong`, `RtlTimeToTimeFields`, `RtlTimeFieldsToTime`, `RtlNtStatusToDosError`;
    - critical sections: `RtlInitializeCriticalSection`, `RtlEnterCriticalSection`, `RtlLeaveCriticalSection`;
    - SHA-1: `XcSHAInit`, `XcSHAUpdate`, `XcSHAFinal`;
    - x86 only: `RtlUnwind`, `RtlRaiseException`.
  - `xkrnl::TIME_FIELDS`, `xkrnl::XBOX_HARDWARE_INFO`.
  - Initial values for the `HalBootSMCVideoMode` and `XboxHardwareInfo` data exports.

- [ ] **Step 1: Check the signatures in Ghidra**

As in Task 5 Step 1. Known callers:
- `XapiInitProcess` calls `0x001473BC` before comparing with the certificate's ratings; that call is likely `ExQueryNonVolatileSetting` through XAPI's wrapper at `0x0014B78E`;
- XAPI's `XCalculateSignatureBegin` (`0x00146C44`) calls the `XcSHA*` wrappers at `0x0014B77C`–`0x0014B788`;
- `XapiBootToDash` (`0x0014ADA3`) leads to `HalReturnToFirmware`.

Expected (all stdcall):

| Function | Arguments → result |
|---|---|
| ExQueryNonVolatileSetting | ValueIndex, Type*, Value, ValueLength, ResultLength* → NTSTATUS |
| HalReturnToFirmware | Routine (never returns) |
| HalInitiateShutdown | none |
| HalIsResetOrShutdownPending | none → BOOLEAN |
| HalRegisterShutdownNotification | ShutdownRegistration*, Register |
| RtlInitAnsiString | DestinationString*, SourceString |
| RtlEqualString | String1*, String2*, CaseInSensitive → BOOLEAN |
| RtlCompareMemoryUlong | Source, Length, Pattern → bytes |
| RtlTimeToTimeFields | Time*, TimeFields* |
| RtlTimeFieldsToTime | TimeFields*, Time* → BOOLEAN |
| RtlNtStatusToDosError | Status → Win32 error |
| RtlInitializeCriticalSection / RtlEnterCriticalSection / RtlLeaveCriticalSection | CriticalSection* |
| XcSHAInit | Context |
| XcSHAUpdate | Context, Input, Length |
| XcSHAFinal | Context, Digest (20 bytes) |
| RtlUnwind | TargetFrame, TargetIp, ExceptionRecord, ReturnValue |
| RtlRaiseException | ExceptionRecord* |

Also find the size of the SHA context XAPI allocates or reserves. Look at what `XCalculateSignatureBegin` passes to `XcSHAInit`, and the allocation or stack size around it. Record it in the `xc_sha1.cpp` comment. The plan assumes at least 116 bytes (the XDK's `A_SHA_CTX`). If XAPI's buffer is smaller, stop and report.

- [ ] **Step 2: Write the failing tests**

`tests/xkrnl/test_settings_hal.cpp`:

```cpp
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>

#include <cstring>
#include <thread>

#include "kernel_fixture.h"

using namespace xkrnl;

TEST_CASE("ExQueryNonVolatileSetting answers the console settings a retail NTSC-U Xbox would (spec M2 §4.6)") {
    KernelFixture f;
    ULONG type = 0, value = 0, size = 0;
    REQUIRE(ExQueryNonVolatileSetting(0x07 /* XC_LANGUAGE */, &type, &value, sizeof value, &size) == STATUS_SUCCESS);
    CHECK(type == 4);   // REG_DWORD
    CHECK(size == 4);
    CHECK(value == 1);  // English
    REQUIRE(ExQueryNonVolatileSetting(0x08 /* XC_VIDEO_FLAGS */, &type, &value, sizeof value, &size) == STATUS_SUCCESS);
    CHECK(value == 0x00080000);   // 480p allowed, widescreen off
    REQUIRE(ExQueryNonVolatileSetting(0x103 /* XC_FACTORY_AV_REGION */, &type, &value, sizeof value, &size) ==
            STATUS_SUCCESS);
    CHECK(value == 0x00400100);   // NTSC-M
    REQUIRE(ExQueryNonVolatileSetting(0x0A /* XC_PARENTAL_CONTROL_GAMES */, &type, &value, sizeof value, &size) ==
            STATUS_SUCCESS);
    CHECK(value == 0);            // no parental control
    uint16_t small = 0;
    CHECK(ExQueryNonVolatileSetting(0x07, &type, &small, sizeof small, &size) == STATUS_BUFFER_TOO_SMALL);
    CHECK(size == 4);
    CHECK(ExQueryNonVolatileSetting(0x55, &type, &value, sizeof value, &size) == STATUS_OBJECT_NAME_NOT_FOUND);
}

TEST_CASE("HalInitiateShutdown raises the process-exit signal (spec M2 §3.1)") {
    KernelFixture f;
    CHECK(HalIsResetOrShutdownPending() == FALSE);
    HalInitiateShutdown();
    CHECK(f.kernel->wait_for_exit() == ExitReason::Shutdown);
}

TEST_CASE("HalReturnToFirmware raises the exit signal and never returns") {
    KernelFixture f;
    // The calling thread blocks for good, so it runs on a detached thread that dies with the test process.
    std::thread([] { HalReturnToFirmware(2 /* HalQuickRebootRoutine */); }).detach();
    CHECK(f.kernel->wait_for_exit() == ExitReason::ReturnToFirmware);
}

TEST_CASE("hardware data exports have retail values") {
    KernelFixture f;
    uint32_t smc_video_mode = 0;
    std::memcpy(&smc_video_mode, f.kernel->data_export(356), 4);
    CHECK(smc_video_mode == 1);   // HDTV AV pack
    XBOX_HARDWARE_INFO info{};
    std::memcpy(&info, f.kernel->data_export(322), sizeof info);
    CHECK(info.GpuRevision == 0xA2);
    CHECK(info.McpRevision == 0xD3);
    uint8_t zero_key[16] = {};
    CHECK(std::memcmp(f.kernel->data_export(323), zero_key, 16) == 0);   // XboxHDKey
    uint32_t launch_data_page = 1;
    std::memcpy(&launch_data_page, f.kernel->data_export(164), 4);
    CHECK(launch_data_page == 0);   // not launched by another title
}

TEST_CASE("HalRegisterShutdownNotification stores and removes registrations") {
    KernelFixture f;
    uint8_t registration[16] = {};   // HAL_SHUTDOWN_REGISTRATION: routine, priority, list entry
    HalRegisterShutdownNotification(registration, TRUE);
    HalRegisterShutdownNotification(registration, FALSE);
}
```

`tests/xkrnl/test_rtl.cpp`:

```cpp
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>

#include <thread>

#include "kernel_fixture.h"
#include "time_util.h"

using namespace xkrnl;

TEST_CASE("RtlInitAnsiString and RtlEqualString") {
    KernelFixture f;
    STRING a{}, b{};
    RtlInitAnsiString(&a, "Media");
    CHECK(a.Length == 5);
    CHECK(a.MaximumLength == 6);   // counts the terminating NUL
    RtlInitAnsiString(&b, "MEDIA");
    CHECK(RtlEqualString(&a, &b, TRUE) == TRUE);
    CHECK(RtlEqualString(&a, &b, FALSE) == FALSE);
    STRING empty{};
    RtlInitAnsiString(&empty, nullptr);
    CHECK(empty.Length == 0);
    CHECK(empty.Buffer == nullptr);
}

TEST_CASE("RtlCompareMemoryUlong counts the bytes before the first mismatch") {
    KernelFixture f;
    const uint32_t words[4] = {0x11111111, 0x11111111, 0x22222222, 0x11111111};
    CHECK(RtlCompareMemoryUlong(const_cast<uint32_t*>(words), sizeof words, 0x11111111) == 8);
    CHECK(RtlCompareMemoryUlong(const_cast<uint32_t*>(words), 8, 0x11111111) == 8);
}

TEST_CASE("RtlTimeToTimeFields and RtlTimeFieldsToTime convert both ways") {
    KernelFixture f;
    LARGE_INTEGER epoch{0};
    TIME_FIELDS t{};
    RtlTimeToTimeFields(&epoch, &t);
    CHECK(t.Year == 1601);
    CHECK(t.Month == 1);
    CHECK(t.Day == 1);
    CHECK(t.Weekday == 1);   // 1601-01-01 was a Monday

    LARGE_INTEGER unix_epoch{detail::kUnixEpochIn100ns};
    RtlTimeToTimeFields(&unix_epoch, &t);
    CHECK(t.Year == 1970);
    CHECK(t.Weekday == 4);   // a Thursday

    TIME_FIELDS leap{2000, 2, 29, 12, 34, 56, 789, 0};
    LARGE_INTEGER time{};
    REQUIRE(RtlTimeFieldsToTime(&leap, &time) == TRUE);
    TIME_FIELDS back{};
    RtlTimeToTimeFields(&time, &back);
    CHECK(back.Year == 2000);
    CHECK(back.Month == 2);
    CHECK(back.Day == 29);
    CHECK(back.Hour == 12);
    CHECK(back.Minute == 34);
    CHECK(back.Second == 56);
    CHECK(back.Milliseconds == 789);
    CHECK(back.Weekday == 2);   // a Tuesday

    TIME_FIELDS bad{2001, 2, 29, 0, 0, 0, 0, 0};   // 2001 is not a leap year
    CHECK(RtlTimeFieldsToTime(&bad, &time) == FALSE);
}

TEST_CASE("RtlNtStatusToDosError maps the statuses the kernel returns") {
    KernelFixture f;
    CHECK(RtlNtStatusToDosError(STATUS_SUCCESS) == 0);
    CHECK(RtlNtStatusToDosError(STATUS_OBJECT_NAME_NOT_FOUND) == 2);    // ERROR_FILE_NOT_FOUND
    CHECK(RtlNtStatusToDosError(STATUS_OBJECT_PATH_NOT_FOUND) == 3);    // ERROR_PATH_NOT_FOUND
    CHECK(RtlNtStatusToDosError(STATUS_NO_MORE_FILES) == 18);           // ERROR_NO_MORE_FILES
    CHECK(RtlNtStatusToDosError(STATUS_END_OF_FILE) == 38);             // ERROR_HANDLE_EOF
    CHECK(RtlNtStatusToDosError(STATUS_MEDIA_WRITE_PROTECTED) == 19);   // ERROR_WRITE_PROTECT
    CHECK(RtlNtStatusToDosError(NTSTATUS(0xC0001234)) == 317);          // ERROR_MR_MID_NOT_FOUND
}

TEST_CASE("critical sections: recursion, and mutual exclusion between two threads") {
    KernelFixture f;
    RTL_CRITICAL_SECTION cs{};
    RtlInitializeCriticalSection(&cs);
    CHECK(cs.LockCount == -1);
    RtlEnterCriticalSection(&cs);
    RtlEnterCriticalSection(&cs);   // the owner may enter again
    CHECK(cs.RecursionCount == 2);
    RtlLeaveCriticalSection(&cs);
    RtlLeaveCriticalSection(&cs);
    CHECK(cs.LockCount == -1);
    CHECK(cs.OwningThread == nullptr);

    int counter = 0;
    auto work = [&] {
        for (int i = 0; i < 20000; ++i) {
            RtlEnterCriticalSection(&cs);
            const int seen = counter;
            counter = seen + 1;   // a lost update would show up if two threads were inside at once
            RtlLeaveCriticalSection(&cs);
        }
    };
    std::thread a(work), b(work);
    a.join();
    b.join();
    CHECK(counter == 40000);
    CHECK(cs.LockCount == -1);
}
```

`tests/xkrnl/test_sha1.cpp`:

```cpp
#include <doctest/doctest.h>
#include <xkrnl/functions.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

#include "kernel_fixture.h"

using namespace xkrnl;

namespace {
std::string hex(const uint8_t* p, size_t n) {
    std::string s;
    char b[3];
    for (size_t i = 0; i < n; ++i) {
        std::snprintf(b, sizeof b, "%02x", p[i]);
        s += b;
    }
    return s;
}

std::string sha1_of(const std::string& text, size_t chunk) {
    uint8_t context[116] = {};   // the XDK's A_SHA_CTX size
    uint8_t digest[20] = {};
    XcSHAInit(context);
    for (size_t at = 0; at < text.size(); at += chunk) {
        const size_t n = std::min(chunk, text.size() - at);
        XcSHAUpdate(context, reinterpret_cast<uint8_t*>(const_cast<char*>(text.data() + at)), ULONG(n));
    }
    XcSHAFinal(context, digest);
    return hex(digest, sizeof digest);
}
}  // namespace

TEST_CASE("XcSHA* compute SHA-1 (FIPS 180 test vectors)") {
    KernelFixture f;
    CHECK(sha1_of("", 1) == "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    CHECK(sha1_of("abc", 1) == "a9993e364706816aba3e25717850c26c9cd0d89d");
    CHECK(sha1_of("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 7) ==
          "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
    CHECK(sha1_of(std::string(1000000, 'a'), 1000) == "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
}
```

`tests/xkrnl/test_rtl_seh.cpp` (x86 only, because it includes `<windows.h>` for SEH):

```cpp
// RtlRaiseException is forwarded to ntdll (spec M2 §4.6): an exception raised through it is caught by an ordinary
// __try/__except. This file includes <windows.h>, so it uses no xkrnl header that would clash with it.
#include <doctest/doctest.h>
#include <windows.h>

#include <xkrnl/functions.h>

namespace {

bool raise_and_catch() {
    EXCEPTION_RECORD record{};
    record.ExceptionCode = 0xE0000042;   // an application-defined code
    __try {
        xkrnl::RtlRaiseException(&record);
    } __except (GetExceptionCode() == 0xE0000042 ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return true;
    }
    return false;
}

}  // namespace

TEST_CASE("RtlRaiseException raises a real SEH exception") {
    CHECK(raise_and_catch());
}
```

In `tests/CMakeLists.txt`:
- add `xkrnl/test_settings_hal.cpp xkrnl/test_rtl.cpp xkrnl/test_sha1.cpp` to the xkrnl sources;
- inside the first `if(JSRF_BUILD_HOST)` block (x86 only), add `target_sources(jsrf_tests PRIVATE xkrnl/test_rtl_seh.cpp)`.

- [ ] **Step 3: Run the build to see it fail**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```
Expected: `ExQueryNonVolatileSetting`, `TIME_FIELDS` and others not declared.

- [ ] **Step 4: Structures and declarations**

Append to `libs/xkrnl/include/xkrnl/xbox_types.h` (static_asserts in the layout block):

```cpp
// TIME_FIELDS: a broken-down time (RtlTimeToTimeFields). Weekday: 0 = Sunday.
struct TIME_FIELDS {
    CSHORT Year, Month, Day, Hour, Minute, Second, Milliseconds, Weekday;
};

// XBOX_HARDWARE_INFO (the XboxHardwareInfo data export).
struct XBOX_HARDWARE_INFO {
    ULONG Flags;
    UCHAR GpuRevision;
    UCHAR McpRevision;
    UCHAR Reserved[2];
};
```
```cpp
static_assert(sizeof(TIME_FIELDS) == 16, "TIME_FIELDS");
static_assert(sizeof(XBOX_HARDWARE_INFO) == 8, "XBOX_HARDWARE_INFO");
```

Append to `libs/xkrnl/include/xkrnl/functions.h` (with the Step 1 evidence as comments):

```cpp
// ---- Settings and HAL (src/ex_settings.cpp, src/hal.cpp) ----
NTSTATUS XBOXAPI ExQueryNonVolatileSetting(ULONG ValueIndex, ULONG* Type, PVOID Value, ULONG ValueLength,
                                           ULONG* ResultLength);
void XBOXAPI HalReturnToFirmware(ULONG Routine);
void XBOXAPI HalInitiateShutdown();
BOOLEAN XBOXAPI HalIsResetOrShutdownPending();
void XBOXAPI HalRegisterShutdownNotification(PVOID ShutdownRegistration, BOOLEAN Register);

// ---- Rtl (src/rtl.cpp, src/rtl_critical_section.cpp) ----
void XBOXAPI RtlInitAnsiString(ANSI_STRING* DestinationString, const char* SourceString);
BOOLEAN XBOXAPI RtlEqualString(const STRING* String1, const STRING* String2, BOOLEAN CaseInSensitive);
SIZE_T XBOXAPI RtlCompareMemoryUlong(PVOID Source, SIZE_T Length, ULONG Pattern);
void XBOXAPI RtlTimeToTimeFields(const LARGE_INTEGER* Time, TIME_FIELDS* TimeFields);
BOOLEAN XBOXAPI RtlTimeFieldsToTime(const TIME_FIELDS* TimeFields, LARGE_INTEGER* Time);
ULONG XBOXAPI RtlNtStatusToDosError(NTSTATUS Status);
void XBOXAPI RtlInitializeCriticalSection(RTL_CRITICAL_SECTION* CriticalSection);
void XBOXAPI RtlEnterCriticalSection(RTL_CRITICAL_SECTION* CriticalSection);
void XBOXAPI RtlLeaveCriticalSection(RTL_CRITICAL_SECTION* CriticalSection);

// ---- SHA-1 (src/xc_sha1.cpp) ----
void XBOXAPI XcSHAInit(UCHAR* Context);
void XBOXAPI XcSHAUpdate(UCHAR* Context, UCHAR* Input, ULONG Length);
void XBOXAPI XcSHAFinal(UCHAR* Context, UCHAR* Digest);

#if defined(_M_IX86)
// ---- SEH, forwarded to ntdll (src/x86/rtl_seh.cpp) ----
void XBOXAPI RtlUnwind(PVOID TargetFrame, PVOID TargetIp, PVOID ExceptionRecord, PVOID ReturnValue);
void XBOXAPI RtlRaiseException(PVOID ExceptionRecord);
#endif
```

- [ ] **Step 5: Implement settings and HAL**

`libs/xkrnl/src/ex_settings.cpp`:

```cpp
// ExQueryNonVolatileSetting (spec M2 §4.6): the console's EEPROM settings, answered from fixed values for a retail
// NTSC-U console set to English, 480p-capable, no widescreen, no parental control. Indexes and values are the XDK's
// XC_VALUE_INDEX and XC_* constants.
#include <cstring>
#include <iterator>

#include "kernel_state.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace {

constexpr ULONG kRegDword = 4;   // REG_DWORD: every setting here is one 32-bit value

struct Setting {
    ULONG index;
    ULONG value;
};

constexpr Setting kSettings[] = {
    {0x000, 0},            // XC_TIMEZONE_BIAS: UTC
    {0x007, 1},            // XC_LANGUAGE: XC_LANGUAGE_ENGLISH
    {0x008, 0x00080000},   // XC_VIDEO_FLAGS: XC_VIDEO_FLAGS_HDTV_480p (no widescreen, no 720p/1080i)
    {0x009, 0},            // XC_AUDIO_FLAGS: stereo
    {0x00A, 0},            // XC_PARENTAL_CONTROL_GAMES: no limit
    {0x00C, 0},            // XC_PARENTAL_CONTROL_MOVIES: no limit
    {0x011, 0},            // XC_MISC_FLAGS: none (automatic power-down off, daylight saving off)
    {0x012, 1},            // XC_DVD_REGION: region 1
    {0x103, 0x00400100},   // XC_FACTORY_AV_REGION: NTSC-M
    {0x104, 1},            // XC_FACTORY_GAME_REGION: XC_GAME_REGION_NA
};

}  // namespace

NTSTATUS XBOXAPI ExQueryNonVolatileSetting(ULONG ValueIndex, ULONG* Type, PVOID Value, ULONG ValueLength,
                                           ULONG* ResultLength) {
    const Setting* found = nullptr;
    for (const Setting& s : kSettings) {
        if (s.index == ValueIndex) found = &s;
    }
    if (!found) {
        detail::warn_once("ExQueryNonVolatileSetting", ValueIndex,
                          "unknown setting; returning STATUS_OBJECT_NAME_NOT_FOUND");
        return STATUS_OBJECT_NAME_NOT_FOUND;
    }
    if (Type) *Type = kRegDword;
    if (ResultLength) *ResultLength = sizeof(ULONG);
    if (ValueLength < sizeof(ULONG)) return STATUS_BUFFER_TOO_SMALL;
    std::memcpy(Value, &found->value, sizeof(ULONG));
    return STATUS_SUCCESS;
}

}  // namespace xkrnl
```

`libs/xkrnl/src/hal.cpp`:

```cpp
// HAL functions (spec M2 §3.1, §4.6): rebooting or shutting down ends the guest; nothing is ever pending.
#include <xplat/xplat.h>

#include <algorithm>
#include <cstdint>

#include "kernel_state.h"
#include "xkrnl/functions.h"

namespace xkrnl {

void XBOXAPI HalReturnToFirmware(ULONG Routine) {
    // Routine: 0 halt, 1 reboot, 2 quick reboot (how XLaunchNewImage and XapiBootToDash leave), 3 debugger reboot,
    // 4 fatal-error reboot. All of them end the guest; boot() logs it and exits with code 0.
    detail::log(LogLevel::Info, "HalReturnToFirmware(%u): the guest asked to reboot or return to the dashboard",
                unsigned(Routine));
    detail::state().exit.request(ExitReason::ReturnToFirmware);
    // The Xbox never returns from here. Park this thread until the process ends.
    for (;;) xplat_sleep_ns(1'000'000'000);
}

void XBOXAPI HalInitiateShutdown() {
    detail::log(LogLevel::Info, "HalInitiateShutdown: the guest shut the console down");
    detail::state().exit.request(ExitReason::Shutdown);
}

BOOLEAN XBOXAPI HalIsResetOrShutdownPending() {
    return FALSE;   // the host has no reset or eject button
}

void XBOXAPI HalRegisterShutdownNotification(PVOID ShutdownRegistration, BOOLEAN Register) {
    // The routines would run before a real shutdown. The host ends the process instead, so they are only kept.
    detail::KernelState& k = detail::state();
    std::lock_guard<std::mutex> guard(k.shutdown_lock);
    auto& list = k.shutdown_registrations;
    if (Register) {
        list.push_back(ShutdownRegistration);
    } else {
        list.erase(std::remove(list.begin(), list.end(), ShutdownRegistration), list.end());
    }
}

}  // namespace xkrnl
```

In `libs/xkrnl/src/kernel_state.h`, add the members (and `#include <vector>`):

```cpp
    // HalRegisterShutdownNotification registrations (src/hal.cpp).
    std::mutex shutdown_lock;
    std::vector<PVOID> shutdown_registrations;
```

`libs/xkrnl/src/data_exports.cpp`, add these cases to `set_initial_value`:

```cpp
        case data_ordinal::HalBootSMCVideoMode: {
            const ULONG hdtv_pack = 1;   // SMC_VIDEO_MODE_HDTV: the AV pack that allows 480p
            std::memcpy(storage, &hdtv_pack, sizeof hdtv_pack);
            break;
        }
        case data_ordinal::XboxHardwareInfo: {
            // Retail revisions as Cxbx-Reloaded reports them: NV2A A2, MCPX X3. Flags 0: no debug or arcade bits.
            const XBOX_HARDWARE_INFO info{0, 0xA2, 0xD3, {0, 0}};
            std::memcpy(storage, &info, sizeof info);
            break;
        }
```
`XboxHDKey`, `XboxSignatureKey` and `XboxAlternateSignatureKeys` stay zero: saves are not valid on a real Xbox (spec M2 §4.6). `LaunchDataPage` stays null.

- [ ] **Step 6: Implement Rtl and critical sections**

`libs/xkrnl/src/rtl.cpp`:

```cpp
// Rtl string, memory and time helpers, and the NTSTATUS -> Win32 error table (spec M2 §4.6).
#include <cctype>
#include <cstring>
#include <iterator>

#include "kernel_state.h"
#include "time_util.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace {

constexpr int64_t kTicksPerMillisecond = 10'000;   // 100 ns units
constexpr int64_t kMillisecondsPerDay = 86'400'000;

// Days between 1970-01-01 and a date in the proleptic Gregorian calendar (H. Hinnant's days_from_civil).
int64_t days_from_civil(int64_t y, int m, int d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const int64_t year_of_era = y - era * 400;
    const int64_t day_of_year = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int64_t day_of_era = year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year;
    return era * 146097 + day_of_era - 719468;
}

// The inverse (H. Hinnant's civil_from_days).
void civil_from_days(int64_t z, int64_t& y, int& m, int& d) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int64_t day_of_era = z - era * 146097;
    const int64_t year_of_era = (day_of_era - day_of_era / 1460 + day_of_era / 36524 - day_of_era / 146096) / 365;
    const int64_t day_of_year = day_of_era - (365 * year_of_era + year_of_era / 4 - year_of_era / 100);
    const int64_t mp = (5 * day_of_year + 2) / 153;
    d = int(day_of_year - (153 * mp + 2) / 5 + 1);
    m = int(mp < 10 ? mp + 3 : mp - 9);
    y = year_of_era + era * 400 + (m <= 2);
}

// Days from 1601-01-01 (Xbox time zero) to 1970-01-01.
const int64_t kDays1601To1970 = -days_from_civil(1601, 1, 1);   // 134774

bool is_leap(int64_t y) {
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

int days_in_month(int64_t y, int m) {
    static const int days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return m == 2 && is_leap(y) ? 29 : days[m - 1];
}

// NTSTATUS -> Win32 error, for the statuses xkrnl returns (spec M2 §4.6: a table limited to those).
struct StatusError {
    NTSTATUS status;
    ULONG error;
};
constexpr StatusError kErrors[] = {
    {STATUS_SUCCESS, 0},                          // ERROR_SUCCESS
    {STATUS_TIMEOUT, 258},                        // WAIT_TIMEOUT
    {STATUS_PENDING, 997},                        // ERROR_IO_PENDING
    {STATUS_BUFFER_OVERFLOW, 234},                // ERROR_MORE_DATA
    {STATUS_NO_MORE_FILES, 18},                   // ERROR_NO_MORE_FILES
    {STATUS_UNSUCCESSFUL, 31},                    // ERROR_GEN_FAILURE
    {STATUS_NOT_IMPLEMENTED, 1},                  // ERROR_INVALID_FUNCTION
    {STATUS_INVALID_INFO_CLASS, 87},              // ERROR_INVALID_PARAMETER
    {STATUS_INFO_LENGTH_MISMATCH, 24},            // ERROR_BAD_LENGTH
    {STATUS_INVALID_HANDLE, 6},                   // ERROR_INVALID_HANDLE
    {STATUS_INVALID_PARAMETER, 87},               // ERROR_INVALID_PARAMETER
    {STATUS_NO_SUCH_FILE, 2},                     // ERROR_FILE_NOT_FOUND
    {STATUS_INVALID_DEVICE_REQUEST, 1},           // ERROR_INVALID_FUNCTION
    {STATUS_END_OF_FILE, 38},                     // ERROR_HANDLE_EOF
    {STATUS_NO_MEMORY, 8},                        // ERROR_NOT_ENOUGH_MEMORY
    {STATUS_CONFLICTING_ADDRESSES, 487},          // ERROR_INVALID_ADDRESS
    {STATUS_ACCESS_DENIED, 5},                    // ERROR_ACCESS_DENIED
    {STATUS_BUFFER_TOO_SMALL, 122},               // ERROR_INSUFFICIENT_BUFFER
    {STATUS_OBJECT_TYPE_MISMATCH, 6},             // ERROR_INVALID_HANDLE
    {STATUS_NOT_COMMITTED, 487},                  // ERROR_INVALID_ADDRESS
    {STATUS_OBJECT_NAME_INVALID, 123},            // ERROR_INVALID_NAME
    {STATUS_OBJECT_NAME_NOT_FOUND, 2},            // ERROR_FILE_NOT_FOUND
    {STATUS_OBJECT_NAME_COLLISION, 183},          // ERROR_ALREADY_EXISTS
    {STATUS_OBJECT_PATH_NOT_FOUND, 3},            // ERROR_PATH_NOT_FOUND
    {STATUS_SHARING_VIOLATION, 32},               // ERROR_SHARING_VIOLATION
    {STATUS_INVALID_PAGE_PROTECTION, 87},         // ERROR_INVALID_PARAMETER
    {STATUS_DELETE_PENDING, 5},                   // ERROR_ACCESS_DENIED
    {STATUS_INSUFFICIENT_RESOURCES, 1450},        // ERROR_NO_SYSTEM_RESOURCES
    {STATUS_DEVICE_NOT_CONNECTED, 1167},          // ERROR_DEVICE_NOT_CONNECTED
    {STATUS_FREE_VM_NOT_AT_BASE, 487},            // ERROR_INVALID_ADDRESS
    {STATUS_MEMORY_NOT_ALLOCATED, 487},           // ERROR_INVALID_ADDRESS
    {STATUS_MEDIA_WRITE_PROTECTED, 19},           // ERROR_WRITE_PROTECT
    {STATUS_FILE_IS_A_DIRECTORY, 5},              // ERROR_ACCESS_DENIED
    {STATUS_NOT_SAME_DEVICE, 17},                 // ERROR_NOT_SAME_DEVICE
    {STATUS_DIRECTORY_NOT_EMPTY, 145},            // ERROR_DIR_NOT_EMPTY
    {STATUS_NOT_A_DIRECTORY, 267},                // ERROR_DIRECTORY
};
constexpr ULONG kErrorMrMidNotFound = 317;   // ERROR_MR_MID_NOT_FOUND: what NT returns for unmapped statuses

}  // namespace

void XBOXAPI RtlInitAnsiString(ANSI_STRING* DestinationString, const char* SourceString) {
    DestinationString->Buffer = const_cast<char*>(SourceString);
    const size_t n = SourceString ? std::strlen(SourceString) : 0;
    DestinationString->Length = USHORT(n);
    DestinationString->MaximumLength = SourceString ? USHORT(n + 1) : 0;   // counts the NUL
}

BOOLEAN XBOXAPI RtlEqualString(const STRING* String1, const STRING* String2, BOOLEAN CaseInSensitive) {
    if (String1->Length != String2->Length) return FALSE;
    for (USHORT i = 0; i < String1->Length; ++i) {
        unsigned char a = static_cast<unsigned char>(String1->Buffer[i]);
        unsigned char b = static_cast<unsigned char>(String2->Buffer[i]);
        if (CaseInSensitive) {
            a = static_cast<unsigned char>(std::toupper(a));
            b = static_cast<unsigned char>(std::toupper(b));
        }
        if (a != b) return FALSE;
    }
    return TRUE;
}

SIZE_T XBOXAPI RtlCompareMemoryUlong(PVOID Source, SIZE_T Length, ULONG Pattern) {
    // Compares whole ULONGs only (a trailing partial ULONG is ignored), returning the bytes that matched.
    const auto* bytes = static_cast<const uint8_t*>(Source);
    SIZE_T matched = 0;
    for (; matched + 4 <= Length; matched += 4) {
        ULONG v = 0;
        std::memcpy(&v, bytes + matched, 4);
        if (v != Pattern) break;
    }
    return matched;
}

void XBOXAPI RtlTimeToTimeFields(const LARGE_INTEGER* Time, TIME_FIELDS* TimeFields) {
    const int64_t total_ms = Time->QuadPart / kTicksPerMillisecond;
    const int64_t days_since_1601 = total_ms / kMillisecondsPerDay;
    int64_t ms = total_ms % kMillisecondsPerDay;
    int64_t year = 0;
    int month = 0, day = 0;
    civil_from_days(days_since_1601 - kDays1601To1970, year, month, day);
    TimeFields->Year = CSHORT(year);
    TimeFields->Month = CSHORT(month);
    TimeFields->Day = CSHORT(day);
    TimeFields->Hour = CSHORT(ms / 3'600'000);
    ms %= 3'600'000;
    TimeFields->Minute = CSHORT(ms / 60'000);
    ms %= 60'000;
    TimeFields->Second = CSHORT(ms / 1000);
    TimeFields->Milliseconds = CSHORT(ms % 1000);
    TimeFields->Weekday = CSHORT((days_since_1601 + 1) % 7);   // 1601-01-01 was a Monday; 0 = Sunday
}

BOOLEAN XBOXAPI RtlTimeFieldsToTime(const TIME_FIELDS* TimeFields, LARGE_INTEGER* Time) {
    const TIME_FIELDS& t = *TimeFields;
    if (t.Year < 1601 || t.Month < 1 || t.Month > 12 || t.Day < 1 || t.Day > days_in_month(t.Year, t.Month) ||
        t.Hour < 0 || t.Hour > 23 || t.Minute < 0 || t.Minute > 59 || t.Second < 0 || t.Second > 59 ||
        t.Milliseconds < 0 || t.Milliseconds > 999)
        return FALSE;
    const int64_t days = days_from_civil(t.Year, t.Month, t.Day) + kDays1601To1970;
    const int64_t ms = days * kMillisecondsPerDay + t.Hour * 3'600'000LL + t.Minute * 60'000LL + t.Second * 1000LL +
                       t.Milliseconds;
    Time->QuadPart = ms * kTicksPerMillisecond;   // Weekday is ignored, as on the Xbox
    return TRUE;
}

ULONG XBOXAPI RtlNtStatusToDosError(NTSTATUS Status) {
    for (const StatusError& e : kErrors) {
        if (e.status == Status) return e.error;
    }
    detail::warn_once("RtlNtStatusToDosError", uint32_t(Status), "no Win32 error for this status; returning 317");
    return kErrorMrMidNotFound;
}

}  // namespace xkrnl
```

`libs/xkrnl/src/rtl_critical_section.cpp`:

```cpp
// Critical sections (spec M2 §4.6), using the Xbox RTL_CRITICAL_SECTION layout and the NT protocol, so guest code
// that looks at the fields sees what it expects:
//   - LockCount starts at -1 (free). Every Enter increments it and every Leave decrements it, so a value above 0
//     means other threads are waiting;
//   - RecursionCount counts the owner's nested Enters;
//   - OwningThread is the owner's KTHREAD;
//   - the embedded synchronization event wakes one waiter when the owner leaves.
#if defined(_MSC_VER)
#include <intrin.h>
#endif

#include "kernel_state.h"
#include "xkrnl/functions.h"

namespace xkrnl {
namespace {

// Interlocked +1 / -1 on a guest LONG, returning the new value. Guest code may use LOCK-prefixed instructions on the
// same field, so these must be real atomic read-modify-writes.
LONG atomic_increment(LONG* value) {
#if defined(_MSC_VER)
    return _InterlockedIncrement(reinterpret_cast<volatile long*>(value));
#else
    return __atomic_add_fetch(value, 1, __ATOMIC_SEQ_CST);
#endif
}

LONG atomic_decrement(LONG* value) {
#if defined(_MSC_VER)
    return _InterlockedDecrement(reinterpret_cast<volatile long*>(value));
#else
    return __atomic_sub_fetch(value, 1, __ATOMIC_SEQ_CST);
#endif
}

}  // namespace

void XBOXAPI RtlInitializeCriticalSection(RTL_CRITICAL_SECTION* CriticalSection) {
    detail::init_dispatcher_header(CriticalSection->Synchronization, EventSynchronizationObject,
                                   sizeof(KEVENT) / 4, 0);
    CriticalSection->LockCount = -1;
    CriticalSection->RecursionCount = 0;
    CriticalSection->OwningThread = nullptr;
}

void XBOXAPI RtlEnterCriticalSection(RTL_CRITICAL_SECTION* CriticalSection) {
    detail::ThreadContext& self = detail::current_thread();
    HANDLE const me = self.kthread;
    if (atomic_increment(&CriticalSection->LockCount) == 0) {
        // It was -1: free. Take it.
        CriticalSection->OwningThread = me;
        CriticalSection->RecursionCount = 1;
        return;
    }
    if (CriticalSection->OwningThread == me) {
        ++CriticalSection->RecursionCount;   // nested Enter by the owner
        return;
    }
    // Held by another thread: wait for the event its Leave sets, then take over.
    DISPATCHER_HEADER* event = &CriticalSection->Synchronization;
    detail::state().dispatcher.wait(self, &event, 1, WaitAny, false, nullptr);
    CriticalSection->OwningThread = me;
    CriticalSection->RecursionCount = 1;
}

void XBOXAPI RtlLeaveCriticalSection(RTL_CRITICAL_SECTION* CriticalSection) {
    if (--CriticalSection->RecursionCount > 0) {
        atomic_decrement(&CriticalSection->LockCount);   // a nested Leave: still owned
        return;
    }
    CriticalSection->OwningThread = nullptr;
    if (atomic_decrement(&CriticalSection->LockCount) >= 0) {
        // Someone is waiting: wake exactly one (a synchronization event resets when it satisfies a wait).
        detail::state().dispatcher.set_event(*reinterpret_cast<KEVENT*>(&CriticalSection->Synchronization));
    }
}

}  // namespace xkrnl
```

- [ ] **Step 7: Implement SHA-1 and the SEH forwards**

`libs/xkrnl/src/xc_sha1.cpp`:

```cpp
// XcSHAInit / XcSHAUpdate / XcSHAFinal (spec M2 §4.6): SHA-1 (FIPS 180-4), used by XAPI to sign saves. The state
// lives in the guest's context buffer, which is at least the XDK's A_SHA_CTX (116 bytes; <the size found in Step 1>).
// It is copied in and out with memcpy, because the guest buffer is not guaranteed to be aligned for our fields.
#include <cstring>

#include "xkrnl/functions.h"

namespace xkrnl {
namespace {

struct Sha1State {
    uint32_t h[5];
    uint64_t total_bytes;
    uint8_t block[64];
    uint32_t block_used;
};
static_assert(sizeof(Sha1State) <= 116, "the SHA-1 state must fit the guest's A_SHA_CTX");

uint32_t rotl(uint32_t v, int n) {
    return (v << n) | (v >> (32 - n));
}

void compress(uint32_t h[5], const uint8_t block[64]) {
    uint32_t w[80];
    for (int i = 0; i < 16; ++i) {
        w[i] = uint32_t(block[4 * i]) << 24 | uint32_t(block[4 * i + 1]) << 16 | uint32_t(block[4 * i + 2]) << 8 |
               uint32_t(block[4 * i + 3]);
    }
    for (int i = 16; i < 80; ++i) w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; ++i) {
        uint32_t f = 0, k = 0;
        if (i < 20) {
            f = (b & c) | (~b & d);
            k = 0x5A827999;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDC;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6;
        }
        const uint32_t t = rotl(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = rotl(b, 30);
        b = a;
        a = t;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
}

void update(Sha1State& s, const uint8_t* data, size_t length) {
    s.total_bytes += length;
    while (length > 0) {
        const size_t n = std::min<size_t>(64 - s.block_used, length);
        std::memcpy(s.block + s.block_used, data, n);
        s.block_used += uint32_t(n);
        data += n;
        length -= n;
        if (s.block_used == 64) {
            compress(s.h, s.block);
            s.block_used = 0;
        }
    }
}

Sha1State load(const UCHAR* context) {
    Sha1State s;
    std::memcpy(&s, context, sizeof s);
    return s;
}

void store(UCHAR* context, const Sha1State& s) {
    std::memcpy(context, &s, sizeof s);
}

}  // namespace

void XBOXAPI XcSHAInit(UCHAR* Context) {
    Sha1State s{};
    s.h[0] = 0x67452301;   // FIPS 180-4 initial hash value
    s.h[1] = 0xEFCDAB89;
    s.h[2] = 0x98BADCFE;
    s.h[3] = 0x10325476;
    s.h[4] = 0xC3D2E1F0;
    store(Context, s);
}

void XBOXAPI XcSHAUpdate(UCHAR* Context, UCHAR* Input, ULONG Length) {
    Sha1State s = load(Context);
    update(s, Input, Length);
    store(Context, s);
}

void XBOXAPI XcSHAFinal(UCHAR* Context, UCHAR* Digest) {
    Sha1State s = load(Context);
    // Padding: one 0x80 byte, zeros up to 56 bytes into a block, then the message length in bits, big-endian.
    const uint64_t bit_length = s.total_bytes * 8;
    const uint8_t one = 0x80;
    update(s, &one, 1);
    const uint8_t zero = 0;
    while (s.block_used != 56) update(s, &zero, 1);
    uint8_t length_bytes[8];
    for (int i = 0; i < 8; ++i) length_bytes[i] = uint8_t(bit_length >> (56 - 8 * i));
    update(s, length_bytes, 8);
    for (int i = 0; i < 5; ++i) {
        Digest[4 * i] = uint8_t(s.h[i] >> 24);
        Digest[4 * i + 1] = uint8_t(s.h[i] >> 16);
        Digest[4 * i + 2] = uint8_t(s.h[i] >> 8);
        Digest[4 * i + 3] = uint8_t(s.h[i]);
    }
    store(Context, s);
}

}  // namespace xkrnl
```
(add `#include <algorithm>` for `std::min`.)

`libs/xkrnl/src/x86/rtl_seh.cpp`:

```cpp
// Why x86-only, and why ntdll: guest SEH frames are real Windows x86 SEH frames (the XBE's code chains them on
// fs:[0], which the host leaves alone), and EXCEPTION_RECORD has the same layout on both systems, so the Windows
// implementations are exactly right (spec M2 §4.6).
//
// Both are tail jumps, not calls. RtlUnwind captures its caller's context and resumes there when it is done, so it
// must see the guest's own return address and arguments, untouched by a wrapper frame.
#include <windows.h>

#include "xkrnl/functions.h"

namespace xkrnl {

static void* g_rtl_unwind = reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlUnwind"));
static void* g_rtl_raise_exception =
    reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlRaiseException"));

__declspec(naked) void XBOXAPI RtlUnwind(PVOID, PVOID, PVOID, PVOID) {
    __asm jmp dword ptr [g_rtl_unwind]
}

__declspec(naked) void XBOXAPI RtlRaiseException(PVOID) {
    __asm jmp dword ptr [g_rtl_raise_exception]
}

}  // namespace xkrnl
```

In `libs/xkrnl/CMakeLists.txt`, add `src/ex_settings.cpp src/hal.cpp src/rtl.cpp src/rtl_critical_section.cpp src/xc_sha1.cpp` to the sources, and:

```cmake
# The SEH forwards jump straight into ntdll (spec M2 §4.6), so they exist only for 32-bit Windows.
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
  target_sources(xkrnl PRIVATE src/x86/rtl_seh.cpp)
endif()
```

`libs/xkrnl/src/implementations.cpp`, add a group:

```cpp
        // Task 10: settings, HAL, Rtl, Xc
        detail::implementation_entry(24, &ExQueryNonVolatileSetting),
        detail::implementation_entry(47, &HalRegisterShutdownNotification),
        detail::implementation_entry(49, &HalReturnToFirmware),
        detail::implementation_entry(269, &RtlCompareMemoryUlong),
        detail::implementation_entry(277, &RtlEnterCriticalSection),
        detail::implementation_entry(279, &RtlEqualString),
        detail::implementation_entry(289, &RtlInitAnsiString),
        detail::implementation_entry(291, &RtlInitializeCriticalSection),
        detail::implementation_entry(294, &RtlLeaveCriticalSection),
        detail::implementation_entry(301, &RtlNtStatusToDosError),
        detail::implementation_entry(304, &RtlTimeFieldsToTime),
        detail::implementation_entry(305, &RtlTimeToTimeFields),
        detail::implementation_entry(335, &XcSHAInit),
        detail::implementation_entry(336, &XcSHAUpdate),
        detail::implementation_entry(337, &XcSHAFinal),
        detail::implementation_entry(358, &HalIsResetOrShutdownPending),
        detail::implementation_entry(360, &HalInitiateShutdown),
#if defined(_M_IX86)
        detail::implementation_entry(302, &RtlRaiseException),
        detail::implementation_entry(312, &RtlUnwind),
#endif
```

- [ ] **Step 8: Run the tests, then the boot**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```
```powershell
& "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_tests.exe" --test-case="ExQueryNonVolatileSetting*,Hal*,hardware data exports*,RtlInitAnsiString*,RtlCompareMemoryUlong*,RtlTimeToTimeFields*,RtlNtStatusToDosError*,critical sections*,XcSHA*,RtlRaiseException*"
```
Expected: all pass. Then run `jsrf.exe` five times as in Task 6 Step 8, and update the golden file if the frontier moved.

- [ ] **Step 9: Run everything and commit**

Run both presets, then:
```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xkrnl tests/CMakeLists.txt tests/xkrnl tests/golden/boot_frontier.txt
git -c user.email="jaylon@kobo.io" commit -m "xkrnl settings, HAL, Rtl, critical sections, SHA-1, SEH forwards

ExQueryNonVolatileSetting answers a retail NTSC-U English console;
HalReturnToFirmware/HalInitiateShutdown raise the exit signal; SHA-1 passes
the FIPS 180 vectors. Frontier: <the TRAP line, or 'unchanged'>

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---


## Task 11: XPP stubs (`libs/xapi`)

Spec: M2 §5, §3.3 (registry entries; `xdk.csv` gets the verified `callconv`).

**Files:**
- Create: `libs/xapi/CMakeLists.txt`, `libs/xapi/include/xapi/xpp.h`, `libs/xapi/src/xpp.cpp`, `tests/xapi/test_xpp.cpp`
- Modify: `CMakeLists.txt`, `host/CMakeLists.txt`, `host/boot.cpp`, `tests/CMakeLists.txt`, generated `symbols/xdk.csv` (and anything else the re-export changes), `tests/golden/boot_frontier.txt` (if the frontier moves), `README.md` (the counts example)

**Interfaces:**
- Consumes: `xkrnl/callconv.h`, `xkrnl::CallConv` (`xkrnl/exports.h`); `host::patch::Registry::add_xdk` (Task 4); `symbols::SymbolDb::xdk()` (M1).
- Produces:
  - `xapi::Services{set_last_error}` and `xapi::set_services(const Services&)`;
  - `xapi::XdkReplacement{name, function, conv}` and `xapi::xpp_replacements()`;
  - the stub functions `xapi::XInitDevices`, `XGetDevices`, `XGetDeviceChanges`, `XInputOpen`, `XInputGetState`, `XMountMUA`;
  - CMake target `xapi`.

- [ ] **Step 1: Check the six functions in Ghidra and record their convention**

For each of `XInitDevices` (`0x001BD5FA`), `XGetDevices` (`0x001BD5FF`), `XGetDeviceChanges` (`0x001BD621`), `XInputOpen` (`0x001C3BA1`), `XInputGetState` (`0x001C3E14`) and `XMountMUA` (`0x001BE7DE`):
1. `mcp__ghidra__disassemble_function`, and note the `RET n` at its end. Expected: `RET 8`, `RET 4`, `RET 0xC`, `RET 0x10`, `RET 8`, `RET 0xC`. That is stdcall with 2, 1, 3, 4, 2 and 3 arguments. If a function has no `RET n` (for example a 5-byte function that only jumps somewhere), follow the jump and use that function's `RET`. Write the finding in the comment above its stub.
2. Set the calling convention to `__stdcall` in Ghidra (`mcp__ghidra__set_function_prototype` with the XDK prototype from the table in Step 3, or the calling-convention field alone).
3. `mcp__ghidra__save_program`.

Then re-export (Global Constraints) and validate:
```bash
cd "/c/Users/jaylo/JSRF Decompilation" && python tools/validate_symbols.py symbols; echo "exit=$?"; git diff symbols/xdk.csv
```
Expected: `symbols OK`, `exit=0`, and exactly these six `xdk.csv` rows changing their `callconv` column from `unknown` to `stdcall`. If any other row changes, stop and report.

- [ ] **Step 2: Write the failing tests**

`tests/xapi/test_xpp.cpp`:

```cpp
#include <doctest/doctest.h>
#include <xapi/xpp.h>

#include <fstream>
#include <sstream>
#include <string>

namespace {
uint32_t g_last_error = 0;
void XBOXAPI record_last_error(uint32_t error) {
    g_last_error = error;
}
}  // namespace

TEST_CASE("XPP stubs report that nothing is attached (spec M2 §5)") {
    xapi::set_services(xapi::Services{&record_last_error});
    xapi::XInitDevices(0, nullptr);
    CHECK(xapi::XGetDevices(nullptr) == 0);
    uint32_t insertions = 7, removals = 7;
    CHECK(xapi::XGetDeviceChanges(nullptr, &insertions, &removals) == 0);   // FALSE: nothing changed
    CHECK(insertions == 0);
    CHECK(removals == 0);
    g_last_error = 0;
    CHECK(xapi::XInputOpen(nullptr, 0, 0, nullptr) == nullptr);
    CHECK(g_last_error == 1167);   // ERROR_DEVICE_NOT_CONNECTED, through the game's own SetLastError
    CHECK(xapi::XInputGetState(nullptr, nullptr) == 1167);
    char drive = 0;
    CHECK(xapi::XMountMUA(0, 0, &drive) == 1167);
    xapi::set_services(xapi::Services{});
}

TEST_CASE("every XPP stub matches a stdcall redirect=yes row of symbols/xdk.csv (spec M2 §3.3)") {
    std::ifstream f(std::string(JSRF_SOURCE_DIR) + "/symbols/xdk.csv", std::ios::binary);
    std::stringstream text;
    text << f.rdbuf();
    const std::string csv = text.str();
    REQUIRE_FALSE(csv.empty());
    CHECK(xapi::xpp_replacements().size() == 6);
    for (const xapi::XdkReplacement& r : xapi::xpp_replacements()) {
        INFO(r.name);
        // Columns: address,name,library,callconv,redirect,prologue.
        CHECK(csv.find("," + std::string(r.name) + ",XAPILIB,stdcall,yes,") != std::string::npos);
        CHECK(r.conv == xkrnl::CallConv::Stdcall);
        CHECK(r.function != nullptr);
    }
}
```

In `tests/CMakeLists.txt`, after the xkrnl lines, add:

```cmake
target_sources(jsrf_tests PRIVATE xapi/test_xpp.cpp)
target_link_libraries(jsrf_tests PRIVATE xapi)
```

- [ ] **Step 3: Write the library**

`libs/xapi/include/xapi/xpp.h`:

```cpp
#pragma once
// Stubs for XAPI's hardware-facing entry points in the XPP section, the USB, input and memory-unit stack (spec M2
// §5). They report "nothing attached". The host registers them as XDK replacements; real input and memory units
// come in M4. Each stub is stdcall, like the XAPI function it replaces (checked in Ghidra; see xpp.cpp).
#include <cstdint>
#include <vector>

#include <xkrnl/callconv.h>
#include <xkrnl/exports.h>

namespace xapi {

// What the stubs need from outside this library.
struct Services {
    // The game's own XAPI SetLastError (0x00146429 in JSRF, which runs natively), so an error a stub reports is the
    // one GetLastError returns. May be null (tests).
    void(XBOXAPI* set_last_error)(uint32_t error) = nullptr;
};
void set_services(const Services& services);

// One stub, named as in symbols/xdk.csv.
struct XdkReplacement {
    const char* name;
    const void* function;
    xkrnl::CallConv conv;
};
const std::vector<XdkReplacement>& xpp_replacements();

// The stubs. Parameter names follow the XDK prototypes.
void XBOXAPI XInitDevices(uint32_t preallocated_type_count, void* preallocated_types);
uint32_t XBOXAPI XGetDevices(void* device_type);
int32_t XBOXAPI XGetDeviceChanges(void* device_type, uint32_t* insertions, uint32_t* removals);
void* XBOXAPI XInputOpen(void* device_type, uint32_t port, uint32_t slot, void* polling_parameters);
uint32_t XBOXAPI XInputGetState(void* device, void* state);
uint32_t XBOXAPI XMountMUA(uint32_t port, uint32_t slot, char* drive);

}  // namespace xapi
```

`libs/xapi/src/xpp.cpp`:

```cpp
#include "xapi/xpp.h"

namespace xapi {
namespace {

Services g_services;

constexpr uint32_t kErrorDeviceNotConnected = 1167;   // ERROR_DEVICE_NOT_CONNECTED

void report_error(uint32_t error) {
    if (g_services.set_last_error) g_services.set_last_error(error);
}

}  // namespace

void set_services(const Services& services) {
    g_services = services;
}

// XInitDevices (0x001BD5FA): RET 8, so stdcall with 2 arguments (Ghidra, Task 11 Step 1).
void XBOXAPI XInitDevices(uint32_t, void*) {
    // There is no USB stack to start: no devices will ever be found.
}

// XGetDevices (0x001BD5FF): RET 4, stdcall with 1 argument.
uint32_t XBOXAPI XGetDevices(void*) {
    return 0;   // the bitmask of ports with a device of this type: none
}

// XGetDeviceChanges (0x001BD621): RET 0xC, stdcall with 3 arguments.
int32_t XBOXAPI XGetDeviceChanges(void*, uint32_t* insertions, uint32_t* removals) {
    if (insertions) *insertions = 0;
    if (removals) *removals = 0;
    return 0;   // FALSE: nothing was plugged in or out
}

// XInputOpen (0x001C3BA1): RET 0x10, stdcall with 4 arguments.
void* XBOXAPI XInputOpen(void*, uint32_t, uint32_t, void*) {
    report_error(kErrorDeviceNotConnected);
    return nullptr;
}

// XInputGetState (0x001C3E14): RET 8, stdcall with 2 arguments.
uint32_t XBOXAPI XInputGetState(void*, void*) {
    return kErrorDeviceNotConnected;
}

// XMountMUA (0x001BE7DE): RET 0xC, stdcall with 3 arguments.
uint32_t XBOXAPI XMountMUA(uint32_t, uint32_t, char*) {
    return kErrorDeviceNotConnected;
}

const std::vector<XdkReplacement>& xpp_replacements() {
    static const std::vector<XdkReplacement> list = {
        {"XInitDevices", reinterpret_cast<const void*>(&XInitDevices), xkrnl::CallConv::Stdcall},
        {"XGetDevices", reinterpret_cast<const void*>(&XGetDevices), xkrnl::CallConv::Stdcall},
        {"XGetDeviceChanges", reinterpret_cast<const void*>(&XGetDeviceChanges), xkrnl::CallConv::Stdcall},
        {"XInputOpen", reinterpret_cast<const void*>(&XInputOpen), xkrnl::CallConv::Stdcall},
        {"XInputGetState", reinterpret_cast<const void*>(&XInputGetState), xkrnl::CallConv::Stdcall},
        {"XMountMUA", reinterpret_cast<const void*>(&XMountMUA), xkrnl::CallConv::Stdcall},
    };
    return list;
}

}  // namespace xapi
```
The comment above each stub states the `RET n` this plan expects. If Step 1 found something different, change the stub's parameter list and its comment to match Ghidra. If a function turned out not to be stdcall, stop and report: its registry entry and the test would need a different convention.

`libs/xapi/CMakeLists.txt`:

```cmake
# XAPI replacements (spec M2 §5). Only the XPP stubs: the rest of XAPI runs natively (M2-D1).
add_library(xapi STATIC src/xpp.cpp)
target_include_directories(xapi PUBLIC include)
target_compile_features(xapi PUBLIC cxx_std_17)
target_link_libraries(xapi PUBLIC xkrnl)
```

Root `CMakeLists.txt`: add `add_subdirectory(libs/xapi)` after `add_subdirectory(libs/xkrnl)`. `host/CMakeLists.txt`: `target_link_libraries(jsrf_host_core PUBLIC xkrnl xapi)`.

- [ ] **Step 4: Register the stubs in `boot()`**

In `host/boot.cpp` (add `#include <xapi/xpp.h>`), right after the kernel `registry.add_kernel` loop, add:

```cpp
    // The XPP stubs (spec M2 §5). They report errors through the game's own SetLastError, which runs natively.
    const symbols::XdkSym* set_last_error = nullptr;
    for (const symbols::XdkSym& x : syms.xdk()) {
        if (x.name == "SetLastError") set_last_error = &x;
    }
    if (!set_last_error) return fail("symbols: xdk.csv has no SetLastError, which the XPP stubs need");
    xapi::set_services(xapi::Services{reinterpret_cast<void(XBOXAPI*)(uint32_t)>(uintptr_t(set_last_error->address))});
    for (const xapi::XdkReplacement& r : xapi::xpp_replacements()) {
        if (!registry.add_xdk(r.name, r.function, r.conv, err)) return fail("registry: " + err);
    }
```
Also change the registry comment above the kernel loop: drop "(XDK replacements are added in Task 11.)".

- [ ] **Step 5: Build, run, and check the counts line**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```
```powershell
& "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_tests.exe" --test-case="XPP stubs*,every XPP stub*"
```
Expected: both pass. Then run `jsrf.exe` as in Task 6 Step 8. The counts line now reads `XDK: 6 registered, 181 trapped, 66 native`. Update the golden file if the frontier moved (five identical runs).

- [ ] **Step 6: Update the README counts example, run everything and commit**

In `README.md`, change the example counts line to the one `jsrf.exe` printed in Step 5. Run both presets, then:

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xapi CMakeLists.txt host/CMakeLists.txt host/boot.cpp tests/CMakeLists.txt tests/xapi symbols tests/golden/boot_frontier.txt README.md
git -c user.email="jaylon@kobo.io" commit -m "xapi: XPP stubs for input and memory units, registered as XDK replacements

XInitDevices, XGetDevices, XGetDeviceChanges, XInputOpen, XInputGetState and
XMountMUA report nothing attached. Their stdcall convention was checked in
Ghidra, set there, and re-exported into xdk.csv. Frontier: <...>

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---


## Task 12: The trap loop, until the frontier is `Direct3D_CreateDevice`

Spec: M2-D6, §8 item 12, §1 (exit criteria), §7 (integration test). This task is a loop, not a fixed change. Each iteration is one TDD cycle and one commit.

**Files (per iteration, depending on the trap):**
- one xkrnl family file and its test (`libs/xkrnl/src/*.cpp`, `tests/xkrnl/test_*.cpp`), or `libs/xapi/src/xpp.cpp` and `tests/xapi/test_xpp.cpp`;
- `libs/xkrnl/include/xkrnl/functions.h`, `libs/xkrnl/src/implementations.cpp`;
- `tests/golden/boot_frontier.txt`;
- `docs/superpowers/notes/2026-10-01-m2-trap-loop.md` (created in Step 1);
- at the end: `tests/integration/test_boot.cpp`.

**Interfaces:**
- Consumes: everything from Tasks 1–11.
- Produces: the final golden line `TRAP xdk Direct3D_CreateDevice (0x0018E460) called from 0x...`; a trap-loop record; integration-test checks for exit criteria 2 and 3.

- [ ] **Step 1: Start the trap-loop record**

Create `docs/superpowers/notes/2026-10-01-m2-trap-loop.md`:

```markdown
# M2 trap loop record

One row per iteration of plan Task 12 (spec M2-D6). "Evidence" is what Ghidra showed: the caller, the arguments
pushed, the callee convention, and which structure fields the guest reads.

| # | Trap line (before) | Function | Evidence | Change | Commit |
|---|---|---|---|---|---|
```

- [ ] **Step 2: Run one iteration** (repeat this step; the cap is 25 iterations)

1. **Run the boot and read the trap.**
   ```powershell
   & "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\host\jsrf.exe" --xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe" --log "$env:TEMP\jsrf_loop.log"; "exit=$LASTEXITCODE"; Get-Content "$env:TEMP\jsrf_loop.log" -Tail 40
   ```
2. **Decide what it is:**

   | What the log ends with | Action |
   |---|---|
   | `TRAP xdk Direct3D_CreateDevice (0x0018E460) ...` | Done: go to Step 3. |
   | `TRAP xdk <D3D8 / DSOUND / XGRAPHC function>` before `Direct3D_CreateDevice` | **Stop and report** (spec §8 limit): out of scope. Give the trap line and the call stack (Ghidra callers). |
   | `TRAP kernel <name> (ordinal N)` | Implement the kernel function (item 3). |
   | `TRAP xdk <XPP function>` | Add an XPP stub (item 4). |
   | `CRASH` block | Debug with superpowers:systematic-debugging. The cause is almost always an implemented function returning something XAPI does not expect; the `CRASH` block's stack names the guest function. Fix it with a regression test first. |
   | no trap, the process hangs (the integration test's 60 s timeout) | Debug: attach a debugger or add temporary logging, and find the wait that never ends. Typical causes: a missing signal, an event type mix-up, a lost wake-up. Fix it with a regression test first. |
   | the trap names a subsystem the M2 spec does not cover (for example network) | **Stop and report**. |

3. **Kernel function.**
   1. In Ghidra, find every caller of its thunk slot (`symbols/kernel_imports.csv` gives the slot address). Write down the arguments pushed, how the result is used, and which fields of any structure it receives are read or written.
   2. Write a failing unit test in the test file of its family (`test_files.cpp` for `Nt*File`, `test_memory.cpp` for `Mm*`, and so on) using Xbox-layout structures. Add any new structure to `xbox_types.h` with `static_assert`s.
   3. Run it and see it fail (an undeclared function counts).
   4. Implement it in the family's source file, and declare it in `functions.h` with the Ghidra evidence as a comment. Add an `implementation_entry` row in a `// Task 12: trap loop` group. Unsupported flags and classes inside it: M2-D7.
   5. Run the unit tests.
4. **XPP function.** Same as Task 11:
   1. check its `RET n` in Ghidra and set `__stdcall` there;
   2. re-export and validate;
   3. write a failing test;
   4. add the stub and its `xpp_replacements()` row;
   5. update the size check in `test_xpp.cpp`.
5. **Run the boot five times.** Each run must end with the same TRAP line (risk M2-R4: investigate any difference, do not paper over it). Write that line into `tests/golden/boot_frontier.txt`.
6. **Run both presets** (Global Constraints). Everything must pass.
7. **Record and commit.** Add a row to the trap-loop record. Then:
   ```bash
   cd "/c/Users/jaylo/JSRF Decompilation"
   git add <the files you changed by name> tests/golden/boot_frontier.txt docs/superpowers/notes/2026-10-01-m2-trap-loop.md
   git -c user.email="jaylon@kobo.io" commit -m "Trap loop <n>: implement <function>

   <one line of Ghidra evidence>
   New frontier: <TRAP line>

   Co-Authored-By: <model> <noreply@anthropic.com>"
   ```

**Iteration cap:** after 25 iterations without reaching `Direct3D_CreateDevice`, stop and report the record (spec §8).

What the likely candidates mean (from the XDK; still check each in Ghidra before relying on it):

| Function | Expected semantics |
|---|---|
| `DbgPrint` (cdecl, varargs) | Format with `vsnprintf` and log it at Info. Return `STATUS_SUCCESS`. Register through the varargs `implementation_entry` overload. |
| `XeLoadSection(Section)` / `XeUnloadSection(Section)` | `Section` is an `XBE_SECTION_HEADER*` (the header lives at `0x10000+`, Task 3). M1's `map_sections` already maps every section, so loading only increments the header's section reference count and unloading decrements it. Return `STATUS_SUCCESS`. Check the reference-count field offset in Ghidra against the XBE section header layout (`host/xbe/xbe.cpp`). |
| `NtFsControlFile` / `IoDismountVolumeByName` | `XMountUtilityDrive` formats a cache partition (spec M2 §4.5). Treat "format" as emptying the partition's folder; dismount is a no-op that returns success. |
| `NtDeviceIoControlFile` | Disk geometry and partition info for cache partitions, with values matching the 64 MB `Namespace` device. Other codes: M2-D7. |
| `KeBugCheck(Code)` | A fatal guest error: log `KeBugCheck 0x%08X` at Error and raise a crash (`std::abort()`), so the crash filter writes a dump. |

- [ ] **Step 3: Finish — the frontier is `Direct3D_CreateDevice`**

With the final golden line in place, extend `tests/integration/test_boot.cpp`'s frontier test so it also checks spec M2 §1 exit criteria 2 and 3. Inside the 5-run loop, after `CHECK(line == expected);`, add:

```cpp
        // Exit criterion 2: at least one file under D:\Media was opened and read. The first successful read of
        // each file object logs its device path (spec M2 §4.5).
        std::string lower = text;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        CHECK(lower.find("ntreadfile \"\\device\\cdrom0\\media\\") != std::string::npos);
        // Exit criterion 3: exactly one trap, the frontier, and no crash (CRASH is checked above).
        CHECK(text.find("TRAP ") == text.rfind("TRAP "));
```
Add `#include <algorithm>` and `#include <cctype>` to the file.

Run both presets, then update the record with a final row ("frontier reached"), and commit:

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add tests/integration/test_boot.cpp tests/golden/boot_frontier.txt docs/superpowers/notes/2026-10-01-m2-trap-loop.md
git -c user.email="jaylon@kobo.io" commit -m "Reach the M2 frontier: TRAP xdk Direct3D_CreateDevice

The integration test now also requires a successful read under D:\\Media and
exactly one trap (spec M2 §1 exit criteria 1-3).

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---


## Task 13: Documentation

Spec: M2 §8 item 13, §1 exit criterion 5, AGENTS.md rule 6. The umbrella-spec amendments to D4 and §7.3 were already made with the M2 spec (commit `900c3ef`). This task checks they still match what was built.

**Files:**
- Modify: `README.md`, `AGENTS.md`, `docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md`, `docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md` (only if the D4 / §7.3 text no longer matches)

**Interfaces:**
- Consumes: the final state after Task 12.
- Produces: documentation only.

- [ ] **Step 1: README**

1. Replace the Status paragraph with:
```
**Status: milestone M2.** The host runs the game's original startup code — native XAPI on our own Xbox kernel, with real threads, files and memory — up to its first Direct3D call, where it stops with a trap. Nothing is drawn yet: Direct3D is milestone M3. The roadmap is in the [architecture spec](docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md) (§11, milestones).
```
2. Running section, the `--data` and `--userdata` rows: make sure they say what M2 does with them:
   - `--data`: `Folder with the game's files, mapped read-only to the Xbox D: drive`;
   - `--userdata`: `Writable Xbox drives: hdd\ is the hard disk's partition 1 (saves), cache\3 to cache\5 are the cache partitions. Created on first use.`
3. Replace the "What you'll see" text with what a run prints now:
```
**What you'll see.** The log shows:
- the XBE being identified;
- the patch counts line, for example `patched 24 fs: sites; XDK: 6 registered, 181 trapped, 66 native; kernel: <K> implemented, <U> trapped`. *Registered*: XDK functions replaced by our code. *Trapped*: functions that stop the game with a trap until they are implemented. *Native*: original XAPI functions that run unmodified. *Kernel ... implemented*: kernel functions and variables we provide;
- `IoCreateSymbolicLink "\??\D:" -> "\Device\CdRom0"` (XAPI mapping the D: drive), then one line per file the game opens, with its Xbox path, the host path and the status;
- for each file, its first read: `NtReadFile "\Device\CdRom0\..."`;
- this line, after which the process exits with code `0x7A`:

    <the final line of tests/golden/boot_frontier.txt>

Each trap line names the missing function and where the game called it from.
```
   Fill in `<K>`, `<U>` and the trap line from a real run. Keep the existing sentence about the `CRASH` block and `jsrf-crash.dmp` after it.
4. Exit codes table: add a note under it: `When the guest itself asks to reboot, return to the dashboard or shut down (HalReturnToFirmware / HalInitiateShutdown), jsrf.exe logs "guest stopped: ..." and exits with 0.`
5. Tests table:
   - add `header_overwrite`: `A process linked like jsrf.exe copies an XBE header over its own PE header and checks that SEH, minidumps, TLS and module queries still work (spec M2-D3)`;
   - update `integration`: `Needs -Xbe for the boot checks: boots the real XBE five times and checks the frontier trap in tests/golden/boot_frontier.txt, that a file under D:\Media was read, and that nothing crashed; the refusal test; and (no game needed) that a crash on a guest thread produces a CRASH block`.
6. Repository layout table, `libs/` row: `Platform-agnostic libraries: xplat (platform layer over SDL3), xkrnl (the Xbox kernel), xapi (XAPI replacements: the input and memory-unit stubs)`.

- [ ] **Step 2: AGENTS.md**

1. Repository layout block, `libs/` line: `libs/        platform-agnostic libraries (C++17): xplat (platform layer), xkrnl (kernel), xapi (XPP stubs); later xd3d8, rhi, xdsound, xgraphics`.
2. Replace the last bullet of "Working with Ghidra" (the native-root rule) with:
```
- Redirect decisions can be forced through `symbols/redirect_overrides.csv`. `redirect=yes` means "may be redirected" (spec M2-D2). What the host does with a `redirect=yes` function: registered replacement → JMP to it; XAPILIB outside the XPP section → runs natively; XPP, D3D8, DSOUND, XGRAPHC → trap. **Native-root rule:** the XBE entry (`0x00148023`) and the thread start routine (`0x00147FB4`) run natively, so every XDK function they reference must be `redirect=yes`.
```
3. Add a section after "Working with Ghidra":
```
## Implementing a kernel function or an XDK replacement

The workflow of the M2 trap loop (plan `docs/superpowers/plans/2026-10-01-m2-kernel-xapi-boot.md`, Task 12):

1. Run `jsrf.exe` and read the `TRAP` line.
2. In Ghidra, check the function's callers: arguments pushed, the callee's `RET n` or register use, which structure fields are read. Write that evidence as a comment above the declaration.
3. Kernel function: write a failing test in `tests/xkrnl/` using Xbox-layout structures (`libs/xkrnl/include/xkrnl/xbox_types.h`, every structure with `static_assert`s), implement it in its family file under `libs/xkrnl/src/`, declare it in `functions.h` with `XBOXAPI` / `XFASTCALL` / `XCDECL`, and add an `implementation_entry` row in `implementations.cpp` (the registry checks the convention against `exports.cpp`).
4. XDK replacement (XPP stubs, later D3D/DSOUND): set the calling convention on the function in Ghidra and re-export, so `xdk.csv`'s `callconv` column matches the registry entry; the host refuses to patch a registered function whose `xdk.csv` convention differs.
5. Unsupported flags or information classes inside an implemented function return `STATUS_NOT_IMPLEMENTED` and call `detail::warn_once` (spec M2-D7).
6. Run the boot five times, update `tests/golden/boot_frontier.txt`, run both presets, commit.

Kernel rules that are easy to break:
- Lock order: the dispatch lock (raising to DISPATCH_LEVEL), then the timer-queue lock, then the dispatcher lock. Never call guest code while holding the dispatcher lock. Never take the dispatcher lock recursively.
- Everything the guest can hold a pointer to comes from the low pool or `xplat_vm_reserve(..., below_2gb = 1)`: below `0x80000000`.
- `xkrnl` and `xapi` never include `<windows.h>` (only `libs/xkrnl/src/x86/`), and the kernel's constant headers (`status.h`, `mm_constants.h`, `io_constants.h`) must never meet it: it defines the same names as macros.
```
4. Verified binary facts table: add rows
```
| XAPI thread startup | `0x00147EBB` (`xapi__FUN_00147EBB`), SystemRoutine of every CreateThread |
| TLS area | `align16(raw + zero fill) + 4` bytes = `0x14`; StackBase = TlsData + size |
| XBE header | copied to `0x00010000` over jsrf.exe's PE header (spec M2-D3) |
```

- [ ] **Step 3: Specs**

- M2 spec header: change `- **Status:** Draft for review` to `- **Status:** Implemented (plan docs/superpowers/plans/2026-10-01-m2-kernel-xapi-boot.md; trap loop record in docs/superpowers/notes/2026-10-01-m2-trap-loop.md)`.
- Read the umbrella spec's D4 row and §7.3 against what was built. If anything no longer matches (for example the list of replaced XAPI functions), correct it and say so in the commit message.

- [ ] **Step 4: Check every exit criterion, then commit**

Go through spec M2 §1 one by one and note the evidence in the commit message:
1. **Frontier:** the integration test passes 5 runs on the `Direct3D_CreateDevice` golden.
2. **Disc reads:** the integration test's `NtReadFile "\Device\CdRom0\Media\` check.
3. **No crash, no unexpected trap:** the integration test.
4. **Unit tests:** every row of `implementations.cpp` has a test. To check, `grep` each function name in `tests/xkrnl/`. List any without one and add the missing tests before committing.
5. **Builds and docs:** both presets build warning-free and pass; README and AGENTS.md are updated.

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add README.md AGENTS.md docs/superpowers/specs
git -c user.email="jaylon@kobo.io" commit -m "Document M2: README run output and drives, AGENTS.md kernel workflow, spec status

Exit criteria (spec M2 §1): <evidence for 1-5>

Co-Authored-By: <model> <noreply@anthropic.com>"
```

---

## Self-review notes (for the executor)

- **Spec coverage.** Each item of spec M2 §8 maps to the task with the same number. Spec §3.1 is Task 2; §3.2 is Task 3; §3.3 and §3.4 are Task 4. §4.1 and §4.2 are Tasks 5 and 9; §4.3 is Task 6; §4.4 is Tasks 2 and 7; §4.5 is Task 8; §4.6 is Tasks 9 and 10. §5 is Task 11, §6 is Task 1, §7 is spread over the tasks' tests plus Task 12 Step 3. Where the plan narrows the spec, the ruling table at the top says so, and the task edits the spec.
- **Names used across tasks:**
  - `detail::state()`, `detail::current_thread()`, `detail::warn_once()`, `detail::implementation_entry()`;
  - `Kernel::{make_current, start_entry_thread, wait_for_exit, data_export, start_services}`;
  - `patch::{Registry, plan_xdk, patched_functions, apply_xdk_plan}`;
  - `loader::{DataExportStorage, KernelThunkCounts, install_xbe_header}`.
  A later task that seems to need a different name is wrong: use these.
- **Frontier lines** after Task 5 are only known from running the game. Every task that can move the frontier ends by running the boot five times and recording the line.
