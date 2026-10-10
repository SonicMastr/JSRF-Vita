# M14 Native Runtime Implementation Plan

> **For agentic workers:** the main session runs this plan inline (AGENTS "How work is organised"). Task 7 runs as three parallel `sdd-implementer` batches in git worktrees (spec M12-D10), one per library, which the main session merges and verifies. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Run the recompiled game without the XBE's x86 code: the libraries reach guest memory through `xmem` at any base (M14a), and a native host runs the translation on x64 Windows and Linux and matches the hybrid host frame for frame (M14b).

**Architecture:** One guest block laid out alike on every host (the image at its addresses, the arena at 0x02000000). Exports take and return guest addresses, so one adapter template calls any of them from translated code. Guest-visible allocations have host-independent sizes, and host state lives in host tables.

**Spec:** `docs/superpowers/specs/2026-10-07-m14-native-runtime-design.md`. The facts are in `docs/superpowers/notes/2026-10-07-m14-pointer-inventory.md`.

## Global constraints

- AGENTS' rules hold:
  - test first;
  - warning-free on both presets and in the portable check;
  - README current;
  - nothing generated from the XBE committed.
- The hybrid host's behaviour does not change. At base 0 every conversion is the identity, and the full real-game suite passes on both presets before each PR.
- Every export keeps its x86 ABI (spec M14-D3):
  - a pointer parameter on the stack is `xmem::GuestPtr<T>`;
  - a register parameter is `xmem::GuestAddr`;
  - a pointer result is `GuestAddr`.
  An MSVC x86 probe (2026-10-07) showed that `GuestPtr<T>` by value is a 4-byte stack argument (`_f@8`, `ret 8`).
- A guest-visible allocation's size never depends on `sizeof` of a host object (M14-D4).
- No library calls guest code except through `xkrnl::call_guest` (M14-D6).
- Run the portable check after any change to `xmem` or `game`.

---

## M14a: the libraries at a base

### Task 1: The low arena (M14-D1)

- [x] Probe: `--check-layout` at 0x02000000 failed. The loader's stack, heap and NLS mappings occupy 0x01F10000-0x0395B000 at `main()`. Ruling: the arena and the kernel-state slot become `jsrf.exe`'s `.arena` image section (spec M14-D1, amended).
- [x] Test first:
  - `tests/host/test_guest_arena.cpp`: the constants (the arena at 0x02000000, 128 MB; the slot at 0x0A000000), `image_block_covers`, and the reservations with and without an image block;
  - `tests/xkrnl/test_arena.cpp`: `ArenaBacking::Committed` (fresh pages read as zero, decommitted pages are no-access).
- [x] `host/reserve.asm`: the `.arena` section (uninitialized, 0x09E70000 bytes; `/SECTION:.arena,ERW`).
- [x] `host/guest_arena.h/.cpp`: the image block and the refusal messages.
- [x] `xkrnl`: `GuestArenaRange::committed`, the arena's committed backing, and the state slot used in place.
- [x] `--check-layout`: the section covers the arena and the slot, and its size matches.
- [x] The arena probe and its `arena_fixed_base` test are removed (the image replaces the run-time reservation it checked).
- [x] Kernel: the low pool stays at the arena's start (32 MB), with 96 MB above it.
- [x] Docs: README (exit code 1's "no 512 MB below 2 GB"), AGENTS (the kernel rules' arena line), and the M4b spec's D2 amended to point at M14-D1.
- [x] Run the lockstep and recomp integration tests on release. Commit.

### Task 2: Guest memory for the libraries and their tests

