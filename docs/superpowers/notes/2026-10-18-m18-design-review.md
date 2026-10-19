# M18 design review: findings and resolutions (2026-10-18)

The M18 draft (`docs/superpowers/specs/2026-10-18-m18-game-thread-design.md`, written outside the repository on
2026-10-18) had two adversarial reviews: a correctness lens (15 findings) and a performance lens (13 findings). The
spec at `a809e65` is the revision. An independent re-check of that revision then found 27 of the 28 findings resolved,
C7 only partly, and twelve new problems; the last section maps those to the second revision. This note maps each
finding to its resolution and to the spec sections that carry it. "Applied" means the reviewer's fix, as proposed.
"Resolved differently" names the difference and why.

Section names are the spec's (M18-Dn, Tn, Sn). Facts are cited from `notes/2026-10-18-m18-game-thread-facts.md`.

## Correctness lens

- **C1 [blocker] D3 rule 1 does not fix the switch that trapped, and the guard cannot see it; `0x0004EF90` uses
  `jae`.**
  - The finding: `0x00100773` has no bound check, so "otherwise the old run applies" still gave one case, and the guard
    fired only on bounded tables. `0x0004EF90`'s guard is `jae`, which allows n rows, not `ja`'s n+1.
  - Applied. D3 rule 1: every table jump reads the live row and leaves through the dispatch table when the row is not
    a resolved target, with `game::unreachable` for a zero row. Rule 2 sets the bound by branch form: `ja`/`jbe` give
    n+1 rows, `jae`/`jb` give n. Guard (b) checks the default; guard (a) checks bounded tables.
  - Fixtures: the `0x0021FF88` shape (a zero row, an unmarked row) and the `0x001FA008` shape (`jae`, then a non-code
    dword).
  - Both tables and both guards were checked by disassembly (facts §9).
- **C2 [important] The recorder's wake protocol can lose a wakeup and deadlock Swap's drain.**
  - Applied in D4.6:
    - the Dekker handshake, with a sequentially consistent fence on both sides;
    - unconditional posts before every fence or drain wait;
    - 1 ms timed sleeps that recheck their condition;
    - a lost-wake counter that D0 rule 5 requires to be zero;
    - a stress doctest whose 2 s timeout fails the test.
  - One addition: qemu-arm on an x86 host orders memory more strongly than ARM, so it checks the ARMv7 build's logic
    but not its ordering. The spec says so, and the device's lost-wake counter covers the rest.
- **C3 [important] The two-cursor arena is racy, contradicts D5a's spill and rhi's one-region contracts, and makes
  T2's byte identity impossible.**
  - Resolved differently: the two-cursor arena is gone. The front captures indices, UP vertices and everything else
    into its own cached staging ring (D4.2). The back appends to the arena exactly as today, in call order.
  - So there is no shared cursor and no race, and D5a's spill rule is unchanged. Desktops keep their growable arenas.
    The frame-record format, `rhi::validate` and `compare_frames` keep their one-region contracts.
  - Frame lists stay byte-identical to base in every mode (D0 rule 4, T2), which is stronger than the reviewer's
    fallback of restating T2.
  - The arena budget is unchanged. Run e counts the captured bytes that size the staging ring, which is entered in the
    heap ledger (D4.7).
  - This also resolves P10.
