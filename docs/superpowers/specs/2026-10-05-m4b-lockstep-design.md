# M4b: Lockstep replay — Design

- **Date:** 2026-10-05
- **Status:** Draft, decisions taken by the controller under the user's standing instruction to finish the project autonomously (recorded here, as every milestone's are).
- **Parent spec:** `docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md` (umbrella), milestone M4 "Input, saves, replay" (§11) and the lockstep row of §10. M4 was split by M4-D1 (`2026-10-05-m4a-input-design.md`); this spec splits the remainder once more (M4b-D1):
  - **M4b** (this spec): deterministic runs and lockstep replay with per-frame state hashes;
  - **M4c** (a later spec): the save round trip (survey §6), which needs a script that reaches the first save prompt and benefits from M4b's determinism (the save bytes are scrambled with RNG1 keys, so they are only byte-comparable under lockstep).
- **Starting point:** M4a is merged. Input comes live or from a poll-keyed script (`--input-script`), can be recorded (`--record`) and replayed at the input level; `tests/integration/inputs/new_game.txt` enters the GG's Garage.
- **Evidence:** the M4 survey `docs/superpowers/notes/2026-10-05-m4-survey.md` ("M4 survey §n") and the M4b survey `docs/superpowers/notes/2026-10-05-m4b-survey.md` ("survey §n"; static research, Ghidra read-only plus code reading).

---

## 1. Goal and exit criteria

**Goal:** a run can be made deterministic: given the same XBE, data, warm `Z:` cache and input, every run executes the guest identically, so the game-logic state after every frame is the same. A per-frame hash log of that state is the reference that later replacement runs (M7) are compared against.

**Exit criteria** (all must hold):
1. **Pristine runs agree.** Three `jsrf.exe --deterministic --unpaced --hidden-window --input-script tests/integration/inputs/new_game.txt --hash-log H<i>` runs, from the same warm `--userdata`, write identical hash logs for every presented frame from the first to frame 4000 (boot, logos, warning, title load, the menus, and garage gameplay; the title-load span where two of four non-deterministic pairs diverged, M4 survey §4.4, is inside it). The runs reach the M4a stage-entered marker, with no `TRAP` and no `CRASH`.
2. **A recording replays identically.** A deterministic run with `--record R` and a deterministic run with `--input-script R` write identical hash logs to frame 4000.
3. **Divergence is reported, exactly.** `--hash-compare H` stops the run at the first frame whose hash differs from `H`, logs `lockstep: diverged at frame <n> (tick <t>) in <region>` and exits with code 3. Because both runs are deterministic, re-running each with `--dump-frame <n> --dump-dir <folder>` writes that frame's hashed regions, and `tools/lockstep_diff.py` names the first differing dword's address and both values. An integration test plants a one-dword change with the developer option `--poke` at a known frame and checks the reported frame, region and address.
4. **Normal mode is unchanged.** Without `--deterministic`, every M3b and M4a integration test still passes (title path, pacing, probes, new game, record/replay). The guest arena (M4b-D2) is on in both modes.
5. **Deterministic play is watchable.** `--deterministic` without `--unpaced` paces virtual time to host time: the M3b title pacing check (presented frames per second over the title) holds in a deterministic paced run on an idle machine.
6. **Unit tests** cover the arena allocator and its `NtQueryVirtualMemory`/`NtFreeVirtualMemory` answers, the virtual clock, the run token (ordering, wake-ups, timeouts, priorities, self-suspend, thread exit), the CRI glue replacements' byte checks, the hasher, the hash-log writer and comparer, and `tools/lockstep_diff.py` (a Python unittest, like `validate_symbols.py`).
7. **Builds and docs.** All presets warning-free, all tests pass; `README.md` documents `--deterministic`, `--unpaced`, `--hash-log`, `--hash-compare`, the developer options, the new exit codes (3 diverged, 4 lockstep hang or deadlock) and the warm-cache requirement.

**Out of scope:** the save round trip (M4c); auto-bisection and `replacements.toml` (M7); deterministic audio output (M6: DSOUND stays silent-but-time-accurate, its cursors follow the virtual clock); a deterministic first-run `Z:` copy (it is deterministic but slow; recordings require a warm cache, M4b-D9); moving guest thread stacks into the arena (M4b-R2).

## 2. Decisions

