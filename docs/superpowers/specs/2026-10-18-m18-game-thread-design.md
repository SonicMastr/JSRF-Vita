# M18: the game thread to 60 fps on the Cortex-A9

Status: design, 2026-10-18, revised the same day after two adversarial reviews (a correctness lens and a performance
lens, 28 findings) and again after an independent re-check of that revision (one finding partly resolved, twelve new
problems). `notes/2026-10-18-m18-design-review.md` maps each finding and problem to its resolution. Only Task T1 is
built (on main at `8a45369`, M18-D3).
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
  talk: 75 draws a tick. Garage free roam draws 81, the title 565 [facts §1, §3] and Dogenzaka Hill, the first stage,
  217 a frame on the PC (`notes/2026-10-18-recomp-table-coverage.md`, "The stage route"; the trace's "stage", 212, was
  the garage's closed Rokkaku-dai Heights passage, not a stage). The game thread's cost grows by about 125 µs a draw
  (estimate, [facts §5]). So M18 is designed for the per-draw cost and is measured in free roam and a stage as well as
  in gameplay.
- **Every lever is unmeasured on the current build.** M18 starts with instruments and a spike, and builds each
  mechanism only after a gate.

In a stage, 60 shown frames a second is out of M18's reach: Dogenzaka Hill's game thread is about 43-44 ms today
(estimate: [facts §5]'s model with its 216.7 draws and 2.55 MiB a frame), and the expected-gains table below leaves it
at 21.5-43 ms. There the goal is full game speed with catch-up (M18-D0 pass rule 1).

## M18-D0: the acceptance test

**Arms**

- **Base**: the build at the end of Task T0a. That is M17's gxm renderer with K1 and M17-D5a, plus T1's translator fix
  (M18-D3), plus T0a's committed instruments: the census, the audio counters and the scene signature, with the phase
  timers off.
  - T1 is in base, not in the candidate. It changes every table jump's translation (a live-row load and compare), so
    its cost is part of every base number, and free roam and the stage run on base at all.
  - At HEAD `a12967a`, and still on main at `8a45369`, D5a exists only as spec text: there is no `arena_fence` in
    `libs/`, and `kHeapBytes` is still 64 MiB (`host_native/vita/budget.h:7`). Base waits for D5a.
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
| free roam | `garage_free_roam.txt` ticks 3600-4400 | tick | garage free roam: 81 draws a tick in the trace |
| stage | `dogenzaka_stage.txt` ticks 24300-25300 | tick | Dogenzaka Hill: 216.7 draws a frame in the PC's scene signature |

With `--catch-up 3` every window is selected by tick, using the pacing line's tick field (M18-D10). Frame numbers no
longer follow scene time with catch-up on (measurement note, rule 3).

The last two windows use committed routes (`tests/integration/inputs/`, M18-D3). On the PC, garage free roam runs
from frame 3,400 to 4,500 of T1's `garage_free_roam.txt`, and the stage from tick 23,960 to 25,600 of
`dogenzaka_stage.txt` (Dogenzaka Hill: `notes/2026-10-18-recomp-table-coverage.md`, "The stage route", and the routes'
headers). T1's own stage route, `rokkaku_stage.txt`, never left the garage (the passage it pushed into is signposted
for Rokkaku-dai Heights, an area a new game cannot reach); it is `garage_skate.txt` now. Each window keeps a margin
inside its scene for the device's different loading ticks. The free roam window's draws come from the trace's private
route [facts §1, §3], the stage's from the PC's scene signature; T0b counts them again on the committed routes, and the
scene signature rejects a run that lands elsewhere.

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

   A mechanism becomes a default only when all of these hold, against the build before it, in its target window:
   - the paired differences favour it, by the window's sign rule below;
   - the median paired difference is at least E, which is 1% of the base value;
   - rule 2 holds.

   The sign rule depends on σ, the standard deviation of base's run values in the window, which T0b measures. The plan
   records each target window's σ and rule before the first device run.
   - **σ ≤ 0.6 E** (0.29 fps in gameplay; M17 measured σ about 0.1-0.2 fps, spreads 0.05-0.40): at least five
     interleaved pairs, and every paired difference favours it.
   - **0.6 E < σ ≤ E**: eleven interleaved pairs, of which at least nine favour it. Past 0.6 E the first rule's power
     falls fast (a 2% gain passes in 92.8% of evaluations at σ 0.3 fps, 76.5% at 0.4 and 60% at 0.5), and more pairs
     under the every-pair rule lower it further, not raise it: 51% with seven pairs at σ 0.5.
   - **σ > E**: the window is too noisy for rule 3. T0b lengthens it, or moves it within its scene, until σ ≤ E.

   Error rates, simulated with independent normal run noise (200,000 evaluations a case; base 47.76 fps, E = 1%, rules
   2 and 3 together):

   | Rule | σ (fps) | A change that does nothing passes | A 2% gain passes |
   |---|---|---|---|
   | five pairs, all favour | 0.2 | 0.02-0.03% | 99.7% |
   | five pairs, all favour | 0.25 | 0.13% | 97.7% |
   | eleven pairs, nine favour | 0.4 | 0.36% | 97.8% |
   | eleven pairs, nine favour | 0.5 | 0.93% | 91.3% |

   - Whatever the noise, a change that does nothing can never pass in more than 1 in 32 under the first rule, or 67 in
     2,048 (1 in 31) under the second: the chance that the sign rule alone passes.
   - Rule 2, over its 14 comparisons with the repeat, failed a change that does nothing in none of 4,000 simulated
     evaluations.

   D5 is an enabler rather than a lever:
   - on its own it is held only to rules 2 and 5, because its own expected gain is 0 to 0.5 ms;
   - D4's thread mode is measured with D5 on (D4.6).
4. **Correctness.** Checked twice: with every M18 option off, and with every one on.
   - Deterministic guest hash logs and probes are byte-identical to base on the six routes: fast_route213, attract,
     `new_game.txt`, `save_game.txt`, `garage_free_roam.txt` and `dogenzaka_stage.txt`. Base runs the last two
     because it includes T1, whose own check tied the translation to the hybrid host's pristine run (M18-D3; for
     `dogenzaka_stage.txt` see `notes/2026-10-18-recomp-table-coverage.md`, "The stage route").
   - Both hold on the hybrid host, jsrf-native x64, Linux GCC and Clang, and the Vita.
   - `integration_native`, `integration_diff` and `integration_lockstep` pass.
   - The `--record-frames` frame lists are byte-identical to base in every recorder mode and capture policy, because D4
     leaves the arena's bytes unchanged (D4.2).
   - With D4a's run dedupe on, the frame lists differ by design, but probes and hash logs must still match.
5. **Normal-mode safety.** A normal-mode device run of every route must show:
   - zero in each of D4's must-be-zero counters (D10): lost wakes (D4.6's skipped posts, not its timeout wakes), lazy
     jobs past their tick, foreign D3D entries, unwaitable fences, eager texture misses, the back's heap allocations
     after frame 600, and the mismatches of both checks (`--d3d-recorder-check`, `--dedupe-check`);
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
| Free roam did not run natively | Three translator defects at `a12967a`. Task T1 fixed them on main at `8a45369`, and both committed routes now run to their end on the PC | [facts §9], `notes/2026-10-18-recomp-table-coverage.md` |

## Decisions

### M18-D1: measure first (Tasks T0a and T0b), with stop rules

