# M18: the game thread to 60 fps on the Cortex-A9

Status: design, 2026-10-18, revised the same day after two adversarial reviews (a correctness lens and a performance
lens, 28 findings; `notes/2026-10-18-m18-design-review.md` maps each finding to its resolution). Nothing is built.
Builds on M16 (clocks, DirectMemory, the dispatch page index, the four native installs, logic catch-up M16-D12) and M17
(the gxm renderer, K1, zero-copy frame arenas M17-D5a). The facts it rests on, with their sources, are in
`notes/2026-10-18-m18-game-thread-facts.md`, cited as [facts §n]; that note condenses four reader reports of 2026-10-17
that stay outside the repository. This change also corrects two stale M17 figures (AGENTS rule 4): M17's "roughly 29
ms" game thread and its "about 294 draws a frame" heavy scene.

Paths below are relative to the repository root. `notes/` means `docs/superpowers/notes/` and `specs/` means
`docs/superpowers/specs/`.

## Mandate

The user's standing goal is "optimize this to run at full speed and optimize all fragment and vertex programs +
rendering + cpu usage + recomp hot paths to work with the cortex a9 CPU on the Vita with 3 available cores. Make no
mistakes." Logic catch-up is approved (M16-D12), but 60 fps shown is the priority.

With zero-copy arenas, gameplay's render thread idles while it waits for the game thread
(`notes/2026-10-17-m17-frame-prep-design.md:9-13`). The game thread is therefore the limiter. M17-D19 named this
milestone.

Two facts shape the design:

- **"Gameplay" is the lightest 3D scene.** The device's gameplay window is, on the PC, the garage hub during Corn's
  talk: 75 draws a tick. Garage free roam draws 81, a stage 212 and the title 565 [facts §1, §3]. The game thread's
  cost grows by about 125 µs a draw (estimate, [facts §5]). So M18 is designed for the per-draw cost and is measured in
  free roam and a stage as well as in gameplay.
- **Every lever is unmeasured on the current build.** M18 starts with instruments and a spike, and builds each
  mechanism only after a gate.

In a stage, 60 shown frames a second is out of M18's reach: the stage's game thread is about 40-46 ms today
(estimate, [facts §5]), and the expected-gains table below leaves it at 21.5-43 ms. There the goal is full game speed
with catch-up (M18-D0 pass rule 1).

## M18-D0: the acceptance test

**Arms**

- **Base**: the build at the end of Task T0a. That is M17's gxm renderer with K1 and M17-D5a, plus T0a's committed
  instruments: the census, the audio counters and the scene signature, with the phase timers off.
  - At HEAD `a12967a`, D5a exists only as spec text: there is no `arena_fence` in `libs/`, and `kHeapBytes` is still
    64 MiB (`host_native/vita/budget.h:7`). Base waits for D5a.
  - K1 and D5a together have never been measured [facts §5]. T0b re-baselines this build.
- **Candidate**: the same `jsrf.cfg` with M18's options at their defaults.

Both arms use:

- `--renderer gxm` with zero bank misses;
- clocks 444/222/222/166 MHz and the release libgxm;
- no probes and no hashing;
- Console Size, with DevKit Size reported beside it.

**Method.** `notes/2026-10-17-vita-devkit-measurement.md` rules 1-7, made stricter:

- reboot first;
- at least five pairs of runs, interleaved A-B-A-B in one session;
- decide on the paired differences (pass rule 3);
- a run whose scene signature (below) does not match the reference is rejected and repeated.

**Windows**

| Window | Route and range | Selected by | Note |
|---|---|---|---|
| intro | fast_route213 frames 121-1111 | frame | vblank-capped |
| heavy | fast_route213 frames 1171-1441 | frame | the title-screen city flyover: 576.5 draws a frame in the census |
| garage | fast_route213 frames 1531-1621 | frame | the talk's speech bubble: 79.2 draws |
| gameplay | fast_route213 frames 1681-2941 | frame | the garage talk on the PC: 71.9 draws [facts §1] |
| attract | `none.txt` frames 2942-6000 | frame | 310 draws a frame in the census; T0b names the scene |
| free roam | `free_roam.txt` ticks 3800-4600 | tick | garage free roam: 81 draws a tick in the trace |
| stage | `free_roam.txt` ticks 5300-6300 | tick | Rokkaku-dai Heights: 212 draws a tick in the trace |

With `--catch-up 3` every window is selected by tick, using the pacing line's tick field (M18-D10). Frame numbers no
longer follow scene time with catch-up on (measurement note, rule 3).

**Scene signature.** The device's landing in these windows is unverified: its loading ticks differ from the PC's, and
free roam is driven by the stick [facts §1]. So every timing run logs, per window:

- its mean draws a frame and its mean vertex-run MiB a frame, from xd3d8's counters;
- the path of the last file the game opened before the window (from `NtCreateFile` or `NtOpenFile`).

These are numbers and a path; no probe is taken. A run is valid when its signature matches the reference, which is
the hybrid host's deterministic run of the same route: draws and MiB within 10%, and the same file. T0b first checks
on the PC that the signature tells the scenes apart (title, talk, free roam, stage). If it does not, T0b adds one guest
word that does, found on the hybrid host and logged as a number.

**Measures**

1. With `--catch-up 1`: shown fps per window, which here equals ticks per second.
   - A run's value is the median of its 30-frame lines in the window.
   - An arm's value is the median of its runs.
   - The spread S is the larger of the two arms' max-minus-min run values.
2. With `--catch-up 3` (the Vita default): ticks per second per window.

**Pass**

1. **Goal.**
   - Gameplay reaches at least 59.4 fps with `--catch-up 1`. That is within 0.5 fps of 59.94 Hz, M17-D17's rule for a
     capped window.
   - Gameplay, garage, free roam and stage reach at least 59.4 ticks/s with `--catch-up 3`.
2. **No regression.**
   - In every window and for both measures: candidate ≥ base − max(S, 1% of base).
   - A window that fails is measured once more with fresh pairs, and the candidate fails only if it fails again.
3. **Per mechanism.** Each mechanism's task names its target window in the plan before its first device run. That is
   the goal window (gameplay, free roam or stage) where T0b predicts its largest gain.

   A mechanism becomes a default only when all of these hold, against the build before it, in at least five
   interleaved pairs in its target window:
   - every paired difference favours it;
   - the median paired difference is at least E, which is 1% of the base value;
   - rule 2 holds.

   Error rates, simulated with independent normal run noise:
   - at the noise M17 measured in gameplay (σ about 0.1-0.2 fps; spreads 0.05-0.40), a change that does nothing passes
     in at most 0.02% of evaluations. It can never pass in more than 1 in 32, the chance that the sign rule alone
     passes;
   - a real 2% gain passes in more than 99%;
   - rule 2, over its 14 comparisons with the repeat, failed a change that does nothing in none of 4,000 simulated
     evaluations;
   - at σ 0.5 fps a 2% gain passes only 60% of the time, so a window that noisy gets seven pairs.

   D5 is an enabler rather than a lever:
   - on its own it is held only to rules 2 and 5, because its own expected gain is 0 to 0.5 ms;
   - D4's thread mode is measured with D5 on (D4.6).
4. **Correctness.** Checked twice: with every M18 option off, and with every one on.
   - Deterministic guest hash logs and probes are byte-identical to base on fast_route213, attract, `new_game.txt` and
     `save_game.txt`.
   - On `free_roam.txt` they are compared with the hybrid host's pristine run instead, because base traps there before
     T1.
   - Both hold on the hybrid host, jsrf-native x64, Linux GCC and Clang, and the Vita.
   - `integration_native`, `integration_diff` and `integration_lockstep` pass.
   - The `--record-frames` frame lists are byte-identical to base in every recorder mode and capture policy, because D4
     leaves the arena's bytes unchanged (D4.2).
   - With D4a's run dedupe on, the frame lists differ by design, but probes and hash logs must still match.
5. **Normal-mode safety.** A normal-mode device run of every route must show:
   - zero in each of D4's must-be-zero counters (D10): lost wakes, lazy jobs past their tick, foreign D3D entries,
     unwaitable fences, and the mismatches of both checks (`--d3d-recorder-check`, `--dedupe-check`);
   - D5's audio thresholds met.

If pass rule 1 fails after T7:

- the levers that passed rule 3 still land;
- the final build's profile is recorded with the shortfall, using T0b's method;
- the spec status says so, as M17-D17 does.

## What the evidence says

