# M22: the game thread's budget (the user's direction of 2026-10-23)

## Why

The user, 2026-10-23: "we are extremely cpu constrained here and this game is just an Xbox game. We SHOULD be able to
optimize this if we try really hard." This spec is the brainstorm they asked for: every lever we know of, ranked by
expected game-thread milliseconds per unit of risk, with the evidence for each, and the order one implementer works
them in. One Opus subagent implements it; the main session merges nothing by hand.

The target is the title's heavy window (frames 1171-1441, `fast_route213`), the only window the user wants measured
(2026-10-20). There the PS Vita's game thread takes about 41 ms a frame and is scheduled 98% of the time: it is the
frame-rate limiter, alone. 30 fps needs it under 33 ms; 60 fps would need 16.7 ms, which no exact change here reaches
(see "Not in this milestone").

## What we know (the evidence this ranking stands on)

Baseline p31-normal8, 2026-10-21, Razor CPU capture of 3045 ms (`C:\Users\jaylo\Desktop\jsrf-razor\JSRF-prof-cpu-p31-normal8-20261021\CPU-pc-sample-1171-1441\report.md`, `report.json`, `cpu.db`):

| Thread | Scheduled ms | % of wall | Core |
|---|---:|---:|---|
| xbox thread (the game thread, priority 96) | 2991 | 98.2 | 1 |
| render (the GXM back, 96) | 2005 | 65.9 | 0 |
| d3d recorder (191) | 1268 | 41.7 | 2 (979), 0 (287) |
| xbox timers and DPCs (112) | 363 | 11.9 | 2 |

Core occupancy: core 0 79%, core 1 98%, core 2 55%. So about 1.3 cores of the three are idle while the game thread
runs flat out: the structural levers (D6, and M21) have room.

The report's top rows are process-wide (every thread), not the game thread's; and 518,793 of 3,112,282 samples have
module attribution only. `<SceLibKernel>` 8.95% and `<SceGxm>` 7.67% are the two largest rows of all; `rhi::copy_run`
2.64%, `plan_draw` 2.40%, `VertexDrawDataPool::create_deferred` 2.15%, `write_indices<BackRecorder::DrawIndices>`
1.68%, `collision_gather::run` 0.98%, `run_adapter` 0.89%, `PacketRing::release` 0.80%, `matrix::transform_point` 0.74%,
`snapshot_blocks_equal<NeonLanes>` 0.68%, `Handshake::back_published` 0.67%, `Handshake::back_wait_for` 0.48%.

The M20 census of the same build (spec M20 "Why", p31cpu, 39.26 ms): translated game code 12.9 ms, bridges 3.4,
decompiled rows and runtime helpers 6.5, native hot paths 3.6, the D3D front 9.1, library 2.8. Its caveat, recorded in
M20-D5: the ranking script counted every library and module sample as the game thread's, so the library row and the
two module rows are unproven; the other rows are symbol-identified code that runs only on the game thread.

What was tried and what it taught:

- **Decompiling one for one is not faster** (M20 "Device results"): `draw::draw_record` 0.63 ms plus its bridge 0.12
  against 0.50 for the translation; a decompiled leaf under a translated caller pays a bridge about its own size
  (`stage::find_value` 0.27 + 0.25). Those functions are bound by guest-memory loads the C++ makes as the translation
  does. Wave 1 (157 rows) was level with the baseline on the game thread and 1.1 fps lower.
- **The translator is already lean where it counts**: flags are computed only where live (`flow.py`, M13-D4); the
  registers live in locals, written to the `Cpu` only around calls (`emit.py` `sync_out`/`sync_in`); DIV divides in
  32 bits when EDX is 0 (`div32`); the translation at `-Os` beat `-O2` on the device (44.8 against 47.3 ms, M16) and
  the hot-list `-O2` arm was 2.5% slower (M18-D6). The code is instruction-cache-bound; smaller wins.
- **The clocks are at their maximum** already: ARM 444, bus 222, GPU 222, crossbar 166 (`host_native/vita/budget.cpp`).
- **M19 `overlap`** (the game's own draw on a second thread) ran 25.9-27.4 fps against 23.2 but with flicker and torn
  geometry: 67 pages both threads write (M19-D5). It is the only lever that reaches far past 30 fps, and it is not
  exact. **M21** (the D3D front's host-side work on a thread) is its exact, smaller form: about 4 ms (M21-D1).
- **The SSE NaN rule** (M15-D13) is paid after every SSE arithmetic op: the scalar helpers test the result's bits once
  (`game/include/game/sse_arithmetic.h`: a VFP-to-core move and a test per op); the packed `Float4` on NEON does
  `vceqq_f32` and four `vgetq_lane_u32` moves and a branch per op (`float4.h`, the NEON `arithmetic_result`). On the
  Cortex-A9 a NEON-to-core register move waits for the NEON queue to drain (tens of cycles). The translation emits
  every SSE op through these helpers (`tools/recomp/emit_sse.py`), and so does every decompiled function outside the
  M18-D8 fast paths. The cost on the game thread has never been measured.

## The levers, ranked

Expected ms are for the game thread in the heavy window; "risk" is the chance of an exactness or stability regression
and the cost of finding it. Each lever is kept by M18 pass rule 3: an ABA in one device session, the candidate at least
0.5 ms better on the game thread and not slower in fps, with a Razor CPU capture.

| # | Lever | Expected | Risk | Verified by |
|---|---|---:|---|---|
| D1 | The per-thread census: split `SceLibKernel`, `SceGxm`, `copy_run` and every row by thread from `cpu.db`; name what the game thread calls in the modules | decides D2-D5 | none | the numbers |
| D2 | The D3D front in place: a dirty flag instead of the 1,096-byte compare, `plan_draw` cached per resident index range, constant and transform deltas, fewer packet bytes, no handshake spin | 2-3 | low: the recorder's identity rule (hash log and `--frame-digest-log` equal in `inline`, `deferred`, `thread`) catches every mistake on the PC | identity + device |
| D3 | The bridges: a compile-time (typed) bridge for the XDK adapters as `run_typed_game_row` is for the game rows, fewer `Cpu` syncs per crossing | 1-1.5 | low: `integration_native`, `test_typed_game_row` | integration + device |
| D4 | The NaN rule's cost: first a measurement-only arm (the rule off; never shipped) for the ceiling; then exact cheaper forms: a branch-free NEON select (`vbslq`) with no core moves, one folded move for the scalar test, and, if the ceiling warrants, a block fast path in the translator (a basic block's register-only SSE arithmetic unchecked, one test before any store, compare, convert or call, the block's inputs kept and recomputed with the rule on a NaN; M18-D8's argument at block scope) | 0-4, unknown | medium: bit-exactness; `--ab recompiled`, the fixtures with NaN inputs, the hash compare | ceiling first |
| D5 | The module share: whatever D1 shows the game thread calling in `SceLibKernel` (lock fast paths in user space, time reads, `memcpy` through the module), and in `SceGxm` | 0-3, unknown | low-medium | D1 first |
| D6 | M21 phase 1, the front thread, on what D2 leaves (spec M21-D1; the entry table first) | 2-4 | medium-high: the deferred part's captures | identity + device |

D1 is first because the census is the only evidence that is wrong in a known way. D2 and D3 are exact, PC-verifiable
and sure. D4 and D5 are the two unknowns that could be large; each gets its ceiling measured before any design. D6 is
the structural step and comes last, because D2 shrinks what it moves.

If every expected value lands: 41 - (2.5 + 1.2 + 2 + 1 + 3) = about 31 ms, 32 fps. Without D4 and D5's unknowns:
about 34 ms, 29 fps.

## M22-D1 The census per thread

`cpu.db` holds the capture's samples with their thread. The implementer writes a script (in `tools/`, committed, with
a unit test on a small fixture database) that ranks symbols per thread and attributes module-only samples by thread,
and reruns the M20 census for the game thread alone. Its output for p31-normal8 goes into this spec's "Results"
section before any code changes. The script also reports the game thread's samples inside `SceLibKernel` and `SceGxm`
by address, so the module's functions can be named from the SDK's export tables (the `vita-sdk-reference` skill's
guides, and the NID database of `vitasdk-open-source`).

## M22-D2 The front in place

Each item is a change the front makes on the game thread today and a smaller form of it; each keeps the owner table of
spec M18-D4.1 and is proven by the recorder's identity rule on the PC before the device:

- the render-state block compare (`snapshot_blocks_equal`, 1,096 bytes a draw): the front sees every
  `SetRenderState`, `SetTextureStageState` and constant write, so a dirty flag set there replaces the compare; the
  compare stays as a debug check behind an option, and a run with the check on must never report a miss;
- `plan_draw`: the index range scan and the keys cached per (index buffer, start, count) while the buffer is resident
  and unwritten (the resident-buffer rule of M18-D4.11; a Lock or a free invalidates);
- the constant and transform copies into packets (about 0.56 ms): deltas of what changed since the last draw;
- the handshake: `back_published` and `back_wait_for` on the game thread are time the front spends waiting on the
  back; find why (the ring full, or a drain) and remove the wait from the game thread's path.

## M22-D3 The bridges

`run_adapter` runs every XDK call from translated code through a generic descriptor. Give the XDK rows the same
compile-time bridge the game rows have (`native::run_typed_game_row<F, C>`, spec M18-D7): the adapter's call shape is
known from its row, so the guest-stack residue, the argument loads and the result store compile to straight-line code
per row. `tests/native/test_typed_game_row.cpp`'s comparison extends to the adapters. Then count the `Cpu` syncs per
crossing in the disassembly and remove those nothing reads.

## M22-D4 The NaN rule's cost

1. The ceiling: a build with `JSRF_MEASURE_NAN_RULE_OFF` (CMake option, default OFF, refused by the production
   identity rule) that makes `host_sse_result` return the hardware result and `Float4`'s NEON arithmetic skip the
   lane test. One device session: baseline, the arm, baseline. The arm's number is the most the rule can cost; it is
   recorded here and the arm is deleted after the measurement.
2. If the ceiling is under 0.5 ms, D4 ends. Otherwise, in order, each measured on the device:
   - the packed NEON `arithmetic_result` without core moves: the SSE rule as `vbslq_f32` selects (the destination's
     NaN quieted, else the source's, else the hardware result, with NEON's default NaN replaced by negative indefinite),
     straight-line, no branch; and the scalar test folded to one move;
   - the translator's block fast path, as the table describes, with `TRANSLATION_FORMAT` raised, the fixtures with NaN
     inputs extended (`tests/recomp/fixtures.py`, `tests/game/test_recomp_fixtures.cpp`), and `--ab recompiled` and the
     hash compare clean. Spec M15-D13 is amended in the same change to admit the block fast path beside M18-D8's.

