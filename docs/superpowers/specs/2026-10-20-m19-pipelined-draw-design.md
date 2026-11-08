# M19: the pipelined draw (the user's ruling of 2026-10-20)

## Why

On the PS Vita the game thread is the title flyover's limit: about 40.8 ms a frame in Razor profiling builds
(`docs/superpowers/notes/2026-10-20-m18-profile-loop.md`). The update phase takes about 13 ms of it and the draw phase
about 30 ms (`--game-phase-timers`). The exact levers of M18 are close to exhausted.

MH3, a Wii game recompiled for the Vita (facts note §8; its `docs/optimizations/threading/pipelined-draw.md`), runs the
draw of frame N on a second core while the game thread runs the logic of frame N+1. On its devkit that took 36.2 to
42.9 logical fps.

The user chose that route on 2026-10-20, knowing what it costs:

- **Live play can differ from the original.** The draw writes state the next update reads: facts note §4 lists twelve
  feedback paths, five of which fire every tick. With the draw a frame behind, the next update can see a value a step
  older or newer.
- **Deterministic mode is exempt.** It stays serial and exact (AGENTS, lockstep rules), and every hash and A/B check
  keeps its meaning.

Expected result on the title: the update (about 13 ms) leaves the critical path, and the draw (about 30 ms) sets the
frame rate, about 24 to 33 fps. Reaching 60 also needs the draw phase itself about twice as fast; that is beyond this
milestone.

## The frame, as the handoff sees it

The facts note §1 describes the frame, checked again by disassembly on 2026-10-20. The turn function `0x00013A80` runs
PRE, UPD (`0x000123E0`), MID, then calls DRAW (`0x00013930`) at `0x00013D79` with ECX = game, the only argument.

**DRAW:**
- It is a thiscall with no stack argument and ends in a bare `RET`.
- Nothing after the call reads EAX (`0x00013D7E` compares `[esi+0x18]` with EBX).
- It reads QPC at its start (`0x0001393C`) and end (`0x00013A46`), and passes the difference to `0x0006E910`, the
  frame-time statistics.

**After DRAW, without the debug overlay (`game+0x18 == 0`):**
- The turn jumps to `0x00013F1C`.
- Unless `game+0x74` is set, it calls the device wrapper's slot `0xB8` (`0x0014D090`), which:
  - calls `0x00154C30` and `0x00154AE0` on the wrapper;
  - zeroes `0x00264C1C`;
  - calls `D3DDevice_Swap`.
- It then increments `game+0x87E0` and `+0x87E4`.

**With the debug overlay (`game+0x18 != 0`):** POST makes wrapper calls before Present: slots `0xA8`, `0xB0`, `0x148`,
`0x144`, six `+0x20` calls and `0x00011C90`.

**Pacing mode 1 (`game+0x94 != 0`, `0x00013B2C`):** the turn skips UPD's draw half entirely. It waits until the vblank
counter `0x00265174` (read by `0x0015FA10`) differs from `game+0x87D0`, then presents through the same slot `0xB8`.

## M19-D1 Options

`--draw-thread off|serial|overlap`, on `jsrf-native` only: the PS Vita's host. `jsrf.exe` runs the original x86 code on
per-thread fake KPCRs and refuses the option, exit code 2. Default `off` until stage 3 passes on the devkit; then
`overlap` becomes the PS Vita's default.

| Mode | Where | Behaviour |
|---|---|---|
| `off` | everywhere | The draw runs on the game thread, as today. |
| `serial` | normal and deterministic runs | The draw thread runs each draw job while the game thread waits. Output must equal `off`'s: hash logs and `--frame-digest-log` match. |
| `overlap` | normal runs only | The game thread hands the job over and goes on. With `--deterministic`, `--ab` or `--record-frames` it is a bad command line, exit code 2. |

## M19-D2 The draw job and its thread

- **The job.** A draw job is DRAW's call followed by every device-wrapper Present (`0x0014D090`) the game thread makes
  before its next DRAW. Both are overridden:
  - DRAW's override posts the job, with ECX, and waits for it (`serial`) or returns at once (`overlap`).
  - The Present wrapper's override, while a job is open, appends "present" to it and returns as the original's
    `RET 4` would, EAX = 0; the caller ignores EAX (`0x00013F30` jumps to `0x00013F5C`).
  - Pacing mode 1's Present (no DRAW before it) runs on the game thread after joining any open job.
- **The thread.** The draw thread is a guest thread of its own. The kernel creates it like any `PsCreateSystemThreadEx`
  thread, with a host routine as its start (spec M14-D5, D6). So it has its own KTHREAD, TIB, KPCR view and TLS area,
  and kernel objects it owns (critical sections the draw enters: the heap's, for the trail records' `malloc`) name it,
  not the game thread.
  - No TLS copy (amended 2026-10-20): no game code reads TLS. `symbols/fs_accesses.csv` lists 24 KPCR reads, all in
    XAPI (`GetLastError`, `SetLastError` and the thread startups); the game's own `fs:` accesses are `fs:[0]`, the
    SEH list, which each thread has of its own. The draw thread keeps its own last error and TLS area.
  - On the PS Vita it is pinned to CPU2 (`HostThreadRole::Draw`, chosen by its start routine): first at priority 120
    below the timer/DPC thread (112) on the same CPU, since 2026-10-23 at 96 alone on CPU2 (M19-D5, "The overlap
    layout"). It waits on a semaphore for its next job; MH3's brief
    spin before parking (wakes of 0.1-1.9 ms) is left for the devkit captures to justify.
- **Its stack.**
  - `serial` runs the job on the game thread's guest stack, at the ESP DRAW's call left. The game thread is blocked in
    the override, so the job writes the same stack bytes the inline call wrote, and stack residue, which the game reads
    (AGENTS, decompiling rules), stays identical.
  - `overlap` runs it on the draw thread's own guest stack.
- **Deterministic `serial`.** The draw thread is a guest thread under the run token (spec M4b-D5): the game thread
  waits on a kernel event, which passes the token, and the draw thread signals it at the job's end.

### M19-D2 amendment (2026-10-20, stage 2): the job is the turn's tail

A job of DRAW alone overlaps nothing: right after it the turn makes the device wrapper's calls (`+0xA8`, `+0xB0`,
`+0x144`, `+0x148`, `+0xB4`, `+0xB8`) and the font's `+0x20`, and MID before it makes the wrapper's `+0x1C8` calls,
SetGammaRamp and FogColor. Each would join at once. So the job is the turn's whole tail, everything after UPD:

- **Split points.** The recompiler's split list (`tools/recomp/recomp.py`, `SPLIT_ENTRIES`) makes three addresses inside
  `0x00013A80` entries of their own: `0x00013B24` (the tail: MID, DRAW, POST, Present, pacing mode 1), `0x00013F1C`
  (the Present decision: `CMP [ESI+0x74],EBX; POP EDI; JNE; CALL [wrapper+0xB8]`) and `0x00013F5C` (the end:
  `game+0x87E0`, `+0x87E4` incremented, `POP ESI; POP EBP; POP EBX; RET`). Code that falls or jumps into an entry
  tail-calls it through its slot (spec M13-D7), so the split translation runs the same instructions in the same order;
  only the slots let an override in. State at `0x00013B24`: EBX = 0, EBP = 1, ESI = game, the caller's EDI, and the
  frame's four dwords (ESI, EBP, EBX saved; the return address into `0x00013F80`). Nothing jumps from the tail back
  into the head (disassembly, 2026-10-20). The loop at `0x00013F80` reads nothing `0x00013A80` returns.
- **`serial`** runs the tail on the worker, which impersonates the game thread on its stack, while the game thread
  waits: hash logs equal `off`'s.
- **`overlap`** at `0x00013B24` on the game thread:
  1. joins the open job (the previous tail), then flushes the deferred frees;
  2. with pacing mode 1 (`game+0x94 != 0`), runs this tail at once on the game thread and returns (loads only);
  3. otherwise captures `game+0x74` (UPD's value, which the tail's Present decision must read), copies the matrix
     stack's state and the frame's four dwords to the draw thread, and posts the tail with the registers;
  4. does the end itself: increments `game+0x87E0` and `+0x87E4` (so the next UPD reads them as it would after the
     inline tail: eight functions read `+0x87E4`), pops ESI, EBP and EBX from the frame and returns.

  On the draw thread the tail runs on its own guest stack. `0x00013F1C`'s override takes the captured `game+0x74`
  instead of guest memory (the next PRE clears it at `0x00013B1C` before the tail would read it), and `0x00013F5C`'s
  skips the increments the game thread made and only pops.
- The stage-1 DRAW and Present overrides are no longer needed.

## M19-D3 Stage 1: serial

Stage 1 delivers the options, the overrides, the thread, the TLS copy and the stack placement, with tests:

- the override pair's call shapes (pops, EAX);
- the job order: DRAW, then each Present, then the next DRAW;
- pacing mode 1's join.

**Pass rule.** Deterministic fast_route213 and `dogenzaka_stage` runs with `--draw-thread serial` write hash logs equal
to `off`'s, from the same warm snapshot (integration test `integration_draw_thread`, on `jsrf-native`).
Every difference is a thread-identity assumption to fix before stage 2; MH3's lesson is that each one shows up here with
unchanged output.

**Instrumentation.** The draw thread counts its `fs:` reads by offset class (`Cpu::fs_base` and `tib_base`, as
`symbols/fs_accesses.csv` classes them) and its kernel calls by import. The `draw thread:` log line names both, so
stage 2 knows every thread-dependent path the dynamic draw takes. The static call tree from DRAW holds only 57
functions and 125 virtual call sites, and touches `fs:` nowhere.

## M19-D4 Stage 2: separating the flows

Stage 2 is a conflict trace on the PC (`jsrf-native`, x64, `JSRF_RECOMP_TRACK_WRITES`). With `--draw-thread serial`
and `--draw-conflicts <file>`:

- every guest page the draw job of frame N reads or writes is marked;
- every write the next update makes to a marked page is logged with its writer (the translated function and site, or
  the override row);
- the trace runs over fast_route213's title window and `dogenzaka_stage`.

Each conflict gets one of these treatments. The table lists those the word-level trace of 2026-10-17 found (facts note
§4; its report, `m18-coupling.md`, sections 5-9 and 13, outside the repository), with the treatment each gets. That
report's verdict for M18 was "no full pipelining": no snapshot of the draw's inputs is possible on the Vita (the
translated draw reads absolute guest addresses through one base, and there is no user-mode copy-on-write), and the gain
is bounded by the draw alone. M19 accepts both, as MH3 does. The overlapped draw reads live state the next update is
rewriting: object poses, particles and trails a step newer or torn. Only the hazards that corrupt shared scratch or
reach freed memory are separated.

Two of the WAW rows below need code before stage 3:
- **`0x00231D40..0x002322E0`**, the output of `matrix::transform_points 0x001BABA0`, is an immediate in 17 functions on
  both sides (`0x00014370`, `0x00015D90`, `0x00016040`, `0x0003A920`-`0x0003B790`, `0x000A6DC0`, `0x000BFF60`,
  `0x000CFCE0`, `0x000D27F0`, `0x000E45D0`, `0x000EB870`, `0x000EDC30`).
- **`0x00264BB4`**, the math library's result dword, is stored by 17 functions. 16 are decompiled rows that store it
  and return the value directly; the 17th, `0x00186A90`, stored it and loaded it back, and is decompiled the same way
  (stage 2 task 2). No function reads it back now, so the two threads' stores to it cannot change a result.
- The transform scratch is addressed by 19 functions (12 translated, 7 decompiled; scan of the translation,
  2026-10-20). Each writes it and reads it back inside one call, so in `overlap`, off the draw thread, each joins the
  open job before it runs (`host_native/runtime/scratch_lock.h`). There is no lock: every join is the game thread
  waiting for the draw, which never waits for the game thread, so no join can deadlock. `0x000A6DC0` keeps the
  scratch's address in its object (`+0x89C`) and may read the other thread's points later; that read is accepted.

The draw side's users of each (the trace names them) are decompiled or overridden to use a per-thread copy; the update
side keeps the original addresses.