| Fact | Value | Source |
|---|---|---|
| Gameplay game thread at 444 MHz, no markers | About 20-21 ms a frame (derived). Zero-copy gameplay runs at 47.76 fps while the game thread limits the frame; that was S6's scratch build over the bring-up renderer, and K1 alone ran 44.88. A marker-free vitaGL capture measured 21.5 ms running. M17's "29 ms" was a scaled guess; this change corrects it. | [facts §5] |
| What "gameplay" shows | The garage hub during Corn's talk on the PC (the device's landing is unverified): 71.9 draws and 1.17 MiB of runs a frame | [facts §1, §5] |
| Draws a tick on the traced routes | talk 75.5, garage free roam 80.6, stage 212.4, title 564.5 | [facts §3] |
| D3D calls a tick (lower bounds) | talk 853, free roam 861, stage 2,219, title 4,717 | [facts §3] |
| Heavy scene | The title city: about 97 ms of game thread a frame, against 42-58 ms on the render thread | [facts §5] |
| Scaling term (estimate) | `T = F + d × draws + 3.23 × MiB`, with d ≈ 123-125 µs a draw and F ≈ 8.2-8.9 ms (a two-point fit). It predicts about 22-24 ms in free roam and 40-46 ms in the stage. | [facts §5] |
| Instrumented 333 MHz frame (stale) | update children 9.42 ms, object callbacks 18.07 ms, draw entries (xd3d8) 16.56 ms, of about 49 ms | [facts §5] |
| xd3d8's work per draw on the game thread | 1,096-byte snapshot compare, index min/max, NV2A compaction, two allocations plus a constant copy per NV2A draw, XYZRHW conversion, texture unswizzle, run appends. About 4-6 ms in gameplay, of which the appends are 3.1-3.8 ms (estimate). | [facts §5] |
| Bus | A CPU1 copy into uncached memory slows a CPU0 pointer chase by 44%; CPU reads slow it by 0-1%; GPU reads of uncached memory slow it by 13%. Reading a source in no cache of the reading core costs 9-13 ms/MiB. | [facts §5] |
| Feedback from the draw to the next update | 12 paths. Five fire every tick in the gameplay-like windows: #4, #5, #6, #7 and #9. | [facts §4] |
| Scratch both phases write | the matrix stack `0x00264C04`/`0x00264C10`; `0x00231D40` (an immediate in 17 functions); `0x00264BB4`; `0x00264BD8`; per-object matrix palettes | [facts §4] |
| Dynamic vertex-buffer brackets | `NtProtectVirtualMemory` in the draw: 4.3 a tick in the title, 0.69 in free roam, none in the talk or the stage. Two of the six callers are separate open and close methods. | [facts §1, §3] |
| Cores in gameplay | Render thread about 85% of one core (17.8 of 20.9 ms, of which about 2.4 ms is fence-wait idle). DPC and mix about 18% at 333 MHz; `SceShellMain` 157 ms a second on a core; the third core unmeasured. Nothing is pinned except libgxm's display queue. | [facts §5, §7] |
| Free roam does not run natively | Three translator defects; Task T1 is fixing them now | [facts §9] |

## Decisions

### M18-D1: measure first (Tasks T0a and T0b), with stop rules

T0a commits the instruments, with tests. T0b runs them on the device on base, after T1, because free roam and the
stage need T1's translator fix.

**Instruments committed in T0a**

- **Thread census.** This is M17's Task F0 as designed (`notes/2026-10-17-m17-frame-prep-design.md:647-699`), with
  that review's fixes (L1175-1176):
  - xplat's registry of the UIDs of the threads it creates;
  - `CensusWindows`;
  - `FrameQueue::wait_stats()`, with the game's acquire waits split by what held the oldest recording: parked for a
    GPU fence, queued, or executing;
  - the render loop's pop waits, and its fence waits with nothing queued;
  - `--thread-census <windows>`, Vita only.
- **GPU-limit signals for G1.** The render loop's time waiting on a GPU fence or slot while a frame is queued, and,
  per frame, the time from its last scene submission to its fragment notification. PMON at 222 MHz is optional,
  because M17's spike S13 leaves it open (`specs/2026-10-17-m17-native-gxm-renderer-design.md:1052`).
- **`--game-phase-timers`**, normal mode only. It takes three clock reads per tick:
  - the draw-tick hook (`0x0015FA20`, called at `0x00013B33`, right after the update returns);
  - Swap entry (`libs/xd3d8/src/present.cpp:64`);
  - Swap exit.

  At the hook and at Swap entry it also reads every CPU's idle clock (`sceKernelGetSystemInfo`), so each window
  reports per-CPU idle inside the draw phase. It installs the draw-tick hook with skipping and catch-up off
  (`host_common/pacing/draw_tick.cpp:78-83`). Every 30 frames it logs
  `phases: update <u>, draw <d>, swap <s> ms a tick; draw-phase idle cpu0 <a>, cpu1 <b>, cpu2 <c> ms`. A clock read
  costs about 0.72 µs [facts §5].

  It is refused with `--deterministic`, because only runs without the draw-tick hook stay byte-identical
  (`host_common/pacing/draw_tick.h:22-23`).
- **`--d3d-discard`** makes xd3d8 record nothing:
  - `record_draw` returns after its counters, and texture uploads are skipped;
  - every guest-visible effect is unchanged: shadow globals, return values, Swap's pacing;
  - so the guest runs exactly the same code.

  It is for measurement only, and it is refused with `--deterministic`, `--probe-frames` or `--record-frames`.
- **Audio counters and CRI timestamps** (D5). The kernel stamps each `NtResumeThread` of a suspended thread and that
  thread's return from its `NtSuspendThread`, so the ADX server's wake-to-run latency per resume is measured.
- **The scene signature** (D0) and **the pacing line's tick field** (D10).

**Scratch tools for T0b** (not committed)

- the counts of run e;
- S15, a two-core push microbenchmark;
- run c's interference helper.

**Device runs (T0b).** They use `--catch-up 1`, per window, on fast_route213, attract and `free_roam.txt`:

| Run | What it gives |
|---|---|
| a. timers on against timers off | The timers' own cost, which must be within S. |
| b. timers with `--d3d-discard` | X = draw(normal) − draw(discard): the game thread's time inside Direct3D recording. **X_direct** = X minus the normal run's game-thread acquire waits inside the draw phase. The recording is acquired at the first Clear (`libs/xd3d8/src/frame_builder.cpp:11-14`), inside the draw phase, and D4 keeps that acquire on the game thread. X_direct is cross-checked against run d: xd3d8's and FrameList's share of the game thread's PC samples, times the draw phase. When the two differ by more than 25%, G2a uses the smaller. |
| c. b plus a scratch helper on CPU2 | The helper copies the window's mean run bytes per tick into a `USER_RW_UNCACHE` block during the draw phase. **I_c** = draw(c) − draw(b). It is only a lower bound of the bus interference: its source is warm and private, it writes in one burst, and the discard world's bus is quieter than production's. S14 measures the real interference. |
| d. census and profiles, with the timers, nothing pinned | Per-CPU idle, for the whole frame and inside the draw phase; per-thread run clocks and CPUs; per-thread PC samples (Razor without scopes); the render loop's waits; the G1 signals. |
| e. counts per tick (scratch build) | Host crossings by entry. `__emutls_get_address` calls (`-Wl,--wrap`). xd3d8 calls by D4 class, and jobs. Fences by kind (Lock, protect to writable, protect to read-only, free, file read) and their ranges. Captured bytes: indices, UP vertices, shadow captures, pointer arguments. Vertex-run bytes per frame, total and unique, keyed by (stream Data, lo, hi, stride) and reset at every Lock, protect and Swap. NV2A draws and their heap allocations. The snapshot reuse hit rate. Texture uploads. Peak job and staging bytes per tick. |
| S15. push microbenchmark (scratch app, two cores) | **c_push**: the front's cost per job, with the real job record size, the release store and D4.6's handshake. **c_capture**: the cached staging copy rate per MiB at the ring's size. **c_compare**: the shadow compare per draw. |

The results go into `notes/<date>-m18-game-thread-profile.md`.

**Stop rules**

| Rule | Condition | Effect |
|---|---|---|
| **G1, renderer first** | In gameplay or free roam, any one of: the render thread busy (execute less its waits) more than 15.5 ms a frame; the render loop waiting on the GPU with a frame queued for at least 1 ms a frame; a frame's submission-to-fragment-notification time over 15.5 ms. | Game-thread work alone cannot reach 60 there. M18 stops and the spec is revised. |
| **G2a, recorder prediction** | Below. | S14 runs only if G2a holds. |
| **G2b, recorder decision** | S14 (D4.0). | T2 and T4 are built only if G2b holds. |
| **G3, runtime** | An item's cost (its calls a tick from run e, times its per-call cost measured once on the device) is at least 0.3 ms a tick in a goal window. | The D7 item is built. |
| **G4, ports** | A game-thread function is at least 2% of the game thread's samples in gameplay, free roam or the stage. | It becomes a D8 candidate. |
| **G5, milestone** | Evaluated at the end of T0b, and again after S14. Below. | The spec is revised before T2a, or before T2. |

**G2a.** This is the recorder's full net prediction, per window, at the 16.68 ms target frame:

G = X_direct − Xc − N_jobs × c_push − T_tail − F_fence − I_c

- **X_direct** comes from run b.
- **Xc** is what the front keeps: the captured bytes from run e times c_capture, N_draws × c_compare, and the work
  D4.1 leaves on the front.
- **N_jobs** comes from run e, and **c_push** from S15.
- **T_tail** is the back's work left at Swap, plus the cost of waking the front:
  - T_tail = max(0, W_back − A_draw) + the wake cost;
  - W_back = X_direct − Xc is the moved work;
  - A_draw is the CPU time the back can get inside the draw phase: the sum, over the two CPUs other than the game
    thread's, of max(0, idle_draw(c) − ΔD). Here idle_draw(c) comes from run d, and ΔD is the base frame's excess over
    16.68 ms. This assumes the other threads' work per tick is unchanged, so their idle time shrinks as the frame does;
  - the wake cost is 0 when the front spins, and 0.1-1.9 ms otherwise (MH3's measured parked wake, [facts §8]).
- **F_fence** is run e's fences a tick, times the back's mean backlog at a fence. Because the ring is in call order, a
  fence waits for every earlier job, so the backlog is predicted as half the tick's moved work. This is zero under the
  eager capture policy, which has no range fences (D4.0).
- **I_c** comes from run c.

G2a holds when both of these are true in gameplay, free roam or the stage:

- G ≥ 1.0 ms;
- A_draw ≥ 1.25 × W_back.

This replaces the draft's summed-idle test. Idle time outside the draw phase is of no use to the back (frame-prep
review L1175(c)), and idle time measured on 20.9 ms frames overstates what is left at 16.68 ms.