T0a commits the instruments, with tests. T0b runs them on the device on base, which includes T1's translator fix
(done), because free roam and the stage need it.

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
- **The committed routes in `integration_native`.** T1 verified `garage_free_roam.txt` and `rokkaku_stage.txt` by hand
  (M18-D3), and `integration_native` then ran `new_game.txt` alone. T0a added both routes to it, from a warm snapshot
  on which they reach free roam and the stage (T1's runs used one made by `jsrf.exe` with `new_game.txt`), because pass
  rule 4 rests on them. `rokkaku_stage.txt` turned out to stay in the garage, so the stage route there is
  `dogenzaka_stage.txt` (2026-10-18), and the garage pattern is kept as `garage_skate.txt`, outside the test.

**Scratch tools for T0b** (not committed)

- the counts of run e;
- S15, a two-core push microbenchmark;
- run c's interference helper.

**Device runs (T0b).** First, T1's device check (M18-D3): both committed routes run to their end in deterministic mode
with the PC's hash log. Then, with `--catch-up 1`, per window, on fast_route213, attract, `garage_free_roam.txt` and
`dogenzaka_stage.txt`:

| Run | What it gives |
|---|---|
| a. timers on against timers off | The timers' own cost, which must be within S. |
| b. timers with `--d3d-discard` | X = draw(normal) − draw(discard): the game thread's time inside Direct3D recording. **X_direct** = X minus the normal run's game-thread acquire waits inside the draw phase. The recording is acquired at the first Clear (`libs/xd3d8/src/frame_builder.cpp:11-14`), inside the draw phase, and D4 keeps that acquire on the game thread. X_direct is cross-checked against run d: xd3d8's and FrameList's share of the game thread's PC samples, times the draw phase. When the two differ by more than 25%, G2a uses the smaller. |
| c. b plus a scratch helper on CPU2 | The helper copies the window's mean run bytes per tick into a `USER_RW_UNCACHE` block during the draw phase. **I_c** = draw(c) − draw(b). It is only a lower bound of the bus interference: its source is warm and private, it writes in one burst, and the discard world's bus is quieter than production's. S14 measures the real interference. |
| d. census and profiles, with the timers, nothing pinned | Per-CPU idle, for the whole frame and inside the draw phase; per-thread run clocks and CPUs; per-thread PC samples (Razor without scopes); the render loop's waits; the G1 signals. |
| e. counts per tick (scratch build) | Host crossings by entry. `__emutls_get_address` calls (`-Wl,--wrap`). xd3d8 calls by D4 class, and jobs. Fences by kind (Lock, protect to writable, protect to read-only, free, file read) and their ranges. Captured bytes: indices, UP vertices, shadow captures, pointer arguments. Vertex-run bytes per frame, total and unique, keyed by (stream Data, lo, hi, stride) and reset at every Lock, protect and Swap. NV2A draws and their heap allocations. The snapshot reuse hit rate. Texture uploads. Peak job and staging bytes per tick. |
| S15. push microbenchmark (scratch app, two cores) | **c_push**: the front's cost per job, with the real job record size, the release store and D4.6's handshake. **c_capture**: the front's copy rate per MiB into the cached staging ring. **c_read**: the back's copy rate per MiB, with PLD, from ring bytes the front has just written on its own core into the uncached arena. Both rates at ring sizes of 256 KiB, 512 KiB, 1 MiB and 2 MiB; the size with the lowest c_capture + c_read is the ring's (D4.2). **c_compare**: the shadow compare per draw. |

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

**G2a.** This is the recorder's full net prediction, per window and per capture policy (D4.0), at the 16.68 ms target
frame:

G = X_direct − Xk − Xcap − N_jobs × c_push − T_tail − F_fence − I_c

- **X_direct** comes from run b.
- **Xk** is today's work that the front keeps: N_draws × c_compare, and the rest of what D4.1 leaves on the front.
- **Xcap** is the front's new work, the capture copies: run e's captured bytes times c_capture. It is not part of
  X_direct, so it is not subtracted from the moved work below.
- **N_jobs** comes from run e, and **c_push** from S15.
- **T_tail** is the back's work left at Swap, plus the cost of waking the front:
  - T_tail = max(0, W_back − A_draw) + the wake cost;
  - W_back = (X_direct − Xk) + B × Δc is the moved work, at the back's cost. B is the bytes the back reads that the
    game thread's core wrote just before: every captured byte, and under lazy also the vertex runs and texture levels
    it reads from guest memory. Δc is what reading them on another core adds: S15's c_read less the warm copy rate.
    Until S15, the planning value is 4-6 ms/MiB (a copy with PLD from bytes in no cache of the copying core) less 2.7
    (from a warm source) [facts §5]. Today the game thread reads those bytes warm, so taking W_back as the front's own
    cost would understate the back's work and T_tail, and lean G2a toward building D4;
  - A_draw is the CPU time the back can get inside the draw phase: the sum, over the two CPUs other than the game
    thread's, of max(0, idle_draw(c) − ΔD). Here idle_draw(c) comes from run d, and ΔD is the base frame's excess over
    16.68 ms. This assumes the other threads' work per tick is unchanged, so their idle time shrinks as the frame does;
  - the wake cost is 0 when the front spins, and 0.1-1.9 ms otherwise (MH3's measured parked wake, [facts §8]).
- **F_fence** is run e's fences a tick, times the back's mean backlog at a fence. Because the ring is in call order, a
  fence waits for every earlier job, so the backlog is predicted as half the tick's moved work. This is zero under the
  eager capture policy, which has no range fences (D4.0). Waits for room in a full ring (D4.2) are not predicted: S14
  measures them at S15's ring size.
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

### M18-D3: the translation reaches free roam (Task T1, done)

Task T1 is on main at `8a45369` (commits `a41efb9` to `8a45369`). Its note, `notes/2026-10-18-recomp-table-coverage.md`
(cited here as [coverage]), records the defects, the changes to `tools/recomp/`, the coverage guard, a whole-binary
audit, what the guard leaves unchecked and why, and the PC verification. This section states what later tasks rely on,
in the form that landed. The code it cites is main's at `8a45369`. [facts §9] describes the defects at `a12967a`.

**Rule 1: table jumps read the live row.** Every `jmp [index*4 + table]` reads the live table dword at the index through
translated memory, because the tables are in `.data` and writable. Then:

- a row that is a label of the function is a `goto`;
- a row that is another function's entry, or code outside the function's extent, is a tail call;
- a zero row stops with `game::unreachable` (the original would jump to address 0);
- any other row, which the game wrote into the table later, leaves through the dispatch table as an indirect tail
  jump (`JSRF_RC_TAIL_INDIRECT`). A value with no translation stops the run with M14-D12's `TRAP` line. With values on
  the static x87 stack this case stops instead.

**Rule 2: which rows are translated statically.** The checks on every path to the jump bound the rows
(`tools/recomp/tables.py`; the forms are [coverage]'s table):

- `cmp r, n` with `ja` (fallen through) or `jbe` (taken) gives rows 0 to n, and with `jae` or `jb` rows 0 to n-1;
- masks, byte tables after the check, and negative indices have their own forms, and a merge takes the union of its
  paths' rows;
- `0x0004EF90`'s guard is `cmp eax,0x15; jae` at `0x0004EF93`-`0x0004EF96`, so it has 21 rows, and its row 21
  (`0x001CAAF0`) is not a target. Its seven rows outside its extent are functions of their own now.

With no bound, the rows are read from the table's start while the export marks them, or while they are zero or a known
start (read again after discovery), with trailing zeros dropped. Failing that, they are read while they are code near
the function. Rule 1 covers every row this misses.

The previous revision described the old walk inexactly. At `a12967a`, `flow._switch` took the marked rows, and fell
back to the rows that decode as code near the jump only when no row was marked (`tools/recomp/flow.py:160-174` there).
Table `0x0021FF88` (the jump at `0x00100773`, which has no bound) now gets its 11 nonzero rows as cases, the bare-`ret`
row `0x00011C90` included. Its row 3 is 0, so it stops with `game::unreachable`. On the XBE there are 471 table jumps:
451 bounded and 20 unbounded.

**Rule 3: a start inside another function's instruction is demoted.**

- A discovery candidate whose instruction runs over a known start claims that start's code, so `0x000FFFD0` is found
  (vtable row `0x001D1CBC`, 1,509 bytes).
- The translator demotes every entry that lies strictly inside another translated function's instruction. The entry
  keeps its translation, but it is neither a function start nor call-only
  (`game/include/game/recomp/runtime.h:32-39`). On the XBE that is `0x00100000` alone, Ghidra's `FUN_00100000`, which
  starts inside `0x000FFFFF`'s `movzx`.
- The Ghidra project is unchanged (AGENTS "Working with Ghidra").

**The hybrid host's check uses the same criterion.** `plan_recompiled` never patches a call-only row that lies inside
the code another translation decoded from its entry with no gap (`DispatchEntry::code_bytes`;
`host/patch/recompiled.cpp:84-95`, `:113-116`).

- A translation's decode stops at every other entry it reaches. So a row inside its decoded code lies inside one of
  its instructions: rule 3's criterion, not a function's extent.
- Extents that overlap in `symbols/functions.csv` without this defect are untouched, because each decode stops at the
  inner start. Nine starts there lie inside seven other functions' extents, among them `0x00052090` inside
  `0x00052050`'s 755 bytes, `0x0017E6F3` inside `0x0017E64C`, and `0x001811EE` inside `__lseek`.
- Such a row is skipped and counted: it stays on as a translation, it is never patched (`RecompiledPlan::inside`), and
  the plan's log line counts it. The boot does not fail. `tests/host/test_recompiled.cpp` covers it.

**Rule 4: the coverage guard.** The generation fails, naming each target, when a target the game reaches through data
has no translation: a table jump's case, a vtable row, a call table's row, a function pointer's value, or a registered
routine (`tools/recomp/coverage.py`). [coverage] lists what the guard does not require, and why. Nothing is missing on
the XBE, and `TRANSLATION_FORMAT` was 5 here (6 since D7's x87 stores, Task T5.2).

**The routes.** Both are committed in `tests/integration/inputs/`, hold pad timings only (spec M4a), run from a warm
`--userdata` snapshot, and replace the previous revision's single `free_roam.txt`:

- `garage_free_roam.txt`: fast_route213, the rest of the garage talk, then garage free roam from frame 3,400 to 4,500
  (`0x00100770`'s state dispatch and the vtable row `0x001D1CBC` first run there). At about frame 4,600 it skates into
  the garage's passage signposted for Rokkaku-dai Heights and pushes into its end wall: that area opens in Chapter 2,
  so no stage loads. `--run-for 160`.
- `rokkaku_stage.txt`, now `garage_skate.txt`: the same to poll 4640, then a turning and jumping pattern through the
  garage from frame 5,100 to 10,500. It was taken for a stage route; it never leaves the garage. `--run-for 190`.
- `dogenzaka_stage.txt` (added 2026-10-18, [coverage] "The stage route"): a new game's whole garage tutorial, the
  Jet Set Radio broadcast and the hub, then Dogenzaka Hill, whose files open from tick 22,110 and where the player
  skates from tick 23,960 to 25,600. `--run-for 425`.

**Verification on the PC** ([coverage], "Verification"). It was run on T1's two routes (`garage_free_roam.txt` and
what is now `garage_skate.txt`), deterministic, unpaced and with `--renderer null`:

- the hybrid host's `--recompiled all --stack-scrub` hash log equals its pristine log on all 9,591 and 11,389 frames;
- jsrf-native with every override equals the hybrid host's `--recompiled all` log on every frame, and so does
  jsrf-native with `--replacements none`;
- `--ab recompiled --ab-every 1` ran `garage_free_roam.txt` to its end with no exit code 5.

On `dogenzaka_stage.txt` ([coverage], "The stage route"), jsrf-native equals the hybrid host's `--recompiled all` log on
all 25,475 frames with and without the decompiled functions, once the PC's SSE arithmetic kept SSE's NaN priority
(Float4's SSE backend and the translation's helpers, fixed with it). The pristine comparison holds for the game object
and the heap on every frame but not for the game globals from frame 7,340: M13-D6's documented MXCSR deviation (the
STMXCSR at `0x0015F0F1` stores DE and UE that the translation's own SSE work does not collect) changes the hashed word
`0x00265150`, and every-call A/B stops on it at `f_0015F6B0`.

**What T1 leaves to M18.**

- The routes are in no ctest. T0a adds them to `integration_native` (D1).
- Nothing ran on the devkit. The routes' device check moves to T0b: each route runs to its end in deterministic mode
  with the PC's hash log.

### M18-D4: the Direct3D recorder (Tasks T2 and T4)

This is the host-side split (b1). All guest code stays on the game thread, in its original order. Only the host work
xd3d8 does behind each Direct3D call moves.

**D4.0 Capture policy, and the spike that decides it (S14).**

| Policy | The front copies at the call | The back reads |
|---|---|---|
| `eager` | Everything a job reads: shadow bytes, header fields, pointer arguments, indices, UP vertices, each draw's vertex run ([lo, hi] × stride), and the levels of every texture it binds that the back may upload (D4.2). | Only the job ring, the staging ring and host state. No guest memory. |
| `lazy` | The same, except vertex runs and texture levels. | Vertex runs and texture levels from guest memory, under D4.3's fences and D4.4's invariant. |

Eager needs no range fence and no lazy-read invariant, because nothing the back reads can change. Its price is a
cached copy of every run on the game thread, into the staging ring (D4.2), and the back's cross-core read of it.

Lazy moves the whole append. It rests on one argument: the game rewrites a draw's vertex data only through calls the
host sees. M16's lifetime audit 325 found that this does not hold across frames: "raw Data pointers escape,
header/payload aliases remain writable" [facts §6]. D4.4 states the within-frame form of the argument and enforces it.

**S14** is a scratch build, never merged, made after T2a:

- It starts from base plus the D4a levers that landed.
- `record_draw`'s run appends, gathers and NV2A compaction (`libs/xd3d8/src/draw_recorder.cpp:296-341`) are deferred to
  a helper thread through an SPSC queue and drained at Swap. The front reserves each range with `allocate`, so the
  offsets do not change, and the helper writes it.
- It has two arms. In the lazy arm the helper reads the guest bytes. In the eager arm the front copies them into a
  cached ring at S15's size (D4.2), and the helper copies the ring into the arena.
- The helper runs where D5 puts the recorder, with D5's layout.
- It is measured in gameplay, heavy, free roam and the stage: at least five interleaved pairs per arm against base,
  with the census and the helper's tail at Swap.
- It has no fences. It is for timing only.

S14 measures, in one number per arm, what G2a predicts from parts:

- the moved appends;
- less the front's pushes, the tail and the bus interference (S6 measured +44% on a CPU0 pointer chase while CPU1
  copied into uncached memory);
- and less the cross-core reads: for lazy, of vertex lines the game thread just wrote; for eager, of the ring the front
  just wrote. A copy from a source in no cache of the copying core costs 9-13 ms/MiB, or 4-6 with PLD, against 2.7 from
  a warm source [facts §5].

**The decision (G2b).** D4 is built with the arm that passes pass rule 3 in its target window.

- When both arms pass, lazy is built only if it beats eager by E in paired runs. Otherwise eager is built, because it
  carries no lazy-read risk.
- When neither arm passes, D4's thread mode is rejected.

**D4.1 Ownership.** xd3d8 is split in two.

- The **front** runs on the thread that calls Direct3D. That is the game thread; CRI's vsync threads call only
  `BlockUntilVerticalBlank` [facts §3].
- The **back** runs on the recorder thread (`thread`), on the thread whose fence needs it (`deferred`), or inside each
  call (`inline`) (D4.5).
- Each entry runs its front part, then hands its back part over as a job.
- In `thread` and `deferred` mode, jobs go through one single-producer, single-consumer ring, in call order. In `inline`
  mode each job runs at once (D4.2).
- The ring's release store orders every earlier guest store before the back's reads. ARMv7 needs that barrier, because
  translated stores are plain [facts §7].

Every piece of xd3d8 state has one owner:

| State | Owner | Notes |
|---|---|---|
| `Shadows g_shadows` (`0x0019DCE0`-`0x0019E340`), `shadows()` | front | Guest-visible. The back reads them through a view: a captured copy, or a direct view in `inline` mode. |
| `Device::params`, `token`, `refcount`, `front`, `back[2]`, `depth`, `render_target`, `depth_target`, `tiles` | front | `Get*` results and out-parameters |
| `Device::frames_presented` | front | Swap's result. The BeginFrame job carries the number that `frame()` reads today (`present.cpp:67-68`). |
| `Device::vblank` | front | Atomic. CRI's vsync threads wait on it. |
| `Device::draws` (`DrawCounters`) | front | Counted at the call, as today. |
| `Device::state` (`StateBlock`) | both | The front's copy answers `Get*`. The back keeps a recording copy, updated by jobs. |
| `Device::immediate` (Begin/End) | front | The front accumulates the values; End's job carries the vertices. |
| `Device::recording`, `recording_open`, `pass_target`, `last_frame_draw_bytes`, `last_frame_draws` | back, from the recording's acquire to Swap's drain | The front acquires the recording (`frame_builder.cpp:11-14`) and hands it over in a job. After the drain, the front pushes it as today. |
| `render_targets` (`RenderTargets`) | back | |
| `texture_cache` (`TextureCache`) | back | Lock's `mark_texture_dirty` becomes a job. |
| the eager texture marks | front | Which bound textures the back may upload, kept by the front for eager capture (D4.2). |
| D4a's dedupe table | front | Each key names the earlier run's job; the back maps that job to its arena range (D4a). |
| the back's log once-set and message ring | back; the front empties the ring | Logging without a lock on the back (below). |
| `draw_cache` (`DrawStateCache`), `stats` (`DrawStats`) | back | The front reads `stats` after Swap's drain, for the `d3d: draws` line. |
| `g_vertex_handles`, `g_pixel_handles` (`shaders.cpp:66-67`) | front | |
| `g_vertex_states` (`HostTable<VertexShaderState>`, `shaders.cpp:70`) | front | Jobs carry a `const VertexShaderState*`. `DeleteVertexShader` retires the record to a list that is freed after the next Swap's drain. |
| `g_gpu_vertex_program_failures` (`shaders.cpp:73`) | front | The reason moves into `VertexShaderState`, so the back needs no map. |
| `thread_local IndexedVertices compact` (`draw_recorder.cpp:300`) | back | A member of the back's context, which is also one emutls site fewer. |
| `VertexWorkers` | back | `run()` is called only from the recording thread (AGENTS). |
| `g_services`, the default-state tables `g_tables` | set before the guest starts | Read-only afterwards. |
| `g_device_created` | front | Set at CreateDevice, before any job. |

**What the back may touch.** The back reads guest memory only through views the front gives it, calls no kernel
service, and takes no lock another thread takes.

- **Views.** Every byte a job reads arrives as a view: a host pointer and a size that the front made at the call. A
  view is one of three kinds:
  - *staged*: a copy in the staging ring (D4.2), in `thread` and `deferred` mode;
  - *lazy*: guest memory, under the lazy policy in `thread` and `deferred` mode, read under D4.3's fences and D4.4's
    invariant;
  - *direct*: guest memory or the shadows, in `inline` mode only, where the job runs inside its own call.

  The back reads a lazy or direct view through `lazy_read`. In debug and test builds it asserts that a pending job
  registered a lazy view's range, and that a direct view belongs to the job running inside its call.
- **Logging.** The back never calls `warn_once` or `xkrnl::log`.
  - `warn_once` locks `warned_lock` on every call, not only on a message's first occurrence
    (`libs/xkrnl/src/kernel.cpp:166-173`). The back would reach it on every skipped draw, such as the range skips the
    title has (`libs/xd3d8/src/draw_recorder.cpp:42-44`), and on every draw with an approximated filter
    (`draw_state.cpp:196`).
  - The host's log takes its mutex for every line, and flushes warnings to the file under it
    (`host_common/log.cpp:62-69`).
  - Instead, the back keeps its own once-set of (function, value) pairs. It is a fixed table reserved at boot that only
    the back touches, so a repeat costs one lookup and no lock.
  - A first occurrence goes into a fixed message ring (single producer, single consumer), also reserved at boot. The
    front empties it after each drain and passes each message to `warn_once` or `xkrnl::log` on its own thread, so the
    kernel's set still removes duplicates across the front and the back.
  - A full ring or once-set drops the message, and the drop is counted (D10).
  - In `inline` mode the back runs on the front's thread, and its log function forwards directly, as today.
  - The previous revision accepted logging's locks as "taken only on a message's first occurrence". That premise was
    false.

This is enforced at compile time. The back is its own CMake target, `xd3d8_back`, whose include path holds neither
xmem's headers, nor xkrnl's, nor the shadows', so it can neither name a guest address nor log through the kernel. It
works on views and on captured values in its own structures, never on guest-layout records. A CMake test checks the
include path.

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

**D4.2 Captures and the staging ring.** In `thread` and `deferred` mode the front writes what it captures into a
staging ring in cached memory.

- **Size.** The ring holds the back's backlog, not a whole tick.
  - Under eager every vertex run is captured: about 1.17 MiB a frame in gameplay and 5.17 MiB in heavy [facts §5].
    A ring sized from a tick's peak with a margin of 1.5, as the previous revision had it, would be about 1.8-7.8 MiB.
    That is beyond the L2 cache it claimed to stay in, and for heavy beyond the 7.2 MB the 40 MiB heap keeps free
    after D5a (`specs/2026-10-17-m17-native-gxm-renderer-design.md:432-434`).
  - The ring's size is fixed at boot. It is whichever of 256 KiB, 512 KiB, 1 MiB and 2 MiB has the lowest
    c_capture + c_read in S15, and it enters the heap ledger (D4.7).
  - On desktops, where memory is not the limit, it is sized from T0b's peak captured bytes a tick with a margin of
    1.5, so `deferred` mode reaches each fence with the tick's jobs still pending.
- **A full ring waits for room.** When a capture does not fit, the front waits until the back's progress frees the
  bytes it needs. That is a wait for the oldest jobs, not for everything. A full job ring waits the same way. Both
  waits are counted, with their time, and S14 measures them. In `deferred` mode the same event runs the back until the
  room exists, so deferred mode cannot hang on a full ring.
- **A capture larger than the whole ring** cannot wait for room, for example the levels of a large texture under
  eager. The front drains the back and runs that job as `inline` mode does, with direct views. That is exact, because
  no earlier job is pending. It is counted as staging oversize.

Captures never go into the uncached arena, because the back reads every captured byte at least once:

- NV2A compaction remaps and gathers indices (`draw_recorder.cpp:296-311`);
- XYZRHW conversion reads every UP vertex (`:321-331`);
- the CPU reads uncached memory at 7.59 ms/MiB [facts §5].

Reading the ring has a cost too. The front wrote it on another core, and a copy with PLD from bytes in no cache of the
copying core costs 4-6 ms/MiB (9-13 without), against 2.7 from a warm source [facts §5]. The previous revision priced
the back's reads at the warm 2.24 ms/MiB. G2a now counts the difference in W_back, and S15 measures the ring's own rate
(c_read).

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
- under eager only: vertex runs, and the levels of the textures a draw binds that the back may upload (below).

**Eager texture capture.** The back's TextureCache uploads a bound texture's levels in three cases, and skips the
upload in one (`TextureCache::bind`, `libs/xd3d8/src/texture_cache.cpp:114-135`):

- it uploads when the texture has no entry, when its header's Format changed in place, or when a Lock has marked it
  dirty;
- it uploads nothing while a render target aliases the texture's memory (`color_for`).

The entries and the render targets are back state, so the front cannot mirror that decision exactly. It keeps a
conservative superset instead. The front captures a bound texture's levels when:

- the header is new to the front, that is, never bound since its creation or its Release;
- its Format differs from the last one the front captured;
- a Lock has marked it since its last capture;
- its memory overlaps a surface the front has ever bound as a render target (`SetRenderTarget` is a front entry).
  Such a texture is captured at every bind, because the front cannot see when the alias ends.

Extra captures cost copies only, and run e counts them. Under eager the back has no guest-read door. So when the back
must upload levels its job does not carry, it binds magenta, as it does for a texture it cannot convert, and counts an
eager texture miss. That counter must be 0 (D0 rule 5). The deterministic identity runs (D4.9) would also show a miss
as a frame-list difference against base.

**Inline mode copies nothing.** In `inline` mode every capture is a direct view, read by the job that runs inside its
own call. So inline reads what today's code reads, when today's code reads it, VertexWorkers included: on the GLES2
renderer, CPU vertex programs read the draw's vertex bytes through the view. Inline builds each job record on the
stack and calls the back's handler. It uses neither ring, and its cost is today's work plus that record and one call.
`--d3d-capture` therefore applies only to `thread` and `deferred` (D10).

**D4.3 Fences.** A fence makes a thread wait until the back has finished every job that reads a given guest range, or
every job. Under the lazy policy every row below applies. Under eager, the back reads no guest memory, so only the last
two rows apply. In `inline` mode no job outlives its call, so no fence ever waits.

| Fence | Range | Raised by |
|---|---|---|
| Lock entries: `D3DVertexBuffer_Lock` (`resources.cpp:326`) and the three texture or surface Locks | the resource's memory | the front |
| A front part that writes guest memory, such as `CopyRects` (`targets.cpp:74`) | its destination | the front |
| `NtProtectVirtualMemory` to a writable protection | the range, which stays write-open until a protect back to read-only (D4.4) | any thread |
| Kernel paths that free, decommit or re-protect guest pages. These are `xkrnl::free_virtual_memory`, which `NtFreeVirtualMemory` reaches and the decompiled heap also reaches directly through `game::kernel` (`game/hybrid/src/kernel_services.cpp:21-22`, `host_native/runtime/game_services.cpp:22-23`); the protect implementation; and `MmFreeContiguousMemory`, which xd3d8's own Release path also calls (`surfaces.cpp:71`). | the range | any thread |
| Kernel paths that write file data into guest memory: `NtReadFile`'s buffer (`libs/xkrnl/src/io_file.cpp:276-302`), which CRI's ADX server calls [facts §3] | the buffer | any thread |
| `D3DDevice_Swap`, `Reset`, a capture larger than the whole staging ring | everything | the front |
| A full job ring or staging ring | room: the oldest jobs (D4.2) | the front |

**Kernel hooks.** xkrnl gains a guest-range hook that the host registers, because xkrnl must not depend on xd3d8. It is
called at service entry, before any kernel lock is taken.

The hook has two users: the lazy fences, and D4a's dedupe invalidation. It is installed whenever the lazy policy or
dedupe is on. T2a builds it for dedupe, before D4 exists, and T2 adds the fences. Under eager with dedupe on, it
invalidates dedupe entries and raises no fence.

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
   - It runs on the six routes (D0 rule 4), the intro and a load.
   - T2a runs the same report over D4a's reused runs first (D4a).
   - A report with any such write blocks lazy until either the writer is fenced through a call the host sees (a new
     D4.3 row, with Ghidra evidence), or its resource class goes eager.
5. **`--d3d-recorder-check`**, normal mode, on the device.
   - The front hashes each lazy range at the call, and the back hashes it again when it reads it.
   - A mismatch is counted and logged with the range's resource.
   - D0 rule 5 requires 0 mismatches, and a mismatch is handled as in item 4.

**D4.5 Modes.** `--d3d-recorder` and `--d3d-capture` choose the mode and the policy.

| Mode | What it does |
|---|---|
| `inline` | Each job runs at the call, on the calling thread, with direct views and no copies (D4.2). The desktops' default. |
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
- **Timeouts.** Every sleep is timed (1 ms) and rechecks its condition when it wakes.
  - A timeout whose recheck finds the condition true is not by itself a lost wake. The waker may have seen the
    sleeper's flag and be about to post: the front publishes the head, fences, reads `back_sleeping` set, and the
    back's 1 ms runs out before the post. With frequent idle sleeps that race recurs, so such wakes are counted only as
    timeout wakes, which are reported and not held to zero.
  - A lost wake is a skipped post. Each waker records the last value it published after which it read the sleeper's
    flag clear, and so did not post. The front records the sequence number of such a push. The back records its
    progress after such a check: one record for the front, and one for the foreign waiters with the slots its check
    saw registered.
  - A sleeper that wakes by timeout reads that record before it clears its own flag. It counts a lost wake only when
    the record satisfies its condition: a job past the head the back read before it slept, or progress at or past the
    job the waiter needs.
  - Why that counts only real failures: the sleeper's re-read missed the publication, so by the Dekker order the
    waker's read of the flag came after the sleeper set it, and the flag stays set until the sleeper reads the record.
    A skipped post with a satisfying value is then possible only if the fences are wrong. A post that was made and is
    late is a timeout wake.
  - D0 rule 5 requires 0 lost wakes.
- **No spinning without the layout.** With `--thread-layout default`, neither side spins. The Vita does not time-slice
  equal priorities [facts §7].

**Priority boost.** The recorder's base priority is the lowest (D5). While any thread waits on the recorder (a fence,
the drain, a full ring), it runs at 128, the top of the common queue. The level is set with
`sceKernelChangeThreadPriority` by UID: a running thread's priority can be changed, and only its affinity cannot
[facts §7].

- **One count decides the level.** Each waiter increments an atomic waiter count before it first waits, and decrements
  it when its wait ends. The waiter whose increment found 0 raises the recorder to 128. The one whose decrement left 0
  restores 191.
- **Overlapping waiters.** The front and a foreign fence can wait at once, and their raise and restore can reach the
  kernel out of order: the first to finish would otherwise drop the recorder to 191 while the other still waits. So
  after each priority call the caller re-reads the count, and calls again while the level the count asks for differs
  from the one it set.
- **Why that needs no lock.** Take the last priority call to take effect. Its caller re-read the count after the call
  returned, and stopped only because the level it set matched that count. A later move of the count to or from 0
  would be followed by its own waiter's call, which would take effect later still. So the level the recorder is left
  at always matches the final count.
- Boosts and boosted time are counted.

**Locks.** The back takes no lock that another thread takes. So a thread can wait on the back only for its progress,
which the boost covers. A lock wait would not be boosted.

- **Logging** goes through the back's once-set and message ring (D4.1). The back never reaches `warned_lock` or the
  host log's mutex.
- **Memory.** `VertexDrawData`, clip vertices and upload staging come from pools reserved at boot; D4a's
  allocation-free `VertexDrawData` is the first of them. Every container the back owns (the TextureCache and
  RenderTargets maps, the StateBlock copy, the DrawStateCache) allocates from a back-private block reserved at boot,
  through an allocator only the back uses (`std::pmr::unsynchronized_pool_resource`).
- **newlib's heap.** An allocation that falls back to newlib's heap would take a lock every thread shares, so it is
  counted from the first frame. After frame 600 the count must be 0 (D0 rule 5). A recording that outgrows its
  reservation (`rhi::FrameReservation`) grows on the back's thread, as today, and counts as such an allocation too.
- **The FrameQueue lock** stays with the front, which pushes after the drain.

**Tests.**

- A stress doctest of random push, fence, foreign-fence and drain interleavings, run on x86 (where the store buffer
  lets a store pass a later load), on AArch64 hosts where present, and compiled for ARMv7.
- The test sets the timeout to 2 s, and fails if any wait reaches it or any lost wake is counted.
- A planted waker that reads the sleeper's flag as clear, as a missing fence would let it, must count a lost wake.
- The boost's count runs from several threads against a fake priority setter that delays and reorders its calls. The
  level left must match the final count in every interleaving.
- Under qemu-arm the ARMv7 build runs the same test. That checks its logic but not ARM's weaker ordering, because qemu
  on an x86 host orders memory more strongly. The device's lost-wake counter covers the rest.

**D4.7 Memory.**

- The recorder's memory goes into M17-D5a's heap ledger (the 40 MiB heap's margins) and is held through M17-D15.2's
  headroom check:
  - the job ring, sized from T0b's peak jobs a tick × 1.5, and the staging ring, at S15's size (D4.2, at most 2 MiB);
  - the back's log once-set and message ring;
  - the back-private block for the back's containers (D4.6), sized from T0b's peak × 1.5;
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
  - a full ring in `deferred` mode drains instead of hanging, and a full ring in `thread` mode waits only for room;
  - a capture larger than the whole ring runs inline after a drain, with identical frame lists;
  - eager texture marks: a texture rebuilt in place, a texture re-created after its Release, and a texture that
    aliases a render target are captured; a planted front that drops a mark must count an eager texture miss;
  - the back's messages reach `warn_once` through the front, once each;
  - D4.6's stress test, its planted lost wake and the boost test;
  - the include test of `xd3d8_back`.
- **Game.** Run the six routes (D0 rule 4; fast_route213 whole, in chunks) under `--record-frames`, both plain and with
  `--skip-draw-every 2` and `--skip-draw-every 3`.
  - The frame lists and hash logs must be byte-identical across `inline`, `thread` and `deferred`, under both
    policies, and to base.
  - `integration_native` also runs in `thread`.
- **Normal mode.** The check (D4.4 item 5) and D10's counters.

### M18-D4a: remove recording work before moving it (Task T2a)

The frame-prep review concluded "prefer levers that remove work rather than move it" (L1167). Each candidate below is
built only when run e predicts at least E in a goal window, and kept only by pass rule 3.

1. **Within-frame run dedupe.**
   - **Only raw runs.** Dedupe applies only to runs whose arena bytes are the guest bytes of [lo, hi] × stride,
     verbatim: the fixed-function append (`libs/xd3d8/src/draw_recorder.cpp:334`) and the uncompacted GPU-program
     append (`libs/xd3d8/src/vertex_program.cpp:262`).
     - For those runs, and only for them, the key (stream Data, lo, hi, stride) determines the appended bytes.
       Nothing rewrites them later: `scale_target_coordinates` rewrites only pre-transformed runs, and scales an NV2A
       draw's uniforms instead (`draw_recorder.cpp:205-224`).
     - Every other run depends on more than the key: an NV2A gather on the index set (`vertex_program.cpp:259-260`),
       an XYZRHW conversion on the target size, the depth scale and the stages' coordinate sets
       (`draw_recorder.cpp:321-331`), and a CPU vertex program on its constants.
     - `--dedupe-check` compares guest bytes only, so it could not catch a wrong reuse of those runs. They are never
       deduplicated.
   - **Reuse.** A raw run whose key equals that of one appended earlier in the same tick and recording reuses that
     run's arena range. It does not when an event has touched the range since the first append: a Lock of its
     resource, a protect, a free or decommit, or a file read into it (the Lock entries and D4.3's kernel hooks).
   - **Scope.** The table is reset at each Swap and at the tick check (D4.4 item 2), so a reuse never spans an update.
   - **Write-open ranges.** A run that overlaps a write-open range (D4.4 item 1) is neither entered nor reused. Between
     a protect to writable (the bracket `0x00159C90`) and the protect back to read-only (`0x00159D00`), the game can
     rewrite the range with no event at all [facts §1].
   - **Events from other threads.** A kernel hook runs on whichever thread calls the kernel (an ADX file read runs on
     CRI's server), but the table is the front's. A hook on another thread appends its range to a bounded
     multi-producer log, which the front applies before each lookup. A full log clears the table, and is counted.
   - **What it needs, built first.** Dedupe needs the kernel hooks, the write-open state and the tick check under every
     policy, eager included, and before D4 exists. So T2a builds all three (D4.3's hook, D4.4 items 1 and 2), and T2
     reuses them for the fences.
   - **Gate and check.** Dedupe rests on the same within-frame argument as lazy reads, so it carries the same tracer
     gate, run in T2a. The private tracer (D4.4 item 4) logs the reused runs' ranges, and reports every guest write into
     one between its first append and its reuse, by function and thread. A report with any such write blocks dedupe
     until the writer is fenced through a call the host sees, or its resource class is left out. Dedupe also has its
     own check: `--dedupe-check` (normal mode) compares a reused range's guest bytes with the earlier run's. Mismatches
     must be 0.
   - Run e counts unique against total raw run bytes. M16's census 328 counted shared ranges twice and measured no
     unique records [facts §6].
   - Frame lists change by design, because the arena holds fewer bytes. Probes and hash logs must not change.
   - Under D4, the front keeps the table (each key names the earlier run's job), and the back maps that job to its
     arena range. Under eager, a reused run is not captured again.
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
  `vita-elf-create`), so it is fixed when the program is linked. Its priority can be changed at run time.
- **SDL's main thread is the first thread that initializes SDL** (`SDL_InitMainThread`,
  `external/SDL/src/SDL.c:292-299`). jsrf-native does not use `SDL_main` (`host_native/main.cpp:40`), so any thread
  can be SDL's main thread.

**Layout** (`--thread-layout m18`):

| Thread | Vita priority | CPUs | Queue |
|---|---|---|---|
| game: the XBE entry thread | 96 at Xbox NORMAL, 80 at HIGH, 64 at TIME_CRITICAL (inside CRI's lock), 120 at LOW | one CPU, G: T3 chooses CPU0 or CPU1 from T0b's per-CPU foreign load, because CPU2 holds libgxm's display queue (M17-D14) | individual |
| render: created by `main` with this placement (below) | 96, set after SDL and audio start (160 before) | the other of CPU0 and CPU1 | individual |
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
- **The render thread.** On the Vita the render loop leaves the process main thread, because a thread's CPUs are fixed
  when it starts, and the main thread's when the program is linked.
  - `main` (`host_native/main.cpp:40`) parses the command line, as today. It then creates the render thread with
    `xplat_thread_create_placed`, the layout's render placement, and the 512 KiB stack the main thread has today
    (`kMainStackBytes`, `host_native/vita/budget.h:11`), and waits for it to end.
  - The render thread runs `boot` exactly as the main thread does today: SDL, the renderer, the game's start and the
    render loop. It is SDL's main thread, because it initializes SDL first. When it ends, `main` exits the process as
    today.
  - `--thread-layout m18` creates it at 160 on the CPU of the render row. It raises its own priority to 96 after the
    audio get-callback's first call (below), so SDL's audio thread is never created from a thread at 96.
  - `--thread-layout default` creates it at 160 with mask 0 (all CPUs). That is the main thread's placement today, so
    the default layout keeps today's placement for every thread.
  - Why not the link-time mask: `sceUserMainThreadCpuAffinityMask` would fix the render thread's CPU in the build.
    Then `--thread-layout default` could not keep today's all-CPU render thread, T3's comparison of the two layouts and
    its CPU0-against-CPU1 choice would need separate builds, and a main thread raised to 96 with mask "all" would be
    the unpinned individual-queue case that C8 warned about.
  - The process main thread keeps its link-time stack size until T3 measures its use. The render thread's stack
    enters the M15 memory budget.
  - Desktops keep the render loop on the main thread, because they place no thread.
- **SDL audio.** xplat registers a get-callback on the playback stream (`SDL_SetAudioStreamGetCallback`). It runs on
  SDL's audio thread. On its first call, it records the thread's UID for the census and sets the thread's own priority
  to the audio role's (159 on the Vita). So the thread lands where the table says, whatever its creator's priority. The
  same callback counts underruns.
- xkrnl's `host_priority` is keyed by role: the game thread, other guest threads, the DPC thread, the tick thread.
- Without `--thread-layout m18`, every thread keeps today's priority and CPUs (the render thread as above), and D4's
  spins are off.

**Thread log.** This is T3's device check, replacing the table above as a claim.

- At boot and in every census window, the host logs `thread <name>: priority <p>, cpus <mask>, queue <individual|common>`
  for every thread xplat created (the render thread among them), the process main thread and SDL's audio thread.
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

- T3 measures this layout against today's (rules 2 and 5), with the game on CPU0 and on CPU1, all in one build.
- T3 also checks on the device that the render thread's pad, touch and display work as the main thread's did.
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

- deterministic runs of fast_route213, attract and `dogenzaka_stage.txt` (which includes the garage tutorial, its
  free roam and Dogenzaka Hill), for the translation;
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
  - **T5.1, built.** The T6 profile (`notes/2026-10-18-m18-t6-profile.md` §3) put row crossings past G3 in every
    window: 30,163 a tick in heavy and 32,544 in the stage at 0.36-0.42 µs, 11.9 and 11.7 ms, plus a `sceClibMemcpy`
    of the argument bytes each. Every override-list row's slot now runs its compile-time bridge,
    `native::run_typed_game_row<F, C>` (`host_native/runtime/typed_game_row.h`), which `make_game_override<F, C>`
    (`game_overrides.h`) pairs with the row's adapter and call shape from the one function and convention of the
    `JSRF_ROW` expansion in `game_overrides.cpp`: the M14-D10 residue as one block of fixed-size moves from the base
    read once (in integer arithmetic, as `xmem::host`), the arguments read with xkrnl's layout and conversions, the
    function called directly, and `run_game_row` itself when a write observer is installed. `run_adapter` stores its
    save area word by word. Every source that instantiates a bridge compiles with the vectorizers off
    (`JSRF_BRIDGE_OPTIONS`, `attachment_install.cpp` included, whose Vita object is the same with or without them),
    and the bridge body is always inlined, so no source's out-of-line copy stands in for another's: GCC 15.2 at -O3
    moved a bridge's argument pair through a NEON register and back to a core register, and built `run_adapter`'s
    save area with `vtbl` and lane stores.
  - **Measured on the PC** (`tools/bridge_bench`: a crossing's cost over the function called directly, the mean of
    eleven hot rows, on one pinned core of a Ryzen 9 7950X loaded by other work, load average 23-64):

    | Compiler, -O3 | Generic bridge | Compile-time bridge | Ratio | XDK crossing (`run_adapter`) |
    |---|---:|---:|---:|---:|
    | GCC 13.3, against main's generic bridge (first runs) | 21.3-21.7 ns | 6.7-7.0 ns | 0.31-0.33 | 25.6-27.2 ns on main, 12.7-14.3 ns here |
    | GCC 13.3, against this branch's generic bridge (review rerun) | 17.8 ns | 7.6 ns | 0.43 | 14.3 ns |
    | Clang 18, against this branch's generic bridge | 11.7-13.7 ns | 5.4-6.5 ns | 0.46-0.47 | 10.1 ns |

    - "This branch's generic bridge" is `run_game_row` with the word-by-word save area, already cheaper than main's;
      the saving per crossing over main is the first row's, 11-22 ns by row.
    - On the Vita's compiler the `max_float` bridge is 64 instructions in all, 54 on the path with no observer
      (the call of `max_float` included), with no vector instruction and no library call.
    - Text: `game_overrides.o` grows from 40,054 to 109,130 bytes (+69 KB for 318 bridges). Each of the 2,048
      override records gains one pointer: +8 KB of bss on the Vita and other 32-bit targets, +16 KB on x64 (a record
      grows from 32 to 40 bytes there).
  - **Expected on the device (estimate, not measured):** a row crossing at 0.33-0.50 of its T6 price saves 0.20-0.28
    µs, and an XDK crossing about half of `run_adapter`'s time: heavy 6.6-8.6 ms a tick (of 93.8), Dogenzaka stage
    6.1-8.1 ms (of 64.0), garage talk 1.1-1.5 ms (of 20.8), free roam 1.5-1.9 ms (of 25.4), before the removed
    `sceClibMemcpy` calls, which the T6 profile counts in the shared code. The PC ratio comes from a benchmark that
    calls one row at a time, so the generic bridge's shared indirect call is perfectly predicted there; on the A9 the
    old costs also came from NEON lane stores and the cross-module `sceClibMemcpy`, and the 318 distinct bridges (about
    217 bytes each) replace one shared hot `run_game_row`, whose i-cache and branch-target cost is not estimated. The
    device run decides it (pass rule 3).
  - **T5.1 and T6's estimates overlap.** T6's port table (`notes/2026-10-18-m18-t6-profile.md` §7) prices every
    removed crossing at the pre-T5.1 0.396, 0.360 and 0.419 µs, and lets a native port remove half its crossings' cost
    "by typed bridges". After T5.1 every slot already runs a typed bridge, so the two estimates count the same
    crossings and must not be added. Re-priced with T6's own maps (a crossing at k = 0.50 or 0.33 of T6's price; a
    decompile removes its crossings at that price and adds one a call of its entry; a native port removes none of
    their cost; recomp helpers and half the translated time as before), "removed", ms a tick, T6 / k = 0.50 / k = 0.33:

    | Port | Form | Heavy | Stage | Talk | Free roam |
    |---|---|---:|---:|---:|---:|
    | T6.1 collision-tree transform | decompile | 5.01 / 2.81 / 2.07 | 4.64 / 2.60 / 1.90 | 0.06 / 0.04 / 0.03 | 0.01 / 0.01 / 0.01 |
    | T6.2 billboard group | native | 1.17 / 0.71 / 0.71 | 1.79 / 1.05 / 1.05 | 0.00 / 0.00 / 0.00 | 0.00 / 0.00 / 0.00 |
    | T6.3 colour packers and 0x00150D90 | decompile | 1.53 / 1.01 / 0.84 | 0.47 / 0.29 / 0.23 | 0.12 / 0.08 / 0.07 | 0.24 / 0.15 / 0.12 |
    | T6.4 gamma ramp 0x00151DD0 | decompile | 0.75 / 0.44 / 0.34 | 0.67 / 0.40 / 0.30 | 0.79 / 0.47 / 0.36 | 0.79 / 0.47 / 0.36 |
    | T6.5 task-tree traversals | native | 0.50 / 0.37 / 0.37 | 2.35 / 1.60 / 1.60 | 0.15 / 0.11 / 0.11 | 0.19 / 0.14 / 0.14 |
    | T6.6 keyframe update | native | 0.27 / 0.20 / 0.20 | 0.30 / 0.22 / 0.22 | 0.00 / 0.00 / 0.00 | 0.00 / 0.00 / 0.00 |
    | T6.7 mesh draw glue | native | 0.42 / 0.42 / 0.42 | 0.14 / 0.14 / 0.14 | 0.05 / 0.05 / 0.05 | 0.06 / 0.06 / 0.06 |
    | Sum | | 9.65 / 5.97 / 4.95 | 10.37 / 6.30 / 5.45 | 1.18 / 0.75 / 0.62 | 1.29 / 0.83 / 0.69 |

    - The overlap was 3.7-4.7 ms in heavy and 4.1-4.9 ms in the stage. T5.1 and the re-priced T6 together are
      12.6-13.6 ms in heavy, 12.4-13.6 in the stage, 1.9-2.1 in talk and 2.3-2.6 in free roam (each k with its own
      T5.1 figure: k = 0.50 with the low one), still estimates.
    - Re-priced, T6.1 still leads in heavy and the stage (2.1-2.8 and 1.9-2.6 ms); next come T6.5 and T6.2 in the
      stage and T6.3 in heavy, and T6.4 is still the one port that counts in talk and free roam. Ports are ranked on
      these figures, not T6's.
    - Profiling after T5.1: every slot's crossing is a `run_typed_game_row<F, C>` sample (the body is inlined into
      it). T6's scratch classifier (`vita_map.py`) put such samples in "typed crossing (native paths)" and priced a
      crossing from "crossing" alone, so a before/after comparison by bucket must count `run_typed_game_row` and the
      remaining `run_game_row` samples as one crossing bucket.
  - **Exactness.** Which builds ran what (the six routes of pass rule 4, each against the hybrid host's
    `--recompiled all` run of the same route from the same warm snapshot, frame for frame):

    | Build | The bridges' optimization | Unit tests | Routes |
    |---|---|---|---|
    | Windows win-x64-debug (MSVC 14.51) | none (`native_runtime` at /Od /Ob0) | 2,289 of 2,289 | all six identical |
    | Windows win-x86-debug (MSVC 14.51) | none | 2,429 of 2,429 | the hybrid host's reference runs |
    | Linux GCC 13.3, Release | -O3 -DNDEBUG: the bridges, runtime, game core and translation | 2,232 of 2,232 | all six identical |
    | Linux Clang 18, Release | -O3 -DNDEBUG, as GCC | 2,232 of 2,232 | all six identical |
    | PS Vita stage B (GCC 15.2), Release | the runtime at -O3, the translation at -Os | not run (built warning-free) | not run: the null-renderer hash compare on the devkit is the integrator's |

    - "All six identical": `fast_route213.txt` (3,597 frames), `new_game.txt` (3,597), attract (`none.txt`, 5,995),
      `garage_free_roam.txt` (9,591), `dogenzaka_stage.txt` (25,475) and `save_game.txt` (5,995), every frame line of
      jsrf-native's hash log the same as the hybrid host's, for the save route against a hybrid run made the same hour
      (see the open item below).
    - The Vita ELF: 318 `run_typed_game_row` and 12 `run_unobserved_typed_game_row` instances, no
      `Direct<F, C>::run` left out of line, and no NEON instruction in any of the 2,380 bridge functions (those, the
      2,048 generic `bridge<I>`, `run_adapter`, `run_game_row`); the one `memcpy` is in `run_game_row`'s
      variable-size argument copy, which only an observer reaches now.
    - `tests/native/test_typed_game_row.cpp` compares the bridges for every parameter and result kind at four
      alignments; its observed half checks only the dispatch to `run_game_row` (no jsrf-native code installs an
      observer). `test_guest_calls.cpp` checks that `make_game_override` takes the adapter, shape and bridge from one
      function and convention, and runs a row from its slot through its bridge.
    - `integration_native` (new game with no row and with every row, garage free roam, the Dogenzaka stage) passes on
      the final debug builds (1,647 s).
    - Not run: `integration_recomp` and `integration_diff`; no translated code, decompiled code or hybrid-host file
      changed (jsrf.exe does not link `native_runtime`).
    - The Linux GCC Release build was made with `-Wno-error=` for GCC 13.3's -O3 object-size diagnostics: it reports
      four false `-Wstringop-overflow`, `-Wstringop-overread` and `-Warray-bounds` warnings inside libstdc++'s
      `std::copy` and `std::equal`, in `apps/gxm_smoke/raster_offset_checks.cpp`, `camera_plane_checks.cpp` and
      `tests/rhi/test_gxm_key_table.cpp`, none of which T5.1 touches; nothing else warns, and Clang 18 Release warns
      nowhere. The repository's presets build Debug on Linux, where none of them appears.
  - **Open, its own task (not T5.1): the save route depends on when it runs.** The same jsrf.exe and jsrf-native
    builds (main's jsrf-native among them), from copies of the same warm snapshot, give one hash log for
    `save_game.txt` when run between 02:07 and 02:13 on 2026-10-19 and another from 03:37 on: the two first differ at
    frame 4700 (tick 4966), in `game_object` and the heap, on both hosts alike. Within each period the runs agree
    (three hybrid runs from 03:42 to 03:52 are identical). Some host state other than the input reaches guest memory
    in the save screens, which spec M4b-D4 forbids: file times, volume sizes and the system time are already fixed in
    deterministic mode (`io_file.cpp` `file_time`, `io_namespace.cpp`, `ke_time.cpp`), so it is something else.
    - In the earlier period jsrf-native also differed from the hybrid host at frame 5033 (tick 5299), as the save
      opens `U:\99271B32E8BB\SaveMeta.xbx` (NtCreateFile, 0xC000003A): heap dwords 0x05CABF84 and 0x05CABF88 held
      0x0408F690 and 0x040DFDE8 on the hybrid host and 0 on jsrf-native, a pair that reads like the ESI and EBP of the
      hybrid stack switch's save area. In the later period the two hosts agree on all 5,995 frames (below), so that
      residue difference follows the same unknown input and is chased with it.
    - The task: find the input (dump both periods' frame 4700 with `--dump-frame`, or a run with its host time
      shifted), fix it at its source, then recheck the 5033 residue and add `save_game.txt` to `integration_native`,
      which does not run it today. Until then the save route is compared only between the two hosts' runs made back to
      back, as here.
  - **Merging with the recorder (D4).** The two branches share AGENTS.md, README.md, this spec,
    `host_native/CMakeLists.txt` and `host_native/boot.cpp`, in different hunks; the recorder touches neither the
    stack switch, `xkrnl/adapter.h`, `overrides.*` nor `typed_game_row.h`. After the merge, `integration_native` runs
    once more on the combined tree, since the recorder changes when XDK calls run in thread mode.
- **Barriers.** A per-function `dmb` count over the Vita ELF [facts §8]. A barrier on a per-call path is removed only
  with a written argument that the ordering stays the same.
- **The x87 operand helpers** (Task T5.2). `x87_f32`, `x87_f64` and the FST/FSTP m32/m64 stores were only `inline`,
  and at `-Os` the Vita's translation called them out of line from 20,680 sites (14,046, 1,083, 5,106 and 445 calls in
  `libgame_recomp.a`); the stores also wrote through the tracked `store_f32`, bypassing `DirectMemory` (M16-D9). T6's
  profile put `x87_store_f32` and `x87_f32` at 1.66 and 1.14 ms of the heavy window's tick. Each helper is now
  integer compares of the operand's magnitude, forced inline, and the whole rule outlined (and `cold`) for the rare
  operands it changes: a denormal (DE), a signalling NaN (quieted) and a store below the format's smallest normal (UE).
  The common test is the `if` arm, marked likely, because GCC at `-Os` lays that arm on the straight path whatever the
  hint. The translation writes `mem.store_f32(a, x87_fst_f32(c, v))` (format 6). Results and flags are the previous
  rule's on every operand (`tests/game/test_recomp_fixtures.cpp`; offline, every float pattern and the double exponent
  edges), but for one correction the branch's review found: the rule tested FST m32's tininess before rounding, and
  the x87 tests it after (M13-D5, amended), so a magnitude in [2^-126 - 2^-151, 2^-126) no longer sets UE. The
  correction is in the outlined rule only, so the inlined test is unchanged; `tests/game_hybrid/test_x87_store_hardware.cpp`
  compares the rules with the PC's x87, and offline 100 million operands matched it (FSTP m64's UE on a denormal copy
  stays M13-D5's documented deviation).
  The cost is text: the Vita's `libgame_recomp.a` grows from 5.36 to 6.14 MB (+14.6%; the ELF's text +7.5%), the
  inline tests and each site's call to the rule, laid out after the function's return; the device A-B decides
  whether the item is kept (pass rule 3).
- **Indirect-call dispatch (Task T5.3), built.** `game::recomp::call_indirect` took 2.38 ms of heavy's tick, 1.63 of
  the stage's, 0.49 of garage talk's and 0.64 of free roam's (the T6 profile: 10,942, 8,845, 2,198 and 2,646 calls a
  tick at 0.217, 0.184, 0.225 and 0.241 µs; 96 cycles at 444 MHz in heavy): past G3 in heavy and the stage.
  - **Sites and targets.** The translation has 5,285 indirect calls (CALL through a register or memory; 3,484 of them
    through `[ecx + n]` or `[edx + n]`, the vtable shape) and 678 indirect jumps (469 table jumps' rows the translation
    did not see, 209 jumps through a register or memory). The T6 counting build (b4a5cbab) counted every call by
    target and return address; its counts hold for this base, since the first wave changed no indirect call site
    (none of its decompiled functions holds one, and T5.1 and T5.2 change no CALL).

    | Window | Sites seen | Targets | Calls at one-target sites | At sites of 9+ targets | Each site's commonest target |
    |---|---:|---:|---:|---:|---:|
    | heavy | 509 | 300 | 86.0% | 8.0% | 91.6% |
    | Dogenzaka stage | 614 | 379 | 62.9% | 34.2% | 83.5% |
    | garage talk | 313 | 222 | 83.7% | 7.3% | 92.0% |
    | garage free roam | 490 | 282 | 84.0% | 7.1% | 92.1% |

    The stage's many-target calls are the task-tree walks (return addresses 0x0001108A, 0x00011D6A, 0x0001118E,
    0x000110FC: up to 54 targets each, the commonest 54-65% of a site's calls).
  - **A table, not a per-site cache or devirtualization.** A one-entry cache per site would miss on most of the stage's
    task-tree calls, and every thread that calls through the site writes it, so it must be one atomic word (a pointer
    to the entry, then two dependent loads); M16's per-CPU cache trial (`notes/2026-10-13-m16-indirect-dispatch-cache.md`)
    regressed on streaming targets. Devirtualizing a site needs its target set, which the translator cannot prove for a
    vtable call (`tables.py` bounds table rows, not what an object's vtable holds). A whole table built once has no
    writes after `set_dispatch`, nothing to fill or invalidate, and serves a site of many targets as well as one of one.
  - **The indirect-call table** (`game/recomp/runtime.h`, `game/src/recomp/runtime.cpp`). `set_dispatch` builds it next
    to the page index: 2^15 buckets over every dispatch entry, each address's home the top 15 bits of the address times
    0x9E3779B9 (Knuth's multiplicative hash), linear probing, entries placed in address order; a table of more entries
    than half the buckets stops. A bucket holds the entry's address and a pointer to its slot (to its function when it
    has none), never a `Function`: every call reads the slot when it runs, so an override installed after the table was
    built (an XDK replacement, a decompiled row, a native hot path; `set_override` at any time) is what runs, with
    nothing to invalidate. Each translated indirect call and jump checks its target's home bucket inline
    (`call_indirect_at_site`, forced inline) and calls the slot's function from the site, so each site is its own
    indirect branch for the Cortex-A9 to predict (the reason for the inline site; what it is worth is not measured,
    below). A target outside its home bucket, or in no entry (a kernel import, a
    host routine), goes through `call_indirect`, which searches the rest of the table and then calls `call_external`.
    `find_function` uses the table; `set_override` and `original_ret_bytes` keep the page index. The table is static:
    256 KiB of bss on 32-bit targets, 512 KiB on 64-bit ones. Of the game's 8,979 entries 88.8% lie in their home
    bucket (the longest search is 9 buckets); of the windows' calls (the counts above), 88.3% in heavy, 93.1% in the
    stage, 86.0% in talk and 85.9% in free roam find their target there.
  - **Exactness.** Every call runs what it ran before: the slot of the entry the dispatch table holds for the target,
    else `call_external`. `JSRF_RC_CALL_INDIRECT` now reads its operand before it pushes the return address, as CALL
    does; format 6 pushed first, so a call through the dword below ESP called its own return address (fixture
    `call_below_stack`). No game site reads its operand from the four bytes below ESP, so the game's translated shards
    are byte-identical to format 6's and only `recomp_generated.h` changes: `TRANSLATION_FORMAT` 7. The hybrid host's
    macros are unchanged (`call_guest`, a real x86 call), so `--recompiled all` and `--ab recompiled` run there as
    before; a tracked native build (`JSRF_RECOMP_TRACK_WRITES`) uses the native macros, as the fixtures' tracked test
    build does.
  - **Measured on the PC** (`tools/dispatch_bench` over the real table: MSVC 14.51 /O2, x64, one pinned core of the
    Ryzen 9 7950X with other work on the machine; three rounds each):

    | ns a call | Page index and one shared call (before) | Indirect-call table at the site | Ratio |
    |---|---:|---:|---:|
    | Lookup alone | 12.4-12.8 | 2.7-3.4 | 3.7-4.7 |
    | Random function starts | 16.2-17.5 | 2.7-2.8 | 5.7-6.2 |
    | One target, repeated | 6.1-6.9 | 1.8 | 3.3-3.8 |
    | Heavy's targets, drawn by their counts | 11.6-12.4 | 2.1-2.7 | 4.6-6.0 |
    | The stage's | 12.8-13.3 | 2.2-2.3 | 5.5-6.0 |
    | Talk's | 11.2-11.6 | 2.1-2.6 | 4.5-5.3 |
    | Free roam's | 11.4-12.1 | 2.2-2.4 | 4.8-5.6 |

    Under WSL on the same machine (the portable check's builds, RelWithDebInfo `-O2`, pinned with `taskset`): GCC
    13.3, heavy's mix 15.7-16.6 ns before and 4.0-4.2 after (3.7-4.1), the stage's 16.5-18.0 and 3.6-3.8 (4.5-4.8),
    one target 5.3-6.2 and 2.3-3.0 (2.0-2.6); Clang 18.1, heavy's 15.0-15.3 and 3.8 (3.9-4.0), the stage's 16.1-17.0
    and 2.8-3.0 (5.4-6.0), one target 4.4-5.7 and 2.4-3.2 (1.5-2.2).
    Per tick that is about 0.10 ms in heavy (10,942 calls at about 9.6 ns saved) and 0.10 ms in the stage (8,845 at
    10.8), estimates from the per-call costs: the PC's whole tick is too noisy on this shared machine to show 1%.
    What the bench measures is the lookup and one call: both of its timed paths are a single call site in one loop.
    It cannot show the per-site branch prediction the inline site is for (each of 5,285 sites predicted from its own
    last target, rather than one shared branch from whichever site called last), nor the cost of spreading the calls
    over that many branches in the Cortex-A9's branch target buffer, and a Zen 4 predictor says little about the
    A9's in any case. Neither is measured; only the device can.
  - **On the Vita** (stage B, GCC 15.2; `f_000C3A60`'s call of its children's +0x30 method): a site's hit is 13
    instructions with four loads (the literal 0x9E3779B9, MUL, LSR, the bucket's address, compare, its slot pointer,
    compare, the slot's function, BLX), against `bl call_indirect` and a hit there of about 46 instructions with eleven
    loads over five or six cache lines (the index's count and bounds, the shift, the page's two first entries, a scan of
    the page's entries, which GCC 15.2 at -O3 vectorizes with NEON when a page holds more than eight, the slot, its
    function, and one shared `bx`), four or five of them dependent; the new hit's dependent chain is the bucket, the
    slot and its function.
    `libgame_recomp.a`'s text grows from 6,135,222 to 6,390,050 bytes (+4.2%: 43 bytes a site), the ELF's text from
    11,351,588 to 11,606,040 (+2.2%), its bss by the table's 256 KiB. Warning-free.
  - **Expected on the device (an upper bound from instruction and load counts, not a prediction):** if a call cost
    0.3-0.5 of its T6 price, it would save 50-70% of `call_indirect`'s time: heavy 1.2-1.7 ms a tick (of 93.8), the
    stage 0.8-1.1 (of 64.0), garage talk 0.25-0.34 (of 20.8), free roam 0.32-0.45 (of 25.4). Four things argue for
    caution:
    1. M16 already cut this function's cost on the device without a game gain. Its CPU-keyed dispatch cache
       (`notes/2026-10-13-m16-indirect-dispatch-cache.md`, run CPU121) took `call_indirect` from 2.475% of the device's
       CPU samples to 1.149%, and the logged frame rate stayed where it was: 5.63 fps against CPU119's 5.61. Those were
       unpaired windows with different draw counts, so they neither show nor exclude a gain, but they show that a
       smaller `call_indirect` line is not a faster tick.
    2. The per-site prediction the inline site is for is not measured (above), and neither is the branch target
       buffer's pressure from 5,285 sites.
    3. The 254 KB of extra text (43 bytes a site; 469 of the sites are table-jump defaults that essentially never
       run, and each site loads 0x9E3779B9 from a literal pool, `m18-dispatch.out/vita/f_000C3A60.dis.txt`) costs the
       instruction cache an amount not estimated.
    4. Once the hit is inlined, its time is charged to the translated callers: a later profile's `call_indirect` line
       falls whether or not the tick gets faster.
    So the device decision rests only on the whole-tick A-B (pass rule 3): the stage's game-thread ms a tick, with
    heavy beside it, against 77060b1a's SELF, never on the profile's `call_indirect` line. Talk and free roam are at
    or below G3 and are reported only. If the A-B shows the text costs more than the lookups save, the first
    remedies are an out-of-line call for the table-jump defaults (a new macro, `TRANSLATION_FORMAT` 8), a multiplier
    the compiler builds with MOVW/MOVT instead of a literal, and a 2^14-bucket table (55% full, 128 KiB of bss).
  - **T6's native ports** call through guest pointers with `call_indirect_at_site` (T6.2's methods, T6.5's task
    methods): the same inline check and a call site of their own, the target read before the return address is pushed.
  - **Verification** (77060b1a + T5.3):

    | Check | Result |
    |---|---|
    | Unit tests, win-x86-debug (MSVC 14.51) | 2,486 of 2,486 with the XBE (an earlier run on the loaded machine failed `xplat virtual memory: concurrent reservations below 2 GB`, a race for address space, which passes alone and on both reruns); `jsrf_recomp_direct_tests` 65 of 65 |
    | Unit tests, win-x64-debug | 2,340 of 2,340 (an earlier run on the loaded machine failed the vblank source's timing test, 22 callbacks in half a second against at least 25, which passes alone and on the rerun); `jsrf_recomp_direct_tests` 65 of 65 |
    | Translator tests (`tools/recomp/test_recomp.py`) | 56 of 56 |
    | Linux GCC 13.3 and Clang 18.1 (Debug, the win-x64-debug translation) | 2,283 of 2,283 each (Clang's first run failed `wait_for_next_field`'s timing on the loaded machine, 294 µs against 217; it passes on the rerun) |
    | Warnings | none: both presets, both Linux builds, the portable check, the armv7-qemu step, the Vita build |
    | `integration_native` | passed (3,444 s on the loaded machine): new_game with no decompiled function and with every one, garage_free_roam (86.7 draws a frame in t3600-4400) and dogenzaka_stage (216.9 in t24300-25300), jsrf-native equal to the hybrid host's `--recompiled all` run on every frame |
    | fast_route213 (120 virtual s) | jsrf-native (Windows, Linux GCC, Linux Clang) equal to the hybrid host's `--recompiled all` run on all 7,193 frames, and both equal to the first wave's hybrid run |
    | dogenzaka_stage on Linux | jsrf-native (Linux GCC and Clang, 425 virtual s) equal to the hybrid host's `--recompiled all` run on all 25,475 frames |
    | save_game (100 virtual s) | jsrf-native equal to the hybrid host's run made at the same time on all 5,995 frames; both differ from the first wave's run (07:42) from frame 4,700 (tick 4,966) in the game object and the heap: the save route's open time dependence (T5.1's open item), not this change |
    | `integration_recomp`, `integration_diff` (hybrid unchanged; no coverage of T5.3) | passed (997 s and 1,221 s) |
    | `--recompiled all --stack-scrub` against `--replacements none --stack-scrub` (hybrid unchanged; no coverage of T5.3) | fast_route213: all 7,193 frames equal. dogenzaka_stage: the game object and the heap equal on all 25,475 frames, the game globals to frame 7,339, then M13-D6's MXCSR word `0x00265150` (T1's finding, `notes/2026-10-18-recomp-table-coverage.md` item 3) |
    | `--ab recompiled` (every 64th call, scrubbed; hybrid unchanged, no coverage of T5.3) | fast_route213: 342,185 comparisons of 736 functions, no difference, its hash log equal to the pristine run's. dogenzaka_stage: stops at `f_0015F6B0` call 2,368 on MXCSR (0x1FB2 against 0x1FA0, the same deviation); with 0x0015F600-0x0015F800 left out, 934,698 comparisons of 872 functions, then `f_0015F3F0` call 83,328 (frame 13,698) on the same flags, its hash log equal to the `--recompiled all` run's to there; with 0x0015F000-0x0015F800 left out, 2,635,585 comparisons of 930 functions to the route's end, no difference, its hash log equal to the `--recompiled all` run's on all 25,475 frames (both stops: `notes/2026-10-18-recomp-table-coverage.md` item 3) |
    | Portable check | GCC, Clang, GCC with FMA, the scalar `Float4`, the ARMv7 compile, and the armv7-qemu step (Docker, `qemu-arm -cpu cortex-a9`): all pass |
    | Vita stage B (Release, FVL on, Razor off) | built; the SELF's SHA-256 `6df3e340179d9f5df0d378cc04f34db8a38190063d3d1b4c90546b47eb0936e6`, its ELF's `9361640cdceeae964e2f7e238949c49d96e7a20453e1db7c620937c46b99a607`, frozen outside the repository for the device A-B against 77060b1a's (`7da23e790a87add299e44bd667a98dbe2f1d79d606678b97929050a13cf6c9d9`) |

    The hybrid host's runs (`integration_recomp`, `integration_diff`, `--recompiled all`, `--ab recompiled`) show only
    that the hybrid host is unchanged: its `JSRF_RC_CALL_INDIRECT` and `JSRF_RC_TAIL_INDIRECT` are still `call_guest`
    and `tail_guest`, so they run none of T5.3's code and are no coverage of it. T5.3 is covered by the unit and
    fixture tests (the fixtures also under qemu's Cortex-A9 in the armv7-qemu step), by `integration_native` and by
    the native route runs on Windows and Linux. The ARMv7 code GCC 15.2 makes of it (the forced-inline sites, the
    literal-pool loads, the Thumb MULS and LSRS of the hash) has run only in the fixtures, never on a game route, so
    the device A-B also compares the frozen SELF's deterministic hash log with 77060b1a's SELF's on fast_route213 (or
    dogenzaka_stage) before the change is kept.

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

*Amendment (2026-10-19, the T6 profile's review): the matrix fast path, a candidate until pass rule 3.* The decompiled
matrix library is the largest guest-code cost in every window of the T6 profile (`notes/2026-10-18-m18-t6-profile.md`
on the T6 branch). Its self time is 7.90 ms a tick of heavy's game thread, 2.31 of garage talk's, 3.31 of free roam's
and 6.22 of the stage's, most of it in `transformed_point`, the rotations, the translations and the products
(`notes/2026-10-19-m18-matrix-fast-path.md` gives the sums and their definitions). Much of that is the per-operation
NaN rule of M15-D13 on the Vita's scalar `Float4`: a VFP-to-core transfer, a compare and a branch after every multiply
and add. The matrix functions that compute rows (not the scales, one multiply a lane), and the math library's sums of
squares and normalizations, now compute with `Float4Unchecked` (`game/include/game/float4.h`: the hardware's IEEE
arithmetic, no rule after each operation), test the lanes they store for NaN once, and compute the same expression
again with `Float4` only when one is NaN. It is exact because the rule changes only NaN results and addition,
subtraction and multiplication propagate NaN: a result that is not NaN had no NaN on its way. The second computation
reads the same inputs (nothing is stored in between), and the expressions are templates on the vector type, so both
paths group the arithmetic the same way. It is a change of D8's kind on decompiled rows (no new row, no install).
A/B, `integration_diff`, `integration_native`, hash logs on every route and the unit tests check that it is exact;
the unit tests also run every function with a vector type whose NaNs are wrong, so a missing recomputation fails on
every target (`game/src/matrix/README.md`).

Exactness does not keep it. Like every D8 port it is kept only by pass rule 3, on a whole-frame gain: the integrator's
device A-B of base `b4a5cbab` against base plus this change (reboot, at least five interleaved pairs, `--renderer gxm`,
every window for rule 2 and the target window the plan names for rule 3, decided on the paired differences), as the
note sets out. Its ceiling is the self time of the functions it changes, 7.48 ms a tick in heavy, 2.21 in garage talk,
3.16 in free roam and 5.56 on the stage (8.0-12.5% of the game thread); how much of that it saves was not measured, and
static instruction counts are not cycles. Until rule 3 passes it is a candidate; if rule 3 rejects it, it is reverted.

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
| `--d3d-capture eager\|lazy` | applies to `thread` and `deferred`; `inline` always reads direct views (D4.2) | the policy S14 chose |
| `--d3d-recorder-check` | normal mode; a diagnostic; lazy policy | off |
| `--dedupe-check` | normal mode; a diagnostic; with D4a's dedupe | off |
| `--game-phase-timers` | normal mode only (exit code 2 with `--deterministic`) | off |
| `--d3d-discard` | measurement only; refused with `--deterministic`, `--probe-frames` or `--record-frames` (exit code 2) | off |
| `--thread-census <windows>` | Vita only (exit code 2 on a PC build); from M17's F0 | off |
| `--thread-layout default\|m18` | Vita | `m18` once T3 passes |
| CMake `JSRF_VITA_PGO=off\|generate\|use`, `JSRF_VITA_PGO_DIR`, `JSRF_VITA_PGO_OPT=os\|o2`, `JSRF_VITA_LTO` | Vita build | `off` |

New log lines:

- every 600 frames and at exit:
  `d3d recorder: <mode> <policy>, jobs <n>, fences <range n, everything n, foreign n> (waited <k>, <ms> ms), boosts <n> (<ms> ms), ring full <n> (<ms> ms), staging full <n> (<ms> ms), staging oversize <n>, staging peak <bytes>, timeout wakes <n>, log drops <n>, eager extra captures <bytes>`;
- every 600 frames and at exit, the must-be-zero counters (D0 rule 5):
  `d3d recorder faults: lost wakes <n>, lazy past tick <n>, foreign entries <n>, unwaitable fences <n>, eager texture misses <n>, back heap allocations after frame 600 <n>`;
- with D4a's dedupe on, every 600 frames and at exit:
  `dedupe: reused <n> runs (<MiB>), invalidated <n>, foreign log full <n>`;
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
- "Workers only read the draw's guest vertex bytes" becomes "the draw's vertex bytes through its view" (direct,
  lazy or staged, D4.1);
- `libs/xd3d8/src/vertex_workers.h:34-35` is updated to match;
- a new xd3d8 rule covering the front and back split, the ownership table, the views and `xd3d8_back`, the back's
  logging through the front, its private allocator, the fences and their hooks, and that the back never writes guest
  memory;
- the thread table and its priorities, and that on the Vita the render loop runs on a thread `main` creates (D5).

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
| **T1** | **Done**, on main at `8a45369`: D3's table-jump rules, the demoted starts, the host's skip, the coverage guard, and the routes `tests/integration/inputs/garage_free_roam.txt` and `rokkaku_stage.txt` (which stays in the garage: now `garage_skate.txt`, and the stage route is `dogenzaka_stage.txt`); `notes/2026-10-18-recomp-table-coverage.md` | D3's fixtures and translator tests; the routes by hand on the PC (D3, "Verification") | Moved to T0b | |
| **T0a** | D1's committed instruments: the census, GPU-limit signals, `--game-phase-timers`, `--d3d-discard`, the audio counters and CRI timestamps, the scene signature, the pacing line's tick; both committed routes in `integration_native`. | CLI tests and refusals; census aggregation on synthetic samples; `FrameQueue::wait_stats`; timer accounting on a fake clock; the audio counters on synthetic due times and callbacks; `integration_native` on both routes | none | D5a landed |
| **T0b** | T1's device check; D1's runs a-e and S15 on base, per window, free roam and stage included; σ per window for pass rule 3; the profile note; G1, G2a, G3, G4, and G5's first evaluation | | Both routes to their end with the PC hash log; runs a-e, S15 | T0a |
| **T2a** | D4a items that pass their run-e prediction, one sub-task each. Dedupe brings D4.3's kernel hook, the write-open state and the tick check (D4.4 items 1 and 2), and runs its tracer gate | Doctests; frame lists (pool) or probes and hash logs (dedupe) against base; the hooks' invalidations, foreign events included; `--dedupe-check` | A-B per item, pass rule 3 | T0b |
| **S14** | D4.0's scratch spike, lazy and eager arms; G2b; G5's second evaluation | | Five or more pairs per arm, four windows | T2a, T3 |
| **T3** | D5: placement in xplat, xkrnl roles, the render thread that `main` creates on the Vita, SDL audio's callback, the thread log | Role-mapping doctests; `KeQueryBasePriorityThread`; the callback's priority and UID on a desktop stand-in | This layout against today's (rules 2 and 5), game on CPU0 and CPU1, in one build; the thread log matches the table; the render thread's input and display | T0b |
| **T2** | D4.1-D4.3 and D4.4 items 1-3, with `inline` and `deferred` mode: the split, the ownership table, `xd3d8_back`, the views, the captures and eager texture marks, the staging and job rings, the back's logging and private allocator, the fences, and the kernel hook, write-open state and tick check unless T2a built them. `inline` exercises the direct views, and `deferred` the copies, the rings and the fences, on one thread. | Doctests; byte-identical hash logs, probes and frame lists against base on the six routes, in `inline` and in `deferred` under both policies, plain and with `--skip-draw-every 2` and `3`; the include test | `inline` against base: rule 2 | G2b |
| **T4** | D4.4 items 4-5 and D4.5-D4.9: the recorder thread, the handshake and its counters, the boost, and for lazy the tracer report and the check | D4.9 in full | `thread` against `inline` with D5 on, pass rule 3; check runs with 0 mismatches; the counters | T2, T3 |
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
  `deferred` mode on the six routes with unpresented ticks, and the normal-mode check exist to find it. Eager is the
  fallback.
- **Priorities.** A role mapping could delay CRI or audio. The audio counters must hold (pass rule 5), T3 measures the
  layout before the recorder uses it, and the boost keeps a waiting game thread from sitting behind a low-priority
  recorder.
- **D5a lands late.** Base needs D5a, which is still spec text on main at `8a45369`. T1 is done.
- **The render thread off the main thread (Vita).** SDL, the renderer and input move to a thread `main` creates (D5).
  SDL takes the first thread that initializes it as its main thread, and T3 checks input and display on the device
  before the layout becomes a default.
- **Scene alignment.** A device run can land in a different scene than the PC's. The scene signature rejects such
  runs.
- **PGO tooling on the Vita.** gcov paths, counter races and memory. The probe comes first, and function ordering is
  the fallback.
- **Untested routes.** Police, bosses and multiplayer may reach code the PC routes never ran. D3's live-row default
  reaches any table row, and the coverage guard fails the build for a target reached through data with no
  translation. The cases the guard does not require are listed in `notes/2026-10-18-recomp-table-coverage.md`.
- **Devkit state.** Every comparison follows the measurement note: reboot first, and interleave the runs in one session.