- **C4 [important] Fences raised from threads other than the front are undefined.**
  - Applied in D4.3:
    - the kernel hooks sit in the shared internals (`xkrnl::free_virtual_memory`, which the decompiled heap reaches
      through `game::kernel`; the protect implementation; `MmFreeContiguousMemory`; `NtReadFile`'s buffer), at service
      entry, before any kernel lock;
    - at DISPATCH_LEVEL or under the dispatch lock, a hook never waits: it counts an unwaitable fence;
    - the front publishes lazy ranges and sequence numbers in a single-writer table that readers validate as a
      seqlock;
    - a foreign fence waits only for the newest overlapping job, never for everything.
  - Doctests in D4.9: a foreign fence raised while the front pushes, and a non-overlapping one that must not wait.
- **C5 [important] The lazy-read safety argument is unproven, its invariant is false, and no deterministic test covers
  unpresented ticks.**
  - Applied in D4.4:
    1. Write-open ranges, from a protect to writable until a protect to read-only, force eager capture.
    2. The invariant is restated per tick.
    3. `--skip-draw-every 2` and `3` join the deterministic identity runs on every route.
    4. The tracer report, extended to log lazy ranges as host reads and to report writes by function and thread, is
       lazy's entry gate in T4.
  - Resolved differently in one mechanism, the enforcement drain:
    - The draw-tick hook is installed only for catch-up and the tick options, so it cannot carry the drain. Instead,
      xapi's QueryPerformanceCounter replacement calls a host-registered tick check.
    - Lazy jobs are stamped with `game+0x87E0`. So the draw's own QPC at `0x00013A46` does not drain, while the next
      update's QPC at `0x000123EB` does.
    - `0x000123EB` was checked by disassembly to be reached with no branch (facts §1). The count of jobs past their
      tick must be zero.
  - The eager policy (D4.0), which reads no guest memory, avoids the invariant altogether, and S14 decides between the
    two policies.
- **C6 [important] Today's recording path reads guest memory and kernel state in more places than D4.2 listed, front
  and back share registries, and nothing enforces the split.**
  - Applied in D4.1:
    - an ownership table of every `Device` field and xd3d8 global, `g_gpu_vertex_program_failures` included;
    - the back is its own CMake target, `xd3d8_back`, whose include path has no xmem, xkrnl or shadows header,
      checked by a CMake test;
    - `lazy_read(range)` asserts registration in debug and test builds;
    - the shader registries are front-owned; jobs carry `const VertexShaderState*`, and deleted records are retired
      until the next drain; the failure reason moves into the record;
    - every live read listed in the finding becomes a capture, `MmQueryAllocationSize` included;
    - the release entry check drains on a foreign D3D entry, as MH3's QuiesceDraw does, and counts it.
  - Resolved differently in one detail: the proposed runtime `shadows()` thread assertion is subsumed by the
    compile-time separation (the back cannot name `shadows()`). The back logs through a function the host registers,
    so `xd3d8_back` needs no xkrnl header.
- **C7 [important] Priority inversion: the game thread waits at every Swap and fence on a 191 thread that periodic
  threads preempt and that holds shared host locks.**
  - Applied in D4.6:
    - while any thread waits on the recorder, the waiter raises it to 128 by UID and restores it afterwards, and boosts
      and boosted time are counted;
    - pools reserved at boot mean the back takes no newlib lock in steady state, and its heap allocations after 600
      frames are counted.
  - Stronger than proposed: the FrameQueue push stays on the front, after the drain, so the back never takes that
    lock.
  - Logging's leaf locks were accepted, as taken only on a message's first occurrence. The re-check showed that
    premise false, and the boost restore racy (R-C7, N4 and N5 below).
- **C8 [important] `sceUserMainThreadPriority` = 96 also re-prioritizes SDL's audio thread, which lands at 95 in the
  individual queue, unpinned.**
  - Resolved differently: instead of opening audio on a helper thread, two changes (D5):
    - the main thread starts at the default 160 and raises itself to 96 only after audio has started;
    - an SDL audio-stream get-callback, which runs on SDL's audio thread, sets that thread's own priority to 159 and
      records its UID for the census.
  - Why: xplat's audio is a push model. The get-callback is the one hook SDL gives on its device thread. It holds
    whatever the creator's priority was, and it also yields exact underrun counts (P13).
  - Applied: the thread log (`sceKernelGetThreadInfo`, every thread the process can name) is T3's device check, in
    place of the table as a claim. The citation is fixed: the Vita numbers come from `SDL_systhread.c:40-43` and
    `:116-133`, and `ps_thread.cpp:19-27` maps Xbox increments to levels.
- **C9 [important] The bogus `FUN_00100000` stays a call-only entry, so hybrid-host recompiled runs patch a JMP into
  `0x000FFFD0`'s body.**
  - Applied:
    - D3 rule 3: a start strictly inside another function's instruction is emitted with neither
      `kEntryFunctionStart` nor `kEntryCallOnly`, and reported;
    - guard (c), with a fixture;
    - a hybrid-host refusal to patch such a row, with a test. Its criterion and outcome were refined after the re-check
      (N9).
- **C10 [minor] `deferred` mode can hang on a full ring, and the 0.5 MiB ring estimate is unsupported.**
  - Applied: a full job ring or staging ring is an "everything" fence that, in `deferred` mode, runs the back. Both
    rings are sized from run e's peak per tick × 1.5 (D4.2, D4.7).
  - Revised after the re-check (N6): a full ring now waits only for room, the staging ring's size comes from S15, and
    a capture larger than the whole ring runs inline after a drain. `deferred` still cannot hang.
- **C11 [minor] D7's per-thread record "reached from the KPCR" would put host state in guest memory.**
  - Applied in D7: the record is reached from `Cpu`, or from a `HostTable` keyed by the KPCR's guest address, and is
    never a KPCR field.
  - TPIDRURW is the default replacement (P11), and this record is its fallback.
- **C12 [minor] PGO training will hit inconsistent-profile errors, and the instrumented build's memory is
  unbudgeted.**
  - Applied in D6:
    - `-fprofile-correction`;
    - S16 logs the instrumented ELF's text, bss and heap peak, and training falls back to DevKit Size;
    - `__gcov_dump` runs from the render loop's exit path, and `tests/cmake/vita_pgo/` checks it.
  - The reviewer offered `-fprofile-update=prefer-atomic` as an alternative. The spec keeps `single` with correction,
    because atomic 64-bit counters on ARMv7 slow the instrumented run further, which risks the game's I/O timeouts in
    normal-mode training.
- **C13 [minor] D0 and D11 contain statements that cannot hold.**
  - Applied:
    - free roam is compared with the hybrid host's pristine run, because base traps there (D0 rule 4). Superseded:
      base now includes T1 (N10), so every route compares with base;
    - exact catch-up would discard only draw and state-recording jobs, never texture or resource jobs (D11);
    - base is built with T0a's counters, with the layout and the recorder off (D0 arms).
- **C14 [minor] D4's spin assumes D5's layout, but rule 3 can reject D5 on its own.**
  - Applied: `--d3d-recorder thread` without `--thread-layout m18` runs with both spins off (D4.6, D10). D5 is held
    only to rules 2 and 5, and D4 is measured with D5 on (D0 rule 3).
- **C15 [minor] Measurement diagnostics can bias G2, and `--game-phase-timers` is not proven hash-neutral.**
  - Applied:
    - X_direct subtracts the game thread's acquire waits inside the draw phase, and is cross-checked against PC samples
      (D1 run b);
    - `--game-phase-timers` is normal mode only;
    - the recorder's rings, stack, StateBlock copy and pools go into D5a's heap ledger and D15.2's headroom check
      (D4.7).
  - The stack is 256 KiB, the host stack the same code runs on today, not the draft's 128 KiB, and its use is measured
    on the PC with `xplat_stack_committed_bytes`.

## Performance lens

- **P1 [blocker] G2 leaves out the costs that decide D4's net gain, and its idle-core test repeats a criterion an
  earlier review rejected.**
  - Applied: G2a is the full net prediction at the 16.68 ms target frame:
    G = X_direct − Xc − N_jobs × c_push − T_tail − F_fence − I_c.
    - c_push comes from S15, a two-core microbenchmark with the real job size, release store and handshake;
    - T_tail uses the back's CPU time available inside the draw phase, A_draw, and the wake cost;
    - F_fence uses run e's fence counts and the backlog;
    - X_direct excludes FrameQueue acquire waits.
  - The summed-idle test is replaced by per-CPU idle measured inside the draw phase (idle clocks read at the draw-tick
    hook and at Swap entry), scaled to the target frame, citing frame-prep review L1175(c).
  - The deciding measurement is S14 (G2b), as P2 asks.
- **P2 [important] D4's gain is mostly moving uncached appends to another core, which S6 found harms the other cores
  most, and run c cannot measure that harm.**
  - Applied: S14 (D4.0) defers the run appends, gathers and compaction to a helper thread placed as the recorder
    will be, drains at Swap, and measures gameplay, heavy, free roam and the stage in at least five pairs.
  - It has a lazy arm and an eager arm, the eager one copying runs on the front into a cached staging ring. Its result
    replaces runs b and c as the decision. Run c stays only as a lower bound inside G2a, and X stays as a cross-check
    against PC samples.
  - Audit 325 is cited in D4.0, and D4.4 says what happens on a mismatch: the writer is fenced through a call the host
    sees, with evidence, or its resource class goes eager.
- **P3 [important] The acceptance goal is set on the lightest 3D scene, and no window measures the stages.**
  - Applied:
    - a stage window (`free_roam.txt` ticks 5300-6300) and a free-roam window join D0;
    - each has an expected-gains column;
    - the mandate says that 60 shown fps in a stage is out of M18's reach, predicting 21.5-43 ms;
    - the stage's goal is full game speed, at least 59.4 ticks/s with `--catch-up 3` (D0 rule 1), and G5 checks that it
      is reachable.
- **P4 [important] The per-mechanism and no-regression rules are decided by noise at three runs per arm.**
  - Applied in D0:
    - at least five interleaved pairs;
    - a target window registered in the plan before the first device run;
    - every paired difference must favour the mechanism, and the median must reach E, 1% of the base value;
    - rule 2's tolerance is max(S, 1%), with one repeat before rejecting.
  - The error rates are stated, from a simulation with iid normal noise at M17's measured spreads: a no-op passes at
    most 0.02% of the time at σ 0.2 fps (never above 1 in 32); a 2% gain passes 99.8%; rule 2 failed no no-op in 4,000
    evaluations. Windows as noisy as σ 0.5 fps got seven pairs, which the re-check showed lowers power (N8).
- **P5 [important] T0's stop rules depend on instruments that do not exist and are not in T0's task list.**
  - Applied: T0a commits, with tests:
    - F0's census: the xplat UID registry, `CensusWindows`, `FrameQueue::wait_stats` with the waits classified;
    - the audio counters;
    - kernel timestamps for the ADX server's resume and run.
  - G1 now uses the render loop's GPU waits with a frame queued, and each frame's submission-to-fragment-notification
    time. PMON is optional and depends on S13.
- **P6 [important] G5's ceiling is built from optimistic transfers.**
  - Applied: G5 counts ports at 10% of their sample share and PGO at 0. D6 measures `-Os -fprofile-use` and
    `-O2 -fprofile-use` as separate arms.
  - Resolved differently in the training: deterministic runs train the translation; normal-mode runs with
    `--catch-up 3` train the host paths deterministic mode never runs; the two are merged with
    `arm-vita-eabi-gcov-tool merge`.
  - Why: deterministic training alone would leave pacing, catch-up, CRI's spin and the recorder thread unprofiled. A
    normal-mode-only run risks the game's I/O timeouts in an instrumented build, so if it trips them, only the
    deterministic profile is used.
- **P7 [important] D5's gating contradicts D4's dependence on it, and the core assignment is unmeasured.**
  - Applied:
    - D5 alone is held to rules 2 and 5 as D4's enabler, and D4 is measured with D5 on;
    - T3 chooses the game's CPU from T0b's per-CPU foreign load, measured with nothing pinned, and measures the game on
      CPU0 and on CPU1 (CPU2 holds the display queue);
    - A_draw in G2a records the recorder's available CPU time inside the draw phase on the other two CPUs.
- **P8 [important] The draft never weighs removing the xd3d8 work against moving it.**
  - Applied: D4a (Task T2a) builds the removal levers first, each gated by run e and kept by rule 3:
    - within-frame run dedupe, with `--dedupe-check` and the tracer gate;
    - allocation-free `VertexDrawData`;
    - any other item run e ranks above E.
  - Run e counts unique against total run bytes, NV2A allocations and the snapshot hit rate. The cached staging ring
    competes as D4's eager arm.
  - Resolved differently in the ordering: rather than build D4 only when its G exceeds the cheaper items, the D4a
    items land first and S14 is measured on top of them. D4 is therefore judged on the work removal leaves, so the two
    levers, which are not exclusive, are never compared as alternatives.
- **P9 [minor] The expected-gains arithmetic and D2's "not enough gain" argument are inconsistent.**
  - Applied:
    - the expected-gains table is recomputed with G5's transfers: gameplay 12.6-20.2 ms (49.5-60 fps), with the
      other columns' arithmetic checked;
    - the spec says that the goal needs roughly the upper half of every range;
    - reason 6 is restated as "not worth its cost": the pipelined draw's ceiling is larger than D4's, but its
      correctness cost is reasons 1-5.
- **P10 [minor] Captures written to the uncached arena are then read back at uncached-read cost.**
  - Applied through C3's staging ring: captures live in cached memory, and only the back's appends, which it writes
    once, go to the uncached arena (D4.2).
- **P11 [minor] D7's thresholds are counts rather than time, and a cheaper TLS route goes unmentioned.**
  - Applied: G3 is in milliseconds (calls a tick × the per-call cost measured on the device, at least 0.3 ms a tick),
    and TPIDRURW is D7's default TLS replacement.
  - A scan on 2026-10-18 found no CP15 c13 access in VitaSDK's libc, libpthread, libgcc, libgcov, SDL3 or vitaGL
    (facts §10); T5 repeats it on the linked ELF.
- **P12 [minor] The free-roam window and its gate are ordered after the measurement they need, and its tick alignment
  is not checked.**
  - Applied:
    - the plan runs T1 before T0b, and G2a is evaluated with free roam and the stage;
    - every timing run logs a scene signature per window (draws and run MiB a frame, and the last file opened);
    - a run whose signature does not match the hybrid host's reference is rejected and repeated, and T0b first checks
      that the signature tells the scenes apart.
- **P13 [minor] The audio safety rule has no counters to read and no decision threshold.**
  - Applied, with each counter's source named:
    - mix-clock lateness from the DPC's due time;
    - ADX latency from kernel timestamps at `NtResumeThread` and at the server's return from `NtSuspendThread`.
  - Resolved differently for underruns: they come from SDL's get-callback (`additional_amount > 0`), not from gaps in
    `sceAudioOutOutput`'s blocking time, which would need a change inside SDL.
  - Thresholds, as proposed (D5): no mix tick later than 10 ms; zero underruns after the first 2 s; ADX p99 within
    1 ms of base, and its maximum at most one field. T0a commits the counters, so base has them.

## Stale figures corrected in the same change

- M17's game thread "roughly 29 ms" (spec lines 51-53 and 961) now reads about 20-21 ms, derived from 47.76 fps and
  the 21.5 ms marker-free capture (facts §5). M17's heavy scene "about 294 draws" (line 34) now reads the census's
  576.5.
- The draft said four feedback paths fire every tick. There are five in the gameplay-like windows: #4-#7 and #9
  (facts §4).
- The draft's SDL audio priority of 159 would have been 95 (C8). The recorder stack is 256 KiB, not 128 KiB (C15).
- The draft's expected-gains Result row (P9), and its summed-idle test (P1), are replaced.

## Re-check of the revision (2026-10-18)

An independent re-check read the revision at `a809e65` against the code and verified 27 of the 28 findings as
resolved. C7 was only partly resolved, and the revision introduced twelve problems (N1-N12, most severe first). The
second revision resolves each as follows, in the sections named.

- **R-C7 [important] Priority inversion, partly resolved.** The boost covered waits on the recorder's progress, but not
  the logging locks, whose "first occurrence only" premise was false (N4), and the boost's restore raced (N5).
  - Resolved by N4 and N5. The back now takes no lock that another thread takes, so a thread can wait on it only for
    its progress, which the boost covers (D4.6 "Locks").
  - Beyond the finding: every container the back owns allocates from a back-private block, and a fallback to newlib's
    heap, whose lock every thread shares, is counted and must be 0 after frame 600 (D0 rule 5). Without that, a stage
    load after frame 600 would allocate texture entries on the back under newlib's lock.
- **N1 [important] Inline mode contradicted the compile-time front/back split.**
  - Resolved by views (the reviewer's first option). Every byte a job reads arrives as a view the front made at the
    call: staged (a copy in the staging ring), lazy (guest memory under the fences), or direct (guest memory or the
    shadows, inline only, read inside the call). `lazy_read`'s assertion is defined for both lazy and direct views
    (D4.1 "What the back may touch").
  - `xd3d8_back` still cannot name a guest address or xmem, so the split holds in every mode; what changes per mode is
    where a view points. Inline copies nothing and reads today's bytes at today's moment, VertexWorkers included, at
    today's cost plus a job record and a call (D4.2 "Inline mode copies nothing").
  - Why views rather than inline captures: copies would add the eager capture cost to the desktops' default and to the
    Vita's GLES2 path, and inline exists to run the split at today's cost.
  - T2 no longer claims rings in inline mode: it builds `inline` (direct views) and `deferred` (copies, rings and
    fences, on one thread), with D4.4 items 1-3, which `deferred` needs for lazy identity. T4 keeps the thread, the
    handshake, the boost, the tracer report and the check (plan table).
- **N2 [important] The lost-wake counter counted benign races.**
  - Applied, in the reviewer's first form. A lost wake is now a skipped post: each waker records the last value it
    published after which it read the sleeper's flag clear, and a sleeper that wakes by timeout counts a lost wake only
    when that record satisfies its condition (D4.6 "Timeouts").
  - By the Dekker order such a record is impossible unless the fences are wrong, so the counter counts only real
    failures. The reviewer's race, a post made and late, is a timeout wake, reported but not held to zero.
  - Added: a planted waker that misreads the flag must count a lost wake, and the stress test fails on any lost wake.
- **N3 [important] The main thread's CPU mask is fixed at link time.**
  - Resolved by the reviewer's second option: on the Vita the render loop moves to a thread that `main` creates with
    the layout's placement and today's 512 KiB stack, and `main` waits for it (D5 "The render thread").
  - Evidence: a thread's mask is fixed when it starts [facts §7, §8]; SDL takes the first thread that initializes it
    as its main thread (`external/SDL/src/SDL.c:292-299`), and jsrf-native does not use `SDL_main`
    (`host_native/main.cpp:40`), so the created thread can own SDL.
  - So `--thread-layout default` keeps today's placement for every thread (the render thread at 160 on all CPUs), and
    T3 compares the layouts and the game's CPU in one build. Separate builds were rejected because they would make
    `default` differ from today and double T3's builds. The device check of the render thread's input and display is
    T3's.
- **N4 [minor] The logging-lock premise was false.**
  - Confirmed: `warn_once` locks `warned_lock` on every call (`libs/xkrnl/src/kernel.cpp:166-173`), the back would call
    it per skipped draw (`draw_recorder.cpp:42-44`) and per approximated filter (`draw_state.cpp:196`), and the host
    log takes its mutex per line and flushes warnings under it (`host_common/log.cpp:62-69`).
  - Applied, and taken one step further: the back keeps a local once-set, as proposed, and also never calls the
    registered log function. First occurrences go into a fixed message ring that the front empties after each drain
    and forwards to `warn_once`, so the back takes no logging lock even once. Drops are counted (D4.1).
- **N5 [minor] The boost restore raced.**
  - Applied: one atomic waiter count decides the level; the waiter that moves it from 0 raises, the one that moves it
    to 0 restores, and each re-reads the count after its priority call and calls again while the level differs. The
    last call to take effect therefore matches the final count, with no lock (D4.6 "Priority boost"). A doctest drives
    it against a fake setter that reorders calls.
- **N6 [minor] The staging ring's size and cost were inconsistent.**
  - Applied: the ring holds the back's backlog, not a tick. Its size is the one of 256 KiB to 2 MiB with the lowest
    capture plus read cost in S15, at most 2 MiB, inside the 7.2 MB the 40 MiB heap keeps free after D5a (D4.2). A full
    ring waits only for room, not for everything, and a capture larger than the ring runs inline after a drain.
  - The back's read of the ring is priced at 4-6 ms/MiB with PLD (9-13 without), not the warm 2.24 [facts §5], and
    S15 measures it (c_read).
  - G2a now separates the front's kept work (Xk) from its new capture copies (Xcap), and W_back adds the cross-core
    read cost B × Δc for both arms, so G2a no longer leans toward building D4 (D1 "G2a").
- **N7 [minor] D4a's run dedupe had gaps.**
  - (a) Applied, by restriction: dedupe applies only to raw runs (the fixed-function append and the uncompacted
    GPU-program append), whose bytes the key determines and which nothing rewrites later. Gathers, XYZRHW conversions
    and CPU-program output are never deduplicated.
  - (b) Applied: a run that overlaps a write-open range is neither entered nor reused. The table is also reset at the
    tick check, so a reuse never spans an update.
  - (c) Applied: T2a builds the kernel hook, the write-open state and the tick check when it builds dedupe, and runs
    dedupe's tracer gate itself; T2 reuses them. T2a's tests cover the hooks' invalidations.
  - (d) Applied: the hook is installed whenever dedupe or the lazy policy is on; under eager it invalidates dedupe
    entries and raises no fence (D4.3 "Kernel hooks").
  - Added: hooks run on whichever thread calls the kernel, so events from other threads reach the front's table through
    a bounded multi-producer log; a full log clears the table, counted (D4a item 1).
- **N8 [minor] Seven pairs lowered power under the every-pair rule.**
  - Confirmed by simulation (200,000 evaluations a case): at σ 0.5 fps a 2% gain passes 60% with five pairs and 51%
    with seven.
  - Applied, as "at least k of n": windows with σ ≤ 0.6 E keep five pairs, all favouring; windows with
    0.6 E < σ ≤ E take eleven pairs with at least nine favouring (no-op 0.36-0.93%, never above 67 in 2,048; a 2% gain
    97.8% at σ 0.4 and 91.3% at σ 0.5); a window noisier than E is lengthened or moved (D0 rule 3). A paired t bound
    was not chosen, because the sign count does not assume normal noise.
- **N9 [minor] The host's refusal criterion differed from the translator's guard.**
  - Resolved by T1 as it landed (`8a45369`): `plan_recompiled` skips a call-only row inside the code another
    translation decoded from its entry with no gap (`DispatchEntry::code_bytes`), which is the instruction criterion,
    not a function's extent. Such a row stays on as a translation, is never patched, and is counted in the boot's
    `recomp:` line; the boot does not fail. The nine starts inside seven other functions' extents in
    `symbols/functions.csv` are untouched (D3).
- **N10 [minor] Base omitted T1.**
  - Applied: base includes T1, now on main, so the live-row load and compare are in every base number, and free roam
    and the stage compare with base like the other routes (D0 arms, rule 4).
- **N11 [minor] Eager texture capture relied on a front mirror of the back's upload decision.**
  - Applied: the front keeps a conservative superset (a header new to it, a changed Format, a Lock since the last
    capture, and every bind of a texture that overlaps a surface ever bound as a render target), and a back that must
    upload levels it was not given binds magenta and counts an eager texture miss, which must be 0 (D4.2 "Eager texture
    capture", D0 rule 5).
- **N12 [nit] Rule 1's description was imprecise.**
  - Applied: D3 now states the landed rules, and says that at `a12967a` the decode fallback ran only when no row was
    marked, and that `0x0021FF88` has 11 nonzero rows while its row 3, which is 0, stops with `game::unreachable`.

T1's landing also changed the spec:

- D3 is rewritten as done, citing `notes/2026-10-18-recomp-table-coverage.md`.
- The committed routes are `tests/integration/inputs/garage_free_roam.txt` and `rokkaku_stage.txt`, not one
  `free_roam.txt`. The free-roam window is `garage_free_roam.txt` ticks 3600-4400 (free roam at frames 3,400-4,500 on
  the PC), and the stage window `rokkaku_stage.txt` ticks 5500-6500 (the stage at 5,100-10,500). Corrected later on
  2026-10-18: that route never left the garage (it is `garage_skate.txt` now), and the stage window is
  `dogenzaka_stage.txt` ticks 24300-25300, in Dogenzaka Hill (`notes/2026-10-18-recomp-table-coverage.md`, "The stage
  route").
- The six routes replace the five everywhere. T0a adds both routes to `integration_native`, which still runs
  `new_game.txt` only, and T0b runs T1's device check, because nothing ran on the devkit.