**G2b.** This is the decision. It comes from S14 (D4.0), run on top of the D4a levers that landed. D4's thread mode is
built only when S14's better arm passes pass rule 3 in its target window. Otherwise T2 and T4 are not built, and the
numbers go into the profile note.

**G5.** The combined ceiling is the sum of:

- the recorder: G at T0b's end, or S14's measured gain afterwards;
- D4a's predicted savings: run e's duplicate run bytes times the append rate, plus the NV2A allocations times their
  cost;
- the ranked ports at 10% of their sample shares. JSRF's installs have moved 0-29% of their local share into the
  whole frame [facts §6];
- PGO at 0. No GCC `-Os` PGO result exists; MH3's +13% came from clang with ThinLTO and a profile collected on armhf
  Linux [facts §8].

The spec is revised before the next task if either of these holds:

- the ceiling leaves gameplay above 16.0 ms;
- the ceiling leaves the stage's predicted catch-up-3 rate below 59.4 ticks/s. Catch-up 3 keeps full speed when the
  shown frame S ≤ 16.68 + 2 × (16.68 − U), where U is an unpresented tick [facts §5].

Only then is the pipelined draw (D2) reconsidered, using T0b's update/draw split.

### M18-D2: what M18 builds, and what it rejects

| Option | Verdict | Evidence |
|---|---|---|
| Remove recording work from the game thread: within-frame run dedupe, allocation-free `VertexDrawData` | **Built first (D4a), by measurement** | "Prefer levers that remove work rather than move it" (frame-prep review L1167); gameplay's render-thread history bore it out (L1166). |
| Direct3D recording moved off the game thread (the "host-side split" b1) | **Built (D4), only past G2a and G2b** | It is exact, because all guest code stays on the game thread in its original order [facts §4]. |
| Thread placement: priorities and affinities | **Built (D5), as D4's enabler** | The scheduler facts [facts §7]. |
| Profile-guided compilation of the Vita build | **Built (D6), measured; planned at 0** | The translation is I-cache bound in MH3's measurements, and `-O2` lost 5.4% to `-Os` in one instrumented JSRF run [facts §5, §8]. |
| Runtime costs: emutls, bridges, barriers | **Conditional (D7)** | Costs in ms from T0b decide (G3). |
| More native hot paths | **By ranking (D8)** | Installs gain locally, but move whole frames only when they are large [facts §6]. |
| MH3's pipelined draw: guest draw N on another core during update N+1 | **Rejected for M18** | Six reasons, listed after this table. |
| Parallel object draws, or parallel update children | **Rejected** | Each top-level object reads what earlier ones wrote: 177-1,038 words a tick. The big update children read each other's writes. RNG2 is stepped in traversal order [facts §4]. |
| The GPU reading the guest block in place | **Rejected** | The GPU reads cached memory through the snooped port: the vertex job takes 5.5 times longer (`specs/2026-10-17-m17-native-gxm-renderer-design.md:363-367`). |
| A guest worker running translated game code | **Not in M18** | It needs a host guest-thread API that does not exist yet [facts §7], and no candidate loop has been shown to pay. |
| Variable step, float shortcuts, a fourth core | **Rejected** | JSRF uses a fixed 1/60 tick [facts §1]. The exact-arithmetic contract stands (M10, M13-D5, M15-D13). The user steered to cores 0-2 [facts §8]. |

Why the pipelined draw is rejected for M18:

1. **Feedback.** Draw-to-update feedback paths would read one-tick-old values or torn ones. Five of them fire every
   tick in the gameplay-like windows [facts §4]:
   - #4, the look-at matrix: `0x00045DC0` writes this+0xF8, and `0x000465B0` reads it;
   - #5, the variant or LOD choice: `0x0006A710` writes +0xC44, and `0x0006A770` reads it;
   - #6, `0x000AE560` → `sub_000AE290`;
   - #7, the D3D dirty word `0x0019DED8`;
   - #9, the matrix-stack top `0x00264C10`.

   RNG2 `0x00251F28` (stepped in the draw by `0x0003E3C0`) and the emitters' +0x15C (written by `0x00064E30`, read and
   cleared by `0x00062F50`) depend on the draw's own traversal and view. They could be kept only by re-running draw
   code.
2. **Races on shared scratch.** Both phases write the same scratch [facts §4].
3. **Use-after-free.** The late pass `0x00011D00` frees killed subtrees and relinks the task lists that the draw walks.
4. **No snapshot.** The unmodified translated draw reads through one base, and the Vita has no copy-on-write in user
   mode, so it cannot be given a snapshot.
5. **No verification.** Lockstep, `--ab` and `integration_native` could no longer verify the result.
6. **Not worth its cost.** Its ceiling, the draw side alone, is about 75-80% of today's frame (an estimate from
   instrumented shares). That is a larger cut than D4's. But reasons 1-5 make it a different game that no lockstep
   tool can check, while D4 keeps the game exact.

### M18-D3: the translation reaches free roam (Task T1, in progress)

Task T1 is being implemented now by another agent, in the worktree `C:/Users/jaylo/jsrf-wt/recomp-coverage` (branch
`claude/wt-recomp-coverage`). This section is its contract, and its tests are the gate. [facts §9] found three
defects, and a Vita build stops at the same places.

**Rule 1: table jumps read the live row.** Every `jmp [index*4 + table]` translates to code that reads the live table
dword at the index through translated memory. The tables are in `.data` and writable. Then:

- a dword equal to a target the translator resolved goes straight to it: a label in the function, or a direct tail
  call to a translated function;
- any other nonzero dword leaves through the dispatch table as an indirect tail jump (`JSRF_RC_TAIL_INDIRECT`), as
  the original's jump would reach it. A value with no translation stops the run with M14-D12's `TRAP` line;
- a zero dword stops with `game::unreachable`, naming the site and the index (the original would jump to address 0).

The trace used this default privately, as "an indirect tail call". The rows translated statically are the ones rule 2
allows. When no bound check exists, they are the rows the old walk finds: the rows `calls.csv` marks, then the rows
that decode as code near the jump (`tools/recomp/flow.py:150-176`). These stay direct targets, and rule 1's default
covers every other row. Table `0x0021FF88`, whose unbounded switch at `0x00100773` trapped, now reaches all 12 rows,
the bare-`ret` row `0x00011C90` included.

**Rule 2: the bound check sets the count.** When `cmp r, n` and a conditional branch on its result dominate the jump:

- `ja`/`jbe` (the default taken above n) give n+1 rows;
- `jae`/`jb` give n rows;
- rows past the bound are never read.

`0x0004EF90`'s guard is `cmp eax,0x15; jae` at `0x0004EF93`-`0x0004EF96`, so it has 21 rows, and its row 21
(`0x001CAAF0`) is not a target. Every row inside the bound is a target. It is translated as a label or a tail call, or
discovered as a function (spec M14-D12) when it starts no known one. That gives `0x0004EF90`'s seven missing targets
their translations.

**Rule 3: a start inside an instruction is not a start.** Take a function start from `functions.csv`,
`discovered_functions.csv` or `gaps.py` that lies strictly inside an instruction of the code running into it. It does
not end that code. It is emitted with neither `kEntryFunctionStart` nor `kEntryCallOnly`
(`game/include/game/recomp/runtime.h:30-33`), and `recomp_manifest.txt` reports the overlap. As a result:

- `0x000FFFD0` is found (vtable entry `0x001D1CBC`);
- `FUN_00100000` is no longer a call-only start. Ghidra made it from the flag constant in `test eax,0x100000`, and it
  starts inside `0x000FFFFF`'s `movzx`. Without this rule, the hybrid host's `--recompiled` and `--ab recompiled` would
  patch a JMP into `0x000FFFD0`'s body (`host/patch/recompiled.cpp:91-106`).

The fix is in the translator. The Ghidra project is unchanged (AGENTS "Working with Ghidra").

**Rule 4: guards.** The translator fails, naming the site, in three cases:

- (a) a bounded table whose rows inside the bound do not all translate;
- (b) a table jump without rule 1's default (by construction there is none);
- (c) a call-only or patched start strictly inside another translated function's instruction.

The hybrid host also refuses to patch a call-only row that lies inside another function's extent (`plan_recompiled`),
with a test in `tests/host/`.

**Tests.** AGENTS "Recompiling game code": the translator test comes first.

- Fixtures in `tests/recomp/fixtures.py`:
  - an unbounded table with a zero row and an unmarked row, the `0x0021FF88` shape;
  - a `jae`-bounded table followed by a non-code dword, the `0x001FA008` shape;
  - a `ja`-bounded table;
  - an under-filled bounded table that must fail;
  - a bogus start inside an instruction.
- Their behaviour in `tests/game/test_recomp_fixtures.cpp`: the default reaches a row the walk never saw, and a row the
  program rewrites is followed.
- The translator's decisions in `tools/recomp/test_recomp.py`.
- `TRANSLATION_FORMAT` raised, and `tests/recomp/generated/` regenerated.