- [x] `xkrnl`, `xd3d8`, `xdsound` and `xapi` link `xmem`.
- [x] `tests/support/guest_block.h`: a fixture that reserves one region (16 MB of test scratch, then the test kernel's 96 MB arena), sets `xmem`'s base so the arena starts at guest 0x02000000, and puts the base back when it ends. It also offers `make<T>()` / `bytes(n)`: zeroed, aligned guest memory from the scratch, with the guest address of each.
- [x] `tests/xkrnl/kernel_fixture.h` builds its kernel on that arena.
- [x] Unit tests of the fixture on both presets: guest addresses round-trip through `xmem::host`/`xmem::guest`, and on x64 `xmem::guest` of a host stack address aborts (a death test is not available; check `guest_fits` instead).
- [x] Commit.

### Task 3: `xkrnl`'s types and exports (M14-D2, D3)

- [x] `xbox_types.h`:
  - `HANDLE`, `PVOID`, `SIZE_T` and `ULONG_PTR` become 32-bit;
  - every pointer field becomes `GuestPtr<T>` or `GuestAddr`;
  - the routine types become `GuestAddr`;
  - the `static_assert`s hold unconditionally (remove `XKRNL_XBOX_LAYOUT`).
  `kpcr.h`'s `put32` writes guest addresses.
- [x] `functions.h`: every export's signature by M14-D3. `implementations.cpp`'s convention check is unchanged.
- [x] The arena hands out guest addresses: `GuestArena`'s maps are keyed by guest address, and its blocks convert with `xmem::host` at the edge.
- [x] Each family file converts at its edges (the inventory §2 and §3 list every site): `mm.cpp` (`in_guest_range` on guest addresses), `ob.cpp`, `ps_thread.cpp`, `thread_context.cpp`, `ke_dispatcher.cpp` (the HANDLE array is 4-byte), `ke_timer_dpc.cpp`, `rtl*.cpp`, `io_*.cpp`, `ex_*.cpp`, `hal.cpp`, `xc_sha1.cpp`, `av.cpp`, `xe_section.cpp`, `data_exports.cpp`.
- [x] Tests: `tests/xkrnl/*` put every guest structure in guest memory through the fixture (Task 2) and pass guest addresses. `test_types.cpp` checks the layouts on every host.
- [x] Both presets' unit tests, then the release integration tests. Commit per family where the tree stays green, or as one commit.

### Task 4: Split host objects from guest records (M14-D4)

- [x] A thread's context: the KTHREAD and KPCR records and the TLS area stay in the pool at fixed Xbox sizes. `ThreadContext` (host state: the wait, the APC queue, the condition variable) moves to a host table keyed by the KTHREAD's guest address.
- [x] File and link objects: the object body in the pool is a fixed record (its OBJECT_HEADER and a 4-byte id). The host state (`std::string`, the stream) is in a host table keyed by the body's address.
- [x] Test: every pool allocation's size is the same constant on x86 and x64. A test records the pool's allocation sizes through a boot-like sequence: create a thread, open a file, create an event.
- [x] Commit.

### Task 5: Host routines and the guest-call hook (M14-D5, D6)

- [x] `xkrnl::host_routine(HostRoutine fn) -> 0xFFFF0000 + n`, where `HostRoutine` is `uint32_t (*)(const uint32_t* args, uint32_t count)`. Every place the kernel calls a routine (the entry point, thread start and system routines, DPCs, APCs, I/O completions) goes through one `call_routine(GuestAddr fn, args, count)`: an id calls its host function, and anything else calls `call_guest`. Tests pass host routines through ids.
- [x] `call_guest(GuestAddr fn, const uint32_t* args, uint32_t count)` and `call_guest_regs`: a hook (`set_guest_caller`). The x86 build installs the stack switch at kernel creation. Elsewhere the default stops with a message until a host installs one (M14b).
- [x] Tests:
  - a host DPC fires through its id;
  - a guest DPC goes through the hook;
  - the hook sees the guest address and the arguments.
- [x] Commit.

### Task 6: Verify `xkrnl` at a base

- [x] `win-x64-debug`: `tests/xkrnl` builds and passes. Every structure sits in guest memory, and the base is above 4 GB.
- [x] `win-x86-debug` and `win-x86-release`: the whole unit suite, plus `integration`, `integration_lockstep` and `integration_recomp`.
- [x] Commit any fixes.

### Task 7: `xd3d8`, `xdsound`, `xapi` at a base (three parallel batches)

Each batch gets a brief with its inventory sections and the kernel's new API (Tasks 3-5), and works in its own worktree. It covers:
- **xd3d8:**
  - `guest_ptr.h` becomes `xmem`;
  - the `T**`, `BYTE**` and `void**` out-parameters become `GuestAddr` slots;
  - shader records are split (M14-D4);
  - the device token is a pool record;
  - the vblank source's KTIMER, KDPC (a host DPC id) and D3DVBLANKDATA live in the pool (M14-D5);
  - tests run through the fixture.
- **xdsound:**
  - `DSBUFFERDESC` holds 32-bit addresses;
  - the DirectSound and Buffer objects are split (fixed guest records, with host state in tables);
  - the Lock pointers are `GuestAddr` slots;
  - the mix clock's KTIMER and KDPC live in the pool;
  - the mixer reads voice data through `xmem::host`;
  - tests run through the fixture.
- **xapi:**
  - the XInputOpen handle is a fixed pool record;
  - the device-type comparison uses guest addresses;
  - the out-parameters become `GuestPtr`;
  - the `< 0x80000000` assertion is replaced;
  - tests run through the fixture.

Each batch also:
- updates its replacement table's signatures by M14-D3;
- runs its library's tests on both presets.

The main session merges the three batches, then runs every library's tests on both presets and the release integration suite.

### Task 8: M14a integration, review, PR

- [x] Full suite on both presets, the portable check, and README and AGENTS (the export signature rule, the fixture, the pool rule).
- [x] The final review (`sdd-reviewer`, opus, highest effort), one round of fixes, the PR, then merge.

---

## M14b: the native host

### Task 9: The adapter template (M14-D7)

- [x] `libs/xkrnl/include/xkrnl/adapter.h`: `xkrnl::adapter<auto Fn, CallConv C>()`, a `void(GuestFrame&)` (in xkrnl, since the libraries' rows instantiate it; spec M14-D7 amended).
  - Parameters are read as dwords: `GuestPtr<T>`, integers and enums take one, a 64-bit value takes two. A float parameter is read from the stack as its bits.
  - Results: `void`; a 32-bit result in EAX; `int64_t`/`uint64_t` in EDX:EAX; `float`/`double` in `st0` with `returns_float`.
  - Stdcall pops its arguments; cdecl leaves them; fastcall reads ECX and EDX first.
- [x] Tests: adapters of hand-written functions with every parameter and result shape, run on a `Cpu` and a guest stack.
- [x] Registration rows instantiate their adapter. A table test checks that every kernel, D3D8, DSOUND and XAPI row has one.
- [x] Commit.

### Task 10: `host_common/`

- [x] Move the CLI core, the render loop, the frame stats, input sources, lockstep hashing/logging/dumps, the XBE parser and the section mapper into `host_common/`. `host/` keeps patching, traps, the fake KPCR's x86 parts, A/B, and the hybrid boot.
- [x] Both presets build; the full unit suite passes. Commit.

### Task 11: The native guest call and threads (M14-D6, D8)

- [x] `game/native/` (or `host_native/runtime/`):
  - a `Cpu` per guest thread;
  - the native `call_guest` hook: push the arguments and a sentinel return address on the thread's guest stack, then run `call_indirect`, which returns when the sentinel is reached;
  - thread start on an arena stack block in every mode;
  - the TIB record.
- [x] Tests on x64: a translated fixture function called through the hook with arguments, plus a guest thread created by `PsCreateSystemThreadEx` running a fixture routine.
- [x] Commit.

### Task 12: `jsrf-native` on x64 Windows (M14-D9)

- [x] `host_native/`: reserve the block, set the base, map the XBE's sections, create the kernel with the block's arena, install the adapters as `call_external` (a map from the thunk table's and the replacements' addresses), and run the entry point.
- [x] Run to the title in deterministic mode with `none.txt`: no stop, frames presented. Then run `new_game.txt` for 60 s. (2026-10-07, x64 debug, `--renderer null`: both 60 virtual seconds, 3597 frames, exit 0; `new_game.txt` reaches the garage. A paced run with SDL GPU draws the logos, the title and the city at 59.94 fps. The first runs stopped at code Ghidra never disassembled, which the translator now finds: spec M14-D12.)
- [x] Commit.

### Task 13: Linux (WSL)

- [x] `jsrf-native` builds with GCC and Clang (null renderer and audio), and runs `new_game.txt` deterministically for 60 s. (WSL, 2026-10-07: both compilers, warnings as errors, 1166/1166 unit tests; both runs match the hybrid host's log on all 3,597 frames.)
- [x] `portable_check.sh` builds `jsrf-native`'s core and compiles it for ARMv7. (Ruling: the core needs `xkrnl`, which needs `xplat` and SDL, so it compiles in the Vita build, `scripts/vita_build.sh`, with the translation, rather than in the portable check, which stays the platform-free libraries.)
- [x] Commit.

### Task 14: The cross-host compare (M14-D10)

- [x] The hash log header separates the host build from what makes runs comparable. `--hash-compare` across hosts checks the XBE, the zcache and the script. (Header version 3 names the host; the script is not in the header, spec D10 as amended.)
- [x] `jsrf-native` (x64 Windows) and the hybrid host's `--recompiled all` run of `new_game.txt` match for 60 virtual seconds, with the replacements off on both. An integration test does this run. (`integration_native`, 3,597 frames, after the hosts' stack residue and MXCSR were made the same.)
- [x] Commit.

### Task 15: Overrides by address (M14-D11)

- [x] `game/overrides/<area>.inc` X-macro lists generated once from today's row tables (a script, run once, not kept), then the hybrid row tables expand them. (315 rows in 15 lists; the planted row stays in the hybrid table.)
- [x] The native build lists each override's adapter in the dispatch table in place of the translation. (Through the slots' bridges, D11 as amended; `--replacements` chooses on both hosts.)
- [x] `jsrf-native` with the overrides on matches the hybrid host with its replacements on. (`integration_native`, both pairings, 3,597 frames each.)
- [x] Commit.

### Task 16: M14b integration, review, PR

- [ ] Full suite on both presets, the Linux run, the portable check, and the docs (README's native host section, AGENTS' layout and rules).
- [ ] The final review, the fixes, the PR, then merge.