| Conflict | Treatment |
|---|---|
| WAW scratch: the matrix stack and its cell (`0x00264C04`, `0x00264C10`), `0x00231D40..0x002322E0`, `0x00264BB4`, `0x00264BD8` | The matrix stack exists twice while a job is open (amended 2026-10-20). The draw thread keeps the real one: the render library caches the real cell variable's address (`0x00154D94` stores a saved record's `current_cell` in the device wrapper at `+0x64` and reads the current matrix through it), so a draw thread on a copy drew from the game thread's matrices (the first PC probes of `overlap`: the title from the wrong camera, its logo and menu missing). The game thread, while a job is open (`xmem::kMatrixCopyTag`), reaches a copy through `stack_global`; the overlap copies the real stack to it at each post and back at each join. Saved records name the real stack's addresses, so each thread restores onto its own stack. The other scratch areas: see the list above. |
| D3D shadow writes from the update (`0x00150970` ORs `0x2000` into `0x0019DED8` and writes `0x0019E22C..0x0019E238`; `SetRenderState_FogColor`; `SetGammaRamp` in MID) | MID's run inside the job since the D2 amendment. Any D3D entry the game thread still makes while a job is open joins first: xd3d8's foreign-entry hook (`set_foreign_entry_hook`) waits for the job and the entry runs as the front's, counted in `joined_entries`. A call the joins' accounting shows to be frequent gets a queue later. |
| D3D calls from the update whose result the game uses (`CreateVertexBuffer`, `D3DVertexBuffer_Lock`, `D3DResource_Release`) | Join, through the same hook. They are rare (loads, creation). |
| Frees of memory the draw may read (task deletion in the late update `0x00011D00`, the trail rings' `0x000147A0`) | Deferred: while a job is open, `game::crt::free` on the game thread queues the block, and the queue is freed after the next join. MH3's `DeferFree`. |
| Destructors that change an object the draw may hold (the late update's deleting destructors, vtable `+0` with argument 1) | Join first: the native late walks call their delete hook (`set_task_delete_hook`) before each killed task's deletion. All five late walks are native for this (`0x00011D00`, and `0x00011DA0`, `0x00011E40`, `0x00011EE0`, `0x00011F80`, the same body with the late method at `+0x14`, `+0x20`, `+0x2C`, `+0x38`; the tick `0x000123E0` calls one of them). |
| Feedback paths (facts note §4 #1-#12: RNG2, particle gating, trails, the look-at matrix, LOD choice, render-library state) | Accepted, one tick apart, unless the trace shows a lifetime hazard (a free or a reallocation), which gets the free deferral. |

**Pass rule.** A `--draw-thread serial --draw-conflicts` run reports every conflict in the table's classes as treated.
The deterministic `serial` runs still match `off`.

## M19-D5 Stage 3: overlap

- The game thread joins the open job at the next DRAW handoff (one frame ahead at most), at the joins of D4, and at exit.
- `draw thread:` log line: jobs; joins by reason (count and ms); the draw thread's busy and spin ms; deferred frees;
  queued D3D calls.
- Window lines add the game thread's waits for the draw.

**Pass rule** (devkit, the title window, Razor profiling and timing builds):

- the game thread's ms a frame falls by at least the update phase's share less the joins;
- the title's fps rises;
- fast_route213 and `dogenzaka_stage` run to their end with no crash, no `TRAP`, and probes that match `off`'s by eye
  (no torn geometry, missing objects or flicker beyond the accepted one-tick feedback);
- a 30-minute free-roam soak runs without a fault.

### The overlap layout (2026-10-23, spec M22 session s8)

Session s8 (the title's heavy window, overlap at 26.0 fps against a 29.9 ms draw and a 12.6 ms update) showed the
38.4 ms frame to be a layout: the draw thread (120) shared CPU2 with the timer/DPC thread (112, 5.5 ms a frame, which
preempts it) and libgxm's display queue (64), and CPU2 ran at 97% while CPU0 and CPU1 ran at 81%. With
`--draw-thread overlap` under `--thread-layout m18` (`host::placement_of(..., overlap_draw)`, passed by
`install_thread_layout`) the draw thread is alone on CPU2 at 96 (the game thread's NORMAL class; only the display
queue's 0.3 ms is above it), and the timer/DPC thread moves to the game thread's CPU at 72: a lower number than the game
thread's NORMAL 96, HIGH 80 and LOW 120, so the audio mixer's DPCs and the vblank callback preempt the update as they
preempted the draw on CPU2; only the game thread's TIME_CRITICAL 64 (short, inside CRI's lock) is above them.
Device (session s9, p52cpu against p46cpu, same heavy window): the draw thread 29.1 ms a frame (26.2 before) alone on
core 2, the game thread 13.2 ms (12.3), the timer/DPC thread 4.65 ms on core 1 at 72; all three cores 95-97% busy (core 2
94%, cores 0 and 1 78-81% before); 42.4 ms a frame against 44.5; steady stretches 28-30 fps against 27-28.

## M19-D6 The glitches, and what a frozen draw state would take (2026-10-20, measurement only)

On the device, overlap ran the title at 25.9 to 27.4 fps against 23.2 off, but with flicker, jitter and torn geometry
everywhere (the user's report). The draw job runs the game's own drawing code for frame N while the game thread runs
frame N+1's update over the same objects, so the draw reads positions, matrices and flags mid-update. No join or lock
can order that: the draw needs the state as it was at the hand-off.

*How much the update writes (PC, a build with `JSRF_RECOMP_TRACK_WRITES`, a write hook installed at the first job that
recorded each 4 KB guest page written while a job is open, by thread; translated stores only, so native hot paths'
writes are missing; not committed):* through the intro, the update writes about 32 pages a job and the draw about 15,
4 of them the same; at the start of the title's heavy window, about 161 pages a job (6.0 MB of stores into them) and the
draw 112 (1.06 MB), 67 of them pages both write. Freezing what the update writes would copy about 645 KB a frame,
about 0.6 ms on the Vita, well under what the overlap gains, but the 67 shared pages say the draw also writes state
the update writes (write-write conflicts that a frozen view alone does not settle).

*The mechanism is the cost.* Translated code, the native hot paths and `xmem::host` reach guest memory through one
base pointer that every thread shares, and the Vita gives user code no page remapping or copy-on-write. For the draw
to read a page's old bytes while the update writes new ones, every guest access would go through a per-thread page
table (the update copying a page's bytes out before its first write in a job, the draw reading the copy), which changes
every memory access in the translator, every native body and every `xmem::host` caller, and adds a table load to
each. That is a milestone of its own; overlap stays off until one is planned.

*Why it is not planned (2026-10-20).* The cheapest form keeps the game thread on the direct base and gives only the
draw thread a page table: at the hand-off the pages the update wrote in the last job (about 645 KB) are copied out,
and the draw reads those copies. But in overlap the draw thread is the limiter (the device's 25.9 to 27.4 fps put it near
37 ms a frame), and a table load on each of its guest accesses (all its translated code, the native walkers and every
`xmem::host` read) costs it the most where the time already goes; at 10 to 20% more per access it gives back most of
the 4 to 6 ms the overlap wins. The 67 pages both threads write are a second, unsolved problem. So the frozen state is
not planned; the title's rate waits on making the game thread's own work cheaper.

## M19-D7 Exact overlap: the draw thread's own view of guest memory (2026-10-23)

**Why now.** The user's target changed on 2026-10-23 to 30 fps presented with the logic at 60 Hz, which fits only with
the draw on its own thread (spec M22, "The direction after s6"). With D5's layout fixed (the draw thread alone on core
2, 59b33e61) overlap runs the title at 28-30 fps, so what keeps it off is D6's tearing alone. The word-level census of
2026-10-23 (`docs/superpowers/notes/2026-10-23-m19-shared-pages.md`) sized that: about 18 KB of words are truly shared
between the update and the draw in the heavy window (10 KB the update writes and the draw only reads: particles,
emitters, object poses and matrices; 4.3 KB of scratch both write; 3.6 KB the draw writes and the next update reads,
646 words of it the billboard records' visibility), on about 118 pages the draw touches a frame. D6's "67 pages both
write" was mostly false sharing on the same pages. The tearing has a second source the hook could not see: the D3D
front staging a vertex buffer the update is rewriting (a `D3DVertexBuffer_Lock` kept while a job is open is replayed at
the join, but the game writes the buffer right after the Lock returns).

**D7.1 The view.** The game thread keeps the direct base. The draw thread reaches guest memory through a page table
`T` (one host pointer per 4 KB guest page: 40,960 entries for the 160 MB block, 160 KB, L2-resident) that maps each
page to the real page or to a private **shadow** of it. Every guest access the draw thread makes goes through `T`:

- the translation: `Memory` (`game/include/game/recomp/runtime.h`) carries `base` and `table`; `load`/`store` compute
  `table ? table[a >> 12] + (a & 0xFFF) : base + a`. The game thread's `Cpu` has `table == nullptr`, so it pays one
  well-predicted branch an access and no load; the draw thread's pays the branch and the table load (the census's
  476k accesses a frame at about 3 cycles: 3.2 ms). The emitted code does not change (it calls `mem.load32`), so no
  `TRANSLATION_FORMAT` change; the emitter keeps its restrict contract;
- the native bodies the draw runs (the material record, the model walker, the billboard group): their accesses go
  through the `Cpu`'s `Memory`, not the global base functions; an audit of `host_native/runtime/*.h` makes it so;
- `xmem::host` (the decompiled rows on the draw thread, `game::global`, the D3D front): `xmem` holds a per-thread table
  pointer, read on the Vita through the fast TLS of `thread_cpu_fast` (TPIDRURO, one load) and on the PC through a
  `thread_local`; null on every thread but the draw thread. A conversion is one table lookup, so a vertex run named by
  one pointer costs one lookup, not one a byte.

**D7.2 The post.** At the hand-off the game thread copies, for every page in the draw's **touched set** (the pages the
draw thread's table recorded in the previous job; about 118, 0.47 MB), the real page into that page's shadow and into
a **pristine** copy (two copies, about 0.95 ms at 1 GB/s on the game thread), and points `T` at the shadows. The
update then writes live memory through any mechanism it likes (translated stores, decompiled rows, native bodies): no
hook on the update is needed, which is what makes this exact for the decompiled code's plain stores. A page the draw
touches for the first time in a job is not shadowed in that job (the first access cannot recover the old bytes); it
joins the touched set for the next post, and the `draw thread:` line counts such first touches a frame: in a steady
scene they must be near zero, and the count is the design's own check.

**D7.3 The join.** The draw's writes landed in shadows. At the join the game thread diffs each touched shadow against
its pristine copy, word by word (about 0.3 ms), and copies only the words that differ back into the real page: the
draw's writes, and nothing the update wrote (whole-page copies would clobber the update's writes on falsely shared
pages). So the next update reads the draw's visibility results one tick late and consistent, D5's accepted one-tick
feedback; scratch words both wrote take the draw's value, which the census says neither thread reads from the other.
Deferred frees (the update frees a page the draw's job still uses) stay as they are: the real page is not reused before
the join, so the copy-back cannot land in a reused page. D2's matrix-stack copy (`xmem::kMatrixCopyTag`,
`copy_thread_stack`) becomes a special case of the shadows and is removed with D7, not kept beside it.

**D7.4 The front.** The front's views are host pointers formed through the draw thread's table, so a staged copy
reads the snapshot. A run named in place (D4.11, the resident vertex buffers) is named only when none of its pages is
shadowed, since the GPU reads the real pages later; a run with a shadowed page is staged as a copy. Dynamic buffers
the update rewrites each tick are therefore copied, which is what the resident rule does with them today.

**D7.5 Costs against the 30 fps budget.** Draw thread 29 + 3.2 = about 32 ms of 33; game thread 13 + 1.3 (the post's
copies, the join's diff) = 14.3 a tick, 28.6 for two ticks beside the DPC thread's 4.7 on core 1. Both fit only if the
recorder's 17 ms a frame comes down (spec M22, sessions s9-s11: the three cores are at 95-97%); D7 and that work are
built together.

**D7.6 Verification.** Unit tests on a fixture guest block: the table maps, the post copies, the join copies back
exactly the written words and nothing else, a first touch is counted and shadowed next time, a run with a shadowed page
is staged. On the PC, overlap against `serial` at fixed probe frames of the title: the images may differ only where the
one-tick visibility lag shows, which a pixel-difference threshold and the eye both check; a `--overlap-page-census`
run reports zero first touches in the steady window. On the device: D5's pass rule (fast_route213 and `dogenzaka_stage`
to the end, probes with no torn geometry, missing objects or flicker beyond the one-tick feedback, the 30-minute soak),
Razor's thread table for the draw thread's and game thread's ms a frame, and the fps and ticks/s of the heavy window
with `--catch-up 2 --overlap-skip-draw on`.

**D7.7 Order of work.** (1) `Memory` with the table and the branch, the game thread unchanged; the HEAD arm must not lose
0.5 ms on the device. (2) `xmem`'s per-thread table and `game::global` through it. (3) The native bodies' accesses
through the `Cpu`'s `Memory`. (4) The touched set, the shadows and pristine copies at the post, the diff and copy-back
at the join, the counters, the matrix-copy special case removed. (5) The front's view rule. (6) The tests, the PC probe
comparison, the device session. Overlap's default stays off until D5's pass rule holds with D7 on.

### M19-D7 as built (2026-10-23, PC; the device session follows in spec M22)

What the code decided where D7 left a call open, and where its numbers were wrong. The mechanism is `libs/xmem/include/xmem/view.h`
(the `View`: the 65,536-entry page table, one `touched` and one `live` byte a page, the shadow pool's description),
`host_native/runtime/draw_view.{h,cpp}` (`DrawView`: the post, the join, the pool) and `host_native/runtime/draw_overlap.cpp`.

- **Where the table pointer lives.** `DirectMemory` (the translation's and the native bodies' `Memory`) reads the thread's table in its
  constructor and branches on it at each access; `table_ == nullptr` on every thread but the draw thread. The pointer is
  in TPIDRURW on the Vita (a value of 4,096 or more is the `View`; below it a thread tag), in a `thread_local` elsewhere.
  `xmem::thread_tag()` and `kDrawThreadTag` stay what they were.
- **Four ways to reach a guest address, one rule each** (D7.1 said "`xmem::host` goes through the table" and that is not safe: a
  host pointer to an object, an array or a byte run reaches past its page, and the pool's slots are not neighbours):
  1. `DirectMemory`, and the runtime's `load32`/`store32` (`xmem::view_host`): one access through the table; the page is marked touched.
  2. `xmem::host<T>` for a `T` that opts in with `xmem::SnapshotType<T>` (the matrix library's `Matrix`, `Vector3`), and
     `xmem::view_object<T>` (which `game::global<T>` uses for a scalar wider than a byte): a pointer into the shadow, with the
     pages of `sizeof(T)` marked; an object across pages that are not contiguous in the view is made live instead.
  3. `xmem::host<T>` for any other `T` (bytes, `void`, a scalar or a structure that may head an array or be larger than a page): a
     pointer to the **real** memory, and its pages become **live**: never shadowed from then on, and a shadow the page has is merged
     into the real page first (`View::revoke`). That is what every host pointer did before D7.
  4. `xmem::host_run(address, bytes)` (marks every page, returns a pointer only when the pages are one contiguous run, else
     nullptr) and `copy_from_guest`/`copy_to_guest` (page by page): the snapshot, for the D3D front.
  `xmem::guest()` turns a pointer into the pool back into its guest address.
- **The pool** (`DrawView`): 512 slots of 4 KB for shadows and guards (4 MB), and as many for the pristine copies, allocated once at
  the first post. Touched pages up to `kGapPages` (2) apart become one run (the pages between are shadowed too); each run has
  `kHaloPages` (2) guard slots after it, copies of the following pages, so an access or an object that extends past the run's last
  page reads a snapshot, not a neighbouring slot. A page that is not committed is never shadowed, and a shadow whose page was
  decommitted meanwhile is dropped at the join.
- **Never shadowed:** the draw thread's guest stack and block; the kernel's memory (the low pool, the first 32 MB of the arena, and
  the kernel-state slot), which every thread's kernel calls change; the page of D3D's vblank counter (0x00265000), which the vblank
  callback increments on the timer thread while the draw runs (the trace found no other thread writing a page the draw reaches).
- **Not every touched page is shadowed** (D7.2 estimated 118 pages): on the PC the heavy window's draw **touches 600 and more
  pages a job** (that census counted stores only), and copying them twice at each post would take about 5 ms on the Vita. The join
  therefore notes, for each shadowed page, whether the update (the real page against the pristine copy) or the draw wrote it, and a
  page unwritten for `kStaticAfter` (3) jobs in a row is left out of the next posts (the draw reads it live, as before D7) and put
  back by every `kProbeEvery`-th (16th) post. The steady title job shadows about 20 pages.
- **The heap.** The draw thread runs the heap rows (`xapi::allocate`, `free_block`, `reallocate`, `block_size`, `extend_heap`) with its
  view suspended (`xmem::ViewSuspend`): the heap and its critical section are shared with the update, so they act on the real memory,
  and a block the draw allocates is then made the draw's view too (`xmem::resync_view`, so a HEAP_ZERO_MEMORY block reads zero in a
  shadowed page). The draw's frees are **kept until after the join's copy-back**, like the update's (`deferred_free.h`): a free
  writes the heap's links into the freed block, and the copy-back of the draw's earlier writes to that block would overwrite them.
- **The matrix stack's copy stays.** D7.3 said the shadows subsume `kMatrixCopyTag` and `copy_thread_stack`. They do not: the stack's
  globals (0x00264BF8..) and its block lie on pages that host pointers also reach, which are live, so the draw and the update would
  share the stack and trash each other's cell pointer (the first PC runs without the copy crashed in `f_000BDE30` within seconds, the
  matrices' diagonal 1.0f stored through a wrong cell). D2's copy is kept beside the shadows.
- **The join** diffs a shadow against its pristine copy word by word, copies the differing words (nothing the update wrote is
  undone), counts them, and puts the table back. A word both threads wrote takes the draw's value.
- **The front (D7.4).** `Shadows` (the D3D globals) read through the view when they are guest memory; `plan_draw` takes the draw's
  indices and vertex run from the snapshot (`xmem::host_run`, else a page-by-page copy into a scratch the packet's views are valid
  in), and names a run in place only when none of its pages has a shadow (`xmem::run_is_real`). On any other thread the front is
  what it was (the recorder-mode identity tests are unchanged).
- **Verification harness.** `--draw-view on` (with `--draw-thread serial`) gives the serial worker the same view and snapshots, and
  flushes the job's writes before the per-frame hash; nothing writes the real pages meanwhile, so the hash log must equal `off`'s.
  It found the pointer-extent cases above (the hash log first differed at frame 2, then 9, then not): 150 virtual seconds
  (8,992 frames of `new_game`) are hash-equal with the view on.
- **Log line:** `draw view: <posts> posts, <pages> pages a post (<guards>), <first touches>, <overflow>, <unmapped>; <words> copied
  back; post <ms>, join <ms> a job`.
### M19-D7: built on the PC, refused by the Vita's memory (2026-10-24)

D7 was built and verified on the PC (branch `claude/d7-shadow-view`, commit `af62d9f6`; not on main) and its step 1 failed on
the devkit: **the table branch in every translated access doubles the translated code, and the Vita cannot boot it.** D7.1's
"one well-predicted branch an access and no load" counted time, not bytes.

- Device (session s15, 2026-10-24, p56cpu = the D7 build with `--draw-thread` off): the translation's text and read-only data
  grow from 11.94 MB (p46cpu, p52cpu) to 23.72 MB (+11.8 MB, +99%; the SELF 41.5 to 53.6 MB). The log says `free user 9437184`
  before the renderer for p46cpu (and `free user 0` after GXM's own allocation) and `free user -2097152` for p56cpu, then
  `rhi: GXM initialize failed: 0x805B0002`: the game does not start, with or without overlap. So the game thread's ms against
  p46cpu's legs cannot be read, and D7 needs a different mechanism for the translation. The device has about 9 MB of
  headroom in all; any per-access code in the whole translation (one instruction an access is about 4 MB) is out.
- What the PC showed (x64 debug, `--renderer null`):
  `--draw-thread serial --draw-view on --deterministic` (the serial worker with the same view and snapshots; the frame hash is
  taken after the job's writes reach the real pages) is hash-equal to `off` over 150 virtual seconds (8,992 frames of
  `new_game`), `integration_native` (1,368 s) and `integration_diff` (733 s) pass, `--draw-thread overlap` runs 120 s with no
  TRAP in 14 of 14 runs, and the title's probe frames at 1200, 1300 and 1400 are intact (no torn geometry; the intro's wipe
  bars are the game's, serial shows them too). Free-running overlap and serial differ at a frame number by the game's own
  timing, so the images cannot be compared pixel for pixel.
- What D7 got wrong, from that build:
  1. **A host pointer cannot be given the snapshot.** `xmem::host<T>` to a byte, a scalar that heads an array, or a structure
     larger than a page reaches past its page, and the pool's slots are not neighbours: the first PC runs crashed in the
     task list's radix sort (a 33 KB structure), in `index_range` (a 16-bit index pointer scanned the pool's end) and in the
     matrix library. The build gave `xmem::host<T>` the real memory and made its pages *live* (never shadowed) for every `T`
     but an opt-in `xmem::SnapshotType` (`Matrix`, `Vector3`), kept the snapshot for `DirectMemory`, `view_object<T>` (used
     by `game::global<T>` for scalars) and `host_run(address, bytes)` (the D3D front), and added a guard of two pages after
     each run of shadows and a fill of gaps up to two pages.
  2. **The shadows do not subsume the matrix stack's copy** (D7.3): its globals and block share pages with data host pointers
     reach (live pages), so the draw and the update shared the stack and trashed it (`f_000BDE30` read the identity matrix's
     1.0f as a pointer within seconds). D2's copy stayed.
  3. **The touched set is not 118 pages.** That census counted stores. The draw touches 600 and more pages a job in the heavy
     window (it reads geometry, textures and tables); copying them twice at each post is about 5 ms on the game thread. The build
     shadowed only pages something wrote (the join compares the update's and the draw's writes with the pristine copy; a page
     unwritten for 3 jobs is left out until a 16th-post probe), about 20 pages a job.
  4. **The heap and the kernel are shared state.** The draw's heap calls had to run on the real memory (the heap's critical
     section lives in guest memory), its frees to wait for the join (a free writes links into a block whose old shadow the join
     would copy back over them), and the kernel's pool, the draw's stack and the vblank counter's page never to be shadowed.
- **What the next attempt needs:** the table branch only in the functions the draw runs (its call tree: the census's functions
  and the native bodies), emitted as a second `Memory` type by the translator and a function list like `--hot-list`, so the
  update's 85% of the code keeps `DirectMemory`; the translation grows by the draw tree's share of the accesses (about a
  seventh) instead of all of it, which a measured Vita build must show to fit in the 9 MB. The mapping, the post and the join,
  the pointer rules and the serial hash harness of the branch carry over unchanged.

### Where the Vita's RAM goes (measured 2026-10-24, p46cpu title route and Dogenzaka, session s15 logs and earlier)

Memory is D7's binding constraint, so before any translator work this is what the logs say (`game-final.log` of
`JSRF-prof-cpu-m22-o-p46-head-20261024` for the boot and the title; the p12cpu/p13cpu/p15cpu Dogenzaka runs for that route):

| What | MB | Source |
|---|---:|---|
| free user memory at boot, before the guest block | 194.0 | `Vita memory before guest block: free user 203423744` |
| the guest block (reserved and backed at once: `xplat_vm_reserve` allocates real memory) | 161 (consumes 169) | `guest block: 161 MB`; free user 34.6 MB after it |
| of which: the image region below the arena (the XBE's sections end near 0x00300000) | 32 reserved, about 3 used | `kImageEnd = 0x02000000` |
| of which: the arena (128 MB reserved) | peak committed 94.0 MB (title route to frame 3,100), **101.3 MB (Dogenzaka)**; highest end 0x08720000 / **0x093B2000** (guest) = 105 / **116 MB** into the arena | `arena budget: peak ...` |
| free user memory before the renderer (after the host heap, stacks, the frame arenas 3 x 8 MB USER_RW_UNCACHE, recording storage) | **9.4** | `Vita memory before renderer: free user 9437184` |
| free user memory after GXM's own allocations | 0 | `gxm memory: free user 0` |
| translated text + rodata | 11.94 (SELF 41.5) | `arm-vita-eabi-size` on p46cpu |
| host heap (newlib) | 32.8 obtained at peak, 19.5 in use in the heavy window; budget 40 | `Vita heap slow execute ended` |
| GXM CDRAM and contiguous pools | separate (CDRAM 117 MB and contiguous 27 MB, 8.4 and 18.9 MB left) | `gxm memory:` lines |

So the headroom is 9.4 MB at the renderer's start and GXM then takes the rest; a build that is 2 MB over fails at GXM
init. The arena's high-water mark is **not** well under 128 MB (Dogenzaka reaches 116 MB into it), so shrinking the arena
frees at most about 8 MB. The cheaper block is the image region: the arena sits at 0x02000000 on every host (M14-D1, so the
hybrid host and the PC hash logs agree), which leaves about 29 MB of the 161 MB block for an image that needs about 3.

Proposed M14-D1 amendment (not built): on the Vita the block's layout is a build constant, the image region 4 MB
(0x00400000) and the arena at 0x00400000 with its size fixed at 120 MB (the Dogenzaka peak of 116 MB, plus 4 MB), the kernel-
state slot after it. That is a 125 MB block for 161 MB: about **36 MB freed** (29 from the image region, 7 from the arena),
four times the 9.4 MB of headroom. A guest allocation past the arena's limit already fails in the arena (`GuestArena`,
`STATUS_NO_MEMORY` and the `arena:` high-water line); the amendment adds a log line naming the limit and the request when one
fails, never a silent null. Guest addresses differ between the Vita and the PC with it, which only the lockstep hash
comparison reads (a Vita run is not hash-compared with a PC run); every constant that spells 0x02000000 or 0x0A000000
(`kArenaBase`, `collision_gather_install.cpp`'s static_assert, `draw_view.cpp`'s kernel exclusion, the resident-buffer map)
becomes the layout's.

### M19-D7 step 2: page-table variants of the draw's functions only (built 2026-10-24)

The table branch is now in a second translation of only the functions the draw thread runs; `DirectMemory` is plain again.

- **Mechanism.** `tools/recomp/recomp.py --view-list <file>` (`JSRF_RECOMP_VIEW_LIST`, a file of hex addresses outside the repository,
  like the hot list) writes each listed function twice: `f_X` as before and `f_X_v`, the same text over `ViewMemory` (cpu.h: the
  table-aware class, whose constructor reads the thread's table), whose calls of a listed callee go through the callee's view slot
  (`JSRF_RC_CALL_V`, `fn##_vslot`) and whose indirect calls through `call_indirect_at_site_view`. `DispatchEntry` gains
  `view_function` and `view_slot`; `set_override` writes both slots (an override is host code that reaches memory through
  xmem); `call_indirect` on a thread with a table reads a view table parallel to the indirect-call table (128 KB more for
  32,768 buckets); natives that call a translation on the draw read the entry's view slot (`entry_function`, the model
  walker's and material record's helpers, the billboard group, the task walk's draw calls, the scratch wrappers). The draw
  thread starts the tail's `f_00013B24_v`. The native bodies the draw runs use `ViewMemory`; the update's walks keep `DirectMemory`.
  `TRANSLATION_FORMAT` is 10, `tests/recomp/generated/` is regenerated with a view list (`tests/recomp/fixtures_view.txt`: `add_args`
  and `double_sum`), `tools/recomp/test_recomp.py` and `tests/game/test_recomp_fixtures.cpp` cover a function compiled both ways and
  dispatched per thread, an override replacing both, and the view slots.
- **The list.** A `JSRF_RECOMP_VIEW_AUDIT` build (PC) makes each function's `Memory` note the function when it starts on a thread
  with a table without a variant, and `--draw-function-census <file>` writes them at exit (`--draw-thread overlap`, or serial with
  `--draw-view on`; a census run shadows nothing). Three overlap runs of the user's game with an empty list gave 231
  (`fast_route213`, 60 s), 241 (`garage_free_roam`, 170 s) and 328 (`dogenzaka_stage`, 430 s) functions, 327 together
  (3.6% of the 8,982 translated). With that list, the same three routes note **none** (the draw's call tree is closed over
  them), except that the first run with the list showed nine functions the scratch wrappers called through their saved direct
  function; the wrappers now keep the entry's view variant too.
- **Size on the Vita** (arm d7v1cpu, commit 9d3a6526; `arm-vita-eabi-size`): text+rodata 11.94 MB (p46cpu) to **13.54 MB, +1.60 MB
  (+13%)** (against +11.8 MB, +99%, for the branch in every access); data+bss +0.13 MB; the SELF 41.5 to 43.4 MB. The headroom at the
  renderer's start was 9.4 MB, so about 7.8 MB remains before the shadow pool (256 slots: 2 MB of shadows and 2 MB of pristine
  copies from the host heap, which peaked at 32.8 of its 40 MB budget) and the View (450 KB). It fits without the M14-D1 block-size
  change; that change stays a proposal.
- **PC checks of the variant build:** overlap runs 30 s in 5 of 5 runs with no TRAP, and `--draw-thread serial --draw-view on` is
  hash-equal to `off` over 150 virtual seconds.

### M19-D7 step 3: the dynamic view, and where it stands (built 2026-10-24; checkpoint not met)

**Decision (main session, 2026-10-24): no address sets, on either host.** Only the function list is offline, as a code property
the PC audit proves. The view (`libs/xmem/include/xmem/view.h`, `host_native/runtime/draw_view.{h,cpp}`) records the rest itself:

- *Shadows* = the pages the table-aware code touched in the previous job (a byte a page, set by `view_pointer`). A page touched
  for the first time in a job is read and written in place for that job and counted (`first touches`).
- *Copy-back* = the words the table-aware stores wrote (a dirty bit a word, set by `ViewMemory::at_store`). The first store to a
  word saves the word's old value (`old_words`, no pristine page copy). At the join a dirty word is copied unless the real word
  differs from its old value (the update wrote it too): the update wins and the conflict is counted. A dirty-slot list makes the
  join visit only slots with stores.
- *Publish*: the D3D front reads guest memory in place on the draw thread, so every `check_front_entry()` calls
  `xmem::publish_view()` (one byte test with the overlap off), which copies the dirty words to the real pages and keeps the shadows.
- *Function list* (`tools/view_list.py`, 305 functions, 86 decompiled rows run as their translation's variant): the PC audit
  (`JSRF_RECOMP_VIEW_AUDIT`) names every function that reaches a shadowed page without a table access; the list grows until the
  audit is empty. Title route: fixpoint at iteration 4 (host sites remaining: the D3D front's `SetTransform`, `SetGammaRamp`, the
  `stream_zero` allocation query and the CRT helper `game::recomp::host`, all reading in place, which publish covers). Each
  audit run now rewrites its file every 5 s, so a crash still leaves what it found. Dogenzaka's loop was started and is not finished.
- Pool 768 slots (the title shadows about 340 pages a post, 4400 candidates a run are unusable, read-write pages only).

**Measured on the PC** (title route, 100 s): the overlap run makes about 160 000 table accesses a job; first touches 62 to 87 a
job, conflicting words 6500 over 6261 posts in the serial run (about 1 a post) and about 212 a job in the first overlap run.

**Measured on the Vita (devkit, session s14, commit 862380ed, arm d7y2, no strict bank, title heavy window 1171-1441):**

| run | fps | game thread (ms a frame) | note |
|---|---:|---:|---|
| p46cpu, no overlap | 24.18 | 40.81 | the gate's reference |
| d7y2, no overlap | 24.25 | 40.71 | gate met: -0.10 ms against the 0.5 ms limit |
| p52cpu, `--draw-thread overlap` | 29.01 | | the control |
| d7y2, `--draw-thread overlap` | 7.59 | | draw 114 ms; `VertexBoundsScan` 17.9 ms and kernel time on the render thread |

So the gate holds (the cold-path front and the single-flag overlap-off path cost nothing) but overlap with the view does not
run: 7.59 fps against 29.01, far outside p52 minus 2. **The checkpoint is not met; D7 stops here until the main session decides.**

**What is unsolved.**
1. d7y2 was built before the publish call existed. Its front read stale vertex and index bytes in place (the table-aware stores
   sat in shadows), which explains the vertex-bounds scan blowing up. The publish build was only run on the PC.
2. Serial `--draw-view on` with publish runs to the end (exit 0) but its frame digests first differ from the no-view run at frame
   1555 (before publish: crash, then a difference at 1109). Something still writes or reads a shadowed page outside the list and
   outside publish; the 6500 conflicting words in a serial run, where no update runs beside the draw, mark the writers: code that
   stores to a page the view shadows without a table access (the front's in-place writes, a native body, a non-listed CRT helper).
3. The audit finds readers by what the title route and Dogenzaka reach; it cannot prove a list complete for a route not run.
4. No probe-frame comparison for tearing was possible with the 7.59 fps build.

**Next, if D7 continues:** run the serial+view hash against the no-view hash with the audit extended to stores by non-view code
(trap on a store to a shadowed page, name the writer), fix to digest equality on both routes on the PC, then one device session
with the publish build (expect the vertex-bounds blowup to be gone), then probe frames.

#### M19-D7 step 3, final state (2026-10-24, D7 stopped by the checkpoint rule; code on branch `claude/d7-shadow-view`, not on main)

- **Function list.** The overlap audit ended at 305 translated functions, 86 decompiled rows run as their translation's variant and 6 native
  entries with view slots. The store trap (serial run, shadowed real pages read-only during a job, `JSRF_VIEW_PROTECT=<log>` in a
  `JSRF_RECOMP_VIEW_AUDIT` build) grew it to 444 addresses and 92 rows: the title route added `f_00013F5C` and the `f_0013FAD0` chain, the first
  Dogenzaka pass added the rows `text::measure` and `matrix::set_translation` and `0x001BB430`. The trap also logs stale table-aware loads
  and, with `JSRF_VIEW_WATCH=<guest address>`, every view event on one word.
- **Title route: exact.** Serial `--draw-view on` against no view, 100 s warm run: hash log equal, frame digests equal, 0 conflicting words, exit 0.
  Two things made it so: `run_adapter` publishes the draw's dirty words before every host, kernel or D3D entry on the draw thread and pulls a
  128-byte window at each pointer argument after it (the entry's out-parameters), and the trap's list.
- **Dogenzaka: not exact.** `dogenzaka_stage`, 520 s: hashes and digests equal for frames 1 to 7279, then the view run crashes in the job of frame
  7280 (`f_00101600_v` reads `[esi+0x88]` = 0 of the object at 0x05CB4CB0; the real word is nonzero, the shadow's is 0 at every post).
  The class: translated functions that call malloc and initialise the new object through `DirectMemory` (`f_0004A8F0`, `f_0015F2D0`, called
  from `f_00101600_v` as plain, non-variant functions) write real memory while the draw reads a stale shadow of the same page. The trap missed
  them because it de-duplicated by the writing instruction, so the heap's `allocate_block` store under a second caller was hidden; it now keys on
  the writer plus its 14 caller frames (committed on the branch, never run to a fixpoint).
- **Gate (overlap off, title heavy window, d7y2):** game thread 40.71 ms a frame against p46's 40.81 (-0.10 ms, limit 0.5); fps 24.25 against 24.18.
- **Overlap+view on the device: 7.59 fps** (probe run 6.68) against p52 overlap 29.01; draw thread 114 ms, `VertexBoundsScan` 17.9 ms a frame on the
  render thread, kernel time high. The cause is unconfirmed. The build predates `publish`/`pull`, so stale in-place reads by the D3D front are
  the likely cause, but no device run has tested that.
- **Costs measured on the Vita:** overlap-off path nothing measurable (gate above); the title post/join on the PC cost 0.40 ms and 0.07 to 0.22 ms
  a job, about 340 pages shadowed a post and 4800 words copied back a join; the device's join showed in the census at `DrawView::join` 3.6 ms a
  frame (overlap run, before the dirty-slot list).
- **If resumed:** (1) run `prot_loop.sh` (scratch, outside the repo) on Dogenzaka until it reports a fixpoint, adding each variant its stacks name;
  (2) rebuild `x64-view` with that list and run `det5.sh g0` (no view) and `g1` (`--draw-view on`): hash log, digests and 0 conflicts must be
  equal over the whole 520 s; (3) title again; (4) build the publish arm (`p59cpu`) and run the gate, overlap+view without the strict bank against
  p52 overlap, and a probe-frame run, reading fps, the draw thread's rows (is `VertexBoundsScan` back to its serial cost), first touches, conflicts
  and copied words a job.

#### M19-D7 step 4: Dogenzaka exact through the view on the PC; overlap+view still crashes at the stage load (2026-10-24, session of the resume)

- **Serial equality, `--draw-thread serial --draw-view on` against `--draw-view off`** (one build, the final list: 405 translated
  addresses and 100 decompiled rows): `dogenzaka_stage` to its end (31,169 frames), `fast_route213` (120 s, 7,194 frames) and the title
  (`new_game`, 100 s, 5,995 frames): frame digests equal, hash logs equal beyond their two header lines, 0 conflicting words, exit 0.
- **The store trap re-arms.** The trap used to open a faulting page for the rest of the job, so the first writer of a page hid every other
  writer of it and the fixpoint it reported was false. It now closes the page again after the one instruction (trap flag). A run with the
  pages protected is a different run (its digests leave the unprotected run's at frame 13,697 instead of 21,519), so the list is grown with
  `JSRF_VIEW_NOPROTECT=1`: the stale-read check and the read audit without the protection (fixpoint at iteration 2: 0 stale reads, 0
  violating functions). `JSRF_VIEW_STALE_ALL=1` logs each stale read with its job; the audit file is rewritten when a site is first
  recorded, so a crashing run leaves it.
- **Three root causes fixed.** (1) `resync` (a heap block, a host call's out-parameters) left the join's old word at the post's value, so the
  draw's later store to the word counted as a conflict and was dropped (227,465 conflicting words; the one differing global at frame 21,520
  was a float the draw had stored). resync now sets the old word to the real word it copied. (2) The D3D front zeroed texture and surface
  blocks in place under shadows that still held the freed block's bytes; it now pulls them. (3) A guest routine the host calls on the draw
  thread (the vblank callback or a DPC run as the clock moves) reads and writes the real pages; it now publishes first and pulls every shadow
  after. The list itself grew from the real-run audit (the model walker's caller chain f_000FC370, f_000FD190 and others that ran plain).
- **Probes** (title flyover on `fast_route213`, `sdlgpu`, frames 1200, 1260, 1320, 1380, 1430; paced, not deterministic): two runs of
  `--draw-thread off` are identical; the overlap+view runs agree with each other (0.01 to 0.8% of pixels); overlap against off differs by 9
  to 30% of the pixels, and side by side (1380, 1430) it is the same scene at a shifted camera time, with no torn geometry and no missing
  object. The join-based overlap with an empty list varies more from run to run than the view's does.
- **Overlap+view crashes at the stage load.** On the PC, `--draw-thread overlap` with the list dies at every try about 27.7 s in, as Stg00
  starts to load (frame about 1550): the draw thread's task walk (`f_00011220_v`) reads `[esi]` of the object at 0x04E9FEA0 as 0 and
  calls through it. The same run with an empty list (the join-based overlap) and the serial run do not crash, so it is a live read of a
  page the update changes. Evidence for the cause: the summary's `over the pool` count is large (276,026 pages over 1,381 posts at the
  title) while the pool is 768 slots; the candidates come in ascending page order, so when a post has more than 768 the heap pages (the
  task nodes, high addresses) are the ones read in place.

#### M19-D7 step 5: the pool, the device and the verdict (2026-10-25; sessions d7-s20 and d7-s21, Razor's thread table, heavy window 1171-1441)

- **The pool was not the cause of the crash.** The 768-slot pool overflowed on the PC (276,026 pages over the pool at the title), and a
  4096-slot pool still crashed at the same stage load. The measured need of one post is a peak of 2,051 pages (the title's heavy
  window and the stage load of `fast_route213`) and 1,806 (Dogenzaka serial, 31,169 posts), a mean of 377 to 754; 0 posts over a
  2304-slot pool. `kShadowPoolPages` is 2304 (the peak plus 12%); when a post has more candidates than the pool, the pages touched in
  the most jobs in a row go first (unit-tested), then the rest by address. The summary line now reads `N over the pool in M posts, peak P
  pages needed` and a device run must show 0. Pool and old-word array are 9.4 MB each: the Vita's heap (`kHeapBytes`) went from 40 to
  60 MiB, because arm p64cpu (pool 2304, heap 40 MiB) died in the heavy window with `Vita allocation failed: newlib heap 41,828,352
  obtained, 41,811,968 in use`; 33.5 MB of user memory were free after the renderer, 13 MB are now.
- **The crash, narrowed.** At the crash the faulting object (guest 0x05F53D10, vtable word 0 in the draw's shadow, `0x001C4390` in the
  real page) is one the update was constructing at that moment: four frames of the update's stack hold its address. A page of the
  draw's snapshot holds the node as it was at the post (zero, just allocated) while the link to it was read from a page the draw
  reads live. Pages are read live when no job touched them before (first touches), when they are excluded (the matrix and D3D globals)
  or when they are unusable; shadowing the pages of small blocks allocated in the last 256 posts did not stop it (reverted). The
  snapshot is exact for what the last job touched; a scene change (the stage load builds objects on pages no job has seen) is
  where the live reads meet the update's writes. Serial runs (the update waits) are exact; overlap is not, and no shadow set
  chosen from the previous job can make it so.
- **Device, arm p65cpu** (commit f7e2ea83: pool 2304, heap 60 MiB; the p64cpu session d7-s20 read the same except the heap), fps and ms a
  frame in the heavy window, Razor's thread table, `fast_route213`, no strict bank:

  | Leg | fps | game thread | draw thread | note |
  |---|---:|---:|---:|---|
  | p46cpu control (s21, before and after the gate) | 24.56 | 40.54 and 40.90 | | the gate's reference |
  | p65cpu, overlap off (the gate) | 24.2 to 25.4 | **41.02** (+0.30 against 40.72, limit 0.5) | | met; s20's p64cpu leg was 41.05 against 40.48 (+0.57, the heap's 40 MiB build; one session apart) |
  | p52cpu `--draw-thread overlap` (control) | **29.12** | 12.97 | 28.97 | |
  | p65cpu `--draw-thread overlap` | **4.92** | 53.5 | **160.2** | TRAP at the stage load (`no translation at 0x00000000, called from 0x0001123E`: the PC's crash) |
  | p65cpu overlap with `-ProbeFrames` | 4.68 | | | the same TRAP; the probes before it are below |

- **Where the draw thread's time goes** (p65 overlap, per frame of 203 ms): `<SceLibKernel>` 81.6 ms over all threads, 74.2 of it at one
  libc address (against 9 in p52: a copy loop nothing in the census names), `VertexBoundsScan` 21.3 on the render thread, `DrawView::copy_dirty`
  14.7, `resync` 4.6, `run_adapter` 3.6; on the game thread the post alone is 9.84 ms a job (435 pages, 1.7 MB: the Vita copies at about
  175 MB/s) and the join 0.68; 692,253 conflicting words (451 a job). The PC's post is 0.28 ms and its join 0.09. The page copies and the
  per-word publishes that cost 4% on the PC cost most of a frame here, and the view's loads and stores are not free on the A9 either.
- **Probes (device, frames 1200, 1260, 1320, 1380, 1430 before the TRAP):** frame 1200 shows vertical black bars and white strips
  across the scene, 1380 is clean, 1430 has lost the title menu and logo. (Correction, D8 checkpoint 1b: the bars at 1200 are the game's own wipe-in of
  the logo, which the serial run shows too; they were not tearing.) The PC's overlap probes (same frames)
  were intact, so the device's lag and the slow frames make the tearing visible.
- **Verdict (M19-D5's pass rule).** `--draw-thread overlap` with the view is **not met**: `fast_route213` does not run to its end (a TRAP at
  the stage load, on the PC and the device), a probe shows torn geometry, and the heavy window runs at 4.9 fps against p52's 29.1. The
  Vita's default stays `off`; p52's join-based overlap (29 fps, tearing at its 67 shared pages) is the other option and has the
  same tearing. What D7 reached: exactness of the serial view on three routes to their ends (the proof that the shadow bookkeeping, the
  list and the audit are right); what it did not: a concurrent snapshot that holds at a scene change, and a cost the A9 can pay.
- **What would be next** if the project continues it: no snapshot taken from the previous job's pages can be exact at a scene change, so
  either overlap joins the draw at scene changes (the stage load, the run list's schedule/unschedule, which is the join-based
  design plus the view for the steady scene), or the draw's reads become a copy-on-write of the whole heap region the update changes
  (a write barrier on the update, 2.6 ms a tick by the census's estimate). The 74 ms libc loop needs a call-graph capture to be
  named; the post's 435 page copies need a bandwidth the Vita's memcpy does not give (a dirty-page list from the update's heap
  and stack writes would copy only what changed).

## Not in this milestone

- Making the draw phase itself faster than 16.7 ms.
- Splitting the draw across more than one thread.
- Any change to deterministic mode's exactness.

## M19-D8 The shared words, handled by name (2026-10-25; the design after D7's device verdict)

D7's device numbers (steps 4 and 5) close the page-granular view: the post copied 435 pages (1.7 MB) a job at the
Cortex-A9's 175 MB/s, 9.8 ms on the game thread; the draw thread spent 160 ms a frame, 74 ms of it in one libc routine
and 14.7 in `copy_dirty`; and a snapshot taken from the previous job's pages cannot be exact at a scene change (the
null-vtable TRAP at the stage load, on the PC and the device). The word census (`docs/superpowers/notes/2026-10-23-m19-shared-pages.md`)
had said why: 18 KB of shared words on 106 pages, so a page design copies 424 KB of address space for 18 KB of data.
D8 keeps p52's join-based overlap (29.1 fps, draw thread 29.0 ms, game thread 13.0 ms) and removes its tearing by
handling each class of the census by name, with hand-written code where the readers are ours and a measured copy where
they are not:

1. **Scratch (4.3 KB, 8 pages): a private buffer per thread.** The MMATRIX point transform's static output buffer
   (`0x00231000`-`0x00232FFF`; the update's `0x001BABA0` against the draw's `0x0014C300`, `0x0014C4C0`, `0x00014370`) and
   the transform scratch `0x001BA950` (already joined by `scratch_lock`): the draw thread's helpers write and read a
   buffer of their own. These are decompiled rows and native hot paths, so the buffer's address is a per-thread
   parameter of ours; nothing is copied and the bytes the game later reads from the original buffer are the update's,
   as in the serial run (the hash compare checks).
2. **Snapshot (10 KB, 73 pages): copied at the post, by structure.** The emitter and particle objects
   (`0x08010000`-`0x08020000`; the update's `0x00062F50` writes, the draw's `0x00064E30` reads) and the drawn objects'
   poses (`math::add_scaled_in_place`, `matrix::transform_point`, `0x0005DAB0` write; the task walk and the model walker
   read). The post copies the emitter pool (64 KB contiguous, one memcpy) and fills a pose table (object address ->
   matrix) by walking the run list the draw will walk; the native walkers read the table, and `0x00064E30` reads the
   pool copy through a per-function variant with a range check on its loads (D7's variant machinery, for one function).
   Every other snapshot word the census lists is handled the same way or by ordering (the update's write moved after
   the draw's read within the frame), each with its writer and reader named in the spec. The post's cost is measured
   and must stay under 0.5 ms on the game thread.
3. **True dependency (3.6 KB; 646 of the 900 words are the billboard group's records): the one-tick lag D7 accepted**,
   and ordering for the rest (the stage visibility word `0x0006A970`/`0x0006C640`, the render stage mode, the task
   nodes' sort links, which the run-list hook already joins).
4. **Scene changes serialize.** A stage load, a run-list schedule or unschedule, and any allocation the draw's walk can
   reach run with the draw joined (the join-based overlap did not crash there; the view did). The hooks exist: the
   run-list hook and the recorder's stage-load knowledge.
5. **The proof is the census, not a digest.** Overlap cannot match a serial digest (the lag). The gate is: the word
   census run in overlap mode reports 0 words in the snapshot and scratch classes touched by both threads in one
   window, no TRAP on `fast_route213` and `dogenzaka_stage` to their ends, and device probes at the heavy window's
   frames with no torn geometry, missing objects or flicker beyond the one-tick feedback; then fps against p52cpu, and
   the game thread's gate against p46cpu with overlap off. The default changes only on that evidence.

Not in D8: the view's page pool and its variants for 444 functions (parked on `claude/d7-shadow-view`; the trap, the
read audit and the word census stay as tools), and any store hook on the native build (DirectMemory stays hook-free,
spec M16-D9).

### M19-D8 step 1: the shared words enumerated, and what the enumeration and two measurements say about the design (2026-10-25)

Method (`--overlap-page-census` with the new second pass, `JSRF_CENSUS_WATCH=<word list>`: for each listed word, every translated
function that stored or loaded it, by role; PC, `fast_route213` frames 1171-1441 and `dogenzaka_stage` frames 24300-24600; the first pass
reproduces the note's 2,499 snapshot, 1,084 scratch, 666 reverse and 234 mixed words). Distinct shared words outside the two stacks:
**fast_route213 4,237 in 396 writer/reader signatures; dogenzaka_stage 3,582 in 143**. Overlap mode (joins in place, the native bodies
invisible): **1,519 words in 194 signatures**, the residue that really runs concurrently and that D8's gate counts. By structure:

| Structure (heap addresses move with the scene and the host layout) | fast (serial census) | Dogenzaka | overlap residue | Writers (update) | Readers (draw) | Treatment |
|---|---:|---:|---:|---|---|---|
| Emitter and particle pool (0x08010000 in the note, 0x0810xxxx here, 0x07E4xxxx at Dogenzaka) | 1,337 | 110 | 1,068 (snapshot 946) | 0x62520, 0x62F50, 0x160830, 0x14870, rep_stos | 0x649D0, 0x63BA0, 0x60BD0, 0x64E30, 0x619D0, 0x613F0, 0x61F10 | copy at the post + range-checked variants of the 7 readers; the pool is found through the emitter manager |
| Billboard group records | 911 | 2,285 | not visible (native bodies) | 0xC2420, 0xC2480, 0xC2630, 0xC2700, 0xC3800, 0xC3410 | 0xC29C0, 0xC3A60 (writes +0x30, +0x48, +0x4C), 0x14C4C0, 0x1BAAA0 | the one-tick lag for the draw's results (466 reverse words); the update's positions: copy by the group's own walk |
| Object poses and attachments (model walker) | 453 | 164 | 80 | 0x5DAB0, 0x5E480, 0x5D9C0, 0x15480, 0x15D90, 0x1BAB20 | 0x5D3B0, 0x5E9B0, 0x15BA0, 0x1BAAE0, 0x1BADB0 | pose table filled at the post by the run-list walk |
| Animated object records | 416 | 520 | 64 | 0xAD7C0, 0xAD4B0 | 0xAD040, 0xAD340, 0x1BAC50 | copy at the post (a contiguous object array) |
| MMATRIX output buffer 0x00231D40-0x002322E0 and the transform scratch | 985 (976 scratch) | 345 | 104 (all reverse: draw 0x14370 writes, the update's gather 0x163D0 reads) | 0x1BABA0, 0x1BA950 | 0x14370, 0x14C300, 0x14C4C0, rep_movs | the 19 scratch users already join (8 joins in 24 s); the gather 0x163D0 is the one reader that does not |
| Task sort and run list links | 24 | 18 | 23 (mixed) | 0xBD8D0, 0xBDE30 | 0xBDFD0, 0xBDBA0, 0x12A20 | the run-list hook joins |
| Stage and material words | 42 | 18 | 41 | 0xB6760, 0x6A970 | 0xB5EB0, 0x81860, 0x6C640 | one word each; copy or lag |
| other | 69 | 122 | 54 | | | named one by one in the full list (kept outside the repository with the addresses) |

Three measurements decide how much of D8's first design can stand:

- **Joining the update's writers does not work.** Making the 13 hottest snapshot writers join the draw like the scratch users (a temporary
  option, not kept) cut the turn joins from 1,410 to 1,091 and put 341 joins at the writers, 5.2 s of waiting against the 22.7 s the
  turn joins had spent: the update waits as long in all. The join began **0.08 ms after the post**: the update's first act every tick
  is to pose the objects, so any join at a snapshot writer is a join at the start of the update, which is the serial schedule.
- **The readers are pointer-rich, not table readers.** `0x649D0` (decompiled in Ghidra) walks the emitter manager's pointer arrays
  (+0x80, +0x14D4), reads fields of each object through them, and calls seven helpers and the matrix rows with values from them. A
  copy of the pool at the post is read exactly only by code that reads the copy: the seven emitter readers need table-aware
  variants (D7's emitter), and each of the other structures needs its readers named and reached the same way (about 30 functions
  with the callees that take their pointers), which is D7's variant list in smaller pieces.
- **The shared sets are scene-dependent.** The emitter pool is at three addresses in three scenes and the billboard words are 911 in the
  title flyover and 2,285 at Dogenzaka (reverse and snapshot+mixed words that are one structure's write by the draw and read by the
  update). A fixed table of ranges does not exist; each copy needs its structure found at each post (through the manager, the
  run list or the group's own list).

**Decision (2026-10-25, the user's requirement is glitch-free overlap): option 1, a per-structure table found at each post.** Why the
alternatives are out: *ordering* (a join at the update's writers) was measured above and is the serial schedule (0.08 ms after the post);
*a fixed range table* does not exist (the emitter pool is at 0x0810xxxx, 0x07E4xxxx and 0x0801xxxx in three scenes); *bounded tearing* is
refused. The rule that keeps the variant set small: a helper that is handed a pointer follows it and needs no variant; only a
draw-side function that derives a pool-internal address (loads it from the manager or from another pool entry) needs the draw-thread
form. The set is read from the watch census (the draw functions that load words inside the structure), not estimated; the variants
are D7's emitter with a prologue that diverts on the draw thread, and a base/size range check on those loads, over a copy at a fixed
delta so a rebased pointer is one add. Checkpoints: (1) the emitter pool alone; (2) poses and the animated object records, then the
collision gather `0x163D0`; (3) the gate and the device (`p66cpu`). The variant tax must stay under 4 ms on the draw thread for the whole
of D8 (p52's draw thread is 29.0 of 33.3 ms); checkpoint 1 stops at the measurement if its set is above 15 functions or its tax above 1.5 ms.

What stands: the scratch class is handled by the joins that exist (plus the gather 0x163D0, which reads the draw's buffer and must be
added to the users or given its own); the task links by the run-list hook; the true dependencies by the lag. What does not: the snapshot
class (about 1,240 words in overlap mode, 65% of them the emitter pool) is not reduced to zero by joins, and by copies it needs the
readers' variants. The two ways forward that the numbers leave: (1) the emitter pool's seven readers and the pose and object-array
readers as D7-style variants over a **table that maps only those structures' pages** (a few dozen pages, found at the post), with the
callee chain diverted through a prologue on the draw thread, which is smaller than D7's list but is still hand work per structure; or
(2) accept a bounded tearing (the emitter pool, poses and object records read a tick newer or torn, as MH3's are) and ship the join-based
overlap with the gather fixed. D8's gate (point 5) is not met by this step; nothing past step 1 is built.

#### M19-D8 checkpoint 1: the emitter pool's variant set (2026-10-25; stopped at the measurement by the 15-function rule)

- **What the structure is.** The emitter instances are task objects (vtable 0x001CB000, constructed by `0x000605B0` from `0x0004ECD0`, base
  class `0x00012100`), each over 6 KB (`this` fields to +0x1550), with arrays of their own (+0x80, +0x84, +0x88, +0x8C, +0x14D4,
  +0x14D8, ...) and, for each particle, a `_malloc(0x88)` object (the pointer array at +0x14D4 holds them) and a `_malloc(n * 12)` track at
  +0x78 (`0x62520`, the spawn). They are not a pool: they sit in the general heap, interleaved with other tasks' objects, and the
  address is the scene's and the run's (0x07E4xxxx in the serial census, 0x0810xxxx in the overlap census). A copy needs the
  instance, its arrays and every particle block, which the manager does not bound; the instances link to the run list by their task
  nodes, which the draw's walk reads live.
- **The variant set, measured** (`JSRF_CENSUS_RANGE=<lo>-<hi>` in the census: draw-thread loads whose 4-byte value lies in the range are loads of a
  pointer into the structure; title heavy window, range 0x07E40000-0x07E50000): 32 translated functions load such a pointer, 11 of them
  emitter code (0x619D0 33,877 loads, 0x613F0, 0x61F10, 0x60470, 0x649D0, 0x63BA0, 0x5FAF0, 0x64E30, 0x5FE80, 0x5FF50, 0x60220), 6 the
  math and matrix helpers that load a vector pointer themselves (0x14C4C0, 0x14C300, 0x14C410, 0x1BA8F0, 0x1BAAA0, 0x1BAB20), and the
  rest the task code that shares the range (the draw's walk 0x110A0, the run-list sort 0x12A20, 0x14370, 0x47690, 0x489E0, 0x1508B0,
  0x150910, 0x15C600, 0x159330, 0x6AAA0, 0x6AC40, 0x13FF0 and others). Even without the task code the set is 17 functions, above the 15 the
  checkpoint allows, and the range cannot be narrowed to the emitters because their instances are interleaved with those tasks'.
- **Not measured:** the copy's cost and the variants' tax (no variant was built; the stop rule applies before).

#### M19-D8 checkpoint 1b: the emitters drawn after the update has stopped (2026-10-25; PC)

**Built** (`draw_part2_gate`, `set_draw_gate_hook`, host_native/runtime/draw_overlap.cpp and task_walk_install.cpp): the draw walk's call of
the emitters' draw method (`0x00064E30`, the +0xC slot of the vtable at 0x001CB040; the walk is ours) goes through a gate on the draw
thread. The gate holds the draw thread until the game thread has joined the job; every join (the next tail, a run-list, D3D or scratch
join) releases it first and then waits for the job, so from the gate to Present (the emitters, the passes after them, Present) the
draw thread runs while the update is idle. A job with no emitter draw never stops. No state moves between threads: the draw thread
continues on its own matrix stack, so no camera globals are saved or restored; the census found no word the update writes and the
emitter draw reads outside the emitters' own (the passes after the emitters read 9 shared words, all emitter-owned or one object).
The D3D front stays single-threaded at every instant (`d3d recorder faults: foreign entries 0` on both routes). The census treats the
draw thread's accesses after the gate as nobody's (nothing runs beside them).

**Order in serial** (the `ORDER` trace of the walks, title flyover): the draw walk runs the flag passes 0x4, 0x8, 0x10, 0x20, 0x4000
(twice), 0x40, 0x80, 0x100, 0x200, 0x8000 (twice), 0x400, 0x800, then 0x1000 (the emitters, both sorted passes), then 0x2000 (six tasks,
`0x14720`) and 0x20000 (one task, `0x4F9A0`), then Present. The emitters are not last, so the gate's rest of the job contains those two
passes too: nothing is reordered; the later passes just run after the update has stopped.

**Measured (PC, overlap, census builds with TRACK_WRITES and TRACK_LOADS):**

| | before | after the gate |
|---|---:|---:|
| overlap-mode census, title heavy window, distinct shared words | 1,519 (snapshot 1,241, scratch 134, reverse 135, mixed 41) | **235** (snapshot 199, scratch 4, reverse 10, mixed 26) |
| of them in the emitter instances (0x0810xxxx) | 1,004 + 120 | **0** |
| of them the MMATRIX buffer 0x00231D40-0x002322E0 (reverse, draw 0x14370 against the update's gather 0x163D0) | 104 | **0** |
| `dogenzaka_stage` frames 24300-24600, distinct shared words | (serial census 3,582) | **275**, all on 0x05F4xxxx-0x05F7xxxx (poses and animated object records) and three stray words |
| `fast_route213` overlap, 200 s (11,400 frames) and `dogenzaka_stage` to frame 31,801 | | no TRAP, no error, exit 0; the stage load passed |

The remaining words are the poses and the animated object records (checkpoint 2) and a few single words. 414 jobs reached the gate in the title run;
the update had already stopped for all but one (it waited 0.2 ms once): on the PC, at 60 fps, the draw reaches the emitters after
the update has ended, so the gate is a guarantee more than a wait.

**Cost, PC.** No variants, no copy, no table: the tax on the draw thread is the gate's two atomic operations a job. The draw job splits
at the gate into 9.19 ms before it (beside the update) and 7.40 ms after it (beside nothing) of 16.6; a PC overlap run of 24 s holds 59.9 fps
as before. **Scaled to the Vita** with p52's census (draw thread 29.0 ms, game thread 13.0 ms), by the PC's 55/45 split: about 16 ms
before the gate and 13 after. The frame is then max(update, 16) + 13 = 29 ms: unchanged against p52's 29.0 while the update stays under 16 ms.
Risk: with `--catch-up 2` (two updates, about 26 ms, in a frame) the update outlasts the part before the gate and the frame becomes 26 + 13 = 39 ms
against p52's 29; the gate would then have to release at the end of the update's last emitter write (the late update walk) instead
of the turn's end. Not built.

**Probes** (sdlgpu, `fast_route213`, frames 1200, 1260, 1320, 1380, 1430, paced; `off` once, overlap twice): the overlap frames show the same
scenes as `off` with no torn geometry or missing object; they differ in the camera's phase (the paced frame number does not name one game time in
overlap: overlap against overlap differs by up to 94% of the pixels at frame 1430, where one run is a scene fade ahead of the other). The bars and
white strips at frame 1200 are the game's wipe-in of the logo and appear in `off` as well.

#### M19-D8 checkpoint 1b: the tail sized for `--catch-up 2` (2026-10-25; from p52's Vita census, no build)

- **Where the tail's time is.** p52cpu's census (session d7-s21, overlap, heavy window 1171-1441, full symbol list): the draw thread is
  scheduled 28.97 ms a frame, 4.84 of it waiting, so about 24 ms run. The emitter draw functions' own time on it is **0.14 ms** in all
  (`0x64E30` 0.043, `0x649D0` 0.037, `0x61C10` 0.025, `0x63BA0` 0.020, `0x5FF50` 0.011; the other emitter helpers do not reach the table):
  the tail is not the emitters' code but the D3D front's work for the draws they and the later passes issue (`plan_draw` 2.4 ms,
  the snapshot compare, the index-range scan, the packet ring: the "game/front" owner is the draw thread's largest), which the census
  cannot split by pass.
- **The tail from the PC split.** The same job on the PC splits 9.19 ms before the gate and 7.40 after it (45% of the job): on the Vita's
  24 running ms that is **about 11 ms (13 ms of the 29 scheduled)** for the emitters, the passes after them (0x2000, 0x20000) and Present.
- **Frame estimates.** Catch-up 1: the update (13 ms) ends before the gate (about 13-16 ms of draw work precede it), so the frame is
  max(13, 16) + 13 = **29 ms**, p52's. Catch-up 2 (two updates, about 26 ms, in a frame): max(26, 16) + 11 to 13 = **37-39 ms**, **about 26 fps**,
  against the 33.3 ms of 30 fps; the tail must be about 7 ms or less for the gate to pace at 30 under catch-up 2, and it is about twice that.
  The device session confirms or refutes it; if it is right, the emitters need the design that removes the serialized tail (the
  emitters owned by the draw thread's tail), D8's next step.

#### M19-D8 checkpoint 1b on the device (2026-10-25; session d8-s30, arm p66cpu = commit 05bd7edd's tree plus the Vita's -Werror fix, Razor's thread table, heavy window 1171-1441, `fast_route213`, no strict bank)

| Leg | fps | game thread | draw thread | emitter gate (all jobs of the 180 s run) |
|---|---:|---:|---:|---|
| p46cpu, no overlap (control, before and after) | 24.45, 24.44 | 40.60, 40.81 | | |
| p66cpu, no overlap (the gate) | 24.73 | **40.04** (0.6 below p46's mean 40.70) | | met |
| p52cpu `--draw-thread overlap` | 29.24 | 13.05 | 29.32 | |
| p66cpu `--draw-thread overlap` | **30.42** | 12.83 | 28.52 | 319 jobs reached the gate, 2 waited (60.9 ms in all); 3.27 ms a gated job after it |
| p52cpu overlap `--catch-up 2` | 29.29 (ticks/s 29.43) | 12.85 | 28.49 | |
| p66cpu overlap `--catch-up 2` | **31.10** (ticks/s 31.10) | 13.01 | 28.22 | 330 jobs, 2 waited (34.6 ms); 3.24 ms after the gate |
| p66cpu overlap with probe frames | 20.41 (the probes' cost) | | | 328 jobs, 1 waited; 3.24 ms |

- **The tail is 3.3 ms on the device, not the 11-13 ms the PC's split suggested** (that estimate, above, is withdrawn): the gate was reached by
  about 4% of the jobs (the emitters are drawn in some scenes only) and after it the job needs 3.24-3.27 ms (the emitters, the passes after
  them, Present's front work). The draw thread waited at the gate twice in 8,300 jobs, about 30 ms each.
- **Overlap with the gate is no slower than p52's overlap**: 30.4 and 31.1 fps against 29.2 and 29.3, the draw thread 28.5 against 29.3 ms, the
  game thread the same. (The p52 SELF is older than p66's tree, so the 1-2 fps is not the gate's.)
- **`--catch-up 2` changes nothing in overlap on either arm** (ticks/s = fps, the update still 13 ms a tick), as spec M22 session s8 found: the
  policy sets only the skip-Present flag and every tick still posts a full draw. The 60 Hz logic needs the tail to skip a tick's draw while a
  job is open (no post, no join) under the catch-up budget; that is separate work from the gate. With it, the frame would be
  max(2 x 13 = 26, 28.5 - 3.3 = 25) + 3.3 = **about 29.5 ms (34 fps)**, inside the 33.3 ms: **the 3.3 ms tail fits catch-up 2** (the budget was about 7 ms).
- **Probes** (device, frames 1200, 1260, 1320, 1380, 1430): the title flyover as in the serial run, the logo, "PLEASE PRESS START" and the menu
  each in their frame, no torn geometry, no missing object; frame 1430 is the fade to the next scene.
- **What is open:** the overlap-mode census still lists 235 shared words (the poses of two model objects, 80; the animated object records, 64;
  the rest in 30 single-word signatures, below), so the gate of D8 point 5 (0 snapshot and scratch words) is not yet met; they are
  not visible in the probes. And the decoupling above, which is what gives 60 Hz logic.

The 235 words by signature (`fast_route213` heavy window, overlap census with the gate; they were stable over four runs):
80 pose words of two model objects (the update's `0x5DAB0`/`0x5E480` write, the draw's `0x5D3B0` reads: an interpolation helper that is handed
pointers into the object's tracks, so the walker's pointer to the object is the one to rebase to a copy); 64 animated-record words
(33 task objects of stride 0xA20, class vtable 0x1CD6E8: the update's `0xAD7C0` writes, the draw method `0xAD040` reads `this`: the walker's `this` is the one to
rebase); 20+3+2+1 mixed words of the sort/links code (`0xBDE30`, `0xBDFD0`, `0xAE430`, `0xAE560`); 9 of `0xB6760`/`0xB5EB0`; about 40 single words
read by the draw method `0x81860` and written by `0x80BD0`, `0x84E80`, `0x9CFF0` and the update's note_write; 7+3 reverse words
(`0xB2D20`, `0xB06E0` write, `0xB1770`, `0xB2270`, `0xB0210` read); the rest single words of `0x13A80`, `0x123E0`, `0x127B0`, `0x24700`.

#### M19-D8: the residue's structures, read in Ghidra (2026-10-25, before building)

- **Animated records** (the 64 words, `AD7C0` writes, `AD040` reads): the task objects of the class with vtable 0x001CD6E8, constructed by
  `0x000AD4B0` from `0x000B4150` with `_malloc(0x21C)`: **540 bytes, `this` only**. The draw method `0xAD040` is the walk's +0xC call with `this` in ECX
  and its census shows no draw store to them, so the treatment is a copy of the 0x21C bytes at the post, passed to the call as `this`
  (the walker's call is ours: `Calls::indirect`).
- **Poses** (the 80 words of two model objects, `0x5DAB0` and `0x5E480` write, `0x5D3B0` reads): `0x5DAB0(tree node, &bone-record cursor, frame,
  &channel-record cursor, track)` walks the bone tree and, for each bone, writes through a **bone record of 0x10 bytes** whose three pointers
  (+4, +8, +0xC) name **three separate arrays**, indexed by the frame: translation `[+4] + frame * 12`, rotation (three shorts) `[+8] + frame * 6`,
  scale `[+0xC] + frame * 12`; flags in the record's first word. `0x5D3B0(short*, short*, int*, float, int)` is a pure interpolation helper that is
  handed pointers into the animation tracks, so it needs no variant. The draw side is the model walker `0x5E9B0`, which is ours: it
  loads each bone record's three array pointers and reads the arrays. A copy at the post is therefore of the bone records and of the three arrays
  of each animated model (the arrays are other allocations), and the walker's loads of the three pointers are the ones to rebase to the copy; no
  translated function other than `0x5D3B0` (handed the rebased pointers) is involved. The table is keyed by the model's bone-record base.

#### M19-D8 the decoupling on the device (2026-10-25; sessions d8-s31, s32, s33, arm p67cpu = claude/d8-logic60: `--overlap-skip-draw`, the animated-object and character copies)

Options: `--draw-thread overlap --catch-up 2 --overlap-skip-draw on` against the same with `off`, `fast_route213`, Razor.
Pass rule asked: at least 55 ticks/s with fps not below p66's 30.4 in the heavy window, no TRAP. Result: failed.

| Heavy, ticks 1171-1441 | fps | ticks/s |
|---|---:|---:|
| skip on (s32, two runs) | 15.8, 15.5 | 28.95, 29.02 |
| skip off | 30.42 | 30.42 |

By tick range (the frame counter counts ticks under catch-up 2, so frames and ticks differ; windows are in ticks):

| Ticks | skip on, ticks/s | skip off, ticks/s |
|---|---:|---:|
| 1171-1370 (s33) | 19.4, 23.2 | 44.5 |
| 1242-1340 (s31 log) | 28-34 | |
| 1380 onward (s31 log) | 50-57 (fps 24-29) | |

Intro, garage and gameplay hold 59.9 ticks/s with the skip on. No TRAP in any leg; the probe leg (frames 1200-1430) is clean (frame 1260 is the logo wipe).

Thread table (ms per frame, Razor, heavy; skip on against off): game 31.9 / 26.5, draw 21.4 / 12.2, render 15.4 / 15.2, recorder 10.2 / 10.4, DPC 2.4 / 1.8.
The game thread's extra 5.4 ms is the work of the ticks that run without a draw: collision gather +1.5, mixer +0.7, transform_point +0.4, kernel +0.9.
Joins: 8,388 turn, 29 run list, 22 d3d, 9 scratch. Emitter gate: 162 jobs, 4-5 waited (70-185 ms in all); before the gate 47.9 ms a job, after it 3.0 ms.

Why it fails (a protocol interaction, not the cores): the tail skips the draw while a job is open, but the job cannot close until the game thread joins at the gate, so the game thread runs three ticks (48 ms) with the draw thread parked at the gate. The fix is in the next section: release the gate at every tick boundary, and adapt the tick count to the frame.

Attribution of the two failing tests: both fail on main before this branch's push (checked out at `53871523^`), so they are not from D8.

#### M19-D8 the protocol fix, adaptive ticks and the copies (2026-10-25; arms p68cpu c34f3decb, p69cpu c6757157, p70cpu bf0d016c; sessions d8-s34, s35, s36)

**What changed.** (1) A skipped tick's tail is a tick boundary (the update is idle): a draw parked at its emitter gate, or already finished, is joined there (`JoinReason::Boundary`) and the tick stays skipped, so a job no longer holds more ticks than part 1 of its draw takes. (2) Adaptive ticks, `OverlapHooks::frame_budget_ns` (two vblank periods, 33.4 ms): a tick the catch-up policy asks to skip is skipped only when another tick fits (now + the tick's measured cost + the last job's part 2 is not past the open job's post + 33.4 ms) and the last two jobs each took no longer than 33.4 ms (s34 showed why: part 1 was 43.5 ms beside two ticks and 35.4 ms beside one, so a draw that fills the frame by itself must not get a second tick). (3) Copies at the post: the animated objects, the characters (0x1178) and their 0x1E9C children, the 0x4C pooled class with its 0x248-byte records, the 0xD0 stage-sequence class and the 0xC4 class (`kSnapshotClasses`; each class's constructor and destructor slots register and forget its objects, the draw method's `this` is the copy); four classes whose draw also stores (0x1A0, 0x290, 0x1D4, 0x4C: vtables 0x1CDAE0, 0x1CD7F8, 0x1CD730, 0x1CD838) are copied and the words the draw changed are merged back at the join where the live word is still the one copied (the update's own store wins; counted as `merged_words` and `merge_conflicts`). (4) The poses: the pose entries 0x0005E7B0 and 0x0005EC20 register each model (the pose object's records at [P+4], the bone tree for the count); at the post the records and the three arrays' blocks are copied and the native walker's loads of a record and of its three array pointers go through `pose_snapshot_rebase` on the draw thread (0x0005D3B0 and 0x0014C8B0 are handed the rebased pointers). (5) `JSRF_OVERLAP_SLOW=<p1 ms>:<p2 ms>` models the Vita's job on the PC; the census's watch pass now writes `CHANGED <word> <n> <windows>`: the words whose value differs between a job's post and its join.

**The game object is not copied.** A shadow of the game object for the draw's ESI crashed the first PC run: the draw's lists are rooted in it (`[game+0x7FB0] = game+0x7FAC` is a sentinel, 0x00012C80 and 0x00013706 append through it), so its address is its identity. Its three shared words stay: +0x74 (the skip flag, read at 0x00013A24 after about fourteen Direct3D calls, cleared by the next turn's PRE at 0x00013B1C), +0x78 (read by 0x00012C80) and +0x94 (read by the tail at 0x00013B24). Each changed in 0 to 15 of 212 job windows (+0x74 changes only on a transition tick; +0x94 only when a load starts). The honest fixes are a native 0x00013930 that takes the skip flag from the job (a port of 25 instructions), or a handshake that holds the next PRE until the draw has passed 0x00013A24; neither is built.

**The census.** 171 words (D8 step 1) became 140 (characters), 60 (poses), 52 (children), 44 (the 0x4C pool's records), 14 (the other classes and the merge classes), on the PC route fast_route213, frames 1171-1441. The 14: seven snapshot words (the game object's three; one 0xC4-class word, 0x04E8831C, which changed in 60 of 212 windows before its class was added and in 0 after; three 0xD0-class words that never change) and seven reverse words (an array of 0x1E0-byte records written by 0x00017F60 and read by the game thread, two of them changing in about half the windows). The gate (0 snapshot and scratch words) is not reached; what remains is 7 snapshot words that never change in the window except the game object's transition words.

**Device (heavy = the title flyover; the Razor window is in ticks, `t1171-1441`, because under catch-up 2 the frame counter counts ticks).**

| Session | arm | skip on: fps / ticks per s | skip off: fps / ticks per s |
|---|---|---|---|
| s34 | p68cpu | 27.5 / 55.1 and 26.7 / 53.3 (2 ticks a frame) | 30.3 / 31.4 |
| s35 | p69cpu | 30.8 / 52.4, 33.0 / 51.8 | 20.9 / 20.9 (VmBook::query 9.4 ms a frame, see below) |
| s36 | p70cpu | 43.2 / 46.0, 42.6 / 44.8 | 28.1 / 29.1 |

The Razor tick window mixes the light first part of the flyover (60 fps) with the heavy second part, so the per-30-frame samples of `game-final.log` are the heavy measure: s36 ticks 1382-1650, skip on 22-28 fps at 20-35 ticks/s, skip off 24-29 fps at 24-31; ticks per job 1.00-1.01 over the run, 299 ticks asked to skip that did not fit the frame, 41-44 skipped (light scenes), 0-2 boundary joins. In the heavy part the decoupling is at parity with the skip-off control (the game thread's 26.7 ms against 27.4-28.7 ms, the draw thread's part 1 36.7 ms against 34-40 ms), because the game thread and the draw each fill about a frame: one tick a frame is all the cores allow. Garage and gameplay hold 59.9-60.4 ticks/s in every leg; no TRAP; the probe legs (`m22.out/device-probes/d8-s34-probe`, `d8-s35-probe`, `d8-s36-probe`) show the title menu and the loading and gameplay frames, no tearing and no half-updated characters (the black frame of s35 and s36 is the fade between the menu and the load).

**Cost found on the device.** p69's copies cost 9.4 ms of a frame in `xplat::VmBook::query` (the page book's mutex-guarded lookup, once for each registered object, each bone tree node and each merge entry, about 500 a post): the skip-off control fell from 29.5 to 20.9 fps. On the Vita the guest block is one physical block whose commit state is only xplat's book (libs/xplat/src/vita/vm.cpp), so a read never faults inside it; `native::guest_readable` (host_native/runtime/guest_readable.h) answers by range there and by the book on the PC. p70 has no `VmBook::query` in its profile; the pose rebase (1.1 ms in p69) rejects an address outside the copied span first. A pose model no entry names for 120 posts is forgotten (a stale model on the Vita is never found by the book).

**Verdict for the user's priority (fps in the heavy part not below the control, logic not below 30 Hz, 60 Hz held in the garage and gameplay).** Held, as parity: in the heavy part the skip leg is not worse than the control and runs 26-35 ticks/s where the control runs 24-31, and 60 Hz holds everywhere else. It does not give 60 Hz logic in the heavy part: the game thread's tick (about 27 ms there) leaves no room for a second one beside a 33 ms draw. The next lever is the tick: the collision gather's +1.5 ms was the largest single item of the extra ticks.

#### M19-D8 the copies' cost by row, the cheaper copies, the native scene draw (2026-10-25; arms p71cpu 5da96b19, p72cpu 45eb7c57, p73cpu a4d4466b; sessions d8-s37, s38, s39; overlap, skip off, catch-up 1, heavy flyover frames 1171-1441, Razor thread table)

**Step 1, correcting the earlier reading.** The "game 26.7 ms" of the by-thread line is the Razor owner category (every thread's game code, the draw thread's included), not the game thread. The game thread's own row, ms a frame, gate only: p66 12.83, p67 12.71, p68 13.06, p70 13.38; p69 24.13 (VmBook::query, fixed in p70). The same-session control's 30.4 → 28 fps was session drift (p67 30.3, p68 29.5, p70 28.1 on identical gate code); within one session the gate-only legs give 30.5-30.8 fps (s37 to s39, six legs).

**Step 4, copies on against gate only (`--overlap-copies on|off`, ABAB in one session).**

| Session | arm | off: fps | on: fps | game thread ms off / on | draw thread ms off / on |
|---|---|---|---|---|---|
| s37 | p71cpu | 30.64, 30.81 | 29.19, 29.52 | 13.06, 12.92 / 13.78, 13.76 | 28.78, 28.69 / 29.19, 29.22 |
| s38 | p72cpu | 30.48, 30.52 | 29.28, 29.18 | 13.03, 13.11 / 13.74, 13.69 | 28.90, 28.96 / 29.33, 29.43 |
| s39 | p73cpu | 30.55, 30.50 | 29.54, 28.82 | 13.00, 13.22 / 13.79, 13.85 | 28.70, 28.87 / 28.92, 29.37 |

Rows that are new with the copies on (p73, ms a frame): `object_snapshot_merge` 0.19 (game thread, serial between two jobs), `pose_snapshot_rebase_copy` 0.16 (draw thread), `object_snapshot_copy_of` 0.05 (draw), `pose_snapshot_post` 0.04 and `object_snapshot_post` 0.035 (game, serial); memcpy, memcmp and memset rows do not move. The sum, 0.48 ms, is on the critical path (the draw is the long thread, and the post and the merge run while it is idle), but the legs lose 1.0 to 1.7 fps (the "update" figure of the window line, which on the overlap is the gap between two jobs, grows from 0.4-0.6 to 1.0-3.1 ms): the profile finds 0.5 of the 1.3 ms; the rest is waiting that no sample shows. What the three builds took out: p71 to p72 the object registry became a vector (`__udivsi3` and `__udivmoddi4`, 0.42 ms of software division from `unordered_map`), the walk's per-call scan of the class list was removed (the draw methods' slots hand over the copy, which also catches a draw reached from translated code outside the walk: the 0xC4 class's word 0x04E4831C changed in 60 of 212 windows before), and the pose rebase rejects an address outside the copied span inline; p72 to p73 the registries use a spin lock (the pose entries are called some hundred times a frame and the Vita's std::mutex is a system call), the merge starts with a memcmp, and the walker rebases a bone's record once. The game thread's cost fell from +2.4 ms (p70) to +0.7-0.8 ms and has stayed there; the fps cost has not moved (-1.2 fps at p71, -1.2 at p72, -1.0 and -1.7 at p73).

**Verdict.** The cheap copies do not meet the pass (within 0.5 ms on the game thread and not below gate-only in fps): +0.75 ms and -1.2 fps (4%). `--overlap-copies` therefore defaults to `off`; the census with it off is the gate-only overlap's 234 words (198 snapshot, 4 scratch, 10 reverse, 26 mixed), with it on 9 words (2 snapshot, 7 reverse). The user decides whether the exactness is worth 1.2 fps.

**The native scene draw (the three game-object words).** `scene_draw_override` replaces 0x00013930 on the draw thread, instruction for instruction (the listing at 0x00013930..0x00013A75: the two QueryPerformanceCounter reads, the fourteen Direct3D calls, the scene body 0x000131F0, the frame timing call 0x0006E910), except that the skip flag test at 0x00013A24 uses the flag the job was posted with: game+0x74 is now out of the census (unit test: a job posted with the flag set draws no scene body, one posted without it draws one, whatever the live word says when the draw reads it). The two game words left are +0x78 (read by 0x00012C80, changed in 3 of 212 windows: a transition) and +0x94 (read by the tail's first instruction at 0x00013B24, changed in 15 of 212 windows; the draw reads it within the first instructions of a job, the update reaches its write later, so a race needs the draw to be late by an update's first millisecond). Residue with the evidence of the census's CHANGED lines; the seven reverse words changed in no window of 196.

**Probes** (`m22.out/device-probes/d8-s37-probe`, `d8-s38-probe`, `d8-s39-probe`, copies on): the title flyover and menu, no tearing and no half-updated characters in any of the fifteen frames.

#### M19-D8 closing the copies' gap, and what did not pay (2026-10-25; arms p74cpu to p79cpu, sessions d8-s40 to s45; overlap, skip off, copies on against off, ABAB in one session, heavy flyover frames 1171-1441)

| Session | arm | what changed | fps off | fps on | game thread ms off / on |
|---|---|---|---|---|---|
| s39 | p73 | (the table above) | 30.55, 30.50 | 29.54, 28.82 | 13.00, 13.22 / 13.79, 13.85 |
| s40 | p74 | counters for the gap between two jobs; the game thread waits after a post for the draw's first read (the +0x94 handshake) | 30.48, 30.70 | 29.34, 29.31 | |
| s41 | p75 | the copies are made beside the draw (snapshot gate); the walker tests the thread once a walk; the pose layout is checked by two bones | 30.79, 30.82 | 29.91, 29.77 | 13.05, 12.97 / 13.78, 13.73 |
| s42 | p76 | NEON copies | 30.91, 30.47 | 28.40, 29.38 | 12.99, 13.13 / 14.11, 14.23 |
| s43 | p77 | the two 0x1E9C children and the 0xD0 class not copied; memcpy again; the merge skips undrawn objects | 30.84, 30.31 | 29.96, 30.06 | 13.15, 13.11 / 13.76, 13.79 |
| s44 | p78 | the 0x290 and the 0x1E0-record classes not copied or merged | 30.50, 30.77 | 30.18, 30.49 | 13.13, 13.23 / 13.71, 13.63 |
| s45 | p79 | the viewport pass's flag (+0x78); the merge by 64-byte memcmp; the pose rebase hits inline | 30.67, 30.60 | 30.09, 30.47 | 13.14, 13.17 / 13.52, 13.60 |

**Where the gap went.** The exit line `draw thread: between two jobs` splits the draw thread's idle time. With copies on, the post's preparation (the snapshots, serial before a job) was 0.30 ms and the join's epilogue 0.07 ms against 0.03 and 0.04 off (s40); beside the draw (p75) the copies' wall time was 0.22 ms a job, and the heavy window's gap fell from +1.0 ms to +0.2. The copies are bound by the device's guest memory, not by instructions: about 200 MB/s for libc's copy, 90 MB/s for a NEON loop (p76 object copies 0.45 ms against 0.15), 100 ns a word read (the merge loop, 0.19 ms a frame, became a 64-byte memcmp walk, 0.09 ms), so what pays is fewer bytes and fewer reads: p77 left out 24 KB of the 45 KB a post copied (the characters' two 0x1E9C children: their eight contested words changed in none of the 212 windows; the 0xD0 class: three words, none), p78 the 0x290 class and the records of the 0x4C class with 0x1E0-byte records (the stores changed a value in 1 and 3 windows of 212 and 197, so at worst the update reads a frame-old value in under 2 percent of the windows) and their merge. A 0.2 ms wall copy became 0.12 (poses 0.045, objects 0.075).

**The game object's words.** +0x94 (the tail's first read): the game thread waits after a post until the draw has called the tick hook (0x0015FA20, which follows that read), `read wait 0.02 ms` a job: the update that writes +0x94 starts only after the read, by construction. +0x78: 0x000129B0 sets it to 1, the update's start clears it, the game thread never reads it and the viewport pass 0x00012C80 reads it on the draw thread: the draw of a tick that ended with 1 read 0 whenever the next update's clear came first, which is nearly always (3 of 212 windows of the flyover, about 1.4 percent of the frames). On the draw thread the wrapper of 0x00012C80 stores the job's value into the word for the pass and puts it back after (a compare-exchange, and the setter's calls are counted so that the update's own store survives), unit-tested.

**Pass or fail.** p79: copies on 30.09, 30.47 against off 30.67, 30.60 (-0.36 fps, 1.2 percent); the game thread 13.52, 13.60 against 13.14, 13.17 (+0.4 ms; the rows: merge and its memcmp 0.2, the object draws' `copy_of` 0.05, the walker 0.04, the posts 0.035, libc's copy in `<SceLibKernel>` +0.29). Not within 0.3 ms and not at or above gate-only: the pass fails by 0.36 fps and 0.1 ms. What did not pay: the whole-object copies of any class whose contested words rarely change (the Vita's memory), and NEON. What is left that would: copying only the contested fields of the characters (6.9 KB) and the poses' rotation arrays (the only contested pose words), which needs a per-class field list and a periodic full refresh for the fields the window did not show.

**The census after all of it** (PC, frames 1171-1441, copies on): 24 contested words, 9 that changed in no window and 15 that changed in some (at most 15 of 212): the 7 reverse words of the records class (3 windows), the 3 of the 0x290 class (1), the characters' children's 8 (0), the 0xD0 class's 3 (0), one word of the 0x4C class's pool (1), and the game object's +0x78 and +0x94, which are handled by the wrapper and the handshake above and which the census still lists because both threads touch them. Gate-only is 234 words.

**D8's conclusion (landed 2026-10-25).** The exact copies (`--overlap-copies on`) run the flyover at 30.1-30.5 fps against gate-only's 30.6-30.7 (s45), with 24 contested words left against 234 (9 never change, 15 change in at most 15 of 212 windows); the +0x78 flag race and the +0x94 read, which the gate-only build still has, are closed in both. All three options default to off (`--draw-thread` off, `--overlap-copies` off, `--overlap-skip-draw` off). The next lever is a per-class field list for the characters and the poses' rotation arrays (the only contested pose words), copying those ranges and refreshing the rest of each object in full every few posts.

### M19-D8 on Dogenzaka's stage (2026-10-26; evidence only, no default changed)

The conclusion above rests on the title flyover. The user reported vertex glitches under overlap in play, so the same census ran on `dogenzaka_stage` (frames 24300-25300 of the route; PC, `--renderer null`, 1001 posts).

| Window (PC census) | copies | contested words | changed in some window | most windows changed |
|---|---|---|---|---|
| title flyover (D8 step 1) | on | 24 | 15 | 15 of 212 |
| Dogenzaka stage | off | 282 | 112 | 986 of 1001 |
| Dogenzaka stage, the classes below copied | on | 47 | 2 | 984 of 1001 |

By class, the stage's changed words (copies off) were mostly the character class's pose and animation blocks (vtables 0x1CCFF8, 0x1CD6E8: 80 words changing in 832-972 windows), the 0x1CDAE0 and 0x1CD730 draw objects, a record class 0x1CA678 and a 0x240-byte child 0x1CD518 that the draw itself stores into. The title had none of them in view. Copied now, with a merge back at the join where the draw stores (`merge_back`, records, a swizzle list): the anim, character, C4, A, H, G, X and Y classes. Not copied: the two 0x1E9C children, D, F, E (no change in the stage census).

The remaining stage words with copies on: 45 never changed; one word at the class created by 0x3FE20 (constructor 0x3F4E0, vtable 0x1CA558, draws 0x402C0 and 0x40300 through 0x3F9E0) changed in 984 of 1001 windows. A copy of that class (0x190 bytes) was tried and crashed the PC run at tick 17181 (not reproduced under cdb), so it is not in the tree.

**A new exactness measure.** The GXM bank's identity set (the keys of every vertex and fragment program the run asks for, `--gxm-identities`) must be equal serial and overlap, because a draw seeing a different object builds a different program key. Serial against overlap differed by 30 + 1 keys with the gate only, 2 + 2 with the copies, 0 + 2 with the Y merge and all classes restored. The two left are fixed-function vertex keys (two texture sets without a matrix) that point at one more source: the family around 0xC25D0 and the 0x3F9E0 pair; the stage is therefore not proven exact.

**Cost.** The object copies a post (stage, by class, in kSnapshotClasses order): 19.1, 1.73, 1.00, 4.04, 12.6, 0.45, 0.40, 0.62. No periodic refresh was built: the changed words change in nearly every window, so a refresh would be a copy a post.

**Device (s46-s52, Razor on, `dogenzaka_stage`, window t24300-25300).** Serial p46cpu: 31.84 fps, game thread 27.02 ms. Overlap p82/p83/p84/p85 (copies on) ran the stage at 47.5-48.1 fps with a draw of 20.3-20.7 ms a tick and the draw-phase idle at 6.7-9.4 ms a core, but every arm that reached the end of the window (p81 to p85) died at tick 20.3-21.1k inside the exit path (coredump, no log line; the terminate handler of p84 on never wrote its line), with the 0x240 child copied (p81 to p84) and not copied (p85). Earlier arms (p80) aborted at strict-bank misses, which new banks fixed. The cause of the crash is unknown; the leg is not a clean stage run, so the numbers above are not a measurement of an exact build. Probe frames (serial, 15 across the stage window; p80 4; p82 2) are in `m22.out/device-probes/d8-s49-*`. The defaults stay off (`--draw-thread`, `--overlap-copies`, `--overlap-skip-draw`).

**The stage-end crash named (2026-10-26, s53, s54).** The deaths at tick 20.4-21.1k are a data abort in `game::math::lerp`'s first load (`ldr r2,[r1,#8]`, a), in both p83 (symbolized: the device's console PC against the retained ELF, module offset) and p86, called from the native model walker (0x5E9B0, the translation-track blend 0x14C8B0). No C++ exception (the p86 terminate handler stayed silent) and no coredump was kept (Target Manager's FSROOT holds none after 2026-08-02; its core-dump transfer setting is a Neighborhood setting, not reachable from `psp2ctrl`). A guard in lerp (p87: log and skip when a pointer is outside guest memory) logged 12 bad calls, all `a = 0x7FFF0000 + k, b = 0x7FFF0000` (the walker's translation-table base is 0x7FFF0000: a record read from the pose copy path whose field +4 is not a table), and with them skipped Dogenzaka ran to the end of the route (74895 jobs, 0 skipped, tick 75470, 15 probe frames, `m22.out/device-probes/d8-s54-p87probe`). Copies off passed the same tick (s53). The PC never sees it (its guest block ends at 0x0A000000 and the run reaches the end). So the pose copy path hands the walker a record whose translation pointer is garbage: 3641 posts refused a layout and 3.3 models were copied a post. The guard is a mask, not a fix, and is not on main. The cause is the pose snapshot's records (stale layout, or a record read while the update rewrites it), to be found by logging the record's words at the first bad call.

**The pose-pointer logging leg, the merge check, and parking (2026-10-26).** The p88 arm (walker report of the copy's and the live record's words) never reproduced the bad pointer: it died earlier, on the new hub route's load, in the translated H-class method at 0xBDE30 (vtable 0x1CDAE0 + 8), again in code the copies do not touch, and the PC with the arena poisoned (`JSRF_SNAPSHOT_POISON`) ran the same route clean. Two deaths in unrelated code (graffiti list, pose table pointer 0x7FFF0000) and one in an H method made a stray write the working theory: the merge-back wrote the draw's words into a block freed and reused since the post (it checked only that the block was readable, and on the Vita everything inside the guest block is). p89 (`f8f72e8b` and its parent `964211d4`) refuses a merge whose owner's vtable word, or a record array's pointer field, is no longer what was copied, counted as `merges refused`; unit-tested. On the device from the hub route (`dogenzaka_from_hub.txt`, stage window ticks 6600-7600) p89 with copies on ran to the end three times with no death: 0 pose pointers outside guest memory, 0 merges refused, 0 skipped jobs, stage window 24.24 ms a frame (41 fps, game thread 14.15 ms) against the serial p46's 31.66 fps in the same window; probes in `m22.out/device-probes/d8-s59-p89probe-from-hub`. The check never fired, so the theory is not confirmed: the deaths stopped, the cause is not shown, and the user reports vertex glitches on the device, so the work is parked here. Branch `d8-default` (local, unpushed), HEAD f8f72e8b. `--draw-thread overlap`, `--overlap-copies` and `--overlap-skip-draw` stay off. The hub save and its route are kept: `m22.out/warm-hub/` (userdata, never committed) and `tests/integration/inputs/dogenzaka_from_hub.txt` (also in the main checkout), in `go-prof-d7.ps1` and `go-prof-m22.ps1` as route `dogenzaka_from_hub` (window t6600-7600, snapshot warm-hub); `run-gpu-d8.ps1` is the d8 copy of run-gpu with JSRF_D8_NOSTRICT. The Target Manager's core-dump transfer is a Neighborhood GUI setting the user can enable for any later crash.

### M19-D9, evaluated on paper: pass-gated overlap (2026-10-27; PC only, no device, nothing pushed but this text)

**The idea.** The draw thread's pass k starts only when the update has finished every method that writes a word pass k reads (and every method that reads a word pass k writes). No copy, nothing torn, on any scene. The draw of tick N then overlaps the update of the same tick N (not N+1, as D8 does): it is serial's order with the passes pipelined inside one tick.

**What the update has instead of passes.** The update does not walk passes: `update_walk` (0x11070) runs every task's +4 method once, depth first, and `late_update_walk` the +8 methods; only the draw walks flag passes (0x4, 0x8, 0x10, 0x20, 0x4000, 0x40, 0x80, 0x100, 0x200, 0x8000, 0x400, 0x800, 0x1000, 0x2000, 0x20000: 15 `draw_walk` calls a job, in that order, spec D8 "Order in serial"). So "update pass j" here is the update's task method, ordered by its place in that walk and timed on the PC.

**Method (a diagnostic build, deleted; not committed).** Each access the page census sees carries the task method running on its thread (the target of `Calls::indirect` in the walks) and, on the draw thread, the flags mask of the outermost `draw_walk`. The census's second pass (JSRF_CENSUS_WATCH) records them per word. Methods and passes are timed on a build with no access tracking (`--draw-thread serial`, 270 and 500 windows). Contested set: overlap gate only, copies off (`--overlap-copies off`), the words of the page census (words.py) with an update store and a draw load or store (or a draw store and an update load). Title heavy window: frames 1171-1441 (`fast_route213`), PC overlap census. Dogenzaka: `dogenzaka_from_hub.txt`, ticks 6629-7129 (frames 6250-6750), a serial deterministic census with the native task walks kept (the overlap census of this route died in `f_000BDE30` +0x23f inside `late_update_walk` three times of four on the PC's tracked build, with copies off: the same H-class method that killed the device, so that crash is not the copies'; the plain overlap build with copies off ran the route clean to frame 8401). Times: the PC's proportions scaled to p52's 13.0 ms update (first task method to last end) and its draw thread's 29.0 ms (25.7 ms of passes plus the measured 3.3 ms tail, spec "checkpoint 1b on the device"). The PC is a Debug build, so the proportions are an estimate; a per-pass or per-task Vita timing does not exist (Razor's census names functions, not passes).

**Contested words.** Title: 49 words with an update store and a draw access, all snapshot class (the update writes, the draw reads), none reverse or mixed. Dogenzaka hub stage: 215 words (181 snapshot, 23 mixed, 10 reverse, 1 scratch) and 69 reverse pairs (the draw stores a word an update method loads: 0x0019DED8 with the update's 0x465B0, D3D-shadow globals; 0x041BC8B0 with 0x80BD0).

**The matrix** (draw pass k, the update's methods that write what it reads, and the Vita ms by which they must be done):

| Pass | Title: writers (words) | needs | Dogenzaka hub: writers (words) | needs |
|---|---|---:|---|---:|
| 0x4 | none | 0 | 0x433C0 (17), 0x43660 (8), one word each of 0x465B0, 0x80BD0, 0x436C0 | 6.4 |
| 0x8 | none | 0 | 0x433C0 (14), 0x465B0, 0x80BD0, 0xB5E70 | 6.4 |
| 0x10 | none | 0 | 0x465B0, 0x80BD0 | 6.4 |
| 0x20 | 0x973D0 (4), 0x97870 (4) | **13.0** | 0x973D0 (2), 0x97870 (2), 0x465B0 | 6.5 |
| 0x4000 | 0x80BD0 (3) | **12.9** | 0x80BD0 (47), 0xA28B0 | 6.6 |
| 0x40 | 0x80BD0 (3) | **12.9** | 0x80BD0 (57), 0x465B0, 0xA28B0 | 6.6 |
| 0x80 | none | 0 | 0x3FEC0 (6), 0x465B0, 0x80BD0 | 6.4 |
| 0x100 (anim and pose pass; the longest: 10.8 Vita ms of the title's draw, 8.8 of the hub's) | 0xAD7C0 (32) | 2.6 | 0xAD7C0 (80), 0xBDE30 (18), 0xC39E0 (3), 0x465B0, 0x80BD0 | 6.4 |
| 0x200, 0x400, 0x800, 0x2000, 0x20000 | none | 0 | none | 0 |
| 0x8000 | none | 0 | 0x465B0, 0x80BD0 | 6.4 |
| 0x1000 (the emitters) | 0x80BD0 (3) | 12.9 | none | 0 |
| outside any pass (the job's own code) | 0x7AF90 (4), 0x66440, 0x24700, one word stored outside any task method (0x041B3AE8) | 0.5 | 0xA5070 (6), 0xA28B0 (2), 0x465B0 (2), one word outside any task method (0x041B3AE4) | 0-6.4 |

By class: 0x80BD0 is the character class's update, 0xAD7C0 the animated objects', 0xBDE30 the H class's, 0x433C0, 0x43660 and 0x436C0 the X-class records', 0x973D0 and 0x97870 the 0x1CD320 children's; 0x3FEC0, 0xA28B0 and 0xA5070 are small ones.

**The schedule** (the update runs back to back from t=0; draw pass k starts at max(draw pass k-1 done, the update done with k's writers); frame = the draw's last pass end plus the 3.3 ms tail):

| | frame | where the draw waits | against |
|---|---:|---|---|
| title heavy window | **39.2 ms** | pass 0x20 waits 10.2 ms (it reads 8 words that the update's last two task methods, 0x973D0 and 0x97870, write at 13.0 ms) | p52 overlap 29.0; serial 40.7 (p46's 40.6-40.8) |
| Dogenzaka hub stage | **35.4 ms** | pass 0x4 waits 6.4 ms at the start (25 words of 0x433C0 and 0x43660, written at 6.4 ms) | the same |

Sensitivity (the same schedule with the named passes' constraints removed, as if those words were copied instead): title 39.2; without 0x20's, 38.5; without 0x20's and 0x4000's, 37.1; only when the 11 words of three methods (0x973D0, 0x97870, 0x80BD0) are all handled does it reach **29.0 ms** (every other pass needs the update by 2.6 ms). Hub 35.4; without pass 0x4's 25 words, 29.4 (pass 0x8 then waits 0.4 ms); without 0x4's and 0x8's, 29.0.

**Residue the matrix cannot cover.** (1) Words whose writer ends after the draw's pass has started on the free-running timeline (the cause of every wait above): title 17 of 49 (all snapshot), hub 35 of the 205 with an update store (29 snapshot, 5 mixed, 1 scratch). They are what a copy or merge, not a gate, would have to take. (2) Reverse words (the draw writes, the update reads): none in the title; in the hub 10 words and 69 pairs (the D3D shadow words 0x0019DED8 and 0x0019E22C, written by the draw front, are read by update method 0x465B0 and the update-side D3D calls): each forces the draw's pass to start only after that update method has read it, and an update method that reads after the draw wrote would have to wait for the draw, which in this order is serial. (3) Words stored outside any task method (the main loop and kernel-level code between the walks; 1 word in each run) have no pass: they hold the draw job's first code until the whole update is done unless handled by hand. (4) The scratch class (the matrix stack and the transform buffers, outside words.py's list) is not helped by order: the 19 scratch-user joins stay (p89 on the hub route: 10,364 jobs, turn joins 10,193, run list 132, D3D 25, scratch 11, delete 2; 12.6 ms of scratch joins in all, spec D8).

**Verdict (on paper).** Pass-gating inside one tick is not faster than D8's cross-tick overlap on either scene: 39.2 and 35.4 ms against p52's 29.0 and serial's 40.7. The draw's passes read words that the update's last or middle task methods write (the character class's 0x80BD0 and the 0x1CD320 children at the end of the update; the X-class records, 0x433C0 and 0x43660, in the middle), so the draw waits for most of the update at pass 0x4 or 0x20, and the gate recovers only 1.5 ms (title) to 5.3 ms (hub) of serial's 40.7. It reaches p52's 29.0 only with those few classes' words handled another way (the title's 11 words of three methods, the hub's 25 words of two methods and then 0x8's), which is a copy or merge of those classes, the thing D8 spent its checkpoints on: the order names the small set to copy, but pass-gating alone is not a design. Not built; defaults untouched; nothing on the device. The diagnostics (task-method and pass tags in the census, timing of methods and passes, the late-hooks serial census) are not committed.

### M19-D10: the PC crash in `f_000BDE30` is a draw-to-update race on the H class's flags (2026-10-27)

**The crash.** The tracked census build (JSRF_RECOMP_TRACK_WRITES and TRACK_LOADS), `--draw-thread overlap --overlap-copies off`, the hub route (`dogenzaka_from_hub.txt`), died in `f_000BDE30` +0x23f (a guest `mov ecx,[eax]` of 0xC4ADF9AA) inside `late_update_walk`, on the game thread, in 6 of 7 runs and, under cdb, in 4 of 6; the plain build with the same options ran the route clean. The faulting address and registers are the same every time (cdb: guest esi 0x05FA4800, the object; eax 0xC4ADF9AA; the draw thread inside the anim class's draw at that moment).

**Cause (case a, a real overlap race that the slower tracked build exposes).** 0x000BDE30 is the late update (+8) of the H class (vtable 0x001CDAE0; its +4 update is 0x000BDBA0). Its draw (0x000BDFD0, in pass 0x100) raises the flags +0x98 and +0x9C of the object; the two update methods read and clear them (`BDE30` +0x1AA and +0x1D8 load, +0xD59 and +0xD85 store; `BDBA0` +0x12C4 and +0x12FF load). In serial the update of tick N+1 sees the whole draw of tick N. Beside the draw it does not: a watch on the pair (stores and loads of the range, every thread, with the tick) in the tracked build showed the late update's two loads falling between the draw's two stores of +0x98 in 487 of 2,387 ticks, and the crashing tick (7113) read +0x98 = 1 and +0x9C = 1 the instant the draw had stored them. With both set the method reads field +0x160 as the head of a node list; this object kind keeps a position there (a float, 0xC4ADF9AA = -1391.8; written once by the constructor 0x000BD8D0 at birth, tick 4581, by a 40-byte block store), so the next load is the fault. It is a reverse word pair (the draw writes, the update reads and clears), the census's reverse class, which a copy does not fix. The plain build and the device hit it rarely only because the draw rarely reaches that object during the update's read.

**Not the copies, not the instrumentation.** `--overlap-copies off` crashes; the same tracked build with the gate below does not; the same build with the gate left out crashed on its first run. The device's p86 death in the load, `f_000BDE30` (console PC resolved against the retained ELF, copies on), is this function; whether it is this race is likely, not shown. The lerp deaths (pointer 0x7FFF0000 out of the model walker with the pose copies) are a different function and path; nothing here ties them to this.

**Fix.** The game thread waits at the entry of the two H methods until the draw has begun any pass after 0x100 (0x200, 0x8000, 0x400, 0x800, 0x1000, 0x2000, 0x20000; the H draw ran only in pass 0x100, which the exit line `the H draw ran in passes` reports) or has finished the job (`reverse_gate_wait`, `draw_pass_start`, hooks in `task_walk_install`; 2 s timeout, counted). The update has the slack, so the wait costs no frame time in steady state (the update ends ahead of the draw): the pairs are ordered the way serial orders them. Test: `tests/native/test_draw_overlap.cpp` (blocks until a later pass begins, or the job ends, and not with no job open; it fails with the gate removed). Measured on the PC, the tracked census build, hub route, cdb: 0 of 8 runs crash with the gate (150 s each, past the crashing tick 7113), a gate-off control crashed on its first run; the gate waited 1,985 times in 113,849 calls (27 ms in all in the slow build), 0 timeouts. Overlap stays off by default; the commit is on `d8-default` (local).

**What it implies.** The game state the update reads from the draw is a second dependency direction that D8's copies (update to draw) do not cover: 10 reverse words in the hub census (the D3D shadow words 0x0019DED8 and 0x0019E22C with update method 0x465B0; 0x05FCF688 with the H update), each to be ordered like this one, not copied. Because the update has 13 ms of slack against the draw's 29, ordering a method behind an early draw pass is free; it is the D9 verdict's reverse pairs in practice. The vertex tearing on the device is the other direction (the draw reading what the update is rewriting: the uncopied classes, the 0x190 class with its one word changing in 984 of 1,001 windows); this fix removes a crash and a flag race in game state, not that.

### M19-D11: the contested words with copies on, what each needed, and the first device run of the whole set (2026-10-27)

**The census with tags (PC, tracked build, overlap, copies on; diagnostics not committed).** Each access carries the update's task method (the writer) and the draw's pass (the reader), per 64-byte line and dword, one pass (no address drift between two runs). Title heavy window (frames 1171-1441): 14 contested dwords, 2 of them changing (the game object's +0x94, ordered by the post handshake; one word of class A, 1 change in 212 windows); the 0xD0 stage-sequence class (vtable 0x1CCE70, words changing in 8 and 15 of 212 windows) was the one class missing: copied. Dogenzaka from the hub save (window ticks 6629-7129): 52 contested dwords, 11 changing. What each needed:

| Words (hub) | Writer (update) | Reader (draw) | Fix |
|---|---|---|---|
| 084A93xx..084A9Axx, 3 to 5 words changing in 485 of 501 windows | children of the 0x000C2xxx container (vtable 0x1CDCB0, 0xCC bytes, and 0x1CDC60, 0xD0 bytes; 816 nodes) through `0x000C39E0` | pass 0x100 through the container's draw `0x000C3A60`, which walks the list from [this+0x44] and calls each child's virtuals (`0x000C25D0`) on live pointers | copy the container (vtable 0x1CDD60, 0x4C bytes) and both child types, the head and each next pointer aimed at the copies; an object registered by a base class's constructor is classed by the vtable it holds at the post (the container's constructor runs the base's) |
| 084CB550/560 (+ 084CB3A4..B4), changing in 484 of 501 windows | the 0x240 child (`0x000A28B0`, `0x000A5070`) | the character's draw (`0x00081860`, 3,006 reads a window) | copy the 0x240 child, merged back (it was left out of p85 to p89 for the device deaths that were the H race) |
| 08434C54.. (7 dwords, 11 of 501 windows) | none: the draw writes them (E class, vtable 0x1CD838, pass 0x8) | the update's `0x000B1290` and `0x000B12D0` load them | reverse gate, like the H class's: those two methods wait until the draw has begun a pass after 0x8 |
| 084C193C.. (8), 062A2850.. (6, the 0x190 class `0x3FEC0`), 0410xxxx (outside methods), 084C8C9C, 084CABEC (children classes 0x1CD320, 0x1CD3A0), 0019DED8 and 0019E22C (the D3D shadow words, update `0x000465B0`) | various | passes 0x4, 0x80, 0x10, 0x20, all passes | never change in 501 windows (CHANGED = 0): harmless, nothing needed. The 0x190 class's one word that changed 984 of 1,001 windows on the garage route does not change on the hub route. |

Result: with the copies above and the reverse gates, the hub route's changing contested dwords are 0 of 38 (11 before); the title's are the handshake word and one word. The census cannot see ordering, so the E class's 7 reverse dwords still appear as contested, as do the H flags.

**Device (session s60, p90cpu = the branch `m19-overlap-fixes` commit 47872e89, bank d415, `--catch-up 3`, no strict bank).** Valid legs: serial title (twice), overlap title, serial hub, overlap hub; the title legs ended at 75 s before the window (frames 1171-1441), the hub overlap leg at 247 s before ticks 6600-7600 (13 fps), so no Razor table of an overlap run in a heavy window exists. Findings from the logs:
- **The comparison by frame number is not a comparison by content.** Serial with catch-up 3 runs 3.0 ticks a frame (frame 631 is tick 1657; ticks/s 38-39 at 12.6-13.1 fps); overlap runs 1.0 tick a frame (frame 1171 is tick 1413; 10-11 fps, 10-11 ticks/s), because `--overlap-skip-draw` was off and the overlap's catch-up is that option's policy (boot.cpp: `overlap_decides`). The logic ran at a fifth of serial's rate. Windows must be ticks, and the overlap run must have `--overlap-skip-draw on`.
- **Hub overlap, 4,308 jobs in 247 s.** Draw phase (the game thread's wait in the tail) 57-83 ms a tick against serial's 15-18 ms a drawn tick; update 1.3-7 ms against serial's 9-12. All three cores are 95-98% busy in the draw phase in both modes (idle 1.2-3.7 ms of 57-83 for overlap; 0-1.8 of 15-18 for serial): the system is CPU-bound, not idle. Per job the draw thread: emitter-gate wait 11.4 ms (3,139 jobs reached it, 2,976 waited, 48.9 s in all, 16.4 ms each); recorder ring waits 14.1 ms (4,514 waits, 60.6 s; serial 1,434 waits, 16.4 s over 5,141 frames: 3.2 ms a frame); idle between jobs 7.5 ms (the update, the epilogue 0.42, the copies beside the draw 2.16: poses 0.30, objects 1.84; 389 objects, 113 KB a post). The game thread: reverse gate 127,787 calls, 5,550 waited, 104.7 s in all (18.9 ms each, 42% of the run), turn joins 4,080 (28.7 s, 7.0 ms each), run-list joins 203 (4.2 s, 20.6 ms each).
- **Why the reverse gate waits 19-35 ms on the device and nothing on the PC.** The gate parks an H or E method of the (1-7 ms) update until the draw has begun a pass after 0x100 (0x8 for E): about 50-70% into a 70-90 ms job on the device, 3 ms into a 6 ms job on the PC. The update is not on the critical path, but its end now trails the draw's pass 0x200, and the draw's emitter gate (pass 0x1000, about a millisecond after 0x200 in the PC's order) waits for the update to be idle: the two gates form a chain that stalls the draw thread about 11-16 ms a job. The wait is the draw still being in its earlier passes; the job was posted on time (7.5 ms gap).
- No glitch or crash was seen in the valid legs (no probe leg ran: the session was stopped at the coordinator's request for the CPU3 session).

**D11, the PC model of the device's long job (2026-10-27; diagnostics not committed).** `JSRF_OVERLAP_PASSMODEL=75` makes each draw pass begin at its measured share of a 75 ms job (the hub route's shares: 0x4 at 0, 0x8 0.234, 0x10 0.274, 0x20 0.352, 0x4000 0.372, 0x40 0.407, 0x80 0.564, 0x100 0.572, 0x200 0.916, 0x1000 0.951, 0x20000 1.0), `JSRF_D11_UPDATE_MS=n` sleeps n ms in the update after a reverse-gate wait (the update's work after the gate), `JSRF_D11_NOGATE=1` leaves the gates out. Hub route, overlap, copies on, `--overlap-skip-draw on --catch-up 3`, 130 s, PC:

| Run | fps | ticks/s | ticks a job | reverse gate | emitter gate |
|---|---:|---:|---:|---|---|
| default budget (33 ms), gate on | 13.26 | 13.26 | 1.00 (1,172 asks refused: did not fit the frame) | 813 waits of 20.6 ms | 0 of 427 waited |
| default budget, gate off | 13.27 | 13.25 | 1.00 (1,178 refused) | none | 0 of 432 |
| default budget, update 6 ms after the gate | 12.92 | 13.00 | 1.00 | 824 waits of 12.0 ms | 412 of 432 waited, 4.9 ms each |
| default budget, update 20 ms after the gate | 12.75 | 12.75 | 1.00 | 822 waits of 11.8 ms | 411 of 432 waited, 18.5 ms each (device: 16.4) |
| `--overlap-tick-budget 0`, gate on | 13.30 | 39.7 | 2.89 | 286 waits of 21 ms | |
| `--overlap-tick-budget 0`, gate off | 13.30 | 39.7 | 2.89 | none | |
| budget 0, update 20 ms after the gate, gate on | 13.30 | 39.8 | 2.68 | 468 waits of 5.4 ms | 255 of 596 waited, 15.7 ms each |
| budget 0, update 20 ms after the gate, gate off | 13.30 | 39.8 | 2.89 | none | 0 of 652 |

What it shows. (1) The reverse gate is not what keeps the overlap at one tick a job: with the gate off the default budget still refuses every tick, because the policy holds a tick beside a job to a 33.3 ms frame budget and the job (72 ms) exceeds it; that is `--overlap-tick-budget` (0 = none). (2) With the budget off, the exact gates cost nothing at the model's job length: the first tick after a post waits for the draw to pass 0x100 (21 ms), the others run behind it, 2.89 ticks a job with and without the gate, 13.30 fps both. (3) The chain of the reverse gate and the emitter gate reproduces (18.5 ms waits at the emitter gate with 20 ms of update work after the gate, the device's 16.4) and costs 3.5% of the job count and 7% of the ticks (2.68 against 2.89 a job) in the worst model. So the exact ordering is affordable once the ticks may run beside a long job; whether ticks beside the job slow it on the device (35 ms alone, 43 beside two ticks in the heavy flyover) is the device's to say (session s63).

**D12, merges at a tick boundary; the H class's at its gate (2026-10-28; diagnostics not committed).** The device died twice at the same place in the title attract of a hub-route leg (s63, budget 0, frame 4351, tick ~6150, `f_000CC910`, no core fetched). The PC reproduces the class of crash: `--draw-thread overlap --overlap-copies on --overlap-skip-draw on --catch-up 3 --overlap-tick-budget 0`, an input script holding only `0 0 -` (the title attract, no inputs), the warm-hub userdata, `JSRF_OVERLAP_PASSMODEL=35 JSRF_D11_UPDATE_MS=8 JSRF_D11_METHOD_US=30` (the draw's passes at their shares of a 35 ms job; 8 ms of update after a gate; 30 us spun before each task method the game thread calls, so the PC's update takes the device's 7 to 10 ms a tick): an access violation in `f_000BDE30+0xF1` (the H class's late update, `mov esi,[rdi+rbx]` with RDI = 0x3F800000, a float read as a list head) at tick 6100 to 7300 in three runs of four; none of one run with `--overlap-copies off`. The diagnostics that found the cause: a probe at the H class's methods (the flags +0x98 and +0x9C at the update, compared at the late update of the same object) counted 701 changes in 80,000 pairs (batches of a dozen objects, 0 to 1 in +0x98), and a log of the joins that are not a turn's showed a run-list join in the tick before every crash.

Cause. A join in the middle of a tick (a run list change, a Direct3D entry, a scratch user, a deletion) merged the merge_back classes' words into the live objects while the update was running. An H object's update read its flags before the merge and its late update after it: the serial order never lets an object's flags change between its methods, and the late update took a branch the update had not set up. The device's `f_000CC910` (the 0x1CE320 state class, reading `[owner+0xE0]`; its owner is a 0xEC task of vtable 0x1CDFF0, neither copied) was never executed in 12,000 ticks of the PC's hub route, serial or overlap, nor in the idle title, so the device's site is not proven to be this one; both are the update meeting a word that changed under it, and a merge into a live object is the only write the draw side makes (the census, 88 job windows around the event: reverse words 0).

Fix. (1) A join that is not a tick boundary (Turn, Boundary, Exit) closes the job but leaves the merge pending; the next boundary join makes it, before the post. (2) The H class, whose draw (pass 0x100) writes what its update reads, is merged where the serial order has the update read it: at the reverse gate, once the draw has begun a pass after 0x100, before the update's first H method of the tick, or at a mid-tick join that comes before the tick's first H method (`object_snapshot_merge_class`; the join leaves merged entries alone). Result on the PC (same setup): 0 changes in 140,000 pairs (two runs) against 701 in 80,000, and no crash in three runs of 330 s (to tick 9,680) against three in four. Tests: `M19-D12` in `tests/native/test_draw_overlap.cpp` (fails with every join merging) and `test_object_snapshot.cpp`.

Still not serial-exact. The G, X and Y classes (0x1CD730, 0x1CA678, 0x1CD518) are merged at the boundary: the update beside a job reads their words as they stood before the draw's stores, one tick late. Making them exact is the H class's treatment per class: a gate at the class's first update method that waits for the pass that draws it and merges it.

**D13, the G and X classes merged at their gates (2026-10-28; diagnostics not committed; main cfca4392).** The G (vtable 0x001CD730, draw 0x000AE560 in pass 0x10) and X (0x001CA678, draw 0x00043EC0 in passes 0x4 and 0x8) classes are drawn on copies that D12 merges at the tick boundary, so the update beside a job read the words their draw writes one tick late, where the serial order reads them current: G's +0x10, +0xE0, +0xE4, +0x184 and +0x188, which its update (0x000AE290) and late update (0x000AE430) compare and clear (+0xE0 and +0xE4 at 0x000AE3F1 and 0x000AE44F), and X's +0x1C of each 0x54-byte record, which its update (0x00043370) and late update (0x000433C0) load. Each class now has H's treatment, from one table (`host_native/runtime/reverse_classes.h`, which also lists H and the live-drawn E class and replaces the gate hook's hard-coded method lists): the update's first method of the tick waits until the draw has begun a pass after the class's last (G: after 0x10; X: after 0x8) or finished the job, then merges the class once (`object_snapshot_merge_class`); a join before the tick's first method of the class merges it there; the join leaves merged entries alone. The Y class (0x001CD518, the character's 0x240-byte child; draw 0x000A2960 in the character's draw, pass 0x2000) has no gate: its draw writes +0x1AC, +0x1B0 and +0x1B4, and every load of those offsets in the translation is in the draw (0x000A29D7 to 0x000A3207) or the constructor (0x000A4FE3), none in its update (0x000A5070) or late update (0x000A28B0), so the merge at the boundary, before the next post copies the object, is already exact (1 word merged in the hub route's 24,300 ticks, 72 in the stage route's 24,183).

Result on the PC (idle title; hub route; the Dogenzaka stage route from boot; budget 0; `JSRF_OVERLAP_PASSMODEL=35 JSRF_D11_UPDATE_MS=8 JSRF_D11_METHOD_US=30`; each object's words at the end of its update compared with the start of its late update, against the serial run's own differences): G differed in +0x14 in 1,621 of 12,000 pairs and +0x40 in 3 with the gates off, and in nothing but the serial run's +0x34 and +0x1B8 with them on; X's own +0x1C words never differed between its methods in either state. The words the gates merge before the update reads them (read a tick late without them): G 30,447 (idle, 9,889 ticks), 14,832 (hub), 17,950 (stage); X 18,211 (stage); none are left for the boundary. Tests: one M19-D13 case per gated class in `test_draw_overlap.cpp` (the G case fails with its row removed), the join before a class's first method, the table's consistency and Y's absence from it.

Found on the way, not fixed or not proven: the pose post read the last bone record of a cached layout before it checked the array was readable (`pose_snapshot_post`, `key_of`), which killed the PC's stage route at tick 17,309 in two runs (fixed, own commit 135418fa, with a test). The late update of the class of vtable 0x001CD7B0 (update 0x000AF860, late update 0x000AFA90, draw 0x000AFD40 in pass 0x100, not copied) crashed 3 of 7 stage runs at ticks 22,065 to 22,402 reading a list head of 0x3900 at `[esi+0x1A0]` or `[esi+0x1DC]`; its draw clears +0xC0 and +0xC4, which the late update reads first, but a gate on its methods (and on the 0x290 class, vtable 0x001CD7F8, draw 0x000B06E0 in pass 0x100, whose draw writes +0x130, +0x134 and +0x230 that its methods read) did not stop it, and the serial run is clean to tick 35,986, so the cause is not found; both rows were left out. A draw-thread crash in the model walker (`f_0005D3B0+0x8F9`, null model pointer +0x120, tick 20,035) happened once. The overlap stays off by default.

**D14, the reverse gates are in the methods' slots; the W class (2026-10-28, main c30c99d4; diagnostics not committed).** The stage route (the Dogenzaka stage from boot, `dogenzaka_stage.txt`) died at ticks 22,000 to 22,700 in `f_000AFA90+0xAC` in 13 of the 17 PC runs long enough to reach them (budget 0, the 35 ms job model, a slowed update, under cdb): the late update (0x000AFA90) of the class of vtable 0x001CD7B0 (W, 0x20C bytes, created by 0x000B9E70 with the task flags 0x00200100: drawn in pass 0x100, not copied) following a list head [esi+0x1A0] or [esi+0x1DC] that held 0x3900 or a float. Per-object histories at each call of its update (0x000AF860), late update and draw (0x000AFD40), taken with wrappers on the three slots, gave the cause. W's draw raises +0xC0 (0x000AFD6F) and, when it goes on, +0xC4 (0x000AFE96) (D13 said it clears them; it sets them to 1); its update, seeing both, sets up the list node at +0x194..+0x1B8 and registers it (0x000AFA31 to 0x000AFA87); its late update, seeing both, follows the head (0x000AFAA0 to 0x000AFAE0), a field nothing in the class writes, so it holds the heap's old bytes. In serial the draw of tick N comes before the update of tick N+1. In overlap the update ran with the job's draw not begun (passes 0, c0 = c4 = 0), the draw then raised the flags on the draw thread, and the late update ran with the job finished and both set: c0 came up between an object's update and its late update every tick the object was drawn, and on the tick that raised c4 as well the late update walked the heap's old bytes (tick 22,635 in two runs). The class had no gate, and a gate on the native walk's call did not help (the crash stayed at tick 22,635 with the gate on and off): the game reaches the methods through more than one walk. The update runs through 0x00011070 (calls +4) and through 0x000112A0, a translated function that calls +0x10, whose slot for W (0x000AECC0) is `mov eax,[ecx]; jmp [eax+4]`; the tick ends through one of five late walks (+0x08, +0x14, +0x20, +0x2C, +0x38, chosen by the manager at 0x000123E0), the +0x14 slot (0x000AEE80) being `mov eax,[ecx]; jmp [eax+8]`. The gate hook sat in the native walks' call and so reached only the first of each; the stage transition runs the others, and the D10 and D13 gates (H, G, X, E) had the same gap there. `install_reverse_gates` now wraps each method of the table (`reverse_classes.h`) in its own slot: the gate, then what the slot held, so a call from any walk or from translated code waits; it replaces `set_reverse_gate_hook`. The table gets the W row (draw pass 0x100). Result on the PC (same setup): none of five stage runs with the gates in the slots crashed, to tick 25,000 (13 of 17 did before); the idle title and the hub route (24,000 ticks) are clean. Test: a call of a gated method's own slot waits for the draw's pass and runs the method (`test_draw_overlap.cpp`, fails with the wrapper not installed). Not found: the model walker's null +0x120 read on the draw thread (tick 20,035, once, `f_0005D3B0+0x8F9`) did not recur in 14 later stage runs, so it is not shown to be related; the 0x290 class (vtable 0x001CD7F8, draw 0x000B06E0 in pass 0x100) has the same pattern (its draw writes +0x130, +0x134 and +0x230, which its update and late update read) but no crash, so it has no row. The overlap stays off by default until the device shows it clean.

### M19-D15: the device's s65 overlap run, the head offset in its probe, and the stage-load hang (2026-10-28)

Device (s65, devkit, Razor HUD off, D14's SELF c30c99d4, overlap with copies at `--catch-up 3`): the title flyover ran 22.32 fps at 33.23 ticks a second and the hub (ticks 6,600-7,600) 22.42 fps at 33.30, both clean to tick 12,400 and more; the serial hub ran 18.30 fps at 54.91 ticks. The probe leg (overlap, hub, `--probe-frames`) stopped logging at 122 s, during the hub-to-stage load, and left a core.

D15.1 The probe frame 2600 (overlap against serial; the character's head and hood beside the shoulders in the overlap image) is not evidence of a vertex defect. The two runs are at different game moments at the same frame number (2500: overlap mid-trick under a viaduct, serial standing on the rooftop; 2550: overlap on the loading screen, serial on the rooftop; 2600: camera, yaw and the robot NPC differ), so any comparison by frame number or tick compares different poses. Game logic depends on frame time, so the PC cannot make a same-tick pair either (at hub tick 2,610 the player's root bone differs between the modes), and `--deterministic` refuses `--draw-thread overlap`. Serial against serial is bit-identical per tick, so the tooling is sound and the scenes do diverge. A pose difference is therefore established only by the inputs inside one overlap run. (Corrected by M19-D18: an overlap tear of the head and hood was real, the shared model matrices and the live chains, found with the slowed PC overlap that this section's runs did not use.)

D15.2 Inside one overlap run (PC hub route, copies on, skip-draw on, tick budget 0, `JSRF_OVERLAP_PASSMODEL=35 JSRF_D11_UPDATE_MS=8 JSRF_D11_METHOD_US=30`; diagnostics in `m18-bridge.out/d8/d15_part1_diag.patch` and `d15_part1b_diag.patch`, not committed): pose-copied models (instance class 0x001CA5CC, the characters' 20-bone bodies) never changed node state between two walks of one instance in one job (0 of 244,375 pairs). Models walked live (instances of the helper class 0x001CAA8C, 2- and 11-bone skeletons, about 19% of the walker's calls) disagree within a job less in overlap (11.8%, 5,663 of 47,936) than in serial (23.8%, 14,931 of 62,716): no tearing signature. No draw method of a copied class received the live object, and no pose-entry write fell inside a walk of a live model. The tracked census's live-changing draw reads are D3D (`f_000477C0`, `f_00153B70`, `f_00153C50`) and, in an earlier scene, emitter-stage code (`f_0003C310`, `f_0015A880`, `f_0011DD10`) that part 2 of the draw gates; its `f_0005D3B0` hits are artifacts (a tracked build has no native walker, so nothing is rebased), and so are reads of the copy arena through a snapshot taken at the post, before the copies exist. The game thread's matrix-stack copy differs from the stack the draw leaves in about 94% of jobs, but poisoning its current and scratch matrices with NaN at every post put no NaN into 800,000 palette matrices or anywhere in guest memory, so the update reads no stale stack.

D15.3 (closed) The class with vtable 0x001CAA8C (+4 0x48190, +0xC 0x48390; node builders 0x4798D, 0x48606, 0x4866B, which call the walker 0x5E9B0) is a model-instance helper, not the characters' attachment. The characters' draw reaches the walker through 0x81A5A, 0x48E0F and 0x4798D, and its models are pose-registered and rebased. The live-walked instances belong to map objects: the 0xC3A60 container's children, the 0xB5EB0 class, 0x74CD2, 0x7D8AB, 0xF8026, 0x5BE33 and the scene path 0x1382F. The hair and hood chains are the attachment simulation 0x15520, which runs in the update (from 0x9E910, the character model update, and 0xAE430, 0x1FFF0, 0xCED90) and places its points through the matrix stack at update time; the draw reads no parent bone matrix. The overlap shows no offset between a pose's tick and its body's. No change. (Corrected by M19-D18: the character's draw computes model 0's bone matrices itself, shared with the update, and reads the chains' roots and points, which the update rewrites; both now get the draw's own copies.)

D15.4 (the stage-load hang, not reproduced) Both s65 probe-leg logs end at the first read of `ptclE008.dat`; the clean run's next line opens `ptclE008.bin`. The core (guest base 0x84A00000) shows the game object ticking in pacing mode 0 at tick 4,511, the draw and render threads in the common wait, and the game thread in SceLibKernel (pc 0xE00005E6) under `f_00085FC0`, `f_00023F20`, `f_00023C50`, `f_000265A0`, `f_00086AC0`, `f_0015BF30` and `f_001624B0`; the running threads' symbols are not trustworthy (identical-code folding). The PC did not hang with 40 draw jobs stalled 2.6 s over the load (33 reverse-gate timeouts), with a 1.7 s render stall at nine frames around it under a three-recording budget, or with a 12 s consumer stall (the tick kept moving). Diagnostic, main d0e4e5fa: when the game's tick counter stands still for 5 s, `jsrf-native` logs a `STALL:` warning (again after 10 s more, three lines at most) with the overlap's job, gate, pass and join state (`native::overlap_state_line`) and the frame queue's drops and waits (`host_common/pacing/stall_watch.h`, called from the render loop's new `RenderLoopHooks::idle`, which runs on every turn because the loop wakes about every frame time even when the game and draw threads are stuck). A slow load with no tick for 5 s logs it too, so it is read beside the file lines. The next device hang is diagnosed from that line. The overlap stays off by default.

D15.5 (device, s66, main d0e4e5fa, the same legs as s65's probe legs: hub route, overlap with copies at budget 0, `--catch-up 3`, probes at frames 2000-2600, Razor CPU; HUD off) Both overlap legs passed the hub-to-stage load (each opened `ptclE008.bin` after the `.dat` read at 123 s), logged no `STALL:` line and ran the whole 330 s; the s65 hang did not recur in two runs. Hub window t6600-7600 (with probes, so not a timing run): overlap 668 frames for 1,001 ticks, Razor frame means 39.8 and 38.1 ms; serial 338 frames for 999 ticks, 50.1 ms. The head pose is settled by matching ticks, not frame numbers (the tick lines put overlap's frame 2600 at tick ≈3,180 and serial's at ≈3,640, serial's frame 2400 at ≈3,234): serial at tick ≈3,234 shows the same head-to-the-right pose with the hood's collar showing as both overlap runs at ≈3,180, and serial at ≈3,640 has the head back over the collar. The pose is the character's idle animation at that moment, in both modes; it is not an overlap defect. The two overlap runs at frame 2400 (both mid-trick) agree with each other.

### M19-D16: the 0x290 class gets its reverse gate (2026-10-28, main 439522a2)

D14 left one class with W's pattern ungated because it had never crashed: the 0x290 class (vtable 0x001CD7F8: +4 update 0x000B0210, +8 late update 0x000B0600, +0xC draw 0x000B06E0), created by 0x000B9E70 with the task flags 0x00200100 (0x000B9FFA), so drawn in pass 0x100, and drawn live (`object_snapshot.h`). The draw stores +0x130 (0x000B0713), +0x230 (0x000B09BC) and +0x134 (0x000B09C9). The update reads +0x130 (0x000B03FE) and stores +0x230 (0x000B02F3), which the draw reads (0x000B0808 to 0x000B0917). The late update reads +0x130 (0x000B061D) and clears +0x130 and +0x134 (0x000B06C2, 0x000B06CC). Beside the draw, the update could read the flag before the draw set it and the late update could clear it first, moving the flag a tick, and the update's +0x230 store raced the draw's reads. The overlap's goal is the serial order, so the class gets a row `{0, 0x000B0210, 0x000B0600, 0x100}`; the boot line now reads `reverse gates on 12 methods of 6 classes`. (The other class `object_snapshot.h` names beside it, the 0x4C class with vtable 0x001CD838, is E, gated since D10.) Result on the PC (hub-to-stage route, overlap, copies, skip-draw, budget 0, `JSRF_OVERLAP_PASSMODEL=35 JSRF_D11_UPDATE_MS=8 JSRF_D11_METHOD_US=30`, 330 s): with the row 30,655 gate waits, 90.8 s in all, no timeouts, to tick 19,214; without it 28,400 waits, 101.4 s, one timeout, to tick 18,293. Neither run crashed or logged a `STALL:` line. Test: M19-D16 in `test_draw_overlap.cpp` (fails without the row). The overlap stays off by default.

### M19-D17: early visibility (2026-11-07)

*Why.* With the D3D front inline under overlap the heavy title runs 22 fps at 59 ticks/s (s126; the 26 fps of spec M27's s124 was at 40 ticks/s), and the game thread's waits set the frame: about 7 ms a frame in the reverse gate's polls and 6 ms in other waits, while its update work is about 12 ms a tick. In the s126 capture the first tick after a post polls G's gate for 7 to 12 ms while the draw runs passes 0x4, 0x8 and 0x10; over the route G takes 11,005 of the gate's 11,137 waits. In the exact build H, W and the 0x290 class wait for pass 0x200, about 25 ms into a heavy job (M27, s121 to s124).

*What the gated calls are.* The four classes are 0x000B9E70's map objects. Each draws in one sorted pass (G 0x10, the task flags 0x00200010; H, W, 0x290 0x100, flags 0x00200100), where 0x000110A0's first walk calls the draw with the pass's first argument (the table at 0x001EB880: 2 for pass 0x10, 7 for 0x100) and its sorted walk with the second (3, 8). The first call (`FUN_000ae560` case 2, `FUN_000bdfd0`, `FUN_000afd40`, `FUN_000b06e0` cases 2 and 7) only computes visibility: push the matrix, the object's translate, rotate and scale, `FUN_000b9b50` (the model's sphere point through the current matrix and the device's +0x9C, `game::render::sphere_in_view`, which reads the near, far and side-plane globals 0x0022E6AC, 0x0022E6B0, 0x00264E78..0x00264E94), pop, and store five words of the object (`VisibilityCall::words`); the first word is also stored, as 1, by every call when the object's region bit (0x0020C6C8, set by the camera's draw 0x00023F20 through 0x0006A970) is set. The second call renders. The update methods read only those five words of the draw (Ghidra and the XBE: 0x000AE290, 0x000BDBA0 read the flags and add a record to the tick's collision list 0x0022FCE8, which only the tick 0x000123E0 reads; H's late update 0x000BDE30 starts effects, which create tasks and so join, and clears the flags).

*The design.* At the start of each viewport pass (0x00012C80, whose overlap wrapper already runs on the draw thread) the draw thread walks the run list as the pass's first walks will, with the same tests (the pass's first argument as required flags, the view's +0xC as mask, and for a pass with its second argument set the second walk under push and translate_by(view + 0x18) that skips flag 0x00200000), and makes each visibility class's first-walk call for the tasks of that class in its pass (`host_native/runtime/early_visibility.h`). It publishes the classes it called; the gate (`reverse_gate_wait`) lets a published class's methods through before the pass, except a late update marked `late_waits`: G's (0x000AE430) steps its cloth (0x00015520 on +0xF4, points at [+0x84]) that the pass's rendering call reads live. Because the rendering call now runs beside the update, every class whose late update stores what that call reads must be copied: W (+0x4C, +0xCC) and the 0x290 class (+0x190, +0x194) join H and G as merged copies (`object_snapshot.h`), and their reverse rows name their vtables, so each class is merged at its gate as D13 does. The pre-walk runs only when the game object's walk modes (+0x40..+0x4C) are 0 (0x000110A0 is the walk) and its run list (+0x7FA4) is not empty; a job with no pre-walk gates as before.

*The check.* The pre-walk's calls are exact only if nothing between the viewport pass's start and the class's pass changes what they read (the frustum globals, the region bits, the matrix stack's top, the object's copy). So when the pass's own call comes, the wrapper of the draw's slot makes it on a scratch copy of the object with the five words as they were before the pre-walk's call and compares the stores; the object is not called again. The exit log counts what would make the run differ from serial: calls whose stores differed (the copy then takes the pass's words), pass calls out of the pre-walk's order or past its calls, pre-walk calls the pass never made, and a later viewport pass of the job that changes a published object's words (the gate opened on the first view's). Every one of them should be 0; a nonzero count is a reason to drop the class from the table, not to exclude it from a check.

*E.* The device's s127 showed the heavy title's gate waits were E's, not G's: about 140 a run of about 11.7 ms, where pass 0x10 begins late (G's 11,100 waits are the gameplay scenes'). E (vtable 0x001CD838, task flags 0x00200008, so pass 0x8 with argument 1, one walk) has no call that only computes visibility: its one call, for each record in use whose region bit is set, stores +0x74 = 1 and, unless the record's state +0x144 is 10, its sphere through the record's transform into +0x138 and +0x13C and +0x78 = 1 for class 0 or 1, and renders the record (0x000B2D40..0x000B2F12). So for E (`VisibilityCall::records`) the pre-walk computes the four words natively with the same decompiled rows (the region bit test, matrix push, translate_by, rotate_xyz, scale_by, `classify_view_depth`, pop), and E's pass call is made as it comes, its records' words computed again from the pass's state before it and compared with what it stores after it. E becomes a merged copy with its records, as X is. `JSRF_EARLY_VISIBILITY_AUDIT=1` is the PC's check of the native computation: the pre-walk and the checks run but the gates open only at their passes, and before E's pass call its records get back their words from before the pre-walk, so the draw's own stores are compared with the native ones.

*Tests.* `test_early_visibility.cpp` (the pre-walk's order, filters and mirror, the check and each count, the registers kept, and the records kind) and the M19-D17 cases in `test_draw_overlap.cpp` (a published class's update passes before the pass; a `late_waits` late update still waits).

*The whole-branch review (70f5a28f).* Four facts the first version missed, each with its test:
1. **The sort depth.** The fifth word (+0x10) is the sort key, and the sorted walk reads it from the live task right after the call (0x000110FC: `FLD [ESI+0x10]`, ESI the task), not from the copy the draw was handed. After each call class's visibility call on a copy (the pass's checked call, or an unwalked one) the copy's +0x10 is stored into the live task; the gate's merge stores the same word later.
2. **Objects not copied keep the gate.** When a pre-walked object, or E's records, has no copy (the copies off, the arena full), the pass stores into the live object, so the pre-walk does not publish that class for the view (`calls on objects not copied` in the exit line).
3. **The matrix.** H's, W's and the 0x290 class's visibility calls also store the current matrix (0x001BA950: 16 floats at +0x100, +0x144, +0x1F0; 0x000BE12E, 0x000AFE6B, 0x000B099E) for their rendering call to load (0x001BA8F0). `VisibilityCall::matrix` names it, and the check compares it with the five words.
4. **A viewport pass not pre-walked** (a walk mode set, an empty run list) closes the last pre-walk's calls, so its pass calls are made as they come and are not checked against another view's.

The snapshot's per-merge `drawn` flags became atomics: the draw thread sets them while the game thread may merge at an early gate.

*On the device (GPU-timing Razor builds, heavy window 1081-1231, `fast_route213`, overlap + copies + skip-draw, budget 0, catch-up 3, the D3D front inline).* s128, A-B-A: g8 (ad9c232c, the gates as D16 left them) 22.09 and 22.09 fps at 33.1 ticks/s; e1 (D17 without E) 23.48 fps at 58.6 ticks/s. s130, A-B-A: e1 23.37 and 23.99 fps at 59.0 and 58.9 ticks/s; e2 (D17 with E) 26.26 fps at 58.7 ticks/s, which is the inexact upper bound's 26.23 (s129: every gate of the heavy title removed but G's late update). Over each whole route e2 made 15,019 checked calls, none differing, and E waited 0 times (e1: 134, 1.6 s); G's remaining waits (4,433, 3.3 s) are its cloth's late update in the gameplay scenes. The e2 capture (s130, 24 steady frames of the heavy title) runs 37.7 ms a frame: the game thread 27.8 ms and the draw thread 28.6 ms of work, each waiting about 8 ms a frame for the other, the gate's polls 2.0 ms, and the render thread 28.9 ms (about 5 ms of it the capture's own sceRazorCpuSync).

### M19-D18: the character's model matrices are the draw's own (2026-11-07)

*Symptom.* On the device under overlap (e2 and e3, and g8 with D16's gates) Corn's hat moved off his head, the title's lighting flickered and polygons flashed across the screen for a frame. On the PC the same shows in probe images of consecutive frames with `JSRF_OVERLAP_SLOW=36:3` (the Vita's job timing): a one-frame A-B-A of two poses of Corn, his outline and hat on another pose than his body, and the shadow volume drawn as polygons across the street. A pixel that differs from both neighbouring frames while they agree is the measure: serial's worst dialogue frame has 674 such pixels (animation edges), overlap's 34,115 in the run that found it (the result's 43,747 "without" is the run the fix was compared against, a separate slowed run of the same frames: the measure moves between runs). D17's earlier gates made it more frequent (744k against 449k pixels over 501 frames with the gates at their passes), not new: **D15.1's head and hood offset was this defect, not a difference of game moments.**

*Where.* Holding the update after each post until the draw had begun a given pass bisected it: clean when held until pass 0x40, torn when held only until 0x4000. Pass 0x4000 calls one draw: the character task's (vtable 0x001CCFF8, 0x00082770 -> 0x00081860) with argument 15, which draws the parts of [this+0xF58] (0x00082720..0x0008273B, through 0x0006A100 to 0x00069D70 or 0x00069DC0) under the bones' world matrices of the model at [this+0xF20]. The model (vtable 0x001CA5CC, 0x8C bytes, over the base class 0x001CAA8C of 0x74 bytes) keeps one 0x40-byte matrix a bone at [+0x20], [+0x1C] bones. The walker 0x0005E9B0 stores them (0x0005EA95..0x0005EA9D) for whoever calls 0x00047970 with the model: the character's draw does at 0x00081A55, before its argument switch, in each of its three passes (0x4000, 0x40, 0x1000), and the update does too (gating the class's update 0x00080340 and late update 0x00080BD0 until after pass 0x40 removed the tear: 769 pixels at worst). Beside the draw the update's stores landed between the draw's and its reads.

*Fix.* The model is part of the loaded bank and shared by every object that names it, so the array is scratch each side computes before it reads it. The gate would have to hold until after pass 0x1000 to be exact, and would cost the update most of a heavy job (in s124 pass 0x200, which comes before 0x1000, began about 25 ms into a 32.6 ms job; the title has characters: the gate after 0x40 waited 4,030 times over 150 s of the PC's title). So the object snapshot gives the draw its own: `SnapshotClass::models` and `model_count` name a class's model pointers (the character's thirteen, +0xF20 to +0xF50), and at the post each model with matrices of its own gets a proxy in the arena (its class's bytes, +0x20 aimed at a copy of the matrices as the update left them), and the copy's fields are aimed at it; a model several fields name gets one proxy. Of a character's thirteen models only the first has a bone tree and matrices (the others have +8 null and flag 4, which 0x000480C0 tests): 1.4 to 1.9 proxies a post on the PC routes. The live object and model are untouched, nothing is merged back (each draw call computes before it reads), and a field that is not a model of a known class, or one with more than 256 bones or unreadable matrices, is left live and counted. Under 0x00047970 the walker stores nothing else per model (its mode 2 handler is 0x00011C90, the empty stub).

*Result on the PC (slowed overlap, the same frames).* Corn's dialogue: worst frame 927 pixels on Corn (43,747 without), 99k pixels in all; the skating that follows: worst 1,273 (18,112 without), 38k in all (294k without). The title flyover's own transitions flash by design, so its check is the device's eye.

*The chains (the whole-branch review).* The character's draw also draws its ten hair and hood chains, [this+0xF5C..+0xF80] (stored at 0x0009CD0F), in the loop 0x00082070..0x00082137: 0x00015F90 calls 0x00015BA0, which reads the chain's root matrix (+0x44), its points ([+0x84], 0x5C bytes a bone of the model at +0x38, allocated by 0x00015D90) and its grid (+0x10C, +0x110), and computes the model's matrices from them. The update's chain step 0x00015520 (from 0x0009E910, after it roots each chain at a bone of model [F88] through 0x000480C0) stores the root (0x00015534) and the points (0x000155BF..0x00015614). Beside the draw the hood could be drawn from the next tick's root under this tick's body. So the class's chain fields (`SnapshotClass::chains`, `chain_count`: 0xF5C, 10) are aimed at read-only copies made at the post: the chain's 0x118 bytes (vtable 0x001C454C, constructor 0x00015420, 0x0009CCDC's _malloc) with +0x84 aimed at a copy of its points. The draw stores nothing into the chain, so nothing is merged back; the model at +0x38 stays live, since the draw computes into it as in serial and the update does not. A chain field that is not a chain, a model with more than 256 bones, unreadable points or a full arena leaves the field live and counted. The proxies and the chain copies are made after the swizzle and before the merge entries' copies as made, so a merged class's copy never carries an arena address back into the live object. The exit line reads `<n> model proxies and <n> chain copies a post (spec M19-D18), <n> models and <n> chain fields refused in all`; a model refused in a post is counted once in it.

*Tests.* `test_object_snapshot.cpp`: the proxy (the class's bytes, the matrices copied, the draw's and the update's stores kept apart, one proxy for a shared model, a model without matrices left live), the fields left live and counted, the chain copies (the chain's bytes and points copied, the update's stores kept from them, the live object and model untouched, a field that is not a chain refused), the chains refused for an implausible bone count or unreadable points, and the character row's fields.