**The route.** It is committed as `tests/integration/inputs/free_roam.txt`. It holds pad timings only (spec M4a) and is
derived from the trace's private `route_m18.txt`: fast_route213, A presses to finish the talk, then the left stick
forward with alternating turns. It reaches garage free roam by tick 3800 and Rokkaku-dai Heights by tick 5300 [facts
§1]. If T1 lands without the route, T0a adds it.

`integration_native` gains the route: jsrf-native's deterministic hash log must match the hybrid host's
`--recompiled all` log.

**Device.** The route runs to its end in deterministic mode with the PC's hash log. Free roam and the stage get their
base numbers in T0b.

### M18-D4: the Direct3D recorder (Tasks T2 and T4)

This is the host-side split (b1). All guest code stays on the game thread, in its original order. Only the host work
xd3d8 does behind each Direct3D call moves.

**D4.0 Capture policy, and the spike that decides it (S14).**

| Policy | The front copies at the call | The back reads |
|---|---|---|
| `eager` | Everything a job reads: shadow bytes, header fields, pointer arguments, indices, UP vertices, each draw's vertex run ([lo, hi] × stride), and the levels of any dirty texture it binds. | Only the job ring, the staging ring and host state. No guest memory. |
| `lazy` | The same, except vertex runs and texture levels. | Vertex runs and texture levels from guest memory, under D4.3's fences and D4.4's invariant. |

Eager needs no range fence and no lazy-read invariant, because nothing the back reads can change. Its price is a
cached copy of every run on the game thread, into a staging ring sized to stay in the L2 cache.

Lazy moves the whole append. It rests on one argument: the game rewrites a draw's vertex data only through calls the
host sees. M16's lifetime audit 325 found that this does not hold across frames: "raw Data pointers escape,
header/payload aliases remain writable" [facts §6]. D4.4 states the within-frame form of the argument and enforces it.

**S14** is a scratch build, never merged, made after T2a:

- It starts from base plus the D4a levers that landed.
- `record_draw`'s run appends, gathers and NV2A compaction (`libs/xd3d8/src/draw_recorder.cpp:296-341`) are deferred to
  a helper thread through an SPSC queue and drained at Swap. The front reserves each range with `allocate`, so the
  offsets do not change, and the helper writes it.
- It has two arms. In the lazy arm the helper reads the guest bytes. In the eager arm the front copies them into a
  cached ring, and the helper copies the ring into the arena.
- The helper runs where D5 puts the recorder, with D5's layout.
- It is measured in gameplay, heavy, free roam and the stage: at least five interleaved pairs per arm against base,
  with the census and the helper's tail at Swap.
- It has no fences. It is for timing only.

S14 measures, in one number per arm, what G2a predicts from parts:

- the moved appends;
- less the front's pushes, the tail and the bus interference (S6 measured +44% on a CPU0 pointer chase while CPU1
  copied into uncached memory);
- and, for lazy, less the cross-core reads of vertex lines the game thread just wrote (9-13 ms/MiB from a source in no
  cache of the reading core) [facts §5].

**The decision (G2b).** D4 is built with the arm that passes pass rule 3 in its target window.

- When both arms pass, lazy is built only if it beats eager by E in paired runs. Otherwise eager is built, because it
  carries no lazy-read risk.
- When neither arm passes, D4's thread mode is rejected.

**D4.1 Ownership.** xd3d8 is split in two.

- The **front** runs on the thread that calls Direct3D. That is the game thread; CRI's vsync threads call only
  `BlockUntilVerticalBlank` [facts §3].
- The **back** runs on the recorder thread, or inline.
- Each entry runs its front part, then queues its back part as a job.
- Jobs go through one single-producer, single-consumer ring, in call order.
- The ring's release store orders every earlier guest store before the back's reads. ARMv7 needs that barrier, because
  translated stores are plain [facts §7].

Every piece of xd3d8 state has one owner:

| State | Owner | Notes |
|---|---|---|
| `Shadows g_shadows` (`0x0019DCE0`-`0x0019E340`), `shadows()` | front | Guest-visible. The back reads a captured copy. |
| `Device::params`, `token`, `refcount`, `front`, `back[2]`, `depth`, `render_target`, `depth_target`, `tiles` | front | `Get*` results and out-parameters |
| `Device::frames_presented` | front | Swap's result. The BeginFrame job carries the number that `frame()` reads today (`present.cpp:67-68`). |
| `Device::vblank` | front | Atomic. CRI's vsync threads wait on it. |
| `Device::draws` (`DrawCounters`) | front | Counted at the call, as today. |
| `Device::state` (`StateBlock`) | both | The front's copy answers `Get*`. The back keeps a recording copy, updated by jobs. |
| `Device::immediate` (Begin/End) | front | The front accumulates the values; End's job carries the vertices. |
| `Device::recording`, `recording_open`, `pass_target`, `last_frame_draw_bytes`, `last_frame_draws` | back, from the recording's acquire to Swap's drain | The front acquires the recording (`frame_builder.cpp:11-14`) and hands it over in a job. After the drain, the front pushes it as today. |
| `render_targets` (`RenderTargets`) | back | |
| `texture_cache` (`TextureCache`) | back | Lock's `mark_texture_dirty` becomes a job. The front keeps its own dirty set for eager capture. |
| `draw_cache` (`DrawStateCache`), `stats` (`DrawStats`) | back | The front reads `stats` after Swap's drain, for the `d3d: draws` line. |
| `g_vertex_handles`, `g_pixel_handles` (`shaders.cpp:66-67`) | front | |
| `g_vertex_states` (`HostTable<VertexShaderState>`, `shaders.cpp:70`) | front | Jobs carry a `const VertexShaderState*`. `DeleteVertexShader` retires the record to a list that is freed after the next Swap's drain. |
| `g_gpu_vertex_program_failures` (`shaders.cpp:73`) | front | The reason moves into `VertexShaderState`, so the back needs no map. |
| `thread_local IndexedVertices compact` (`draw_recorder.cpp:300`) | back | A member of the back's context, which is also one emutls site fewer. |
| `VertexWorkers` | back | `run()` is called only from the recording thread (AGENTS). |
| `g_services`, the default-state tables `g_tables` | set before the guest starts | Read-only afterwards. |
| `g_device_created` | front | Set at CreateDevice, before any job. |

**What the back may touch.** The back reads no guest memory and calls no kernel service, except through two doors:

- `lazy_read(range)`, under the lazy policy only. In debug and test builds it asserts that a pending job registered
  the range;
- logging, through a log function the host registers. It forwards to `xkrnl::log` and `warn_once`, which take leaf
  locks, and only on a message's first occurrence.

This is enforced at compile time. The back is its own CMake target, `xd3d8_back`, whose include path holds neither
xmem's headers, nor xkrnl's, nor the shadows', so a direct read does not compile. It works on captured values in its
own structures, never on guest-layout records. A CMake test checks the include path.

Through captures, the back still receives everything today's recording path reads live:

- the shadow bytes `prepare` and `stage_tex_sets` read (`draw_recorder.cpp:72-74`, `:153-155`);
- the snapshot compare's bytes (`draw_state.cpp:385`);
- texture header fields and levels (`texture_cache.cpp:80`; `draw_recorder.cpp:238`, `:246-248`);
- the stream's base and readable size. For the readable size, the front calls `MmQueryAllocationSize`
  (`draws.cpp:41-47`).

**Entry check.** Every xd3d8 entry checks that it runs on the registered front thread, and the check stays on in
release builds. T2 picks the cheapest exact test on each host, for example the stack pointer against the front's
recorded stack ranges, which is how MH3 identifies its threads [facts §8]; run e prices it. `BlockUntilVerticalBlank`
and the vblank source's own paths are exempt.