## M22-D5 The module share

Designed after D1 names the calls. Likely candidates, to confirm or drop: locks taken on the game thread for every
draw (`xdsound`'s API lock from the game's DSOUND calls, the `FrameQueue`'s, `std::mutex` in `xkrnl`'s arena); time
reads (`xplat_monotonic_ns` is a system call on the Vita); `memcpy` and `memset` that newlib routes into the module.
A fast path stays exact: a lock's uncontended path in user space with the kernel on contention; a time read's count
reduced, never its value changed.

## M22-D6 The front thread

Spec M21-D1 as written, after D2: the entry table for the 92 entries first, then the split, `--front-thread
off|inline|thread`, the identity rule across the three, the device.

## Process

- One implementer (an Opus subagent), in the `front-cost` worktree, on `claude/wt-front-cost`, committing each lever
  as it lands and pushing fast-forward to `origin/main` (never a remote branch). Each commit's trailer names the model
  that wrote it.
- Every device measurement is an ABA in one session with a Razor CPU capture (M18 pass rule 3, the harness of
  `recorder.out/series/run_wave1c_p41.sh`); the numbers go into "Results" below with the frozen arm's name. A lever
  that fails the rule is reverted before the next one starts.
- The PC gates before any device run: both presets build warning-free, the tests that matter pass, `integration_diff`
  and `integration_native` pass for a change that touches the hosts or the game code, the recorder's identity rule for
  a change to the front, `bash scripts/portable_check.sh` for a change to the portable libraries.

## Results

### D1: the per-thread census (2026-10-23)

`tools/razor/thread_census.py` with `tools/razor/thread_rules.csv` (unit test `test_thread_census.py`; ctest `razor_tools`).
Razor's HitCount table has no thread, so the script uses what does: ThreadBar and SyscallBar (each thread's scheduled
time and system calls) and a rule table from symbol to thread, written against where each function is defined and who
calls it (the recorder in `thread` mode). Milliseconds are samples over the process's sample density (439 a
millisecond of thread time, all threads alike) and the capture's 72.9 frames. p31-normal8 (symbols from p31cpu's ELF),
ms of one thread's time a frame:

| Thread | Scheduled | Of it in system calls |
|---|---:|---:|
| xbox thread (the game thread, core 1) | 41.02 | 0.57 (WaitSema 0.35, sceIoWrite 0.18) |
| render (core 0) | 27.50 | 14.97 (GXM syscall 7.55, WaitSema 5.84) |
| d3d recorder (cores 2, 0) | 17.39 | 21.57 (WaitSema 20.44; wall time asleep) |
| xbox timers and DPCs | 4.98 | |
| the four other guest threads (CRI) | 2.58 + 0.90 + 0.64 + 0.61 | |

By owner (the game thread is `game/*` + `translated` + part of `shared/libc`):