| # | Decision | Rationale |
|---|---|---|
| M4b-D1 | **Split the save round trip out into M4c.** | The save prompt's position in the game is unknown statically (survey §6) and needs exploration runs plus a long script; lockstep is a self-contained body of kernel work. Same pattern as M3a/M3b and M4a/M4b. |
| M4b-D2 | **A fixed guest arena, always on.** At the very start of `main()`, before logging, SDL and the GPU driver, the host reserves 512 MB at `0x10000000` (`0x10000000`–`0x30000000`). Every address `xkrnl` hands the guest (NtAllocateVirtualMemory, MmAllocateContiguousMemory[Ex], MmAllocateSystemMemory, and the 32 MB low pool at a fixed offset) comes from it, through an address-ordered first-fit allocator: 64 KB alignment for NtAllocateVirtualMemory reservations (the Xbox granularity), page alignment for Mm* memory. `NtQueryVirtualMemory`, `NtFreeVirtualMemory`, `MmQueryAllocationSize` and the reservation-size lookups answer from the arena's own bookkeeping, not from `VirtualQuery`. If the fixed reservation fails, the host takes any free 512 MB below 2 GB and logs `arena: fixed base unavailable, lockstep disabled`; `--deterministic` then refuses to start (exit code 1, README's "refused to start"). | Today next-fit `xplat_vm_reserve` places guest memory among the driver's allocations, so the heap base moves by multiples of 0x10000 between runs (M4 survey §4.4; survey §1.1). The game was built for 64 MB, so 512 MB gives ample room through M8 (survey §1.2; Task 1 measures the high-water mark). Always on, so normal and deterministic runs lay memory out the same way and normal mode tests the arena every run. Details (amendment A7): `MmAllocateContiguousMemoryEx` honours its `Alignment` argument up to 64 KB (page alignment when smaller; the refusal above 64 KB stays); an explicit-base `NtAllocateVirtualMemory(MEM_RESERVE)` must name free arena space, otherwise `STATUS_CONFLICTING_ADDRESSES` (the game makes no such call on the boot-to-garage path, survey §8.1); addresses outside the arena (the mapped XBE image) keep answering `NtQueryVirtualMemory`, `NtProtectVirtualMemory` and `MmQueryAddressProtect` from the OS. A kernel created without a host-given range (the unit tests) reserves its own 96 MB anywhere below 2 GB. |
| M4b-D3 | **Deterministic mode is opt-in: `--deterministic`.** It turns on the virtual clock (D4), the run token (D5) and the glue replacements (D6: the CRI sites and the non-CRI vblank-counter read 0x15FA10). `--unpaced` (only with `--deterministic`) lets virtual time run as fast as the host can compute it. In deterministic mode `--run-for` and the frame probes count virtual time and presented frames. | The run token serialises guest threads, which costs throughput; normal play keeps today's behaviour until deterministic mode has proved itself. Unpaced deterministic runs make integration tests faster than real time. |
| M4b-D4 | **One virtual clock in `xkrnl` feeds every time source the guest can read** (survey §2, T1–T11): interrupt time, `KeQueryInterruptTime`, the replaced QueryPerformanceCounter (`xapi`, same 733,333,333 Hz scale), `KeTickCount` (written when the clock moves; no 1 ms thread), `KeQuerySystemTime` (a fixed epoch, 2001-11-15 00:00 UTC, plus interrupt time), dispatcher wait deadlines, KTIMER/DPC expiry, and `KeStallExecutionProcessor` (advances the clock by the stall). The vblank source and the DSOUND cursors already derive from these and need no change. The clock moves only (a) when no guest thread is runnable, to the earliest pending deadline (a discrete-event model), and (b) by a fixed 1 µs on every QPC or interrupt-time read. File times report the epoch in deterministic mode, for every file the kernel reports (D: and the partitions; survey T11, amendment A3). | Survey §2 lists every entry point of host time. Advancing only when every thread is blocked makes each frame exactly one field (the game thread waits for vblank in Swap). The 1 µs read step lets CRI's QPC-bounded spins (0x1415E5, 0x141640; survey §2) end, and is deterministic because only one guest thread runs at a time (D5). |
| M4b-D5 | **A run token serialises guest threads, like the Xbox's one CPU.** A guest thread runs guest code only while it holds the token. The token changes hands only inside the kernel: when the holder blocks (a dispatcher wait or sleep, self-suspend, the start gate), exits, or readies a thread of strictly higher Xbox priority (the holder then yields to it, as the NT scheduler preempts). The next holder is the ready thread with the highest priority, ties broken by the order in which threads became ready, then by kernel thread id. A woken waiter re-checks its wait only once it holds the token. Expired timers and their DPCs run on the thread that advances the clock, while it holds the token, at DISPATCH_LEVEL. The host timer/DPC thread is not started in deterministic mode. Host-only threads (the render loop, vertex workers) never take the token. | The CRI threads progress on host scheduling today, and the sound manager observes their stream state once per tick (survey §4.2, hypothesis 1: the likely cause of the title-load RNG divergence). Serialising at kernel blocking points makes CRI's progress a function of the tick, and makes the order of pool allocations and kernel object creation deterministic (survey §1.3). |
| M4b-D6 | **Two pieces of CRI glue and the main loop's vblank-counter read are replaced in deterministic mode only**, through a minimal game-code replacement table in the host (address, expected leading bytes from `symbols/`, replacement; the M7 mechanism of umbrella §6.4 later absorbs it): the lock hooks at 0x13B0A0/0x13B0E0 stop resuming the idle-counter thread 0x13B180 (it spins forever without a kernel call, `while(![0x25EFC0]) ++[0x25EFA8]`, and would hold the token forever; 0x25EFA8 is read only by that loop, xrefs 0x13B190/0x13B196), and the handshake wait at 0x13B110 (spins up to 200 M iterations on `[0x25EFA4]`) blocks in the kernel until the server thread clears the flag instead of spinning with the token held, and the vblank-counter read 0x15FA10, whose only caller 0x13A80 spins on it in pacing mode game+0x94 == 1: in deterministic mode the replacement waits for the next field in the kernel when it is called again with the virtual clock unchanged (the caller is spinning), and otherwise returns the counter at once (pre-flight P2; survey §9.1). Task 2 verifies each site in Ghidra (read-only: decompile, xrefs, memory reads) and cites it in the code. | A spin with no kernel call cannot be serialised by a token that passes only in the kernel (survey §7.3); the vblank-counter spin is one on a value only a DPC changes, and under the token the DPC runs only when the clock moves. These are the only such spins found between guest threads; a watchdog (D10) catches others. |
| M4b-D7 | **I/O keeps completing synchronously, now as a tested invariant.** No I/O path returns `STATUS_PENDING`, and APCs are queued to the issuing thread. | Already true (survey §3: `io_file.cpp` `complete_io`); the game's loader finishes on its first poll. Deferring completion to a tick would add a queue for no gain. |
| M4b-D8 | **The per-frame hash** is taken in the `Swap`/`Present` replacement on the game thread, after the game's logic and draw for that frame. Regions, each hashed separately: `game_globals` = 0x1EB760–0x25B760 (game `.data`/`.bss` below the CRI/D3D/DSOUND globals) minus the byte range [0x251D40, 0x251D44) (debug object count); an excluded range is hashed as zero bytes (survey §9.4); `game_object` = the 0x8840 bytes at `*(0x22FCE0)` minus the byte ranges [+0x7C, +0x88) and [+0x87B8, +0x87C8) (the profiling words the debug overlay prints; both ranges also apply to `heap`, which holds the object); `heap` = every committed page of every NtAllocateVirtualMemory reservation, in address order. Never hashed: the low pool (it holds host pointers), Mm* memory (D3D and DSOUND resources), stacks, and the CRI/D3D/DSOUND globals above 0x25B760. Each log line is `frame <n> tick <game tick> <region>=<64-bit hash> ...`, the game tick being `*(*(0x22FCE0) + 0x87E0)`. Once criterion 1 holds, Task 7 tries widening `game_globals` to 0x1EB760–0x27E074 and keeps the widening if the three runs still agree. | M4 survey §4.4–§4.5: below 0x25B760 every non-pointer dword matched at tick 6000; the profiling words and 0x251D40 differ by design. The heap must be included because the game object and task objects live there, and the arena makes its addresses stable. Hashing by region lets a mismatch name its region without storing memory. |
| M4b-D9 | **Recordings and hash logs carry a header**: `# jsrf-lockstep 1`, the XBE's SHA-1, the arena base, `deterministic`/`normal`, the epoch, and the warm-cache state (whether `Z:` held a complete cache at boot, from the cache partition's flag file). `--hash-compare` refuses a reference whose header differs, naming the field. A run with a cold cache in deterministic mode logs `lockstep: cold Z: cache, this run is not comparable` once. | The first-run D:→Z: copy is slow and QPC-checked (M4 survey §6, item 5); comparing a cold run against a warm one is a mistake the tool should catch, not the user. |
| M4b-D10 | **A token watchdog**: in deterministic mode a host thread checks that the token changes hands at least once every 10 s of host time; otherwise it logs `lockstep: token held by thread <id> for 10 s at EIP <addr> [<symbol>]` (the holder's EIP from `GetThreadContext` after a suspend, then resumed) and exits with code 4. | Any other kernel-free cross-thread spin would hang the run silently; the watchdog names it (M4b-R1). |
| M4b-D11 | **Developer options `--poke <addr>=<dword>@<frame>`** (writes one guest dword just before that frame's hash) **and `--dump-frame <n> --dump-dir <folder>`** (writes the hashed regions of frame `n` as `<region>.bin` files plus an address map; they contain game memory, so the folder must be outside the repository, AGENTS rule 3). Documented in README's developer section. | Criterion 3 needs a planted, exactly known divergence. A two-pass dump keeps the hash log small (one line per frame) yet still finds the exact dword, which only deterministic runs make possible. M7's planted bad replacement becomes the end-to-end check later. |

## 3. Facts (survey summary)

- **Allocation paths** (survey §1.1): NtAllocateVirtualMemory and Mm* call `xplat_vm_reserve(nullptr, len, below_2gb)` (next fit, a process-global cursor); the pool is `LowPool`, first-fit in one 32 MB reservation made at kernel creation, before the window; guest stacks come from `SDL_CreateThreadWithProperties`. The XAPI heap reads `NtQueryVirtualMemory` (0x149557).
- **Time** (survey §2): T1 QPC `libs/xapi/src/time.cpp`, T2/T3 `ke_time.cpp`, T4 the 1 ms KeTickCount thread, T5 `time_util.h`, T6 dispatcher deadlines `ke_dispatcher.cpp`, T7 `ke_timer_dpc.cpp`, T8 KeStall, T9 vblank (built on T3, KeSetTimer, KeDelayExecutionThread), T10 DSOUND cursors (T3), T11 file times.
- **I/O** completes inside the call; the loader's poll 0x25400 sees `Internal != 0x103` on its first look (survey §3).
- **Threads** (survey §5): the game thread (0x147FB4 → 0x6F9E0) runs all game logic; CRI's idle counter 0x13B180, vsync threads 0x13B1C0/0x13B230 and server 0x13B2A0 start at init; 0x12F220 and the save-I/O worker 0x127F70 belong to later UI.
- **RNG divergence** (survey §4): most likely the sound manager's per-tick poll 0x116C30 observing host-timed CRI stream state (fill 0x13A9A0, status 0x13BF30); resetting `+0x9C` re-arms RNG2 in the BGM request 0x117350.

## 4. Architecture

### 4.1 Libraries and files

- `libs/xplat`: `xplat_vm_reserve_fixed(base, size)` (reserve at an exact address, or fail), `xplat_vm_commit`/`xplat_vm_decommit` inside a reservation.
- `libs/xkrnl`:
  - `arena.{h,cpp}`: `GuestArena` (bookkeeping, first-fit, alignment classes); `mm.cpp` and `low_pool.cpp` allocate from it; `NtQueryVirtualMemory` answers from it.
  - `virtual_clock.{h,cpp}`: `VirtualClock` (now, advance_to, read_step), and a `TimeSource` switch in `KernelState` so the real-time and virtual paths share every caller.
  - `run_token.{h,cpp}`: `RunToken` (holder, ready queue, acquire/yield/block/hand-off, the watchdog's last-hand-off time). The `Dispatcher` calls it at every blocking point; `ps_thread.cpp` at creation, the start gate, suspend and exit.
  - Deterministic mode is a `KernelConfig` flag set by the host before the entry thread starts.
- `libs/xapi/src/time.cpp`: QPC reads the kernel clock through the existing `xkrnl` interface.
- `host/lockstep/`: `hasher` (a 64-bit word-at-a-time hash; built with optimisation in every configuration like `xshader`), `hash_log` (writer, reader, header, comparer), `frame_dump`, `cri_glue` (the M4b-D6 replacements and their byte checks), `poke`.
- `host/cli`, `host/boot.cpp`: the options; the arena reservation first thing in `main()`; deterministic setup before the entry thread.

### 4.2 Run token semantics

- States per guest thread: running (holds the token), ready, blocked (wait objects and deadline), suspended, exited.
- `block(deadline)`: under the dispatcher lock, the thread records its wait, then hands the token on. If no thread is ready, the clock advances to the earliest deadline among blocked waits and timers; expired timers fire and their DPCs run on this thread (it still holds the token); waits whose deadline passed become ready. If still nothing is ready and no deadline exists, the run is deadlocked: log `lockstep: deadlock` with every thread's state and exit with code 4.
- Signals (`set_event`, `signal`, timer expiry, APC queueing, `NtResumeThread`) move each affected blocked thread to the ready queue in kernel-thread-id order; a woken thread re-checks its wait conditions once it holds the token (the existing re-check loop).
- Pacing (not `--unpaced`): before advancing the clock, the advancing thread sleeps until host elapsed time ≥ the new virtual time.

### 4.3 Hash log format

```
# jsrf-lockstep 1
# xbe-sha1 <40 hex> arena 0x10000000 mode deterministic epoch 2001-11-15T00:00:00Z zcache warm
frame 1 tick 0 game_globals=0123456789abcdef game_object=... heap=...
```

The comparer reads the reference line by line as frames are presented; the first frame with a different hash ends the run (exit code 3) with `lockstep: diverged at frame <n> (tick <t>) in <region>[, <region>...]`. To find the dword, both runs are repeated with `--dump-frame <n>`; `tools/lockstep_diff.py <dirA> <dirB>` compares the region files and prints `first difference at 0x<addr> (<region> +0x<offset>): 0x<a> vs 0x<b>` (exit 1 if they differ, 0 if equal).

## 5. Verification

- Unit tests as criterion 6, with Xbox-layout structures where the guest sees them.
- `integration_lockstep` (new ctest, `RESOURCE_LOCK jsrf_boot`): criteria 1–3 (three deterministic unpaced runs; a record and a replay; a poke run against a reference).
- The existing integration tests run unchanged for criterion 4; one deterministic paced title run for criterion 5.

## 6. Risks

| # | Risk | Mitigation |
|---|---|---|
| M4b-R1 | Another kernel-free cross-thread spin hangs deterministic mode. | The watchdog (D10) names the EIP; add a glue replacement with Ghidra evidence. |
| M4b-R2 | Guest stack addresses (OS-placed) leak into hashed memory, so hashes differ by run. | The region hashes show it; phase 2 then moves guest stacks into the arena (switch ESP in the guest thread entry and set the TEB's StackBase/StackLimit). |
| M4b-R3 | Something already occupies 0x10000000 on some machines. | The fallback base keeps normal mode working; a unit test reserves the fixed range in a fresh test process. |
| M4b-R4 | Serialising threads makes a heavy frame slower in paced mode. | Acceptable in deterministic mode (the Xbox has one CPU too); normal mode is unchanged. |
| M4b-R5 | The divergence's cause is outside D4–D6 (for example a host-side order in xd3d8 or xdsound visible to the guest). | The region hash and first-dword report locate it; fix the source of nondeterminism, never exclude game-logic memory to hide it. |

## 7. Execution order (for the plan)

1. Measure: the arena high-water mark (committed and reserved bytes, largest request) on a run into the garage; record it in the survey.
2. Ghidra verification of the CRI glue sites (D6) and of the hash regions' exclusions, written into the survey.
3. The guest arena (D2), always on, with the bookkeeping-backed queries; all existing tests pass.
4. The virtual clock (D4) behind the time-source switch.
5. The run token (D5) and the watchdog (D10).
6. The CRI glue replacements (D6) and `--deterministic`/`--unpaced` wiring.
7. The hasher, hash log, header, comparer, `--poke`, `--dump-frame` and `tools/lockstep_diff.py` (D8, D9, D11).
8. The lockstep integration test (criteria 1–3, 5) and the widening attempt (D8).
9. Docs: README, AGENTS (lockstep rules), umbrella status.