An entry from another thread first drains the back (MH3's QuiesceDraw, [facts §8]), then runs, and is counted as a
foreign D3D entry. The count must be 0 on every route (D0 rule 5), because front state has no lock.

xd3d8's exact-table test (`tests/xd3d8/test_replacements.cpp`, 92 rows) gains a class for every row: front only, front
plus job, or fence (on everything, or on a guest range).

**D4.2 Captures and the staging ring.** The front writes what it captures into a staging ring in cached memory. The
ring has a fixed size, allocated at boot from T0b's peak captured bytes a tick with a margin of 1.5.

Captures never go into the uncached arena, because the back reads every captured byte at least once:

- NV2A compaction remaps and gathers indices (`draw_recorder.cpp:296-311`);
- XYZRHW conversion reads every UP vertex (`:321-331`);
- the CPU reads uncached memory at 7.59 ms/MiB, against 2.24 ms/MiB from cached memory with a prefetch [facts §5].

The back appends to the arena exactly as today, in call order. So the arena's bytes and every FrameList are
unchanged, and these keep their one-region contracts: D5a's spill rule, the frame-record format, `rhi::validate` and
`compare_frames`.

What is captured:

- the shadow bytes: the 1,096 bytes the draw snapshot compares (`0x0019DEE0`-`0x0019E327`), plus any other shadow word
  the back reads. The back's accessor asserts the range in test builds. They are captured only when they differ from
  the last capture, which costs one compare per draw on the front, as the snapshot reuse does today;
- resource header fields, and a stream's base and readable size;
- indices. `DrawIndexedVertices` takes a raw pointer (`draws.cpp:88`), and no index-buffer Lock exists among the 92
  rows. The front computes the minimum and maximum while it copies, so today's `index_range` scan moves into the copy;
- UP vertex data;
- every pointer argument: constants, matrices, lights, viewports, gamma ramps;
- under eager only: vertex runs, and the levels of dirty textures a draw binds.

**Inline mode captures nothing.** A job that runs at the call reads what today's code reads, so inline costs today's
work plus a job's dispatch.

**A full ring.** A full job ring or staging ring acts as an "everything" fence: the front waits for the back to drain.
It is counted. In deferred mode, the same event runs the back, so deferred mode cannot hang on a full ring.

**D4.3 Fences.** A fence makes a thread wait until the back has finished every job that reads a given guest range, or
every job. Under the lazy policy every row below applies. Under eager, the back reads no guest memory, so only the last
row applies.

| Fence | Range | Raised by |
|---|---|---|
| Lock entries: `D3DVertexBuffer_Lock` (`resources.cpp:326`) and the three texture or surface Locks | the resource's memory | the front |
| A front part that writes guest memory, such as `CopyRects` (`targets.cpp:74`) | its destination | the front |
| `NtProtectVirtualMemory` to a writable protection | the range, which stays write-open until a protect back to read-only (D4.4) | any thread |
| Kernel paths that free, decommit or re-protect guest pages. These are `xkrnl::free_virtual_memory`, which `NtFreeVirtualMemory` reaches and the decompiled heap also reaches directly through `game::kernel` (`game/hybrid/src/kernel_services.cpp:21-22`, `host_native/runtime/game_services.cpp:22-23`); the protect implementation; and `MmFreeContiguousMemory`, which xd3d8's own Release path also calls (`surfaces.cpp:71`). | the range | any thread |
| Kernel paths that write file data into guest memory: `NtReadFile`'s buffer (`libs/xkrnl/src/io_file.cpp:276-302`), which CRI's ADX server calls [facts §3] | the buffer | any thread |
| `D3DDevice_Swap`, `Reset`, a full ring | everything | the front |

**Kernel hooks.** xkrnl gains a guest-range hook that the host registers, because xkrnl must not depend on xd3d8. It is
called at service entry, before any kernel lock is taken.

At DISPATCH_LEVEL, or with the dispatch lock held, the hook never waits: it counts an unwaitable fence and logs it
once. D0 rule 5 requires that count to be 0.

**Foreign fences.**

- The front publishes each lazy job's range and sequence number into a single-writer table of records that any thread
  may read.
- A reader validates a record by reading its sequence number before and after the range (a seqlock), so it never acts
  on a torn record.
- A fence from any thread finds the newest pending job whose range overlaps its own, and waits until the back's
  progress passes that job.
- A foreign fence never waits for everything. An ADX file read therefore stalls only behind a job that reads its own
  buffer, and the traced routes have none.

**D4.4 The lazy-read invariant, and how it is enforced.**

**The invariant.** A job with a lazy range is pending only between its tick's first draw and the drain at that tick's
Swap. Inside that interval, a lazy range changes only through a fenced call.

**Why it should hold.** In the trace's four windows [facts §3, §4]:

- the draw side freed nothing;
- the draw side wrote dynamic vertex buffers only inside VirtualProtect brackets;
- no other guest thread touched a word the draw side touched.

**Why that alone is not enough.**

- The tracer cannot see xd3d8's own reads.
- The brackets are separate open and close methods (`0x00159C90` and `0x00159D00`), so writes happen in the callers
  while a bracket is open [facts §1].
- A tick with `game+0x74` set still issues SetRenderTarget, Clear, SetTexture and slot-0x14C jobs
  (`0x0001394B`-`0x00013A1E`), then skips Present (`0x00013F1C`). Those jobs outlive their tick.
- Audit 325's escaped pointers.

**Enforcement.**

1. **Write-open ranges.** Between a protect to a writable protection and the next protect of the range to read-only,
   the range is write-open. A draw whose lazy range overlaps a write-open range is captured eagerly at the call.
2. **Ticks.**
   - The front stamps each lazy job with `game+0x87E0`, the tick counter, which is incremented at `0x00013F68` after
     Present's call. The host registers the function that reads it, because the game's addresses are host_common's
     knowledge (`kGameObjectPointer` and `kGameTickOffset`, `host_common/pacing/draw_tick.h`), not xd3d8's.
   - xapi's QueryPerformanceCounter replacement calls a tick check that the host registers, on the front thread only.
     xapi does not depend on xd3d8.
   - If a pending lazy job's stamp is older than the current `game+0x87E0`, the front drains and counts a lazy job past
     its tick. The count must be 0 on every route.
   - That QPC call opens the update: it is reached from `0x000123E0` with no branch [facts §1]. So a job that
     outlives its tick is drained before any update code runs.
   - Before it, only PRE runs: its input handling and table clears (`0x00065C80`, `0x000659C0`), one `malloc`, one
     `free` and two critical-section pairs [facts §1]. None of them writes D3D resource memory, and a heap decommit
     there passes D4.3's kernel hook anyway.
3. **Unpresented ticks in deterministic mode.** D4.9's deterministic identity runs include `--skip-draw-every 2` and
   `--skip-draw-every 3` on every route. Catch-up is refused in deterministic mode, so these are its only path through
   unpresented ticks.
4. **The tracer report: lazy's entry gate (T4).**
   - The private M18 tracer [facts §11] is extended to log xd3d8's lazy ranges as host reads, and to report every guest
     write into a pending lazy range, by function and thread.
   - It runs on the five routes, the intro and a load.
   - A report with any such write blocks lazy until either the writer is fenced through a call the host sees (a new
     D4.3 row, with Ghidra evidence), or its resource class goes eager.
5. **`--d3d-recorder-check`**, normal mode, on the device.
   - The front hashes each lazy range at the call, and the back hashes it again when it reads it.
   - A mismatch is counted and logged with the range's resource.
   - D0 rule 5 requires 0 mismatches, and a mismatch is handled as in item 4.

**D4.5 Modes.** `--d3d-recorder` and `--d3d-capture` choose the mode and the policy.

| Mode | What it does |
|---|---|
| `inline` | Each job runs at the call, on the calling thread, with no captures. The desktops' default. |
| `thread` | The jobs run on the recorder thread. |
| `deferred` | For tests only. The back runs a job only when a fence or a full ring needs it. That is the latest moment D4.3 allows, so any guest write that the fences miss changes the frame lists. |

All three modes are legal with `--deterministic` (D9).

Defaults:

- the Vita uses `thread`, with the policy S14 chose, once T4 passes pass rule 3. This needs a GPU-vertex renderer and
  `--thread-layout m18` (D4.6);
- with CPU vertex programs (the default GLES2 renderer), `VertexWorkers` would compete for the game thread's core, so
  `inline` stays.

**D4.6 Waiting and waking.**

The handshake is a Dekker pattern, and its order matters: ARMv7 and x86 both let a store pass a later load.

- **Push.**
  1. The front writes the job.
  2. It publishes the ring head with a release store.
  3. It issues a sequentially consistent fence (`dmb ish` on ARMv7).
  4. It reads `back_sleeping`. When that is set, it posts the back's semaphore.
- **The back, idle.**
  1. The back spins for its next job, for up to 50 µs.
  2. It sets `back_sleeping`.
  3. It issues the same fence.
  4. It re-reads the head, and sleeps only if the ring is still empty.
- **The front, waiting** (for a fence, the drain, or a full ring).
  1. It posts the back's semaphore unconditionally.
  2. It waits for the back's progress to pass the job it needs. It spins for up to 1 ms, MH3's tuned value (a parked
     wake took 0.1-1.9 ms on the devkit [facts §8]), but only when it owns its CPU, that is with
     `--thread-layout m18` (D5).
  3. After the spin, or without it, it sets `front_waiting_for`, issues the fence, re-reads the progress, and sleeps on
     its semaphore.
  4. After each job, the back publishes its progress with a release store, issues the fence, and posts the front when
     its progress passes `front_waiting_for`.
- **Foreign waiters** (D4.3) never spin. Each one registers the job it needs in a small waiter table, issues the fence,
  re-reads the progress and sleeps on its own semaphore. The back, after the same fence, posts every registered waiter
  whose job it has passed.
- **Timeouts.** Every sleep is timed (1 ms) and rechecks its condition. A sleep that ends by timeout while its
  condition already held is a lost wake. It is counted, and D0 rule 5 requires 0.
- **No spinning without the layout.** With `--thread-layout default`, neither side spins. The Vita does not time-slice
  equal priorities [facts §7].

**Priority boost.** The recorder's base priority is the lowest (D5). While any thread waits on the recorder (a fence,
the drain, a full ring):

- the waiter raises it to 128, the top of the common queue, with `sceKernelChangeThreadPriority` by UID. A running
  thread's priority can be changed; only its affinity cannot [facts §7];
- the waiter restores the base priority when its wait ends;
- boosts and boosted time are counted.

**Locks.** In steady state, the back takes no lock the game thread or the render thread needs.

- `VertexDrawData`, clip vertices and upload staging come from pools reserved at boot. D4a's allocation-free
  `VertexDrawData` is the first of them.
- The FrameQueue lock stays with the front, which pushes after the drain.
- Heap allocations on the back after the first 600 frames are counted.
- Logging takes xkrnl's leaf locks, and only on a message's first occurrence.

**Tests.**