| Owner | ms a frame | What |
|---|---:|---|
| translated | 12.81 | the translation (also CRI's guest threads: at most 2-3 of it) |
| game/decompiled | 6.68 | decompiled rows and helpers (`game::matrix`, `game::math`, ...) |
| game/front | 8.68 | the D3D front (`plan_draw` 2.34, `snapshot_blocks_equal` 0.67, `index_range_blocks` 0.33, the ring's producer side 1.0, the `D3DDevice_*` entries 1.5) |
| game/native | 4.11 | the native hot paths (collision gather 1.4, model walker, material record) |
| game/bridge | 4.07 | `run_adapter` 0.87, the typed game rows, `Calls::call`/`indirect` |
| game/runtime | 0.91 | the translation's helpers (`call_indirect`, `parity`, `note_write`, ...) |
| shared/libc | 3.98 | `memcmp` 0.46, `fmod` 0.51, `__aeabi_dadd` 0.46, `__udivmoddi4` 0.34, `__udivsi3` 0.33, `__floatdidf` 0.25, `sceClib*` veneers 0.5, ... |
| recorder | 14.06 | `copy_run` 2.57, `create_deferred` 2.09, `write_indices` 1.64, `note_rows` 1.03, the ring's consumer side 1.3, `fixed_function_program` 0.57, the handshake 1.1 |
| render | 12.71 | the GXM renderer (`validate` 0.91, `DrawEmitter::draw` 0.8, the uniform planners 1.2, ...) |
| dpc | 2.19 | the audio mixer |
| system | 25.77 | `<kernel>` 9.2, `<SceLibKernel>` 8.7, `<SceGxm>` 7.5 (all threads) |

What it settles:

- The game-thread total reconciles: game/* 24.45 + translated up to 12.81 + libc 3.98 is 41.2 against 41.02 scheduled,
  so the module and kernel rows (`<kernel>` 9.2, `<SceGxm>` 7.5, `<SceLibKernel>` 8.7) belong to the other threads. The
  game thread spends 0.57 ms a frame in 290 system calls (1 a frame), of which 0.18 is `sceIoWrite` (the measurement's
  own log). `<SceGxm>` and `<kernel>` are the render thread (27.5 = 12.7 + 7.5 + about 7.5 of syscalls). So D5's upper
  bound on the game thread is about 1 ms, and its main suspect is not a lock or a clock but libc: the 4 ms of
  `shared/libc` is the game thread's (`fmod`, `__aeabi_dadd`, `__udivmoddi4`, `__udivsi3`, `memcmp`, `__floatdidf`).
- `<SceLibKernel>` 0xe000116a (4.4 ms a frame, one address in the module's first 0x140 bytes, with 0.2-0.75 at
  nearby addresses) is the bulk loop of `sceClibMemcpy`/`memmove` (the profile shows the `__sceClibMemcpy_from_thumb`
  veneers; the module is not on disk to disassemble). It is most likely the recorder's copying of vertices, packets and arenas, not
  the game thread's (the recorder thread has 17.4 ms scheduled and only 14.1 in its own symbols; the game thread is
  full without it).
- M20's "D3D front 9.1 ms" holds: the front is 8.7 on the game thread. The handshake (`back_published` 0.66,
  `back_wait_for` 0.47) and `PacketRing::release`/`peek` (1.0) are the recorder thread's, not the game thread's, so
  D2's "no handshake spin" is dropped. `rhi::copy_run`, `create_deferred`, `write_indices`, `note_rows` (7.4 ms) are
  recorder work and cost the game thread nothing.
- The M20 table's other rows stand: translated 12.8 (less CRI's share), decompiled 6.7, native 4.1, bridges 4.1.
- Wave 1 against p31 (p41-wave1c, same tool): the game thread is 42.80 ms scheduled a frame against 41.02 (and 70.2
  frames in the capture against 72.9): decompiled 10.48 (+3.8) and translated 8.97 (-3.8) cancel, native +0.9, bridges
  +0.2, front +0.2. So wave 1 moved time from the translation to the decompiled code one for one and the extra 1.8 ms
  is in the native hot paths and bridges, as M20 found for single functions.

### Revision after D1 (2026-10-23)

D1 changes the ranking. What it removed: D2's dirty flag (the game writes the `D3D_g_RenderState` slots itself after
`SetRenderState_Simple`, AGENTS "Rendering rules", so no entry sees every write and the 1,096-byte compare stays);
D2's cached index range (index-buffer writes are untracked, so a cache cannot be proven exact; the user has also
rejected a next-draw prefetch); D2's handshake item (recorder thread); D5 as written (the modules are the render and
recorder threads' time; the game thread's system calls are 0.57 ms a frame). What it added: the game thread's 4 ms of
libc, and the fact that wave 1 costs the game thread about 1.8 ms a frame (42.80 against 41.02), which is the whole of
its 1.1 fps loss; that loss was never "unexplained", the earlier per-frame figure divided by the wrong frame count.

The order from here, each kept by the pass rule:

| # | Lever | Expected | Evidence |
|---|---|---:|---|
| R1 | Read session s1b (p31, p42 = HEAD, p43 = the NaN rule off, p42 with wave 1's net-loss rows off, p31): the D4 ceiling, and what dropping the rows recovers | decides R2, R4 | the five captures |
| R2 | Wave 1's cost: why a decompiled render row is slower than its translation (`draw_record` +0.62, `copy_transposed_transform` +0.36, `find_value` +0.52 with its bridge, `set_transform` +0.22, `draw_indexed` +0.26, `guest::run_direct` +0.43). Compare the disassembly of `draw::draw_record` with `f_00159650` (instruction count, `xmem::host` base reloads, `game::global` loads, the NaN helpers out of line, `-O3`'s size). Fixes in order of cost: the game core at `-Os` on the Vita (one CMake line; the argument that decided the translation's `-Os`), the NaN helpers inline with a cold out-of-line NaN path, the guest base kept in a register. If none recovers it, the net-loss rows leave the default selection, exactly, and M20's resumption waits on the fix | 1.5-2 | the census diff |
| R3 | libc on the game thread: an exact `fmod` on the VFP for the x87 `FPREM`/`FPREM1` path (newlib's is soft-float: `fmod` 0.51 + `__aeabi_dadd` 0.46), `__floatdidf` out of the x87 conversions (0.25), who calls `memcmp` (0.46) and who divides in 64 bits (`__udivmoddi4` 0.34, `__udivsi3` 0.33) | 1.5-2.5 | the census |
| R4 | D4 by its ceiling: under 0.5 ms it ends; else the scalar fast path first (`Float4` is the scalar backend on the Vita unless `JSRF_FLOAT4_ARMV7_NEON`), then the translator's block fast path | 0-? | p43 against p42 |
| R5 | D2's remainder (the constant and transform deltas, the `D3DDevice_*` entries' 1.5 ms) with D3's typed adapters, which live in `host_native` beside the typed game rows, not in `xkrnl` | 1-1.5 | the census |
| R6 | D6 as written; about 2 ms if the indices must be copied on the game thread | 2 | M21-D1 |

(Each lever's ABA follows as it is measured.)

## M22-R8 Algorithmic rows (2026-10-24; the goal restated on R7's evidence)

R7 measured that a decompiled body written as a transcription of the original (every load the original made, in its
order) costs exactly what its translation costs on the Cortex-A9, so decompiling by itself buys nothing and the bridges
around it cost. What has paid, 17 ms a frame so far (s6), is a body written as a program of its own that yields the
same bytes: the matrix and math fast paths of M18-D8, the native hot paths. R8 makes that the rule for every row that
matters on the game thread:

- **Same bytes, any program.** A row may compute its result by any program that writes the same guest bytes and
  returns the same registers as the original for every input the original accepts: fewer loads (a value the original
  re-read sixteen times is read once when nothing between the reads can write it: one thread, no call, no volatile
  store to that address, which the row's comment proves from the disassembly), block copies and transposes instead of
  element loops, host-side scratch instead of guest scratch the game never reads back (proved by the hash compare: the
  bytes the original left in guest scratch that the game later reads must still be written), and NEON only where
  whole vectors move with no per-element rule (R7: per-element NEON is 0.1 ms slower than the VFP; M18-D8's unchecked
  paths with their NaN test stand).
- **The order of work is the census's**: the hottest bodies first, by ms a frame on the game thread (`game/decompiled`
  8.2 ms, `game/native` 4.6, and the translated bodies of R7's chain on the parked branch `claude/wt-r7-code`:
  `copy_transposed_transform` 0.36, `set_vertex_constants` 0.68 with its registry call, `get_transform`, `draw_record`
  0.73), each with its before and after ms from one device session and kept by the pass rule; a row that does not beat
  its translation by 0.1 ms stays a translation.
- **The crossings a row still pays** are measured, not assumed: the entry bridge from translated callers (0.24 ms on
  `set_vertex_constants`), and the registry's call to an XDK replacement (0.28 ms there). A row whose callers are all
  rows pays no entry bridge; a row that calls the D3D front may call the replacement's C++ function directly
  (`game` may depend on `xd3d8`, AGENTS "Dependency direction") where the hybrid host's instrumentation of that entry is
  not needed, decided per function in the spec.
- Exactness is unchanged: unit tests on hand-worked values, `--ab` every call, the hash compare, `integration_native`.

## Not in this milestone

- Changing what the game draws or computes; every change is exact.
- M19 `overlap` (the game's draw beside its update): the 67 shared pages make it inexact; it stays off.
- 60 fps: the exact levers above end near 30 fps. Past that needs the game's own draw phase in parallel (M19 made
  exact, a milestone of its own) or a native renderer path behind the decompiled render library (M20 "Not in this
  milestone").

### R1: session s1b (2026-10-23, one devkit session, heavy window; game thread ms a frame from the game's thread census)

| Run | Arm | Game thread | Frame |
|---|---|---:|---:|
| m22-p31-a1 | p31cpu (ee500449) | 40.32 | 42.48 |
| m22-p42-head | p42cpu (HEAD 7a070f93, wave 1 on) | 43.25 | 43.38 |
| m22-p43-nan | p43cpu (HEAD, SSE NaN rule off; measurement only) | 41.96 | 49.84 |
| m22-p42-w1off | p42cpu with the 30 render:: rows, draw_record and find_value off | invalid: the file's first line was a `//` comment, which `--replacements` refuses; rerun pending | |
| m22-p31-a2 | p31cpu | 40.75 | 49.18 |

- Wave 1 on HEAD costs the game thread about 2.7 ms against p31's 40.5 (mean of a1, a2) in this session.
- D4's ceiling: the NaN rule costs about 1.3 ms of the game thread (p43 against p42), above the 0.5 ms bar, so D4 goes on. The
  frame times of p43 and p31-a2 (49-50 ms) against 42-43 for the others are not explained by the game thread; the GXM
  side was not read.

### Session 2 (2026-10-23; heavy window; game thread ms a frame from the census; frame ms in brackets)

| Run | Arm | Game thread |
|---|---|---:|
| m22-b-p31-a1 | p31cpu | 41.13 (48.91) |
| m22-b-p42-head | p42cpu, HEAD with wave 1 | 43.24 (50.18) |
| m22-b-p44-x87nan | p44cpu: x87 rounding, exact_fmod, inline NaN path | 43.09 (49.66) |
| m22-b-p45-os | p45cpu: p44 with JSRF_GAME_OS (the decompiled core at -Os) | 42.94 (52.92) |
| m22-b-p42-w1off | p42cpu with the 28 render:: rows, draw_record and find_value off | 40.85 (49.32) |
| m22-b-p31-a2 | p31cpu: the run produced no capture (no game-final.log); the closing leg is s1b's two p31 runs, 40.32 and 40.75 | |

Baseline p31: 40.32, 40.75, 41.13 (mean 40.73). Same draws in p42-head and p42-w1off (the log's `d3d: draws 186581 executed`
counts are equal).

- **R2, the net-loss rows: kept off.** Rows off: 40.85 against HEAD's 43.24 in the same session (-2.4 ms), level with p31.
  The rows are now `JSRF_ROW_OFF` (nothing in either host) in render.inc (all 28), draw.inc (`draw_record`) and stage.inc
  (`find_value`); the table tests' counts are 460 rows. Their functions and unit tests stay.
- **R3 x87 rounding, `exact_fmod`, inline NaN path (ac21f48b): reverted.** p44 -0.15 ms against HEAD: below the 0.5 ms rule.
- **JSRF_GAME_OS: reverted.** p45 -0.30 ms against HEAD with a lower frame rate (the frame time 52.9 against 50.2).
- Wave 1 as a whole stays in the tree except those 30 rows; the remaining 138 rows were not measured one by one.
- D4's ceiling (1.3 ms, s1b) still stands; the scalar-path step is not done.

### Revision after session 2 (2026-10-23)

Main (b88b4d32) is level with the p31 baseline: 40.85 against 40.73. Nothing is below the baseline yet. R3 as a
libc lever is closed: the reconciliation that put 4 ms of libc on the game thread was wrong by at least an order of
magnitude for `fmod` and the x87 conversions (p44: -0.15 ms); the libc rows belong largely to the other threads.
`-Os` for the decompiled core is closed too (p45). The order from here, each kept by the pass rule, with p31cpu as the
long reference and a frozen arm of main (p46cpu) as the HEAD leg of every ABA:

| # | Lever | Expected | Evidence |
|---|---|---:|---|
| R2b | **Why decompiled code loses to its translation.** This decides the user's goal (M20): twice now, decompiled rows made the Vita slower, and R2 only switched them off. Compare the disassembly of `draw::draw_record` (p42cpu's ELF, `arm-vita-eabi-objdump -d`) with `generated::f_00159650`'s: instructions per guest operation; how many times the guest base is reloaded (`xmem::host` reads a global pointer, and a store through `uint8_t*` may alias it, so GCC reloads it after every guest store, where the translation keeps its `const Memory mem` in a register); `game::global<T>` loads; the NaN helpers; code size at -O3. Then the census diff p43 against p42 for the `game/decompiled` owner says how much of the decompiled 10.5 ms is the NaN rule. Fix what the disassembly names (a per-function base local, as the translation has; the helpers inline), prove it on the 30 rows switched back on in an arm (`--replacements` file, no code change), and only then re-enable rows. If the fix holds, M20 resumes on it; if nothing fixes it, M20's premise is false on this CPU and the spec says so | 1-3 on the rows; decides M20 | wave 1 twice |
| R4 | D4's scalar block fast path in the translator: a basic block's register-only SSE arithmetic through unchecked helpers, the NaN test once (a sum of the block's results is NaN only when one of them is; a false positive only re-runs the exact path) before the first store, compare, conversion, call or jump that consumes a result, and the exact helpers replayed from the block's input temporaries (which `emit_sse.py`'s `snapshot` already makes) on a NaN. `TRANSLATION_FORMAT` raised, fixtures with NaN inputs, `--ab recompiled --ab-every 1`, the hash compare; M15-D13 amended for the block scope beside M18-D8. Check the emitted ARM of one hot function first: the test count must fall by the block length | up to 1.3 | p43 |
| R5 | D2's remainder (constant and transform deltas 0.56; the `D3DDevice_*` entries 1.5) with typed adapters in `host_native` (`run_adapter` 0.87 in all) | 1 | the census |
| R6 | D6 as written | 2 | M21-D1 |

### R2b: why decompiled rows lose (disassembly of p42cpu's ELF, -O3, 2026-10-23)

| Function | Instructions | Memory ops | `dmb` | Guest-base loads | Out-of-line calls |
|---|---:|---:|---:|---:|---:|
| `generated::f_00159650` (draw_record's translation) | 265 | n/a | 0 | 1 (kept in r5 for the whole function) | 6 `call_indirect` fallbacks, 6 inline `blx` of a bucket hit |
| `draw::draw_record` (decompiled) | 236 | n/a | 4 | 5 (reloaded after each guest call) | 4 `call_slow` fallbacks, 4 `blx` of `Resolved::run` |
| `run_typed_game_row<draw_record>` (the bridge into it) | 81 | n/a | 0 | 1 | 1 (the body) |
| `f_00154250` (transpose_matrix's translation) | 49 | 32 | 0 | | |
| `render::transpose_matrix` (decompiled) | 38 | 23 | 0 | | |
| `run_typed_game_row<transpose_matrix>` | 58 | 30 | 0 | | |
| `native::translated` (each decompiled-to-guest call, the service behind `Resolved::run`) | 87 | 32 | 0 | | `call_indirect` (full search) |

- The base reload is not the cost. The decompiled bodies are no larger than their translations (236 against 265; 38
  against 49), and draw_record reloads the base only 5 times, once after each call, which a call forces in the
  translation too. The guest base is not reloaded after stores in these bodies.
- The mechanism: every row adds two bridges around a body that is no cheaper than the translation. A call from
  translated code into the row runs `run_typed_game_row` (58-81 instructions, 30 memory operations: pop the arguments
  from the guest stack, call, write the result and the stack back), and every call from the row to a guest function
  marshals a `Call`, loads the registry bucket with an acquire (`dmb ish`, four a draw), and runs `native::translated`
  (87 instructions, 32 memory operations: fill a `Cpu`, then `call_indirect` with the full search). A leaf like
  transpose_matrix pays 58 for a body that saves 11 instructions; draw_record pays 81 + 4 x (call set-up 25 + dmb +
  87) for four calls the translation made in about 20 instructions each.
- Fixes tried here: p49 (relaxed bucket load, `call_indirect_at_site`) removes the four barriers and the full search.
  A per-function base local would change nothing measurable, so none is written. Rows that call guest code cost more
  than they save until the bridge pair is cheaper than the body; leaf rows (transpose_matrix) cannot win at all while
  their bridge is longer than their body. The device runs of p49 and p47 decide whether M20 proceeds on rows that make
  no guest call.

### Session s4 (2026-10-23; heavy window 1171-1441, game thread ms a frame from the census; fps is the log's line at frame 1171)

| Run | Arm | Game thread | fps at 1171 |
|---|---|---:|---:|
| m22-e-p46cpu-head1 | p46cpu (main 91233a82) | 41.32 | 25.98 |
| m22-e-p49cpu-fix | p49cpu (p46 + relaxed bucket load + `call_indirect_at_site`) | 40.96 | 25.82 |
| m22-e-p47cpu-rowson | p47cpu (p49 + the 30 net-loss rows on) | 40.70 | 25.24 |
| m22-e-p48cpu-nan | p48cpu (p46, SSE NaN rule off; measurement only) | 36.58 | 26.29 |
| m22-e-p46cpu-head2 | p46cpu | 38.66 | 26.16 |

- **Noise: the two p46 legs differ by 2.66 ms** (41.32, 38.66; mean 39.99), five times the 0.5 ms bar. A single
  run cannot decide a sub-millisecond lever on this device; only p48 stands outside the spread.
- **p49 (the guest-call fix): not kept.** 40.96 against p46's mean 39.99 (+0.97) and 41.32 / 38.66 individually: inside
  the noise and not 0.5 ms better. With 30 rows off, 460 rows still call guest code far less than draw_record did, so
  the four barriers a draw were never a measurable share. The patch is saved outside the repository
  (m22.out/r2b-guest-call-fix.patch) and not committed.
- **p47 (the 30 rows back on, with the fix): not kept, rows stay off.** 40.70 against 39.99 (+0.7); the thesis that
  the fix makes the rows pay is not supported. The disassembly (R2b above) says why: the bridge pair, not the base
  reload, is the cost.
- **p48 (R4's ceiling at HEAD): 36.58 against p46's mean 39.99, -3.4 ms**, and 4.7 ms under head1 and 2.1 under head2:
  larger than session 1's 1.3 ms. The NaN rule on the translated SSE arithmetic is the largest single lever found so far;
  R4 goes next. Frame time (GXM execute 8.54-9.17 s over 271 frames in all five runs) did not move.

### The metric, and s4 read again on Razor's thread table (2026-10-23)

The s4 table above, and s1b's, took the game thread's ms from the game's own `thread census 1171-1441 xbox thread`
line in `game-final.log`, which averages the whole 271-frame window (11 s). One 0.7 s hitch anywhere in it (the logs
show `s2f max 1247 ms`) moves that average by 2.7 ms: that is the whole of s4's "noise". Razor's capture is 3 s at frame
1231, and its thread table (`tools/razor/thread_census.py`: scheduled ms over the capture's frames) gives the same two
p46 legs **40.56 and 40.46**, with every owner within 0.05 ms; the restore check's p46 run gives 40.47. Decisions use
Razor's thread table from here (session 2's table already did); a single A-B inside a session resolves 0.1 ms, so a
session is three legs. The symbol file is `nm -C -S` filtered to lines with a size.

s4 on Razor's table (ms a frame; symbols from each arm's ELF):

| Run | Arm | Game thread | translated | decompiled | native | bridge | libc | front |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| head1 | p46cpu | 40.56 | 10.62 | 8.21 | 4.60 | 3.99 | 3.98 | 8.86 |
| fix | p49cpu | 40.64 | 10.64 | 8.17 | 4.70 | 3.98 | 4.14 | 8.92 |
| rowson | p47cpu | **41.81** | 8.71 | 9.99 | 5.00 | 4.28 | 4.28 | 8.94 |
| nan | p48cpu | **40.13** | **10.58** | 7.59 | 4.63 | 4.02 | 4.14 | 8.77 |
| head2 | p46cpu | 40.46 | 10.59 | 8.17 | 4.61 | 3.98 | 4.00 | 8.82 |
| check | p46cpu (the restore session) | 40.47 | 10.62 | 8.19 | 4.57 | 3.97 | 4.05 | 8.87 |

- **p49: 0.** +0.1 against the legs. The barriers and the full search were never a measurable share.
- **p47: the 30 rows cost 1.3 ms** (decompiled +1.8, native +0.4, bridge +0.3, translated -1.9). Rows stay off.
- **p48, the NaN rule off: -0.4 ms in all, of which the translation gives 0.04** (10.62 -> 10.58) and the decompiled
  code 0.6. s1b on the same table agrees: p43 (wave 1 on, rule off) 41.46 against session 2's p42 (wave 1 on) 42.03,
  translated 8.74 -> 8.65. **R4 is closed**: the translator's block fast path would recover about 0.05 ms. Its draft
  (emit_sse_block.py, the fixtures, the M15-D13 amendment) is parked outside the repository in m22.out/r4-parked/ and not
  committed. The per-op rule's cost on this CPU is one predictable integer test; the translation's time is its loads.
- The game thread at HEAD on this metric: translated 10.6, front 8.9, decompiled 8.2, native 4.6, bridges 4.0, runtime
  0.75, system calls 0.4; game/* + translated + runtime = 37.8 of 40.5 scheduled, so about 2.3 ms is libc's.
- Open from this table: the remaining 460 rows (decompiled 8.2 + bridges 4.0 against the translation they replace),
  measured next with no build: p46cpu with every row off (`m22.out/m22-all-off.txt`; the native hot paths skip) and
  with every row off except the 31 the hot paths bind (`m22-hotpaths-only.txt`), session s6.

### Session s6: the rows, and what decompilation is worth (2026-10-23, Razor's table, p46cpu, no build)

| Arm | Game thread | translated | decompiled | native | bridge |
|---|---:|---:|---:|---:|---:|
| HEAD, two legs | 41.11 / 40.55 | 10.67 / 10.51 | 8.25 / 8.20 | 4.68 / 4.60 | 4.03 / 3.97 |
| every row off (`--replacements` all 460 `-`; the hot paths skip) | **57.89** | 31.18 | 12.43 (the translation's `game::` helpers, not rows) | 0.27 | 1.30 |
| every row off except the 31 the hot paths bind | **46.90** | 19.39 | 5.84 | 4.06 | 4.47 |

- The six native hot paths with their 31 helper rows are worth **about 11 ms** a frame; the other 429 rows **about 6 ms**
  net. Decompilation pays wherever the body is compute (the matrix and math helpers, the heap, decoding) and loses only
  in thin wrappers that cross back into guest code (the 30 render rows). The pure translation would run the title at
  17 fps.
- Every row scored (`m22.out/analysis/score_rows.py`: body + typed bridge in HEAD against the row's translation in the
  hot-paths-only capture): of the 460 ON rows **one** is a marginal loser (`task::radix_pass_descending`, +0.09 ms), 17
  are measurable winners (-4.8 ms together: `find_key_interval` chain -1.0, `collision::box_of_points` -0.65,
  `math::min_float`/`max_float` -0.4 each, `media::decode_stereo_nibbles` -0.4, `draw::pack_rgb`/`pack_argb` -0.3 each,
  `model::sample_tracks`, `math::dot`, `matrix::multiply_left` ...), the rest within 0.05. The 30 OFF rows' translations
  cost 0.03-0.5 ms each as translations (`draw_record` 0.50, `find_value` 0.37, `copy_transposed_transform` 0.36) and
  more as bridged rows (p47). **The default selection stands as it is; the rows question is closed.**
- The 10.59 ms of translated code left in HEAD is 577 functions; the top 40 hold 6.58, the top 100 8.85. The hottest
  (ms a frame): 0x00159650 0.50, 0x0014DB70 0.41, 0x0006E130 0.37, 0x00154360 0.36, 0x0005D3B0 0.27, 0x00019970 0.25,
  0x00049E99 0.22, 0x00048DB0 0.22, 0x00153B70 0.21, 0x0016B720 0.18, 0x00153C50 0.18, 0x0005BF00 0.18 (the full list:
  `m22.out/analysis/score_rows.md`). These, decompiled as whole chains with their callees so no bridge sits between
  them (R2b), are where the user's goal pays next; the render library's wrappers (0x0014D000-0x0016C000) are among
  them and pay only as a chain, never one row at a time.

### The direction after s6 (2026-10-23, the user): a solid 30 fps with logic decoupled from the frame rate

60 fps in the title is not reachable in days: the GPU alone takes 23.0 ms a frame there (submit-to-fragment mean,
271 of 271 frames over 15.5 ms, at 960x544), the render thread 27.5 and the game thread 40.5. The user's target is
30 fps presented with the game's logic at 60 Hz, the draw skipped on alternate ticks (`--catch-up 2`). On one thread
that is two updates (about 13 ms each) plus one draw (about 27, the front included) = 53 ms: it cannot fit. On two
threads it fits twice over: the update on the game thread (13 x 2 = 26 of 33 ms) and the draw on the draw thread
(27 of 33). That is spec M19's `--draw-thread overlap`, implemented, measured at 25.9-27.4 fps against 23.2 on
2026-10-20, and left off for its 67 shared pages (torn geometry). Session s8 measures it with no build: HEAD, HEAD
with `--catch-up 2`, overlap with `--catch-up 2`, overlap alone. The two-day plan is then: the shared pages made
exact (M19-D5's list, page by page: a copy at the post for pages the draw only reads, ownership for pages both write),
probe-verified against `serial` on the PC and on the device, and `overlap --catch-up 2` as the Vita's default.

### D2a: the index range cached under the resident rule (2026-10-23, session s7; not kept)

Branch `claude/wt-front-range` (15d895bb, 3b32099c; unpushed): a D3D-created index buffer quiet for two frames has its
`(offset, count) -> (smallest, largest)` cached, `--index-range-cache on|off`, identity across the recorder modes and
equal frame digests, `integration_diff` 742 s and `integration_native` 1292 s passed; 91% hits at the title.

| Leg | Game thread | `game/front` | `plan_draw` | `<SceLibKernel>` (all threads) | fps |
|---|---:|---:|---:|---:|---:|
| p46 head1 | 40.78 | 8.84 | 2.33 | 8.55 | 23.89 |
| p51 range | **42.07** | 8.05 | 0.66 | **10.07** | 23.54 |
| p46 head2 | 40.63 | 8.80 | | 8.5 | 24.17 |

- The scan is really 1.7 ms of `plan_draw` and the front got 0.8 ms cheaper, but the game thread got 1.3 ms slower: the
  whole difference is in the modules (`<SceLibKernel>` +1.5, `<kernel>` +0.5), that is, the cache's own allocation or
  module calls on its misses. The lever is real; the implementation would need a fixed-size, allocation-free cache.
- Not kept for a second reason that no implementation fixes: the Xbox's index-buffer Lock is inline in the game, so no
  D3D entry sees the write; the cache could only be audited (a rescan every 64th use, 0 mismatches seen), never proven.
  The resident rule for vertex buffers has `D3DVertexBuffer_Lock` as its signal; index buffers have none. An exactness
  project does not ship an audited guess. Removing the scan exactly needs M21-D1's form (index data named in place with
  the copy gone too) or a write signal the game does not give.
- A lesson for every lever: a change that adds module calls on the game thread hides its own gain; read `<SceLibKernel>`
  and `<kernel>` in the candidate's census, not only the owners.

### Session s8: overlap and catch-up as they are today (2026-10-23, p46cpu, no build, Razor's table)

| Arm | fps | ticks/s | game thread | draw thread | render | recorder | frame |
|---|---:|---:|---:|---:|---:|---:|---:|
| HEAD (`--catch-up 1`) | 24.30 | 24.5 | 40.53 | | 27.65 | 17.21 | 41.2 |
| HEAD `--catch-up 2`, one thread | (the window shifted: the frame counter counts ticks; discarded) | | | | | | |
| `--draw-thread overlap --catch-up 2` | **26.04** | 25.95 | 12.64 | **29.48** | 27.71 | 18.44 | 38.4 |
| `--draw-thread overlap` | **26.09** | 26.09 | 12.85 | 29.87 | 28.14 | 18.72 | 38.3 |

- The split is as estimated: the update 12.6-12.9 ms a tick on the game thread, the draw 29.5-29.9 on the draw thread.
- **The frame is 38.4 ms while the draw thread is busy 29.9 of it.** Razor's core table says why: the draw thread is
  pinned to core 2 at priority 120 (`host_common/thread_layout.cpp`, `ThreadRole::Draw`) with the timer/DPC thread
  (priority 112, higher, 5.5 ms a frame) and the display queue (64); core 2 ran at 97%, cores 0 (render) and 1 (game)
  at 81%. The join polls a semaphore with a timed wait (`draw_thread.cpp`, `wait_for`). The three cores' work is about
  94 ms a frame in all (draw 30, render 28, game 12.6, recorder 15-18, DPC 5.5, the rest 3): divided well it is a
  31-33 ms frame. The layout for overlap: the draw thread alone on core 2 (the display queue's 0.3 ms excepted), the
  DPC thread with the game thread on core 1 at a priority above the game thread's so the mixer keeps its timing, the
  recorder floating (191) as now.
- **`--catch-up 2` changes nothing in overlap** (ticks/s = fps): the policy sets the game's "skip Present" flag, which
  skips only the Present, and the tail still joins the open job and posts a full draw. Decoupling the logic needs the
  tail to **skip the tick's draw** while a job is open (no post, no join; the turn's end as now), under the catch-up
  budget: the game thread then runs 60 Hz updates (12.6 ms each) and the draw thread draws every other tick's state.
- Both are build changes with no exactness content; they decide whether 30 fps presented with 60 Hz logic is reachable
  on this layout before the shared pages are made exact (the census note, `docs/superpowers/notes/2026-10-23-m19-shared-pages.md`,
  when it lands). The tearing (M19-D6) is unchanged by either and remains the ship blocker for overlap.

### The shared pages, measured (2026-10-23; `docs/superpowers/notes/2026-10-23-m19-shared-pages.md`, a52e9d0b)

A word-level census (`--overlap-page-census`, a build with `JSRF_RECOMP_TRACK_WRITES` and the new
`JSRF_RECOMP_TRACK_LOADS`; `--draw-thread serial --replacements none` so every access is a translation's) over the heavy
window's 271 ticks: **about 18 KB of words are truly shared**; the 67 "pages both write" were mostly false sharing.

| Class | Words | Bytes | What |
|---|---:|---:|---|
| snapshot: the update writes, the draw only reads | 2,499 | 10.0 KB | particle and emitter objects (0x08010000-0x0801F000), object poses and matrices (0x05EEB000-0x05EF4000), the billboard records' positions |
| scratch: both write, neither reads the other's | 1,084 | 4.3 KB | transform scratch (0x05BF0000, 0x05D3F000), the MMATRIX output buffers (0x00231000, 0x00232000) |
| true dependency: the draw writes, the next update reads | 900 | 3.6 KB | 646 words are the billboard records' visibility (the draw's pass 0x000C29C0/0x000C2FE0 writes flags, camera distance and the device's result; `update_member` 0x000C2420/0x000C2480 reads them next tick); task sort links; a few single words |

Uncounted: the D3D front's `xmem::host` reads and the native hot paths' accesses (the hook sees translations only).
The update makes 378k accesses a tick, the draw 476k a frame.

**The design this decides (M19-D7, to be written as its own spec before it is built):** a page table on the **draw
thread only**. At the post, the pages the draw touches get private copies (the known set is about 118 pages, 0.5 ms
at 1 GB/s; or copy on first access); every guest access the draw thread makes, in translated code, in the native
bodies it runs and in the front's `xmem::host`, goes through `table[addr >> 12] + (addr & 0xFFF)`: about 3.2 ms a
frame at 3 cycles an access, which the draw thread's 27 ms affords on a 33 ms budget once it has its own core (s8).
The draw's stores set a per-word bit; at the join only the words the draw wrote are copied back (never whole pages:
false sharing would clobber the update's writes), so the next update reads the draw's visibility results one tick
late and consistent, which is the "accepted one-tick feedback" of M19-D5's pass rule; the scratch pages' copy-back is
decided per structure (5 pages). The table on the update thread instead (2.6 ms a tick) does not fit two ticks a frame
beside the DPC thread. Open: the front's and the native bodies' reads must take the table too (a per-thread base in
`xmem` on the Vita, read through the fast TLS of `thread_cpu_fast`); the shared heap pages move between scenes, so the
copy set is discovered at run time, not fixed; a `--catch-up 2` window holds two updates and widens the set. Size:
about a week of build and probe verification; not the two days. Until it lands, overlap tears as M19-D6 describes.

*2026-10-24, D7 step 1 on the device (spec M19-D7's verdict, 89a5ce83):* the table branch in every translated access
doubled the translated code (11.94 -> 23.72 MB of text and rodata) and the Vita, with about 9 MB of RAM headroom, no
longer boots (`GXM initialize failed: 0x805B0002`). The mechanism itself is right: on the PC the branch
`claude/d7-shadow-view` runs overlap through the view with no torn geometry in the probe frames, hash-equal in a serial
run, 14 of 14 runs clean, and the gates pass; the draw shadows about 20 written pages a post and copies back about 144
words a join. Two corrections to D7 as written: host pointers from `xmem::host` cannot walk a shadowed page (only opt-in
types take the snapshot), and the matrix-stack copy stays. **Memory is the binding constraint**, so the order is now: the
Vita's RAM map and the arena's real high-water mark (the 128 MB arena is the hybrid host's deterministic-mode size; the
Xbox had 64 MB), then table-aware variants of only the functions the draw thread runs, emitted by the translator
(`TRANSLATION_FORMAT` up), sized on a Vita build before any device run.

*2026-10-24 05:00, D7's second pass (branch `claude/d7-shadow-view`, spec M19 "Where the Vita's RAM goes"):* the real
headroom is about zero (GXM takes the 9.4 MB after the guest block). The Vita's block as a build constant (a 4 MB image
region, the arena at 0x00400000 with 120 MB, a named error when it is full; the Dogenzaka peak is 116 MB into the arena,
the title's 94) frees about 36 MB and lands on main on its own as an M14-D1 amendment. Table-aware variants of the 327
functions the draw thread runs (a census over three routes) cost **+1.6 MB** of text, against +11.8 for every access; but
the game thread with overlap off runs 44.6 ms against p46's 40.6: 4 ms over the 0.5 ms gate, to be split by owner
(shared translated functions compiled as view variants, or `xmem::host`'s per-conversion thread check in the decompiled
rows) and fixed before anything else. Overlap with D7 stops at the heavy window: the strict offline shader bank has no
program for a draw that serial never makes at that moment (the accepted one-tick lag changes the draw set), so overlap
is measured without `--gxm-strict-bank` and the bank needs the superset of keys the lag can produce; the front keeps
reading the draw thread's view, never live state.

*2026-10-24 morning, D7's third pass:* **the Vita layout is on main (7e4ffd63): +38.8 MB free, the game thread within
0.2 ms of p46.** The rest of D7 as designed is the wrong shape for this CPU: the 4 ms game-thread tax is not the
translation (+0.04) but the presence of thread checks in `xmem`'s accessors across all native code (about 3 ms from code
growth and inlining shifts) plus wrappers (0.9); on the device the draw thread's view costs about 13 ms (per-access
indirection 6.5, the join's diff 2.8 + 2.8, a mutex per page 1.0) against the estimated 3.2, so overlap with D7 is
slower than no overlap; and the per-word diff copies the draw's stale value over words the update also wrote (a null
vtable pointer after the join). The bank's missing programs were real (Dogenzaka: 10 keys serial never makes, the
one-tick lag's draw set) and the device run without the strict bank reached the corruption instead. **D7 is rescoped**
(M19 spec to be amended with the result): the view only in the functions that read pages holding shared words (the
census names them; a PC audit build traps any other read of a shadowed page), the shadow set the pages holding shared
words (about 106), copy-back a whitelist of the true-dependency words (the billboard visibility, the task sort links;
about 3.6 KB) instead of a diff, the page attributes cached at the post. The game-thread tax then is zero by
construction and the draw thread's cost is confined to those readers' accesses.

*2026-10-24 afternoon, D7's fourth pass (branch 84e4c28f):* the third shape is built and proven on the PC: a reader
list of 175 translated functions (1.9% of 8,982), 27 decompiled rows run as their translations' view variants on the
draw, 6 native bodies instantiated twice; a PC audit build traps any read of a shadowed page outside the list and finds
0 sites after four rounds on the title and Dogenzaka; serial through the view is hash-equal; the title's frame digests
are 5,996 of 5,996 equal; table-aware accesses fall to 65-117k a job from the census's 476k. The device exposes the
remaining flaw: the shadow set and the copy-back list were addresses derived offline on the PC and shifted to the Vita's
layout, but the heap lays out differently there (the emitter pages move), so a view variant read a stale pointer and the
run crashed in `game::model::particle_colour`; Dogenzaka's digests also show 98 bursts of 15 differing frames, a word the
draw writes that a *later* update reads, which the N/N+1 census window cannot see. Decided: **no address sets on either
host.** The shadow set is the pages the view functions touched in the previous job (recorded by the table path itself,
free), the copy-back is the words the view functions stored this job (a dirty bit per word; the update wins a conflict
and it is counted), the function list alone stays offline and the audit extends to stores. The HEAD gate (overlap off)
stands at +1.0-1.5 ms against 0.5 and is the other open item (the front's per-entry view lookup and -Os inlining
shifts). Checkpoint: if the next device session does not run the heavy window to its end at p52's fps minus 2 with the
gate met, D7 stops and its measured state is written up.

### D7 closed; storage (2026-10-24 afternoon)

**D7 is stopped** at the user's two-day horizon with its final state in spec M19-D7's step 3 (b8e6f09c) and its code
on the branch `claude/d7-shadow-view` (69a500d9, not pushed): the title route is exact through the view (hash log,
digests, 0 conflicts), Dogenzaka is not (functions that allocate and initialise an object through direct access while the
draw reads a stale shadow; the caller-keyed store trap finds them), the overlap-off gate is met (40.71 against 40.81), and
the one device run of overlap+view (7.59 fps against p52's 29.01) predates the front's publish, so its cause is
unconfirmed. Resume steps are in M19-D7.

**Storage, at the user's demand.** C: had fallen to 8.6 GB free twice. Deleted: 214 Razor capture folders' bulk (each
carried a 40 MB `eboot.bin` and a 36 MB ELF copy plus the raw Razor file; 31 GB), keeping every `report.md`,
`report.json` and `game-final.log` in `m22.out/razor-reports/` (212 MB); 268 M18-era run folders the same way; 81 frozen
arms (6.2 GB), keeping each `FROZEN.txt` in `m22.out/frozen-records/`, with p31cpu, p46cpu, p52cpu, p54cpu, p58cpu and the
newest D7 arms left; 330 `run-input-*` staging folders (100 MB each) in the harness folders; the PC digest runs
(`front-cost.out/d7pc`, 21 GB, and `m22.out/rt`, 3.5 GB); the source tars; the raw census; the dead M18 outputs; and in
WSL 87 GB of build directories down to 0.3 GB (the vitaGL archives kept). C: is at 93 GB free. **Rules from here**
(memory `storage-rules`): the harness puts each run's `--userdata` and `--log` on `host0:<run folder>` and deletes the
run's staging, userdata copy and the capture's binary copies afterwards (`m22.out/harness/run-gpu.ps1`,
`go-prof-m22.ps1`; `-DeviceStorage` is the old path for an A/B); nothing per run stays on the device; arms and build
directories go once measured; no bulk archives anywhere.

**The devkit's card is corrupted.** `ux0:data/jsrf` lists 1,899 entries after a reboot, every real file answers
`ENOTDIR` (exists) and every sampled leftover answers `ENOENT` (listed, not openable), with duplicate names
(`gxm-bank.bin` twice): phantom directory entries, the memory card's filesystem damaged by runs crashing mid-write, and
the likeliest cause of the two days' "emptied game folder" incidents. `psp2ctrl` removed the 87 real leftovers; the
phantoms need a filesystem repair or a format of the card (the user's call), after which `restore-game-data.ps1`, the
bank staging and the route copy rebuild the device in about twelve minutes.

*2026-10-24 14:30, the checkpoint (session d7-s14, arm 862380ed; M19-D7 step 3, 45c35a28):* **the gate is met** (overlap
off, game thread 40.71 against p46's 40.81: the dynamic view costs the game thread nothing); overlap+view runs the heavy
window to its end for the first time on the Vita, but at **7.59 fps** against p52's 29.01 (draw thread 114 ms;
`VertexBoundsScan` 17.9 ms: the arm predates the front's `publish` and read stale vertex and index bytes in place). On the
PC the view is not yet hash-equal (digests diverge at frame 1555 with publish; a serial run through the view shows 6,519
conflicting words, an unlisted writer the audit does not yet trap, since it traps reads only). The list is 305 translated
functions plus 86 rows, 160k table accesses a job. One final bounded round was granted: the audit extended to stores and
iterated to digest equality on the PC first, then one device session with the publish arm and probe frames; D7 stops
after it whatever it shows, with the numbers in M19-D7.

### Sessions s9-s11: the overlap layout (kept, 59b33e61) and the tick skip (not kept) (2026-10-23 night)

| Arm | steady fps | ticks/s | draw thread | game thread | DPC | render | cores 0/1/2 |
|---|---:|---:|---:|---:|---:|---:|---|
| p46 overlap (the old layout: draw thread 120 on core 2 under the DPC) | 27-28 | = fps | 26.2 | 12.3 | 4.8 (core 2) | 28.1 | 78 / 81 / 94% |
| p52 overlap, **the new layout** (draw thread 96 alone on core 2; the DPC thread 72 on core 1 with the game thread) | **28-30** (29.8, 28.2, 29.2, 29.0, 30.2) | = fps | 29.1 | 13.15 | 4.65 (core 1) | 28.1 | **97 / 95 / 96%** |
| p53 overlap + `--catch-up 2 --overlap-skip-draw on` | 23.6 | **45.9** | (no census: the capture window is frame-keyed and shifts with skips) | | | | |
| p53 overlap + `--catch-up 3 --overlap-skip-draw on` | 23.2 | **54** | | | | | |

- **The layout is kept** (`--thread-layout m18` under overlap: `host_common/thread_layout.cpp`, specs M18-D5 and
  M19-D5 updated): about 5% off the frame, steady stretches at 28-30 fps; audio no worse (late 4, underruns 1). The
  recorder floats and lands on core 1 (1.07 s of the capture).
- **The skip works as logic and fails as a frame rate:** ticks/s doubles (the logic near 54-60 Hz) but fps falls to 23.
  Two findings on the way: the draw-tick hook (0x0015FA20, called at 0x00013B33 inside the tail) ran on the *draw*
  thread under overlap and only for drawn ticks, which is also why `--catch-up 2` changed nothing in s8; the skip's
  decision now runs on the game thread in the tail (`draw_tick_overlap_decision`). The two commits (32c405c0, c61e3d06)
  stay on `claude/wt-overlap-30`, unpushed.
- **Why fps fell, and the real constraint:** with the layout, all three cores are at 95-97%. The work a frame is about
  draw 29 + render 28 + game 13 + recorder 17 + DPC 4.7 + the rest 3 = **95 ms against 100 ms of core time at 30 fps**.
  A second update tick adds 13 ms a frame; the recorder, lowest in priority and floating, loses that time, the ring
  fills, and the draw thread's front stalls on it: the "10 ms more per job" the agent could not place. Moving work
  between cores (M21) buys nothing once the cores are full; only removing work does.
- **So 30 fps with 60 Hz logic needs about 15-20 ms a frame of total CPU work removed**, besides the tearing fix. The
  removable blocks, exact and PC-verifiable: the recorder's 17 (`copy_run` 2.6, `create_deferred` 2.1, `write_indices`
  1.6, `note_rows` 1.0, the ring and handshake 1.4: index and vertex data named in place as M21-D1 proposes, no
  per-draw buffer growth, the other project's `IB_CHUNK`/`FAST_FETCH` moves); the render thread's 28 (GXM system calls
  7.5 at 13 µs a draw, `rhi::validate` 0.9, the planners 1.2); the front's 9 on the draw thread (the same named-in-place
  data takes its copies too). The GPU's 23 ms fits 30 fps.

### Session s12: the recorder's first cut (2026-10-23 night, ad1ba226, kept)

| | p52 overlap (control) | p54 overlap | p54 head |
|---|---:|---:|---:|
| recorder thread, scheduled ms a frame | 17.99 | **14.61** | 15.72 |
| draw thread | 29.13 | 29.13 | |
| render thread | 27.8 | 28.6 | |
| core 1 occupancy (update, DPC, the floating recorder) | 94.4% | **90.2%** | |
| fps | 28.82 | 28.96 | 24.02 |

`write_indices` as a NEON `rebase_indices_blocks` 3.05 -> 2.29; `create_deferred` + `note_rows` as `gather_constant_rows`
3.14 -> 2.79; `PacketRing::release` 0.89 and `Handshake::back_published` 0.62 gone (the back publishes every 16
packets, when dry, when the front waits, before OpenFrame and Present); `fixed_function_program` 0.57 -> 0.35 (a matrix
memo, 89% hits). Frame digests and hash logs identical across old and new code in `inline`, `deferred` and `thread`,
with the null renderer and with `--renderer gles2 --gpu-vertices`; `integration_native` 1285 s; the portable check and the
ring's TSan test pass. `rhi::copy_run` (2.6 ms) is the render thread's, not the recorder's: `thread_rules.csv` corrected.
Open: one shutdown segfault in about twenty PC runs after the last digest, none in the old code (a teardown race around
the handshake, being chased before anything ships). The draw thread and the render thread are the frame's limit; the
recorder's cut frees core time for the second update tick. Next cuts: constant rows as deltas against a shared base
(about -2.8 and the matching read on the render thread), indices written once (-2.3), then the render thread's
`rhi::validate` and GXM call count.

### The recorder's second round and the render thread (2026-10-24 night; 7b354914, 44ac52d4, 240f471b)

| Cut | Device result (overlap, heavy window) | Verdict |
|---|---|---|
| the shutdown segfault | pre-existing: `ExitProcess` tore the loader down under live game threads (`ntdll!RtlpWaitOnCriticalSection`), 11-12 of 12 under the debugger in old and new code; `end_process` now ends with `TerminateProcess` on Windows (`platform::exit_process_now`); 0 of 12 after | fixed, pushed |
| constant rows as deltas against a shared base | recorder 14.44 -> 14.58; render **28.4 -> 30.2**: `rolling_rows()` 3.27 ms, 58% on loads of a base the recorder wrote on another core (61 cache lines a base; the title needs a new base far oftener than the PC route's 1 draw in 11) | parked (`claude/rt-delta-parked`) |
| indices written once | already so: the GXM renderer draws from the arena; the 2.3 ms is the uncached write itself; identical lists are 14% of draws but 1.5% of bytes | nothing to do |
| `rhi::validate` out of production (`--gxm-validate`, default off) | render thread **28.35 -> 26.93**, core 0 96.7 -> 93.6%, fps **29.29 -> 30.16** | kept |
| per-draw GXM calls | the state sets are already shadow-diffed; what is left each draw (stream, two uniform buffers, the draw) changes every draw | nothing safe to cut |

The limit of both the recorder (about 14.5 ms) and the render thread (about 27) is now cache lines moving between
cores; the next cut would be the constant blocks the render thread writes to the GPU slot (3 KB a draw, about 350
draws), which needs a block per program and generation and so a bank change.

*The devkit's game data was emptied a second time during the night's interleaved sessions* (the first was 12:44-15:22);
the harness deletes nothing, the cause is unknown, and `go-prof-m22.ps1` now checks `ux0:data/jsrf/game/default.xbe`
before every run and restores the folder (copies only) when it is missing. Two agents also named their next session
script alike and one ran the other's arms; session names now carry an agent prefix.

### R7: the hottest render chain decompiled whole (2026-10-24; session r7-s1, Razor's thread table, heavy window 1171-1441)

**The thesis (R2b, s6): single decompiled rows lose because of the bridge pair around a body no cheaper than its
translation; decompile a hot chain whole, so no bridge sits inside it, and it pays. Result: false for this chain.** The
chain's bodies are no cheaper than their translations even where nothing bridges them; the arm is **+0.7 ms** on the game
thread, not -0.5.

*The map* (`symbols/calls.csv` plus the s6 census, `m22.out/analysis/full-m22-f-p46cpu-head1.md`). The
render library (0x0014D000-0x0016C000) holds 124 translated functions on the game thread, **3.44 ms** a frame at HEAD
(p46cpu). Almost none has a direct caller in `calls.csv`: the library is reached through the device's and the render
manager's vtables (0x001E0F6C, 0x001E0F00: slot +0x68 of the manager is 0x001542A0, `get_transform`) from translated code
and from the decompiled stage passes (through the guest-call registry), so the chain is shallow: a handful of trees.

| Tree (translated ms a frame at HEAD) | Members | Crossings at HEAD |
|---|---|---|
| vertex constants 0.41 + 0.36 + 0.11 | 0x0014DB70 -> 0x00154360 -> 0x00154250; leaves 0x0014DA30, 0x0014DB40, 0x00186950/90 (inlined), dot and normalize (decompiled rows), 0x001905F0 (XDK) | translation -> (nothing) -> translation; translation -> `run_adapter` -> D3D; translation -> row bridge for dot/normalize |
| frustum 0.18 + 0.21 | 0x00153C50 -> 0x00153B70 | translation -> translation |
| record draw 0.50 | 0x00159650 (4 virtual calls) | stage pass (decompiled) -> registry -> translation |
| device wrappers 0.07-0.17 each | 0x00154420, 0x00154250, 0x00155B20/40, 0x00155F40/FE0/EF0, 0x00159700/860/890 (the 28 rows of M20), 0x0014FDE0 (0.13), 0x00150170, 0x001542A0, 0x0014D9F0 | translation -> XDK through `run_adapter` |
| keyframe cursor 0.12 + 0.05 | 0x0015F3F0 (+ 0x0015F3D0, 0x0015F4A0/C0) | translation -> translation |
| object loops 0.19 + 0.09 | 0x0016B720, 0x00169F50 (virtual dispatch) | translation -> translation |

*The arm (p60cpu = p46's base 91233a82 + the chain, branch `claude/wt-r7-code`, 97ab3982).* The 28 render rows and
`draw_record` switched on; 13 new rows (`set_vertex_constants` with the helpers it alone calls folded in as C++ calls and
`copy_transposed_transform`/`transpose_matrix` called directly, `sphere_in_view` with `sphere_visibility`,
`set_texture_by_index`, `set_stage_addressing`, `get_transform`, `set_shader_record`, `clear_shader_block`, the four
keyframe functions, `run_pending_calls`); `call_each_member` is written and tested but has no row (its members reach the
kernel, and the stack scrub of a pristine run stops on an original that lets other code run, spec M11-D8). On the PC:
unit tests (`tests/game/test_render_chain.cpp`), `--ab ... --ab-every 64` on the pure rows (no mismatch), the hash
compare of a real run against the pristine one (matches), `integration_native` (passes). Not calls a script reaches
(`transpose_matrix`, `copy_transposed_transform`, `select_keyframe`, `blend_keyframes` are reached only from the chain's
own C++) are in `kNotReached`.

| Leg (one session, heavy window) | Game thread ms | translated | decompiled | native | bridge | fps (log, frame 1231) |
|---|---:|---:|---:|---:|---:|---:|
| p46cpu (HEAD control) | 40.63 | 10.61 | 8.23 | 4.61 | 3.99 | 24.64 |
| **p60cpu (the chain)** | **41.30** | 7.67 | 10.87 | 4.81 | 4.06 | 24.12 |
| p61cpu (the chain, `JSRF_FLOAT4_ARMV7_NEON`) | 41.41 | 7.66 | 11.17 | 4.77 | 4.07 | 24.01 |
| p46cpu again | 40.58 | 10.62 | 8.16 | 4.61 | 3.98 | 24.49 |

(The game thread is Razor's `xbox thread (1073807915)`; the two p46 legs differ by 0.05. Censuses:
`m22.out/analysis/census-m22-r7-*.md`; frozen records `m22.out/frozen-records/p60cpu-FROZEN.txt`, `p61cpu-FROZEN.txt`.)
The pass rule (at least 0.5 ms below both p46 legs, fps not lower) fails by 1.2 ms: the chain is **0.7 ms slower** and
0.4 fps lower.

*The mechanism the census shows.* `translated` fell 2.94 ms and `decompiled` rose 2.64: the bodies moved owners and cost
the same, and every crossing that remained added:

| Function (ms a frame) | Translation (p46) | Decompiled (p60) |
|---|---:|---:|
| `copy_transposed_transform` / 0x00154360, called by C++ with no bridge | 0.363 | 0.359 |
| `sphere_visibility` / 0x00153B70, no bridge | 0.213 | 0.226 |
| `sphere_in_view` / 0x00153C50 | 0.182 | 0.109 + 0.116 bridge |
| `set_vertex_constants` / 0x0014DB70 | 0.409 | 0.163 + 0.236 bridge + 0.282 in `set_constant` (the XDK call through the registry) |
| `draw_record` / 0x00159650 | 0.504 | 0.616 + 0.111 bridge |
| `set_texture_by_index` / 0x0014FDE0 | 0.134 | 0.170 + 0.120 bridge |

With the bridge gone the body costs the same as its translation (0.359 against 0.363; 0.226 against 0.213): a decompiled
body written in the original's order of loads and stores (a pointer chain read again for each of sixteen cells, a
`global<>` access for each global) has nothing to win over a translation that is a direct transliteration of the same
loads. The chain's crossings that the whole-chain idea removes (translation to translation, row to row) were never the
cost; the ones that remain are the entries from translated callers (a typed bridge, 0.1-0.24 ms each here) and the
XDK/virtual calls through the registry (`set_constant` 0.28 ms), which only decompiling the callers (the draw passes, the
model walker: other trees) would remove. R2b's measurement stands, extended: the bridge pair is the loss, and removing
the inner bridges does not make the body a win.

*The NEON ceiling.* `Float4` on NEON (`JSRF_FLOAT4_ARMV7_NEON`, denormals flushed) is **0.1 ms slower** than the scalar
backend on the game thread (41.41 against 41.30; `decompiled` +0.3), so the lever is below the 0.5 ms bar and no
denormal-safe design is written: the matrix and math helpers are already as cheap as their loads and the NaN rule leave
them.

*What this decides.* Do not decompile more of the render library, or any other hot translated function, as a faithful
transcription: it moves ms from `translated` to `decompiled` and adds the typed bridge of every entry. The rows that won
(s6: `find_key_interval` -1.0, `box_of_points` -0.65, `min_float`/`max_float`, `decode_stereo_nibbles`) won because the
C++ is not a transcription: a different algorithm or a loop the translation cannot vectorize. The next cut, if the user
wants the game thread lower, is of that kind: `copy_transposed_transform` (0.36 ms, 315 calls a frame) re-reads
`[[self + 0x64]]` for each of sixteen cells because the original does; the chain cannot change between the reads, so one
read and a 64-byte copy-and-transpose is about a tenth of the cost (the guest memory model has no other writer during the
call), and the same hoisting applies to `set_vertex_constants`' column copies and `get_transform`. Those are
algorithmic rows with an A/B-checked contract, not transcriptions, and are worth about 0.5 ms together.

The chain's code stays on the local branch `claude/wt-r7-code` (97ab3982); main keeps the render rows off.

### R8: the list, by ms a frame on the game thread (2026-10-24; HEAD census `full-m22-f-p46cpu-head1.md`, R7's per-function numbers)

| # | Body (owner) | ms | R8 verdict |
|---:|---|---:|---|
| 1 | `native::collision_gather::run` (native) | 0.977 | already a hand-written hot path at -Os with prefetch (M16, M18); no repeated loads left to hoist; not touched |
| 2 | `matrix::transform_point` (decompiled) | 0.708 | M18-D8 fast path already; cost is the call and `current()`'s three dependent loads; not touched |
| 3 | `collision_gather::overlap` (native) | 0.540 | as 1 |
| 4 | `matrix::translate_by` | 0.510 | as 2 |
| 5 | `0x00159650` draw_record (translated) | 0.504 | four virtual calls and nothing else: no load repeats, no loop; no algorithmic form exists. Stays a translation |
| 6 | `native_record` (native) | 0.487 | hot path (M16-D16), no change |
| 7 | `model_walker::walk` (native) | 0.465 | hot path, no change |
| 8 | `native_draw_group` (native) | 0.426 | hot path, no change |
| 9 | `0x0014DB70` set_vertex_constants (translated) | 0.409 | **R8 batch 1** |
| 10 | `math::round_float` | 0.390 | R8 batch 1, **reverted**: a float magic-number rounding (no double arithmetic, equal on every 1009th float pattern and the edges) measured 0.340 (-0.05), under the 0.1 bar; `truncate_float` unchanged (0.031 to 0.029) |
| 11 | `0x00154360` copy_transposed_transform (translated) | 0.363 | **R8 batch 1** (one pointer read, fused transpose) |
| 12 | `native_draw_walk` (native) | 0.357 | hot path, no change |
| 13 | `key_search::search` | 0.338 | batch 2 candidate (guest constants hoisted) |
| 14 | `matrix::push` | 0.337 | as 2 |
| 15 | `matrix::turn<2,0>` | 0.336 | as 2 |
| 16 | `matrix::transform_points` | 0.323 | as 2 |
| 17 | `any_reserved_selector` (native) | 0.317 | hot path, no change |
| 18 | `sse_arithmetic_result` | 0.268 | the NaN rule's slow arm, called only on a NaN; not a body to rewrite |
| 19 | `turn<1,2>` | 0.234 | as 2 |
| 20 | `math::min_float` / `max_float` | 0.208 / 0.192 | **R8 batch 1** (float select instead of integer bit selection, non-MSVC) |

*Batch 1 (session alg-s1, 2026-10-24, Razor's thread table, heavy window 1171-1441; arm p62cpu = p46's base 91233a82 + the commit's game and host_native files; `m22.out/analysis/full-m22-alg-*.md`, `m22.out/frozen-records/p62cpu-FROZEN.txt`).*

| Leg | Game thread ms | translated | decompiled | native | bridge | fps (log, frame 1231) |
|---|---:|---:|---:|---:|---:|---:|
| p46cpu | 40.62 | 10.60 | 8.18 | 4.60 | 3.98 | 25.90 |
| **p62cpu** | **39.97** | 9.73 | 8.39 | 4.57 | 3.99 | 26.27 |
| p46cpu again | 40.73 | 10.55 | 8.21 | 4.68 | 3.99 | 24.17 |

The pass rule (0.5 ms below both p46 legs, fps not lower) holds: **-0.65 and -0.76 ms**. Per body (ms a frame, mean of the two p46 legs against p62):

| Body | Before | After | Change |
|---|---:|---:|---:|
| `0x0014DB70` set_vertex_constants + `0x00154360` copy_transposed_transform + `0x00154250` + `0x001542A0` (translations) | 0.409 + 0.363 + 0.110 + 0.040 = 0.922 | 0.153 body + 0.240 entry bridge + 0.134 copy + 0.029 get_transform = 0.556 | **-0.37** |
| the XDK call (sink): `run_adapter` 0.895, `Adapter<SetVertexShaderConstant>::call` 0.058, the front's function 0.372 | 1.325 | 0.692 + 0 + 0.351 = 1.043 | **-0.28** |
| `min_float` / `max_float` (float select, non-MSVC) | 0.209 / 0.191 | 0.128 / 0.121 | -0.08 / -0.07 (kept as one change, -0.15) |
| `round_float` (float magic-number rounding) | 0.391 | 0.340 | -0.05: **reverted** (under 0.1) |

The XDK sink is the largest part (the registry's lookup and word invoker are gone; the front's own function is unchanged);
`copy_transposed_transform` is still 0.134 for 315 calls a frame (the `apart` checks and 16 loads and stores through the
guest base, which a vector transpose would shrink), and the entry bridge of `set_vertex_constants` (0.240) stays until
its callers are rows. `draw_record` was judged to have no algorithmic form (four virtual calls). Kept: p62 minus the
round overload (the arm carried it; its -0.05 is inside the margin).

*Batch 2: the bridge of the hot leaf rows, stopped before the build by its own gate (2026-10-24).* The lean form tried: a
`Direct<F, C>::run_lean` for a row of at most two stack dwords that calls no guest code, bound at install while no
write observer exists (no per-call observer test; no write-back of ECX, or of EAX and EDX when the result is not in
them; nothing live across the call but the Cpu and the entry ESP), with the contract untouched (the same twelve block
stores, so `run_game_row`'s bytes). Compiled for the Cortex-A9 with the Vita's GCC and `-O3` (the probe reproduces the
shipped bridges' sizes exactly, 0x96 and 0xA8 bytes for pop and translate_by), the straight-line path of
`run_typed_game_row<pop>` is 42 instructions and the lean one 35, **17% shorter, not the third the gate asks**
(translate_by 0x6A against 0xA8 bytes counts the cold observer call too). What is left is the contract itself: about
12 stores of the residue and 7 loads of the registers, which cost a cycle each on the A9 whatever instruction packs them.
So the bridge column (push 0.21, pop 0.22, translate_by 0.14, transform_point 0.16, store 0.13, load 0.12,
`set_vertex_constants` 0.24 ms a frame) is not reduced by a leaner bridge; it falls only when the caller stops
crossing (a native walker calling the C++ with the residue written once for a run of calls, or the callers of the
row decompiled). The code was reverted; the NEON transpose and the `key_search` hoists, each under 0.1 ms, were not
built because a batch with them alone cannot reach the 0.5 ms bar.

*R8 closing numbers.* One batch kept: **-0.65 and -0.76 ms** on the game thread (40.62 / 39.97 / 40.73 ms, p46cpu /
p62cpu / p46cpu, fps 25.9 / 26.3 / 24.2), of which the vertex-constant chain is -0.37, the XDK sink -0.28 and the float
select -0.15; the float rounding of `round_float` (-0.05) was reverted. The other bodies of the top 20 are hand-written
native hot paths, bodies whose cost is their call (the matrix library: 3 instructions of work behind three dependent
loads and a bridge), or have no algorithmic form (`draw_record`). R8 closes at batch 1.

*Batch 3: the residue written once for a run of leaf calls in a native body, bounded by the census before any build
(2026-10-24).* The idea is exact (a run of leaf rows with no guest code between them and the same ESP leaves, in guest
memory, only the last call's residue, when the last block covers the earlier ones) but its ceiling is below the 0.5 ms
bar. Only a call that is *not last* in a run can lose its residue, and the native bodies' runs are (read from
`task_walk.h`, `model_walker.h`, `material_record.h`): `matrix::push` followed by `translate_by` (the moved draws of
the three draw walks, the model walker's node head, the material record's head), `math::lerp` followed by
`translate_by` or `scale_by` (the walker's two optional branches, with argument pushes between them that move ESP, so
those two are not even the same-ESP case), and `translate_back_by` followed by `store`. `pop`, `translate_by`,
`transform_point`, `store` and `load` are always last or followed by guest code. The bridge column at p62 (ms a
frame) is push 0.222, translate_back_by 0.080 and lerp under 0.025, which sums to **0.33 ms for every call of those three
rows**; a call keeps about 40% of its bridge (the register loads, the call, the write-back) when only its residue
stores go, and only the calls inside runs qualify (push is followed by a leaf in the moved-draw branch and the
walker/material heads, not in the plain draws). The realistic gain is 0.1 ms and the arithmetic ceiling 0.2, against the
0.5 bar, so the arm was not built; the contract, `run_unobserved_typed_game_row_on` and `test_typed_game_row` stay as
they are. R8 is closed with batch 1.


## Session s68-s72: the serial ranking and the GPU load, re-read after overlap was dropped (2026-11-04, build 439522a2, no code change)

The user dropped the overlap ("Forget about overlap. We need to do a full-on CPU and shader optimization"). The measurements below are on main at M19-D16, serial, `--catch-up 1`, the title heavy window (ticks 1413-1683, frames 1171-1441), one leg each.

- **s68b, Razor CPU (thread census, `tools/razor/thread_census.py`)**: the title runs at 24.6 fps; the game thread is scheduled 40.08 ms a frame, the render thread 26.83. The game thread's samples by owner (ms a frame): translated 8.35, decompiled 6.89, front 6.82, libc 3.40, bridge 3.15, native 3.05, runtime 0.61. No game-thread function is above 0.6 ms except `plan_draw` (1.79); the recorder's `gather_constant_rows` (2.09) and `rebase_indices_blocks` (1.37) and the render thread's `rhi::copy_run` (2.11) are the largest single bodies. The `<SceLibKernel>` cluster (0xe000fa96-0xe000fbba, 5.2 ms a frame over all threads) is `sceClibMemcpy`'s loop, as D1 found; our `memcpy`/`memmove`/`memset` are 4-byte stubs into it.
- **R4 stays closed.** The NaN rule costs about 0.4 ms in all on Razor's table (translation 0.04); the "-3.4 ms" read earlier was a noisy metric.
- **s70, the libc callers** (a scratch build with `--wrap` counters, `m24.out/s70/`, not committed; it cost 2.8 ms of update, so its call counts are large): per tick, `memcpy` 6,656 calls and 1.7 MB, `memset` 6,522 and 1.4 MB, `memmove` 3,172, `memcmp` 2,473, `__aeabi_l2d` 6,079, `__aeabi_ul2d` 2,787, `fmod` 2,297, `__aeabi_uidiv` 926. The int64-to-double and `fmod` calls come from one translated function, `f_00015520` (the attachment simulation), about 0.7-0.9 ms a frame by the census's costs. `FILD m64` is emitted as `double(int64_t(...))`, which GCC compiles to the soft `__aeabi_l2d`; a 32-bit fast path would be exact but is worth about 0.2 ms, under the 4 ms pass rule. The caller names of the other helpers did not resolve reliably (config and SDL functions named as per-tick callers), so only the `f_` rows are claimed.
- **s72, GPU live metrics** (`--gxm-gpu-live 1`, the GPU-trace SELF, `GPU_HUD = 0`; with `GPU_HUD = 1`, s71, Razor refused groups 1-3 with 0x8008C002 because the HUD flag holds PerfMon): heavy window, 271 frames of a 40.05 ms period, GPU active 18.62 ms a frame, vertex jobs 32.31 ms and fragment jobs 37.76 ms (summed over the cores), USSE vertex 41.1% and fragment 36.5%, dependent texture reads 2.3%, non-dependent 10.1%, no partial renders, no vertex pauses, parameter buffer peak 0. The gameplay window (frames 1681-2941): active 10.90 ms, vertex jobs 7.25, fragment jobs 30.85, USSE 41.8% / 49.8%. So the title flyover is vertex-heavy (4.5 times the gameplay window's vertex work, similar fragment work) and the GPU is idle for more than half of its 40 ms frame: shader savings do not raise the title's fps until the CPU frame is under about 19 ms. Group 1 only; groups 2-3 and the two PMON traces (groups 43 and 45, `Desktop/jsrf-razor/JSRF-prof-gpu-s69-g4*-title-20261104`) are unread.
- **Harness facts found on the way**: a GPU leg's PMON lands in the devkit's current file-serving root, not in the root `go-prof-d8m.ps1` moves it from (the s69 files were in another project's stage folder); the GPU-trace SELF needs the `razor-gpu` vitaGL archive (`scripts/build_vitagl.sh <dir> razor-gpu`); `m22.out/harness/go-prof-live.ps1` runs the live metrics.
- **What it means**: the serial game thread is a flat 40 ms with a tail of 0.5-1 ms items; the GPU has about 14 ms of slack at a 33.3 ms frame. No lever found reaches the 7 ms the title needs for 30 fps at one tick a frame.
