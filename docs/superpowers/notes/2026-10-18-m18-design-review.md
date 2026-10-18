# M18 design review: findings and resolutions (2026-10-18)

The M18 draft (`docs/superpowers/specs/2026-10-18-m18-game-thread-design.md`, written outside the repository on
2026-10-18) had two adversarial reviews: a correctness lens (15 findings) and a performance lens (13 findings). The
committed spec is the revision. This note maps each finding to its resolution and to the spec sections that carry it.
"Applied" means the reviewer's fix, as proposed. "Resolved differently" names the difference and why.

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
  - Logging's leaf locks are accepted, because they are taken only on a message's first occurrence; this is stated.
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
    - a hybrid-host refusal to patch such a row, with a test.
- **C10 [minor] `deferred` mode can hang on a full ring, and the 0.5 MiB ring estimate is unsupported.**
  - Applied: a full job ring or staging ring is an "everything" fence that, in `deferred` mode, runs the back. Both
    rings are sized from run e's peak per tick × 1.5 (D4.2, D4.7).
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
    - free roam is compared with the hybrid host's pristine run, because base traps there (D0 rule 4);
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
    evaluations. Windows as noisy as σ 0.5 fps get seven pairs.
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