- A stress doctest of random push, fence, foreign-fence and drain interleavings, run on x86 (where the store buffer
  lets a store pass a later load), on AArch64 hosts where present, and compiled for ARMv7.
- The test sets the timeout to 2 s and fails if any wait reaches it.
- Under qemu-arm the ARMv7 build runs the same test. That checks its logic but not ARM's weaker ordering, because qemu
  on an x86 host orders memory more strongly. The device's lost-wake counter covers the rest.

**D4.7 Memory.**

- The recorder's memory goes into M17-D5a's heap ledger (the 40 MiB heap's margins) and is held through M17-D15.2's
  headroom check:
  - the job ring and the staging ring, sized from T0b's peak per tick × 1.5;
  - the recorder's stack: 256 KiB, the host stack the same xd3d8 code runs on today (`host_native/vita/budget.h:10`).
    Its use is measured on the PC with `xplat_stack_committed_bytes` (M15-D5);
  - the back's StateBlock copy, and its pools.
- The recorder runs no guest code, so it needs no guest stack, KPCR or TLS. None of the gaps for host-owned guest
  threads applies to it [facts §7].

**D4.8 The game's order is unchanged.** All guest code still runs on the game thread, in its original order. So every
write the draw makes that the next update reads keeps its place by construction. That covers:

- RNG2 `0x00251F28`, stepped in the draw only by `0x0003E3C0`;
- the emitters' +0x15C: `0x00064E30` increments it through `0x0005FE80`, and `0x00062F50` reads and clears it at
  `0x00062FE3` and `0x00063746`;
- the look-at matrix at this+0xF8;
- the variant at +0xC44;
- the matrix stack `0x00264C10`;
- the transform scratch `0x00231D40`;
- the dirty word `0x0019DED8`, which the front writes.

The recorder writes nothing the game can read.

**D4.9 Tests.**

- **Doctests** (`tests/xd3d8/`):
  - for every row class, call sequences give identical frame lists in `inline`, `thread` and `deferred`, under both
    policies;
  - a range fence waits exactly for the jobs whose ranges overlap it;
  - a foreign fence raised from a second thread while the front pushes;
  - a foreign fence that overlaps nothing returns without waiting;
  - a write-open range forces eager capture;
  - the tick check drains a job past its tick;
  - a planted test that drops one fence must fail in `deferred`;
  - a full ring in `deferred` mode drains instead of hanging;
  - D4.6's stress test;
  - the include test of `xd3d8_back`.
- **Game.** Run fast_route213 (whole, in chunks), attract, new_game, save_game and `free_roam.txt` under
  `--record-frames`, both plain and with `--skip-draw-every 2` and `--skip-draw-every 3`.
  - The frame lists and hash logs must be byte-identical across `inline`, `thread` and `deferred`, under both
    policies, and to base.
  - `integration_native` also runs in `thread`.
- **Normal mode.** The check (D4.4 item 5) and D10's counters.

### M18-D4a: remove recording work before moving it (Task T2a)

The frame-prep review concluded "prefer levers that remove work rather than move it" (L1167). Each candidate below is
built only when run e predicts at least E in a goal window, and kept only by pass rule 3.

1. **Within-frame run dedupe.**
   - A draw whose (stream Data, lo, hi, stride) equals a run already appended in this frame reuses that run's arena
     range, provided no Lock, protect or free of the range has happened since (the D4.3 hooks).
   - Run e counts unique against total run bytes. M16's census 328 counted shared ranges twice and measured no unique
     records [facts §6].
   - Dedupe rests on the same within-frame argument as lazy reads, so it carries the same tracer gate (D4.4 item 4) and
     its own check: `--dedupe-check` (normal mode) compares a reused range's guest bytes with the earlier run's.
     Mismatches must be 0.
   - Frame lists change by design, because the arena holds fewer bytes. Probes and hash logs must not change.
2. **Allocation-free `VertexDrawData`.** The `shared_ptr` node and the constants vector of each NV2A draw
   (`libs/rhi/src/vertex_payload.cpp:142-180`) come from a per-recording pool that is reset at Swap. The census counts
   244 NV2A draws a heavy frame and 18 in gameplay. D4 needs this pool anyway (D4.6).
3. **Any further item** that run e ranks above E, such as the snapshot compare's hit rate or texture-bind lookups.

The eager staging copy is not a D4a item. It moves work, so it is D4's eager arm.

### M18-D5: threads, priorities and cores (Task T3)

**Facts that bind the layout** [facts §7]:

- **The scheduler** (SDK System guide, "Thread management"):
  - fixed priority, with no time slicing;
  - priorities 64-127 are per-CPU individual queues, which each CPU serves first; such a thread is pinned to one CPU;
  - priorities 128-191 are one common queue, load-balanced; such a thread uses all CPUs;
  - priority inversion is possible.
- **Thread creation today:**
  - SDL creates every thread with priority 0 (the creator's) and mask 0, meaning all CPUs
    (`external/SDL/src/thread/vita/SDL_systhread.c:74-82`);
  - xplat's four levels are SDL's Vita values: LOW 191, NORMAL 160, HIGH 112, TIME_CRITICAL 64 (`SDL_systhread.c:40-43`,
    `:116-133`);
  - xkrnl maps Xbox priority increments onto those levels (`libs/xkrnl/src/ps_thread.cpp:19-27`);
  - xplat cannot place a thread (`libs/xplat/include/xplat/xplat.h:60-67`).
- **SDL's Vita audio thread** raises its priority one step above its creator's (`SDL_vitaaudio.c:204-213`). Opened from
  a main thread at 96, it would run at 95: in the individual range, and unpinned.
- **A running thread's affinity cannot be changed** (MH3). Its priority can, by UID.
- **The main thread's affinity** comes from `sceUserMainThreadCpuAffinityMask` when the process starts (VitaSDK's
  `vita-elf-create`). Its priority can be changed at run time.

**Layout** (`--thread-layout m18`):

| Thread | Vita priority | CPUs | Queue |
|---|---|---|---|
| game: the XBE entry thread | 96 at Xbox NORMAL, 80 at HIGH, 64 at TIME_CRITICAL (inside CRI's lock), 120 at LOW | one CPU, G: T3 chooses CPU0 or CPU1 from T0b's per-CPU foreign load, because CPU2 holds libgxm's display queue (M17-D14) | individual |
| render: the process main thread | 96, set after SDL and audio start (160 before) | the other of CPU0 and CPU1 | individual |
| timer/DPC | 112, as today (`libs/xkrnl/src/ke_timer_dpc.cpp:228-236`) | CPU2 | individual |
| libgxm display queue | libgxm's | CPU2 | |
| every other guest thread: CRI vsync, ADX server, save threads | TIME_CRITICAL 129, HIGH 140, NORMAL 160, LOW 180 (LOW was 191) | all | common |
| xkrnl's 1 kHz tick thread | 160 | all | common |
| SDL audio | 159 | all | common |
| D3D recorder | 191, the lowest; 128 while a thread waits on it (D4.6) | all | common |

What follows from it:

- Game and render are never preempted by anything in the common queue, and they never share a core with each other.
- The ADX server, now at 180, preempts the recorder. This answers the frame-prep review's blocker: a LOW stage sharing
  a non-preempting queue with the ADX server (`notes/2026-10-17-m17-frame-prep-design.md:1168-1170`).
- When the game thread blocks, its CPU runs common-queue work, the recorder included, until the game thread wakes and
  preempts it.
- The kernel keeps each thread's Xbox increment (`ThreadContext::base_priority`, `ps_thread.cpp:40-46`), and the guest
  reads priorities only through the kernel. Only the host level changes, so nothing the guest can read changes. T3
  checks this with a doctest over `KeQueryBasePriorityThread`.

**Changes.**

- `xplat_thread_create_placed(fn, arg, stack, name, xplat_placement)`: a role becomes a priority and a mask through
  `sceKernelCreateThread` on the Vita. Desktops map the level and ignore the mask. xplat records every UID it creates,
  for the census.
- `xplat_thread_set_priority_of(xplat_thread*, ...)`: changes another xplat thread's priority. On the Vita it calls
  `sceKernelChangeThreadPriority` by UID; on Windows, `SetThreadPriority`; on POSIX it does nothing. D4.6's boost uses
  it.
- **The main thread.** Its mask comes from `sceUserMainThreadCpuAffinityMask`. The render loop raises its own priority
  to 96 after audio has started.
- **SDL audio.** xplat registers a get-callback on the playback stream (`SDL_SetAudioStreamGetCallback`). It runs on
  SDL's audio thread. On its first call, it records the thread's UID for the census and sets the thread's own priority
  to the audio role's (159 on the Vita). So the thread lands where the table says, whatever its creator's priority. The
  same callback counts underruns.
- xkrnl's `host_priority` is keyed by role: the game thread, other guest threads, the DPC thread, the tick thread.
- Without `--thread-layout m18`, everything stays as today, and D4's spins are off.

**Thread log.** This is T3's device check, replacing the table above as a claim.

- At boot and in every census window, the host logs `thread <name>: priority <p>, cpus <mask>, queue <individual|common>`
  for every thread xplat created, the main thread and SDL's audio thread.
- The values are read with `sceKernelGetThreadInfo` (`currentPriority`, `currentCpuAffinityMask`).
- Threads the process cannot name, such as system threads, show only as per-CPU busy time beyond our own threads' run
  time.

**Audio counters and thresholds.** They are committed in T0a, so base has them. Pass rule 5 uses them.

| Counter | Source | Threshold |
|---|---|---|
| Late mix ticks | The mix clock DPC's due time, against when it runs (`libs/xdsound/src/mix_engine.cpp:22`, `:98-111`) | No tick later than 10 ms on any route. |
| Underruns | SDL's get-callback asks for more bytes than are queued (`additional_amount > 0`), after the first 2 s of output | 0 on every route. |
| ADX wake-to-run latency | The kernel's timestamps at the server's `NtResumeThread` and at its return from `NtSuspendThread` (D1) | p99 within 1 ms of base, and max at most 16.68 ms (one field). |

**Device.**

- T3 measures this layout against today's (rules 2 and 5), with the game on CPU0 and on CPU1.
- T4 measures D4 on it.

### M18-D6: profile-guided compilation of the Vita build (Task T7)

**Options**

| Option | Value | Effect |
|---|---|---|
| `JSRF_VITA_PGO` | `generate` | Builds `game_recomp`, `game`, the native host and the libraries with `-fprofile-generate -fprofile-update=single`. The render loop's exit path calls `__gcov_dump` before the process ends, because the Vita's exit terminates the process; the counters go to `ux0:data/jsrf/pgo/`. |
| `JSRF_VITA_PGO` | `use` | Builds with `-fprofile-use -fprofile-partial-training -fprofile-correction` from `JSRF_VITA_PGO_DIR`. The instrumented run's counters race between threads (game, CRI, DPC, recorder, render), and `-fprofile-correction` lets GCC repair the inconsistencies instead of failing. |
| `JSRF_VITA_PGO_OPT` | `os` or `o2` | Two arms, measured separately. With `-Os -fprofile-use`, GCC optimizes every function for size whatever its count, so the profile mostly changes layout. With `-O2 -fprofile-use`, hot code builds at `-O2`, and functions the training never ran are optimized for size. Without a profile, `-O2` lost 5.4% to `-Os` in one instrumented run [facts §5]. |
| `JSRF_VITA_LTO` | `ON` | A separate arm. It is kept only if it passes pass rule 3 on its own. |

**Training** uses two sets of runs:

- deterministic runs of fast_route213, attract and `free_roam.txt`, for the translation;
- normal-mode runs with `--catch-up 3` and D4 and D5 at their defaults, for the host paths deterministic mode never
  runs: pacing, catch-up, CRI's spin, the recorder thread.

The two are merged with `arm-vita-eabi-gcov-tool merge`, which VitaSDK ships [facts §10]. If a normal-mode
instrumented run trips the game's I/O timeouts, only its deterministic profile is used.

**Rule 3 (never commit game data).** A profile comes from running the user's XBE. So:

- it stays in the build tree or in `JSRF_VITA_PGO_DIR`;
- it is never committed;
- CMake refuses a profile directory inside the repository.

**A stale profile fails the build.** Under warnings-as-errors, GCC's coverage-mismatch warning is an error, and the
message says to retrain. The build passes `-Wno-missing-profile` for translation units that training never reached.
Because every code change invalidates the profile, PGO is the last lever before acceptance.

**Probe first (S16).**

- A two-file program built with `-fprofile-generate` must run on the devkit and write `.gcda` files that a host build
  then uses.
- The full instrumented ELF's text and bss sizes, and its heap peak, are logged.
- Training runs in Console Size if the build fits, and otherwise in DevKit Size. Training times nothing.
- If libgcov cannot write on the Vita, the fallback is function ordering only:
  - the hottest translated functions from T0b's samples are listed in a file local to the build;
  - `tools/recomp` emits them into a section placed first.

**Exactness.** There is no fast-math and no FMA contraction (M9-D6). The check is the Vita's deterministic hash log
against the PC's (pass rule 4).

**Tests.** `tests/cmake/vita_pgo/` covers:

- the flags for `generate` and `use`, in both `PGO_OPT` arms;
- the refusal of a profile directory inside the repository;
- the stale-profile failure, on a fixture;
- the `__gcov_dump` call on the render loop's exit path.

G5 plans PGO at 0 until S16 and the first arm show a gain.

### M18-D7: runtime costs that T0b must confirm (Task T5)

Each item is built only past G3: its calls a tick (run e), times its per-call cost measured once on the device with
S15's harness, must be at least 0.3 ms a tick in a goal window.

- **Emulated TLS.** With VitaSDK GCC 15.2.0, `thread_local` compiles to `__emutls_get_address`. The sites are
  `libs/xkrnl/src/thread_context.cpp:17-21`, `libs/xkrnl/src/ke_dispatcher.cpp:19`,
  `host_native/runtime/guest_calls.cpp:46`, `libs/xd3d8/src/draw_recorder.cpp:300` (removed by D4.1) and
  `host_common/lockstep/cri_glue.cpp:20-21`.
  - **The replacement is the TPIDRURW thread register.** The SDK says it is "zero-initialized, context-switched, and
    free for application use". A scan of VitaSDK's libc, libpthread, libgcc, libgcov, SDL3 and vitaGL found no CP15
    c13 access [facts §10]. T5 repeats the scan on the linked ELF.
  - If anything in the ELF uses TPIDRURW, the fallback is a per-thread record reached from the thread's `Cpu`, or from
    an `xkrnl::HostTable` keyed by the KPCR's guest address. It is never a KPCR field: the KPCR is a guest record, a
    host pointer does not fit its 32 bits on x64, and a field the guest can read would change guest memory (M14-D3,
    D4).
  - MH3 measured 73 KiB of TLS per thread before the same change and 52 B after.
  - Desktops keep `thread_local`, which is a native TLS access there; the replacement is Vita-only.
- **Host crossings.** T0b counts them, and S15's harness measures the bridge's cost. When their product passes G3,
  the specialized native entries (`specs/2026-10-15-m16-specialized-native-entries.md`: +152 KB of text, never
  measured) are measured for the rows with the most calls.
- **Barriers.** A per-function `dmb` count over the Vita ELF [facts §8]. A barrier on a per-call path is removed only
  with a written argument that the ordering stays the same.

### M18-D8: native hot paths, chosen by the profile (Task T6)

Candidates come from T0b's per-thread ranking (G4), taken after D4. Once D4 moves xd3d8 off the game thread, the guest
draw becomes the larger share.

The known candidates were all measured in M16, instrumented at 333 MHz, and are stale [facts §6]:

- the late callback `0x00080BD0`: 2.31 ms an update;
- the rest of `0x0009E910`: 1.55 ms;
- the sound manager loop `0x00168550`: 1.27 ms, with 194 buffer-wrapper calls a tick;
- material preparation `0x00041BF0`: 4.0 ms a frame outside draws. A private native version, 388, gave no consistent
  gain;
- the vertex-constant dispatcher `0x0014DB70`: 315 calls a frame;
- the object path `0x00081860`;
- the collision output bound: about 1,400 fallbacks after the garage loads.

Each port follows the native-install rules of AGENTS "Recompiling game code", plus A/B and `integration_native`. A
port is kept only by pass rule 3, on a whole-frame gain. Local gains are not enough: the attachment port gained 29%
locally and 2% of the update. G5 counts ports at 10% of their sample share.

### M18-D9: deterministic mode, `--ab`, hash logs and `integration_native`

M18 changes neither what guest code runs nor its order:

- D4 and D4a move or remove only host recording;
- D5 changes host priorities;
- D6 changes compilation;
- D7 changes the host runtime;
- D8 adds replacements under the usual exactness rules.

So every M18 mechanism is allowed under `--deterministic` and is checked there. Three exceptions:

- `--game-phase-timers` is normal mode only, because it installs the draw-tick game patch, and only runs without that
  patch are byte-identical (`draw_tick.h:22-23`);
- `--d3d-discard` is refused there;
- `--d3d-recorder-check` and `--dedupe-check` are normal-mode diagnostics.

**Why the recorder stays deterministic.**

- It is a host thread outside the run token, which admits only the guest threads the kernel starts
  (`libs/xkrnl/src/run_token.h:11-12`).
- It never needs the token: it calls neither the kernel nor guest code.
- Its lazy reads are bounded by fences that every thread raises in its own program order. A foreign fence waits for
  the back, and the back needs no token, so the wait always ends.
- The tick check (D4.4) bounds a lazy job to its tick.
- `deferred` mode, with `--skip-draw-every`, tests that bound at its latest point.

**Other checks.**

- The M4b-D8 hash taken in Swap runs after the drain, as it runs after recording today.
- `--ab` is unchanged, because xd3d8 is not a game row. D8's rows go through A/B as usual.
- `integration_native` runs in both `inline` and `thread`.
- D4a's dedupe changes frame lists, not hash logs.

Lockstep cannot see the recorder's real lag or the effects of priorities. Pass rule 5 checks them, with D10's
counters, the check modes and the audio counters.

### M18-D10: options, statistics, documentation

| Option | Rule | Default |
|---|---|---|
| `--d3d-recorder inline\|thread\|deferred` | `deferred` needs `--deterministic`. `thread` without `--thread-layout m18` runs with both spins off. | Vita: `thread` once T4 passes, with a GPU-vertex renderer. Elsewhere: `inline`. |
| `--d3d-capture eager\|lazy` | applies to `thread` and `deferred` | the policy S14 chose |
| `--d3d-recorder-check` | normal mode; a diagnostic; lazy policy | off |
| `--dedupe-check` | normal mode; a diagnostic; with D4a's dedupe | off |
| `--game-phase-timers` | normal mode only (exit code 2 with `--deterministic`) | off |
| `--d3d-discard` | measurement only; refused with `--deterministic`, `--probe-frames` or `--record-frames` (exit code 2) | off |
| `--thread-census <windows>` | Vita only (exit code 2 on a PC build); from M17's F0 | off |
| `--thread-layout default\|m18` | Vita | `m18` once T3 passes |
| CMake `JSRF_VITA_PGO=off\|generate\|use`, `JSRF_VITA_PGO_DIR`, `JSRF_VITA_PGO_OPT=os\|o2`, `JSRF_VITA_LTO` | Vita build | `off` |

New log lines:

- every 600 frames and at exit:
  `d3d recorder: <mode> <policy>, jobs <n>, fences <range n, everything n, foreign n> (waited <k>, <ms> ms), boosts <n> (<ms> ms), ring full <n>, staging full <n>, staging peak <bytes>, back allocations <n>`;
- every 600 frames and at exit, the must-be-zero counters (D0 rule 5):
  `d3d recorder faults: lost wakes <n>, lazy past tick <n>, foreign entries <n>, unwaitable fences <n>`;
- with a check: `d3d recorder check: <n> mismatches` and `dedupe check: <n> mismatches`;
- when each thread starts, and in census windows: `thread <name>: priority <p>, cpus <mask>, queue <q>`;
- every 600 frames and at exit:
  `audio: late mix ticks <n> (max <ms> ms), underruns <n>, adx wake p50 <a> p99 <b> max <c> ms`;
- with the timers: `phases: ...` (D1);
- per window: `scene <window>: draws <n>, runs <MiB>, file <path>`;
- the pacing line gains `, tick <k>` (`host_common/frame_stats.cpp:41`).

The README documents each option and log line, and the PGO build.

AGENTS changes:

- "Never call run() from any thread but the game thread" becomes "the recording thread";
- `libs/xd3d8/src/vertex_workers.h:34-35` is updated to match;
- a new xd3d8 rule covering the front and back split, the ownership table, what the back may read (`xd3d8_back`), the
  fences and their hooks, and that the back never writes guest memory;
- the thread table and its priorities.

### M18-D11: what M18 does not do

- **The pipelined guest draw, the guest worker, parallel object draws, renderer levers.** Renderer levers are M17-D12
  and D23.
- **Exact catch-up.** That would mean running the game's draw on skipped ticks and dropping only the recording. D4
  makes it a small step: the front would discard a skipped tick's draw jobs and state-recording jobs, but never its
  texture or resource jobs (CreateTexture, the Lock dirty marks, Release, SetRenderTarget). Dropping one of those would
  desynchronize the TextureCache and RenderTargets from the guest, and rhi already requires that texture commands are
  always moved (`libs/rhi/include/rhi/rhi.h:110-114`). The facts note shows that running the draw keeps every write on
  the game side (`notes/2026-10-16-m16-full-speed-facts.md:160-169`). It would cost the draw's guest time on every
  skipped tick, so it is left for a later milestone.

## Plan tasks

| Task | Work | Tests | Device | Needs |
|---|---|---|---|---|
| **T0a** | D1's committed instruments: the census, GPU-limit signals, `--game-phase-timers`, `--d3d-discard`, the audio counters and CRI timestamps, the scene signature, the pacing line's tick. | CLI tests and refusals; census aggregation on synthetic samples; `FrameQueue::wait_stats`; timer accounting on a fake clock; the audio counters on synthetic due times and callbacks | none | D5a landed |
| **T1** | D3: the switch rules, the overlap rule, the guards, the host's refusal, `free_roam.txt`. In progress in `C:/Users/jaylo/jsrf-wt/recomp-coverage`. | D3's fixtures; `integration_native` on the route | The route to its end with the PC hash log | |
| **T0b** | D1's runs a-e and S15 on base, per window, free roam and stage included; the profile note; G1, G2a, G3, G4, and G5's first evaluation | | Runs a-e, S15 | T0a, T1 |
| **T2a** | D4a items that pass their run-e prediction, one sub-task each | Doctests; frame lists (pool) or probes and hash logs (dedupe) against base; `--dedupe-check` | A-B per item, pass rule 3 | T0b |
| **S14** | D4.0's scratch spike, lazy and eager arms; G2b; G5's second evaluation | | Five or more pairs per arm, four windows | T2a, T3 |
| **T3** | D5: placement in xplat, xkrnl roles, the main thread, SDL audio's callback, the thread log | Role-mapping doctests; `KeQueryBasePriorityThread`; the callback's priority and UID on a desktop stand-in | This layout against today's (rules 2 and 5), game on CPU0 and CPU1; the thread log matches the table | T0b |
| **T2** | D4.1-D4.3 in `inline` mode: the split, the ownership table, `xd3d8_back`, captures, the staging and job rings, the kernel hooks | Doctests; byte-identical hash logs, probes and frame lists against base on all five routes; the include test | `inline` against base: rule 2 | G2b |
| **T4** | D4.4-D4.9: the recorder thread, the handshake, the boost, `deferred`, and for lazy the tracer report and the check | D4.9 in full | `thread` against `inline` with D5 on, pass rule 3; check runs with 0 mismatches; the counters | T2, T3 |
| **T5** | D7 items above G3 | Unit tests where code changes | A-B per item | T0b |
| **T6** | D8 ports, one sub-task each | AGENTS decompile rules; A/B; `integration_native` | A-B per port | T4, or G2b's rejection of D4 |
| **T7** | D6: S16, `generate`, training, `use`, both `PGO_OPT` arms, the LTO arm | `tests/cmake/vita_pgo/` | The device hash log against the PC's; A-B per arm | the rest |
| **T8** | D0 on the final build; README, AGENTS, spec status | Full suite on both presets, portable check, Linux and Vita builds | D0's runs; the whole-branch `sdd-reviewer` review | all |

## Expected gains (all estimates, unmeasured)

The base column for free roam and the stage comes from the two-point model [facts §5]. A recorder range runs from
eager's low end to lazy's high end, net of the front's pushes, the tail, fences and interference. Ports are at 10% of
their sample shares. PGO is shown as its range, but G5 plans it at 0.

| Lever | Gameplay (about 20.9 ms) | Free roam (about 22-24 ms) | Stage (about 40-46 ms) | Garage (27.6-31 ms) | Heavy (about 97 ms) |
|---|---|---|---|---|---|
| D4a: dedupe, allocation-free `VertexDrawData` | 0 to −0.8 ms | 0 to −0.8 ms | 0 to −2 ms | 0 to −1 ms | 0 to −5 ms |
| D4 recorder | −0.5 to −4 ms | −0.5 to −4.5 ms | −3 to −10 ms | −1 to −5 ms | −5 to −20 ms |
| D5 placement | 0 to −0.5 ms | 0 to −0.5 ms | 0 to −0.5 ms | 0 to −0.5 ms | about 0 |
| D7 runtime | 0 to −0.5 ms | 0 to −0.5 ms | 0 to −1 ms | 0 to −0.5 ms | 0 to −2 ms |
| D8 ports | −0.2 to −1 ms | −0.2 to −1 ms | −0.2 to −2 ms | −0.2 to −1 ms | −0.5 to −3 ms |
| D6 PGO (planned at 0) | 0 to −1.5 ms | 0 to −1.5 ms | 0 to −3 ms | 0 to −2 ms | 0 to −6 ms |
| **Result** | 12.6-20.2 ms: 49.5-60 fps shown | 13.2-23.3 ms | 21.5-43 ms: 23-46 fps shown | 17.6-29.8 ms | 61-91.5 ms |
| With `--catch-up 3` | full speed | full speed | full speed only in the upper half (S ≤ 34-38 ms) | full speed | about 28-39 ticks/s |

Pass rule 1 needs roughly the upper half of every range in gameplay and in the stage. M18 is a bet that T0b and S14
settle early, and G5 sends the spec back for revision when they do not.

## Risks

- **Little xd3d8 work to move.** If G2a or G2b fails, D4 is not built. M18 then rests on D4a, PGO and ports, and G5
  sends the spec back for revision.
- **Bus interference.** The recorder's uncached appends slow the game thread's memory-latency-bound code: S6 measured
  +44-103% on a pointer chase while copying ran flat out. S14 measures it in the game before T2.
- **A write the fences miss (lazy).** It would change a frame's picture, never the game's state. The tracer report,
  `deferred` mode on five routes with unpresented ticks, and the normal-mode check exist to find it. Eager is the
  fallback.
- **Priorities.** A role mapping could delay CRI or audio. The audio counters must hold (pass rule 5), T3 measures the
  layout before the recorder uses it, and the boost keeps a waiting game thread from sitting behind a low-priority
  recorder.
- **D5a and T1 land late.** Base needs D5a; T0b's free roam and stage need T1. Both are being implemented now in other
  worktrees.
- **Scene alignment.** A device run can land in a different scene than the PC's. The scene signature rejects such
  runs.
- **PGO tooling on the Vita.** gcov paths, counter races and memory. The probe comes first, and function ordering is
  the fallback.
- **Untested routes.** Police, bosses and multiplayer may hit more untranslated tables. D3's live-row default reaches
  them, and its guards catch bounded tables at build time.
- **Devkit state.** Every comparison follows the measurement note: reboot first, and interleave the runs in one session.
