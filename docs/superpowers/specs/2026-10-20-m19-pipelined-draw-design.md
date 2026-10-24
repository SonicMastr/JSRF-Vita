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

## Not in this milestone

- Making the draw phase itself faster than 16.7 ms.
- Splitting the draw across more than one thread.
- Any change to deterministic mode's exactness.
