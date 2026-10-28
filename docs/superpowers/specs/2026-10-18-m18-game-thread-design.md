# M18: the game thread to 60 fps on the Cortex-A9

Status: design, 2026-10-18, revised the same day after two adversarial reviews (a correctness lens and a performance
lens, 28 findings) and again after an independent re-check of that revision (one finding partly resolved, twelve new
problems). `notes/2026-10-18-m18-design-review.md` maps each finding and problem to its resolution. Tasks T1 (on main
at `8a45369`, M18-D3) and T0a (on main at `da091d8`) are built.

Revised again on 2026-10-18 after Task T0b, whose results are in `notes/2026-10-18-m18-t0b-profile.md` (cited as
[profile §n]). The user stopped T0b after nine of its runs and ruled: "we have enough information. So let's make a
recorder thread and do this huge optimization." On that ruling the spike S14 and the gate G2b are skipped (M18-D1,
"T0b's outcome"). With the ruling the user forwarded the advice of vitaGL's author: encapsulate the display list in an
immutable package that another thread draws from while the front end handles frame N+1. D4 is therefore built with the
eager capture policy, and the lazy policy, its fences and its checks are not built (M18-D4.0). Within-frame dedupe is
not built (M18-D4a). G1's first condition held in gameplay and free roam; the ruling proceeds, and the render thread's
cost is recorded as a risk. The "stage" window was garage skating and is renamed (M18-D0).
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
  - D5a landed before T0a (main `4f3ed19`-`eb9367d`, M17 plan Tasks 36-41: lent arena blocks, recordings parked until
    the arena fence passes, runs drawn in place, the arenas in memblocks of their own, a 40 MiB heap). T0b's base is
    main `da091d8` [profile §1].
  - K1 and D5a together were first measured by T0b [profile §3, §5].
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
| garage | fast_route213 frames 1531-1621 | frame | the talk's speech bubble: 79.9 draws on the PC. On the device these frames land before the bubble (95.8-101.8 draws, the last file not yet `TE001.bin`), so the signature rejects them; T3.8 re-selects the window's frames on the device [profile §2] |
| gameplay | fast_route213 frames 1681-2941 | frame | the garage talk: 71.9 draws on the PC, 71.7 on the device [profile §2] |
| attract | `none.txt` frames 2942-6000 | frame | 310 draws a frame in the census; 290.8 in the PC reference [profile §2] |
| free roam | `garage_free_roam.txt` (or `garage_skate.txt`) ticks 3600-4400 | tick | garage free roam: 86.7 draws a frame on the committed routes, on the PC and the device |
| garage skating | `garage_skate.txt` (once `rokkaku_stage.txt`) ticks 5500-6500 | tick | the player skating in the GG's Garage: 112.3 draws a frame. The route never leaves the garage (its last file is free roam's, and the save cannot reach Rokkaku-dai Heights), so this is not a stage [profile §2] |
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
   - Gameplay, garage, free roam and garage skating reach at least 59.4 ticks/s with `--catch-up 3`. The stage joins
     this rule when a route reaches one (the windows table).
2. **No regression.**
   - In every window and for both measures: candidate ≥ base − max(S, 1% of base).
   - A window that fails is measured once more with fresh pairs, and the candidate fails only if it fails again.
3. **Per mechanism.** Each mechanism's task names its target window in the plan before its first device run. That is
   the goal window (gameplay, free roam or, once a route reaches one, the stage) where T0b predicts its largest gain.
   T0b measured no σ (one run a window and arm, [profile §6]), so T3.8's device session measures base's σ in free roam
   and gameplay with at least five base runs each, and the plan records each sign rule before any mechanism's first
   paired run.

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
   - The `--record-frames` frame lists are byte-identical to base in every recorder mode (`inline`, `deferred`,
     `thread`), because the back makes today's FrameList calls in today's order from bytes captured at today's moments
     (D4.2), and with D4a's trims on.
5. **Normal-mode safety.** A normal-mode device run of every route must show:
   - zero in each of D4's must-be-zero counters (D10): lost wakes (D4.6's skipped posts, not its timeout wakes), foreign
     D3D entries, and the recorder's heap allocations on the draw path after frame 600;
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
| T0b: the frame and the game thread (base, `da091d8`) | Gameplay 47.91 fps, the game thread 20.81 ms of CPU a frame; garage free roam 40.25 fps, 25.04 ms; garage skating 39.05 fps, 28.16 ms; heavy 10.57 fps, 93.84 ms | [profile §5, §6] |
| T0b: Direct3D recording on the game thread (X) | gameplay 7.48 ms a tick, free roam 7.70, heavy 44.97 (the garage's 12.87 compares different content). With recording discarded, gameplay and free roam run at 59.94 fps and heavy at 20.7 | [profile §3] |
| T0b: the render thread | 15.74 ms of CPU a frame in gameplay, 16.52 in free roam, 25.52 in garage skating, 54.58 in heavy; 0.74-1.16 with nothing recorded. GPU waits with a frame queued: none | [profile §5] |
| T0b: idle CPU inside the draw phase | CPU2 8.32 ms a tick in gameplay, 10.20 in free roam, 39.72 in heavy; CPU0 and CPU1 2.3-5.3 outside heavy | [profile §3] |
| T0b: waits for recording storage | 0.23-0.39 ms a frame in gameplay and free roam; 3.30 in garage skating, 3.12 of it for the GPU's arena fence | [profile §5] |
| T0b: bus interference at real volume | A CPU2 copy of a draw phase's run bytes into uncached memory cost the game thread nothing measurable in gameplay (one run); heavy unmeasured | [profile §4] |
| S15 (device) | a push 0.43-0.44 µs; the shadow compare 2.23 µs a draw; an NV2A draw's allocations 3.17 µs; a parked wake 21-23 µs; a cold capture into a 256 KiB ring 3.69 ms/MiB, the back's read of it 2.32; a warm copy 1.03; today's append 3.20 cold, 1.43 warm | [profile §8] |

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

The results are in `notes/2026-10-18-m18-t0b-profile.md` ("T0b's outcome", below).

**Stop rules**

| Rule | Condition | Effect |
|---|---|---|
| **G1, renderer first** | In gameplay or free roam, any one of: the render thread busy (execute less its waits) more than 15.5 ms a frame; the render loop waiting on the GPU with a frame queued for at least 1 ms a frame; a frame's submission-to-fragment-notification time over 15.5 ms. | Game-thread work alone cannot reach 60 there. M18 stops and the spec is revised. Its first condition held at T0b; the user's ruling proceeds ("T0b's outcome"). |
| **G2a, recorder prediction** | Below. | S14 runs only if G2a holds. Not evaluated: the ruling skipped S14 ("T0b's outcome"). |
| **G2b, recorder decision** | S14 (D4.0). | T2 and T4 are built only if G2b holds. Skipped on the user's ruling of 2026-10-18 ("T0b's outcome"). |
| **G3, runtime** | An item's cost (its calls a tick from run e, times its per-call cost measured once on the device) is at least 0.3 ms a tick in a goal window. | The D7 item is built. |
| **G4, ports** | A game-thread function is at least 2% of the game thread's samples in gameplay, free roam or the stage. | It becomes a D8 candidate. |
| **G5, milestone** | Evaluated at the end of T0b, and again after S14. Below. | The spec is revised before T2a, or before T2. Not evaluated: the ruling decided the next tasks ("T0b's outcome"). |

**G2a.** (As designed before T0b; not evaluated, see "T0b's outcome" below, and the profile note's indicative
prediction for the eager policy [profile §10].) This is the recorder's full net prediction, per window and per capture
policy (D4.0), at the 16.68 ms target frame:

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

**G2b.** (Skipped on the user's ruling.) This was the decision. It came from S14 (D4.0), run on top of the D4a levers
that landed. D4's thread mode was to be built only when S14's better arm passed pass rule 3 in its target window.
Otherwise T2 and T4 were not to be built, and the numbers would go into the profile note.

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

**T0b's outcome (2026-10-18)** [profile]:

- **What ran.** S15, a calibration run, and the first round of runs a-c: all four arms on fast_route213, base and timers
  on `rokkaku_stage.txt`, and a discard run there that the user stopped at tick 4,648. Rounds 2-5, run c on
  `rokkaku_stage.txt`, runs d and e on the device, and U were not made. Run e's counts build ran on the PC instead, a dry
  run with the null renderer [profile §1, §9].
- **The ruling.** The user stopped T0b and ruled: "we have enough information. So let's make a recorder thread and do
  this huge optimization." Therefore:
  - S14 is not built, and G2a and G2b are not evaluated. T2 and T4 are built on the ruling.
  - With the ruling the user forwarded the advice of vitaGL's author (Rinnegatamante): make the display list an
    immutable package that can be sent to another thread for the draws while the front end handles frame N+1; "that
    usually works", and it is how the RE4 port was set up. D4 is built with the eager capture policy and lets the
    recorder finish frame N while the game runs tick N+1 (D4.0, D4.5).
  - D4's thread mode still becomes the Vita's default only when it passes pass rule 3 in its target window, garage free
    roam (T4).
- **X.** Direct3D recording costs the game thread 7.48 ms a tick in gameplay, 7.70 in free roam and 44.97 in heavy
  (draw with recording less draw with it discarded); with it discarded gameplay and free roam reach 59.94 fps
  [profile §3].
- **G1.** Its first condition held in gameplay (the render thread busy 15.74 ms a frame) and in free roam (16.52 ms).
  Its second held nowhere (no GPU wait with a frame queued). Its third held in free roam in one of the two base runs
  (46 frames over 15.5 ms) and in garage skating. By the table above M18 would stop; the user's ruling proceeds, and the
  render thread is recorded as the next limit (Risks) [profile §5].
- **I_c.** No measurable game-thread cost from a CPU2 copy of a draw phase's run bytes into uncached memory in gameplay
  and the garage; the helper did not run in heavy, so heavy's interference is unmeasured [profile §4].
- **G3** is not evaluated (no device counts). S15 priced the calls: emulated TLS costs 32 ns, so it passes G3 only at
  about 9,000 calls a tick. T5 starts from run e's counts, taken on the T4 build.
- **G4** is not evaluated (no samples). T6 ranks from a sampled run of the T4 build, with heavy's update and draw ranked
  separately, as the user directed at 14:50 [profile, header].
- **G5** is not evaluated: the ruling decides the next tasks.
- **σ** is unmeasured in every window (pass rule 3); T3.8 measures it in free roam and gameplay.

### M18-D2: what M18 builds, and what it rejects

| Option | Verdict | Evidence |
|---|---|---|
| Remove recording work from the game thread: allocation-free `VertexDrawData`, a faster shadow compare | **Built first (D4a)** | "Prefer levers that remove work rather than move it" (frame-prep review L1167); gameplay's render-thread history bore it out (L1166). The compare stays on the front under D4, and the allocations must leave the recorder thread [profile §10]. |
| Within-frame run dedupe | **Not built** | T0b's PC counts put the duplicate runs at 0.07-0.18 ms a tick, below E in every goal window [profile §10]. |
| Direct3D recording moved off the game thread (the "host-side split" b1), as an immutable package (eager capture) | **Built (D4), on the user's ruling of 2026-10-18; S14 and G2b skipped** | It is exact, because all guest code stays on the game thread in its original order [facts §4], and the back reads nothing the game can change. T0b measured 7.5-45 ms of recording a tick on the game thread [profile §3]. |
| The lazy capture policy, with its fences, kernel hooks, write-open ranges, tick check, tracer gate and check | **Not built** | Eager needs none of them (D4.0). |
| Thread placement: priorities and affinities | **Built (D5), as D4's enabler** | The scheduler facts [facts §7]. |
| Profile-guided compilation of the Vita build | **Built (D6), measured; planned at 0** | The translation is I-cache bound in MH3's measurements, and `-O2` lost 5.4% to `-Os` in one instrumented JSRF run [facts §5, §8]. |
| Runtime costs: emutls, bridges, barriers | **Conditional (D7)** | Costs in ms from T0b decide (G3). |
| More native hot paths | **By ranking (D8)** | Installs gain locally, but move whole frames only when they are large [facts §6]. |
| MH3's pipelined draw: guest draw N on another core during update N+1 | **Rejected for M18** | Six reasons, listed after this table. |
| Parallel object draws, or parallel update children | **Rejected** | Each top-level object reads what earlier ones wrote: 177-1,038 words a tick. The big update children read each other's writes. RNG2 is stepped in traversal order [facts §4]. |
| The GPU reading the guest block in place | **Rejected** | The GPU reads cached memory through the snooped port: the vertex job takes 5.5 times longer (`specs/2026-10-17-m17-native-gxm-renderer-design.md:363-367`). |
| A guest worker running translated game code | **Not in M18** | It needs a host guest-thread API that does not exist yet [facts §7], and no candidate loop has been shown to pay. |
| Variable step, float shortcuts, a fourth core | **Rejected** (the fourth core reversed by D5's CPU3 amendment, 2026-10-27) | JSRF uses a fixed 1/60 tick [facts §1]. The exact-arithmetic contract stands (M10, M13-D5, M15-D13). The user steered to cores 0-2 [facts §8]. |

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

D4's overlap is not this. Under D4 the recorder may still be turning frame N's package into a FrameList while the game
thread runs tick N+1 (D4.5), but every guest instruction of tick N, its draw included, has run on the game thread
before tick N+1 begins, in its original order. Only host work overlaps, and the host work reads only the package.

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
xd3d8 does behind each Direct3D call moves, and it moves as an immutable package: everything the recorder reads is
copied at the call or is a host object that no longer changes.

**D4.0 Capture policy: eager (the user's ruling; S14 skipped).**

| Policy | The front copies at the call | The back reads | Built |
|---|---|---|---|
| `eager` | Everything a packet's production reads: the shadow snapshot when it changed, header fields, pointer arguments, indices, UP and Begin/End vertices, each draw's vertex run ([lo, hi] × stride), and the setters' values. Texture levels are converted on the front into immutable buffers the packet names (D4.2). | Only the packet ring, immutable host objects the packets name, and the back's own state. No guest memory, no shadow, no kernel. | **Yes** |
| `lazy` | The same, except vertex runs and texture levels. | Vertex runs and texture levels from guest memory, under range fences and a lazy-read invariant. | No |

**Why eager.** The user forwarded the advice of vitaGL's author with the ruling: make the display list an immutable
package another thread draws from while the front end handles frame N+1 ("T0b's outcome", M18-D1). Eager is that
package. Nothing the back reads can change after the call, so it needs no range fence, no kernel hook, no write-open
range, no tick check, no tracer gate and no recorder check, and it lets the back finish frame N while the game runs tick
N+1 (D4.5), because no Swap has to wait for the back's reads to end.

Its price is the front's copy of every run [profile §10]:

- about 1.04 MiB a tick in gameplay, 1.10 in free roam and 5.46 in heavy (the device's runs and indices from the scene
  signature, plus the PC counts' pointer arguments, shadow snapshots and immediate vertices);
- at S15's warm rates (1.03 ms/MiB cached to cached, 1.43 into the arena) 1.1-1.5 ms a tick in gameplay and 5.6-7.8 in
  heavy; at its cold rate (3.69 ms/MiB into a 256 KiB ring, no prefetch) 3.8 and 20;
- today's append reads the same bytes at the same point of the same thread (3.20 ms/MiB cold, 1.43 warm), so the copy
  costs about what today's append costs, and every other part of X moves. Against X of 7.48 ms in gameplay and 44.97
  in heavy, immutability and no lazy-read risk outweigh it.

The front keeps the copy cheap: it copies into the cached packet ring, with a prefetch 256 bytes ahead of the source
(S6's best distance for cached reads, [facts §5]), and the back appends the ring's bytes into the uncached arena. The
first build (T4) copied with memcpy; since D4.10 the copy is `capture_copy` (NEON with PLD on ARMv7), and
`--d3d-copy plain` keeps memcpy for the device's comparison.

What eager removes from the previous revision: D4.3's range fences and their kernel hooks, D4.4's lazy-read invariant
and its enforcement (write-open ranges, the tick check, the tracer report, `--d3d-recorder-check`), the foreign fences
and their waiter table, the eager texture marks (replaced by the front's own texture bookkeeping, D4.1), the drain at
every Swap (replaced by the one-frame lag, D4.3) and `--d3d-capture`. The previous revision's lazy design stays in this
file's history and in `notes/2026-10-18-m18-design-review.md`.

S14 would have timed both policies; on the user's ruling it is skipped, and T4's device runs measure the built policy.

**D4.1 The split: the front decides, the back produces.**

xd3d8 is split in two.

- The **front** runs on the thread that calls Direct3D. That is the game thread; CRI's vsync threads call only
  `BlockUntilVerticalBlank` [facts §3].
- The **back** runs inside each call (`inline`), on the front's thread when a wait needs it (`deferred`), or on the
  recorder thread (`thread`) (D4.5).
- Each entry runs its front part, then hands its back part over as a packet (D4.2). In `inline` mode the packet is
  built on the stack and executed at once.

**The front decides.** The front makes every decision today's code makes that changes host state the front owns, or
that a later front decision depends on. These are today's functions, called from the front:

- every skip of a draw, for every reason (`prepare`'s checks; the range check; an empty draw; the vertex program's
  refusals in `record_program_vertices`; the feedback skip in `submit`). The front therefore owns `DrawStats` and the
  `d3d: draws` line, as well as `DrawCounters`. Three of the vertex program's refusals (no GPU program, a stride past
  65,535, an invalid target size for `VertexDrawData`) come after today's `write_viewport_constants`
  (`vertex_program.cpp:199-251`), which may change the vertex constants and their generation; such a draw still sends
  a packet that applies the viewport constants on the back, so the generation stays today's;
- the draw's vertex range: the index minimum and maximum (a NEON scan with a prefetch on ARMv7, whose lines the index
  copy then reads warm; not fused with the copy, D4.10), `lo`, `hi` and the scene signature's run bytes;
- the snapshot decisions: the compare of the 1,096 shadow bytes (D4a item 2), the pipeline state and its unmapped flag
  (at `prepare`, as today), and the pixel key, which tells which stages read a texture (at the point today's
  `cached_pixel_half` computes it, so it warns for the same draws);
- the texture and render-target bookkeeping: `TextureCache` (which textures have rhi textures, their ids, formats and
  dirty marks, the magenta texture) and `RenderTargets` (which targets exist on which memory, and their ids). Every bind
  decision today's `TextureCache::bind` makes is made on the front, at the draw, for the stages the pixel key reads;
  the levels it uploads are converted on the front (D4.2);
- the frame's shape: when a frame opens (where today's code first calls `frame()` in the call; a vertex-program draw
  opens it before its refusals are checked, because `record_program_vertices` takes `frame()` as an argument,
  `draw_recorder.cpp:318`), which target each pass draws to (`target_for`, `retarget`), and the pass target's ids that
  the feedback skip compares.

**The back produces.** Everything else of today's recording runs on the back: the pixel uniforms, combiner uniforms and
samplers (from the snapshot's bytes), the fixed-function program and its uniforms, the vertex programs (the viewport
constants, `VertexDrawData`, the CPU interpreter and `VertexWorkers`), NV2A compaction, XYZRHW conversion, index
rebasing and converted topologies, and every `rhi::FrameList` call: the frame, its passes, clears and draws, the arena
appends and gathers, the texture commands, and the recording's acquire and push.

The back makes today's FrameList calls in today's order, from inputs captured at the moments today's code reads them.
So the arena's bytes and every FrameList are unchanged, and these keep their contracts: D5a's spill rule, the
frame-record format, `rhi::validate` and `compare_frames`.

Every piece of xd3d8 state has one owner:

| State | Owner | Notes |
|---|---|---|
| `Shadows g_shadows` (`0x0019DCE0`-`0x0019E340`), `shadows()` | front | Guest-visible. The back sees a snapshot's bytes: a copy (`thread`, `deferred`) or the live bytes inside the call (`inline`). |
| `Device::params`, `token`, `refcount`, `front`, `back[2]`, `depth`, `render_target`, `depth_target`, `tiles` | front | `Get*` results and out-parameters. A draw packet carries the target's size and depth scale. |
| `Device::frames_presented` | front | Swap's result. Open-frame and Present packets carry the frame number. |
| `Device::vblank` | front | Atomic. CRI's vsync threads wait on it. |
| `Device::draws` (`DrawCounters`), `Device::stats` (`DrawStats`) | front | The front decides every draw's outcome, so it counts it. The `d3d: draws` line stays at Swap. |
| `Device::state` (`StateBlock`) | front | It answers `Get*`. The back's `BackState` holds copies of the fields production reads (transforms, material, lights, the stored viewport, the multisample type), updated by setter packets in call order. |
| The vertex constants and their generation (today `StateBlock::vs_constants`, `vs_constant_generation`) | back (`BackState`) | Only production reads them. `SetVertexShaderConstant` sends its rows; `write_viewport_constants` rewrites two rows at each vertex-program draw on the back, as today. |
| `Device::immediate` (Begin/End) | front | End's packet carries the vertices. |
| `Device::recording_open`, `pass_target` | front | The front decides when a frame opens and which target a pass draws to. |
| `Device::recording`, `last_frame_draw_bytes`, `last_frame_draws` | back | The back acquires the recording at the open-frame packet, records it, presents it and pushes it (D4.6's self-boost around the FrameQueue's lock). |
| `render_targets` (`RenderTargets`) | front | Bookkeeping. Its creates and destroys become texture packets; its `d3d: color target` line stays on the front. |
| `texture_cache` (`TextureCache`) | front | Bookkeeping and the conversion of uploaded levels. Its creates, uploads and destroys become texture packets. |
| `FrontSnapshot` (the key of today's `draw_cache`, and the decisions) | front | The 1,096 shadow bytes last seen, the host inputs, a generation, the pipeline, its unmapped flag and the pixel key. |
| The values of today's `draw_cache` (`DrawStateCache`): pixel uniforms, combiner uniforms, samplers | back | Computed from the snapshot packet's bytes on first use and dropped at the next snapshot generation. The back never compares shadow bytes. |
| `g_vertex_handles`, `g_pixel_handles`, `g_vertex_states`, `g_gpu_vertex_program_failures` (`shaders.cpp`) | front | Packets carry a `const VertexShaderState*`. `DeleteVertexShader` retires the state through its packet (D4.4). |
| `thread_local IndexedVertices compact` (`draw_recorder.cpp:302`) | back | A member of the back's context, which is also one emutls site fewer. |
| `VertexWorkers` | back | `run()` is called only from the thread that executes packets. |
| The `VertexDrawData` pool | back; any thread frees | D4a item 1. |
| `BackState::world_view_memo` (the fixed-function matrix products and the three matrices they came from) | back | D4a item 4. Only `fixed_function_program` reads or writes it; keyed by the matrices' bytes. |
| The back's once-set and message ring | back; the front empties the ring | `thread` mode (below). |
| `g_services`, the default-state tables `g_tables` | set before the guest starts | Read-only afterwards. |
| `g_device_created` | front | Set at CreateDevice, before any packet. |

**What the back may touch.** The packets, the back's own state, and the immutable host objects packets name (D4.4).
It never reads guest memory or the shadows, never calls the kernel, and takes no lock another thread takes except the
FrameQueue's, inside its self-boost (D4.6).

This is enforced at compile time. The back is its own CMake target, `xd3d8_back` (`libs/xd3d8/back/`), whose include
path holds rhi's, xshader's, xplat's and its own headers only: neither xmem's, nor xkrnl's, nor the front's
`libs/xd3d8/src` (the shadows). The D3D structure layouts both halves use move into a header with no guest-memory types
(`xd3d8_back/d3d_layouts.h`), which the front's `xd3d8/d3d_types.h` includes. One translation unit of the back fails to
compile when any of those headers is reachable from its include path (`__has_include`), so every build checks it, and a
CMake test proves that the check fires.

**Logging.** The back never calls `warn_once` or `xkrnl::log` itself (it cannot include them).

- It logs through a `BackLog`, a table of two function pointers the front sets: warn once (function, value, message)
  and info (message).
- When the back runs on the front's thread (`inline`, `deferred`), the table forwards to `xkrnl::warn_once` and
  `xkrnl::log` directly, as today.
- In `thread` mode it uses the back's own once-set of (function, value) pairs, a fixed table reserved at boot that only
  the back touches, so a repeat costs one lookup and no lock. A first occurrence goes into a fixed message ring (single
  producer, single consumer), also reserved at boot. The front empties it at each Swap and each wait and passes each
  message to `warn_once` or `xkrnl::log` on its own thread, so the kernel's set still removes duplicates.
- A full ring or once-set drops the message, and the drop is counted (D10).
- `warn_once` locks `warned_lock` on every call, not only on a message's first occurrence
  (`libs/xkrnl/src/kernel.cpp:166-173`), and the host's log takes its mutex for every line
  (`host_common/log.cpp:62-69`), which is why the recorder thread may reach neither.

**Entry check.** Every xd3d8 entry checks that it runs on the front thread, and the check stays on in release builds:
the address of a local against the front thread's host stack range, which CreateDevice records with
`xplat_thread_host_stack_range` (two compares, no TLS). `BlockUntilVerticalBlank`, `d3d__FUN_0018D660` and the vblank
source's own paths are exempt. An entry from another thread is counted as a foreign D3D entry, logged once, and then
runs as today; the count must be 0 on every route (D0 rule 5), because front state has no lock. The range exists on
Windows, the Vita and Linux (`pthread_getattr_np`). On the hybrid host in deterministic mode, where host code runs on
the host half of the thread's arena stack block (M4b-D13), it is exactly that host stack, from the TEB's `StackLimit` to
the guard above it: the stack's allocation is the arena, one allocation with the XBE image, whose base would have made
the front's range cover every thread whose block lies lower. `xd3d8::stop_recorder`, which drains the ring only on the front,
finds the front by the thread id CreateDevice recorded (`xplat_thread_current_id`), not by the range, and treats an
unknown front as another thread: before the split's review it trusted a missing range, so on Linux the render thread
became a second consumer of the ring at exit.

Every one of xd3d8's 92 rows has a class (`xd3d8::replacement_class`): front only (no path through it sends a packet),
front plus packet (some path does), or exempt from the entry check (the vblank wait and the raster status). The classes
are checked by behaviour, not by a restated list (`tests/xd3d8/test_row_classes.cpp`): each front-only row runs in a
world one step from a packet (a frame open, a released texture still bound, released buffers bound) and must send none,
and each front-plus-packet row is driven through a path that sends one. The split's review found six rows classed front
only that do send packets (CreateTexture, the two multisample modes, SetTexture, SetStreamSource, SetIndices) and one the
other way (`D3DDevice_Release`, which only counts).

**D4.2 Packets, views and the ring.**

A packet is a header (type, size, sequence number) and a body: plain values, and **views** of the bytes its production
reads. A view is a host pointer and a size:

- *staged*: the bytes, copied by the front into the packet's own payload (`thread`, `deferred`);
- *direct*: the live bytes, in `inline` mode only, read by the packet that runs inside its own call. So `inline` reads
  what today's code reads, when today's code reads it, `VertexWorkers` included, and copies nothing.

**What a packet carries.**

- **Snapshot**: the generation, the host inputs, the pipeline, its unmapped flag, the pixel key, and a view of the
  1,096 shadow bytes (`0x0019DEE0`-`0x0019E327`). The front sends one before the first draw after its snapshot changed.
  Every shadow word production reads lies in that range (the render states 0-145 and the four stages' states); the back's
  `ShadowView` asserts the range in test builds.
- **Draw** (the four draw entries) and **Immediate** (End): the FVF information or the `const VertexShaderState*`, the
  primitive and its conversion, `lo` and the vertex count, the stride, a view of the vertex run ([lo, hi] × stride, or
  the UP vertices, or the Begin/End vertices), a view of the guest's indices with their smallest value and the draw's
  count, the bound target's size and depth scale, the GPU-vertex flag, per stage the texture id the front bound and the
  size of the render target it aliases (0 for none), and whether the draw ends in the feedback skip after its appends.
- **Texture** commands, before the draw that needs them, in today's order: create (id, description), upload (id, level,
  an immutable buffer), destroy (id). Render targets use the same three.
- **Frame**: open (the frame number), begin pass (the target), end pass, clear, present (the frame number).
- **Setters**: a transform, the material, a light, a light's enable, the viewport as `SetViewport` stores it, vertex
  constant rows, the device parameters the back reads (the multisample type). The pointer arguments are copied at the
  call, as today's setters copy them.
- **Retire**: a `VertexShaderState` that `DeleteVertexShader` removed (D4.4).

Today's texture commands write nothing into the arena (`FrameList::update_texture`'s copying overload keeps the level
in a buffer of its own, `libs/rhi/src/frame_list.cpp:194-200`), so issuing a draw's texture commands before its appends
leaves the commands, the arena and every vector of the FrameList as they are today.

**Texture levels are converted on the front.** The front runs today's `upload_levels` (unswizzle and expand, or the DXT
blocks as they are) into a new `std::shared_ptr<const std::vector<uint8_t>>`, and the upload packet names it. The back
records it with `FrameList::update_texture`'s shared overload (`frame_list.cpp:202-207`), which builds the same
`TextureUpdate` the copying overload builds. The level bytes therefore never pass through the ring, the back allocates
nothing for them, and the front keeps today's conversion cost: a few hundred bytes a tick in the goal windows, more at
loads [profile §9].

**The ring.** One ring of packets, single producer and single consumer, in call order, in cached memory, fixed in size at
boot (`--d3d-ring`, D10).

- On the Vita it starts at 256 KiB, the size with the lowest c_capture + c_read in S15 [profile §8]; T4 sweeps 256 KiB
  to 1 MiB in free roam and sets the default. It enters the heap ledger (D4.7). On desktops, where memory is not the
  limit, it is 16 MiB, so `deferred` mode usually holds a whole frame's packets.
- A packet never straddles the ring's end: a padding packet fills the tail.
- **A full ring waits for room.** When a packet does not fit, the front waits until the back has freed a quarter of the
  ring or the packet's size, whichever is larger. The quarter keeps a back that is behind from waking the front for
  every packet. The wait is counted, with its time.
- **A packet larger than half the ring** (a draw of more than 128 KiB of vertices and indices at the Vita's start size)
  cannot wait for room. The front waits until the ring is empty and runs that packet as `inline` mode does, with direct
  views. That is exact, because no earlier packet is pending. It is counted as oversize.
- Captures never go into the uncached arena, because the back reads captured bytes: NV2A compaction remaps and gathers
  vertices (`draw_recorder.cpp:296-311`), XYZRHW conversion reads every UP vertex (`:321-331`), and the CPU reads
  uncached memory at 7.59 ms/MiB [facts §5]. The back's read of the ring, which the front wrote on another core, costs
  2.32 ms/MiB into the arena at 256 KiB [profile §8].

**D4.3 When the front waits.**

| Wait | Raised by | Waits until |
|---|---|---|
| Room | a packet that does not fit (D4.2) | the back has freed a quarter of the ring, or the packet |
| Oversize | a packet larger than half the ring | the ring is empty |
| The one-frame lag | `D3DDevice_Swap` of frame N+1 | the back has run frame N's present packet |
| Teardown | `destroy_device` (the tests), and `xd3d8::stop_recorder` called on the front | the ring is empty and the recorder has stopped |

- **The exit path does not drain.** Each host calls `xd3d8::stop_recorder` on its exit path, on the render thread,
  after the render loop has seen the run's end, while the game thread may still be inside a D3D call. Off the front it
  only logs the recorder's lines (D10): the ring has one producer and one consumer, and in `deferred` mode the front is
  also the consumer, so the render thread may run no packet. The process then ends with whatever the back has not run.
  So in `deferred` mode the last frame's packets never run, and a deferred run's frame digest log ends one frame
  earlier than an `inline` run's (in `thread` mode, wherever the back is at exit). The identity harness compares the
  shorter log with the longer one's first lines, as it already must for runs that end at different frames (D4.9).

- Nothing guest-side needs a fence: a Lock, a protect, a free, a file read, or `CopyRects` writing a surface
  (`targets.cpp:74`) cannot change a byte the back reads, because the back reads only copies.
- **The one-frame lag** lets the back finish frame N while the game runs tick N+1. The game thread never waits for the
  back at Swap N, only at Swap N+1, and only if frame N is still unfinished then. So the recorder is never more than
  one frame behind, a frame reaches the render thread at most one frame later than today, and the back holds at most
  one recording at a time, as the game thread does today (the FrameQueue's three recordings suffice).
- In `inline` mode no packet outlives its call, and nothing waits.
- In `deferred` mode each wait runs the back on the front's thread until its condition holds.

**D4.4 Immutability, in place of the lazy-read invariant.**

The package is immutable when these hold:

1. A packet holds values, and views. A staged view points into the packet itself. A direct view points at live bytes
   only while the call that made it runs (`inline`, and the oversize path).
2. A packet may name a host object only when that object never changes after it is made, and lives until the back has
   run every packet that names it:
   - a `VertexShaderState` is written only by `D3DDevice_CreateVertexShader` (`shaders.cpp:206-245`), before its handle
     is published. `DeleteVertexShader` takes it out of `g_vertex_states` (`HostTable::remove` hands over the
     `unique_ptr`) and moves it into a retire packet. The back passes it back through its message ring after running
     that packet, which follows every packet that names it, and the front frees it. In `inline` and `deferred` mode the
     retire packet frees it at once;
   - a texture upload buffer is a `std::shared_ptr<const std::vector<uint8_t>>`, which the FrameList then shares.
3. The back writes only its own state, the FrameList it records, and the `VertexDrawData` it creates.

Item 1 and the back's side of item 3 are enforced by `xd3d8_back`'s include path (D4.1). `deferred` mode on the six
routes checks the rest (D4.9): every packet of frame N runs during Swap N+1, after the game has run all of tick N+1's
update and draw, so any packet that still depended on front state or guest memory would change a frame list.

**D4.5 Modes.** `--d3d-recorder` chooses the mode.

| Mode | What it does |
|---|---|
| `inline` | Each packet runs at the call, on the calling thread, with direct views and no copies (D4.2). The desktops' default, and the Vita's until T4 passes. |
| `thread` | Packets are copied into the ring at the call, and the recorder thread runs them as they arrive. |
| `deferred` | For tests only. Packets are copied into the ring, and the back runs them on the front's thread only when a wait needs it (D4.3): frame N's packets run during Swap N+1, or earlier when the ring fills. That is the latest moment D4.3 allows, so any packet that is not self-contained changes the frame lists. |

All three modes are legal with `--deterministic` (D9); `deferred` needs it.

Defaults:

- the Vita uses `thread` (T4 passed pass rule 3 in garage free roam: plan Task T4.6,
  `notes/2026-10-19-m18-t4-device.md`) when the mode is not named. That needs a GPU-vertex renderer and
  `--thread-layout m18`, the Vita's default layout: at the default layout CRI's ADX server runs at 191, the recorder's priority, and the Vita does
  not time-slice equal priorities [facts §7], so `thread` without `--thread-layout m18` is refused on the Vita (exit
  code 2);
- with CPU vertex programs (the default GLES2 renderer), `VertexWorkers` would compete for the game thread's core, so
  `inline` stays.

**D4.6 Waiting and waking.**

The handshake is a Dekker pattern, and its order matters: ARMv7 and x86 both let a store pass a later load.

- **Push.**
  1. The front writes the packet.
  2. At a check point it publishes the ring head with a release store, issues a sequentially consistent fence (`dmb
     ish` on ARMv7), and reads `back_sleeping`. When that is set, it posts the back's semaphore.

  The check points are every draw and Immediate packet, every wait of the front, every Swap, and the 32nd packet since
  the last check point. A packet between check points makes only step 1. S15's 0.43 µs a push includes step 2, and
  heavy pushes about 5,200 packets a tick against 577 draws [profile §8, §9]. A back that went to sleep just before such
  a packet wakes at the next check point.
  3. **Batched wakes** (D4.10). Only the Present's check point and the front's waits are forced. Any other check point
     that finds `back_sleeping` set posts only when at least a quarter of the ring (at most 64 KiB) is unread (the
     head less the back's progress); otherwise it holds the post and counts it. The back then runs those packets at
     the next check point that posts, the next forced one, or its own 1 ms timeout (a timeout wake). A held post is
     not a skipped one: the front read the flag set, so it leaves the lost-wake record alone, and lost wakes still
     count only failed fences. Each side's fields are on cache lines of their own (D4.10).
- **The back, idle.**
  1. The back spins for its next packet, for up to 50 µs, only with `--thread-layout m18`, where nothing else runs at its
     priority. Without it, it does not spin.
  2. It sets `back_sleeping`.
  3. It issues the same fence.
  4. It re-reads the head, and sleeps only if the ring is still empty.
- **The front, waiting** (D4.3).
  1. It publishes and posts the back's semaphore unconditionally.
  2. It never spins. S15 measured a parked wake at 21 µs (p50) and 23 µs (p99), 67 µs at most, not MH3's 0.1-1.9 ms
     [profile §8, facts §8], and a spinning front would keep the recorder off the game thread's CPU just when the back
     most needs a CPU. (The previous revision spun for up to 1 ms with `--thread-layout m18`.)
  3. It sets `front_waiting_for`, issues the fence, re-reads the back's progress, and sleeps on its semaphore.
  4. After each packet, the back publishes its progress with a release store, issues the fence, and posts the front
     when its progress passes `front_waiting_for`.
- **Timeouts.** Every sleep is timed (1 ms) and rechecks its condition when it wakes.
  - A timeout whose recheck finds the condition true is not by itself a lost wake. The waker may have seen the
    sleeper's flag and be about to post. Such wakes are counted as timeout wakes, which are reported and not held to
    zero.
  - A lost wake is a skipped post. Each waker records the last value it published after which it read the sleeper's
    flag clear, and so did not post: the front records the sequence number of such a check point, the back its
    progress after such a check.
  - A sleeper that wakes by timeout reads that record before it clears its own flag. It counts a lost wake only when
    the record satisfies its condition: a packet past the head the back read before it slept, or progress at or past
    the packet the front needs.
  - Why that counts only real failures: the sleeper's re-read missed the publication, so by the Dekker order the
    waker's read of the flag came after the sleeper set it, and the flag stays set until the sleeper reads the record.
    A skipped post with a satisfying value is then possible only if the fences are wrong. A post that was made and is
    late is a timeout wake.
  - D0 rule 5 requires 0 lost wakes.

**Priority boost.** The recorder's base priority is the lowest (D5). While the front waits on it, and while the back
itself holds the FrameQueue's lock, it runs at 128, the top of the common queue. The level is set with
`sceKernelChangeThreadPriority` by UID: a running thread's priority can be changed, and only its affinity cannot
[facts §7].

- **One count decides the level.** Each raiser increments an atomic count before it waits, or before the back calls
  `FrameQueue::acquire_frame` or `push`, and decrements it after. The raiser whose increment found 0 raises the
  recorder to 128. The one whose decrement left 0 restores 191.
- **Overlapping raisers.** The front and the back can raise at once, and their raise and restore can reach the kernel
  out of order: the first to finish would otherwise drop the recorder to 191 while the other still needs 128. So after
  each priority call the caller re-reads the count, and calls again while the level the count asks for differs from
  the one it set.
- **Why that needs no lock.** Take the last priority call to take effect. Its caller re-read the count after the call
  returned, and stopped only because the level it set matched that count. A later move of the count to or from 0
  would be followed by its own raiser's call, which would take effect later still. So the level the recorder is left
  at always matches the final count.
- Boosts and boosted time are counted.

**Locks.** The back takes no lock that another thread takes, except the FrameQueue's, and that only while boosted. A
thread at 191 holding a shared lock could be preempted by any common-queue thread and leave the render thread (96,
pinned) waiting on it.

- **Logging** goes through the back's once-set and message ring (D4.1).
- **Memory.** The `VertexDrawData` pool (D4a item 1), the back's scratch (clip vertices, converted indices, the
  compaction's vectors), which grows to its peak and is kept, and a back-private block, reserved at boot, for the
  containers the back owns (the `BackState` light map), through an allocator only the back uses
  (`std::pmr::unsynchronized_pool_resource`).
- **newlib's heap.** An allocation on the draw path that falls back to newlib's heap would take a lock every thread
  shares, so each kind is counted from the first frame: a pool miss, a scratch growth, a back-block miss. After frame
  600 their sum must be 0 (D0 rule 5). "After frame 600" is after the back produced frame 600: the back takes the
  baseline when it runs frame 600's Present packet, so its lag behind the front (a frame in `deferred` mode, up to one
  in `thread` mode) never moves its frames 599 and 600 past the baseline. A recording that outgrows its reservation (`rhi::FrameReservation`) grows as
  today, and the `rhi arena:` line counts it.
- **The FrameQueue's lock** is a leaf (AGENTS); the back holds it only inside `acquire_frame` and `push`, boosted. At
  128 the recorder is still below every individual-queue thread, so the DPC thread (112, CPU2) can preempt it while it
  holds the lock, for one DPC's length; the render thread's pops would wait that long. The census's render-pop waits
  show it, and T4.6 reads them.

**Tests.**

- A stress doctest of random packet sizes, check points, room waits, oversize drains and one-frame-lag waits, run on
  x86 (where the store buffer lets a store pass a later load), on AArch64 hosts where present, and compiled for ARMv7.
- The test sets the timeout to 2 s, and fails if any wait reaches it or any lost wake is counted. Its pushes mix check
  points and plain packets, so a back that sleeps between check points must wake at the next one.
- A planted waker that reads the sleeper's flag as clear, as a missing fence would let it, must count a lost wake.
- The boost's count runs from two raisers against a fake priority setter that delays and reorders its calls. The level
  left must match the final count in every interleaving.
- Under qemu-arm the ARMv7 build runs the same test where it is installed. That checks its logic but not ARM's weaker
  ordering, because qemu on an x86 host orders memory more strongly. The device's lost-wake counter covers the rest.

**D4.7 Memory.**

- The recorder's memory goes into M17-D5a's heap ledger (the 40 MiB heap's margins) and is held through M17-D15.2's
  headroom check:
  - the packet ring (256 KiB at the Vita's start, at most 1 MiB in T4's sweep);
  - the back's once-set and message ring;
  - the back-private block, sized from the T2 build's peak use on the PC (the `d3d recorder` line logs it) × 1.5. As
    built (T4.3): at most 1,672 bytes on the six routes (Windows x64, `thread` mode), so 4 KiB, which also leaves
    libstdc++'s pool resource its bookkeeping;
  - the back's scratch, reserved when the device is made at the six routes' peaks × 1.5 (T4.3 measured 306
    pre-transformed vertices, 681 converted indices and 8,510 bytes of compaction scratch; reserved: 512, 1,024 and a
    2,048-entry compaction, 75,776 bytes), so steady play allocates nothing, and the `VertexDrawData` pool (D4a item 1:
    4,096,000 bytes, reserved at CreateDevice);
  - the recorder's stack: 256 KiB, the host stack the same xd3d8 code runs on today (`host_native/vita/budget.h:10`).
    Its use is measured on the PC with `xplat_stack_committed_bytes` (M15-D5).
- The recorder runs no guest code, so it needs no guest stack, KPCR or TLS. None of the gaps for host-owned guest
  threads applies to it [facts §7].

**D4.8 The game's order is unchanged.** All guest code still runs on the game thread, in its original order, and the
front's decisions run at the points of each call where today's code makes them. So every write the draw makes that the
next update reads keeps its place by construction. That covers:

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
  - for every packet type, call sequences give identical frame lists in `inline`, `deferred` and `thread`;
  - every skip reason the front decides leaves the frame as today's code leaves it, the feedback skip's appends
    included, and every call opens the frame where today's code first calls `frame()`;
  - the texture bookkeeping on the front issues today's command sequence: a create at CreateTexture, an upload at the
    first bind and after a Lock, a destroy and create for a texture rebuilt in place, a target bound for a texture over
    a render target, magenta for a format xd3d8 cannot convert, a destroy at Release;
  - a shared-buffer upload records the same frame-record bytes as a copied one (`tests/rhi/`);
  - a deleted vertex shader stays valid until its last draw packet has run, in `deferred` mode;
  - a planted packet that keeps a pointer into front state the front then changes makes `deferred` differ from
    `inline`, so the identity runs can catch such a packet;
  - a full ring in `deferred` mode runs the back instead of hanging, and a full ring in `thread` mode waits only for
    room;
  - a packet larger than half the ring runs inline after an empty-ring wait, with identical frame lists;
  - the one-frame lag: in `deferred` mode frame N's packets run during Swap N+1;
  - the back's messages reach `warn_once` through the front, once each, in order;
  - D4.6's stress test, its planted lost wake and the boost test;
  - the include fence of `xd3d8_back` (a CMake test).
- **Game.** Run the six routes (D0 rule 4; fast_route213 whole) deterministically with `--frame-digest-log` and
  `--hash-log`, both plain and with `--skip-draw-every 2` and `--skip-draw-every 3`, with CPU vertex programs and with
  GPU vertex recording (`--renderer null`, and `--renderer null --gxm-identities`). `--record-frames` over a few frames
  names the field when a digest differs.
  - The frame digest logs and hash logs must be byte-identical across `inline`, `deferred` and `thread`, and to base,
    over the frames both runs of a pair finished: a run ends when the render thread sees the deadline, and a deferred
    or threaded run's last frames may not have been produced by then (D4.3, "The exit path does not drain"), so the
    shorter log must equal the first lines of the longer.
  - `integration_native` also runs in `thread`.
- **Normal mode.** D10's counters.

**D4.10 The front's cost in `thread` mode (2026-10-19, after T4.6's first device series).**

*What the device showed* (series s3: `--thread-layout m18 --game-cpu 1`, the 256 KiB ring, the T4 build; medians):
`thread` gained 2.9-4.3% over `inline` (heavy 10.51 → 10.81 fps, gameplay 47.93 → 49.98, free roam 39.93 → 41.34),
and the fast_route213 garage window, which the render thread bounds, lost 2.7%. Against X (the inline game thread less
the `--d3d-discard` one) the game thread kept 86-91% of the recording cost (heavy 94.45 → 90.31 ms a frame, X 46.60),
and the recorder thread spent 80-92% of X again (42.39 ms a frame in heavy): the split had moved almost nothing. A PC
profile showed the same shape at its own scale: heavy's game thread was 14-18% slower in `thread` mode than `inline`.

*Where the front's time went* (an audit of the T4 code, the s2/s3 logs and the PC profile, heavy):

1. The eager copy of every view into the ring: about 6 MiB a frame, about 20 ms at S15's cold rate on the Vita, with
   memcpy where D4.2 said "with a prefetch 256 bytes ahead".
2. A post of the back's semaphore at almost every check point (about 720 a heavy frame): the back outruns the front and
   sleeps between draws. On the PC the posts cost the game thread as much as its copy (0.65-0.79 ms of about 4.5).
3. Cache lines both sides wrote: the ring's producer fields shared a line with the consumer's position, which every
   begin loaded and every release stored, and the handshake's head shared one with the back's progress.
4. Decisions that stay on the front, done slowly: the index scan (a scalar loop over about 0.5 MiB of cold indices),
   `MmQueryAllocationSize` at every draw (the arena's lock and its block map), the vertex shader's two lookups.
5. Oversize packets produced on the front (1.2-3.3 a heavy frame at 256 KiB).
6. Interference: the back's uncached arena writes run beside the game's own memory-bound code (S6: a core copying into
   uncached memory slows a memory-bound one by 42-62%), which inline's appends, on the game's own thread, never did.

*What changed.* Each change is exact: the bytes copied, every decision and the packets' order are as before, so the
FrameLists and the hash logs are byte-identical (the identity runs below).

| Change | Where | Cost it removes |
|---|---|---|
| The views' copy is `capture_copy`: 64 bytes a step with four NEON loads and stores after a PLD 256 bytes ahead on ARMv7, memcpy elsewhere (desktop prefetchers already stream). `--d3d-copy plain` keeps memcpy for the device's comparison | `xd3d8_back/capture_copy.h`, `packets.h` | item 1's read stalls (S6: 8.08 against 2.24 ms/MiB for a cold cached read) |
| Batched wakes (D4.6 step 3) | `handshake.cpp`, `recorder.h`, `recorder_thread.cpp` | item 2: about 100 posts a heavy frame instead of about 720 |
| Each side's fields on cache lines of their own; each side keeps a copy of the other's position and reloads it only when it says there is no room or no packet | `packet_ring.h`, `handshake.h` | item 3 |
| The index scan: 16 indices a step with NEON and a PLD 256 bytes ahead on ARMv7 | `xd3d8_back/index_range.h`, `draw_plan.cpp` | item 4's scan |
| `MmQueryAllocationSize`'s answers remembered by the buffer's page with the arena's block generation (`xkrnl::arena_block_generation`, which moves at every block reserved or released, so an answer is reused only while every answer is the same) | `draws.cpp`, `device.h`, `libs/xkrnl/src/arena.*` | item 4's lock and map walk |
| The vertex shader the last lookup found, remembered until it is deleted | `shaders.cpp` | item 4's lookups |

D4.1's "fused with the index copy" is not built: between a draw's index scan and its draw packet the front sends the
frame's, the textures' and the snapshot's packets, so the copy into the ring cannot happen during the scan. The scan
leaves the index lines in the cache, and the copy reads them warm.

*What stays on the front, and why.* The decisions D4.1 lists (every skip, the vertex range, the snapshot compare and
the pipeline and pixel key the skips and binds depend on, the texture bookkeeping and level conversion, the frame's
shape), the copy (the eager ruling), and the oversize path (T4.6 Step 3's ring sweep sizes the ring it depends on).

*What did not change, on the evidence.*

- The recorder's placement stays D5's row (191, every CPU, the common queue; not boosted on the Vita since T4.6). It never preempts the game
  or the render thread: both are pinned in the individual queues at 96, which each CPU serves before the common queue.
  In heavy it runs about 18 of its 42 ms a frame on CPU0 while the render thread waits for a frame, time CPU0 would
  otherwise idle; the render thread's execute grew by the same 0.4-0.9 ms a frame in the windows where the recorder
  never ran on CPU0 (the garage: CPU0 idle 0.62 → 0.57 ms a frame), so that growth is the memory bus, not the core.
  Pinning the recorder to CPU2 would take CPU0's idle time from it in heavy and leave it behind the DPC thread and
  libgxm's display queue, for no measured gain.
- The ring's size and the room waits: the room waits outside heavy are back-pressure (the recorder waits for the GPU's
  fence, the ring fills); T4.6 Step 3's sweep decides the size.
- The boosts: one for each wait of the front and two a frame on the back.

*What remains.* The copy is the floor of eager capture: with heavy's front at the discard run's 47.85 ms plus about
19 ms of copy and 3 ms of decisions, about 70 ms a frame, the earlier expectation of about 50 ms does not hold under
eager capture. The second copy (the back's, from the ring into the uncached arena, about 12 ms a heavy frame on the
recorder) goes only if the front writes the arena itself: it would take the recording's acquire (and its fence waits)
back, and allocate in production order, NV2A compaction included. Not built.

*Instruments for the device.* `d3d recorder wakes:` (posts, held posts, the back's sleeps, the front's waits, the
oversize packets' bytes) and the recorder's lines at every census window's edge (D10), so a window's counts are the
difference of the lines around it.

*Device result (2026-10-19, `fc` series: `thread`, m18, game CPU 1, ring 512 KiB, `--catch-up 1`, four interleaved
pairs on fast_route213 of the T4 build `da626e79` against these changes at `df1071a5`, and two runs with `--d3d-copy
plain`).* With the NEON copy the changes lost: heavy 10.93 -> 10.28 fps, the garage talk 49.95 -> 46.83 (every pair).
With memcpy they gained: heavy 11.29, the talk 50.70 (both runs). The NEON copy with its PLD is slower than newlib's
memcpy here, as M16 found for NEON copies into uncached memory; `plain` is the default since. The boost that T4.6 made
the thread's own placement no longer calls the kernel (it changed nothing, about 11,000 times a heavy run).

**D4.11 Resident vertex buffers (2026-10-19).**

*Why.* D4.10 leaves the copy as eager capture's floor. A PC study (an instrumented jsrf-native outside the repository,
hashing every draw's vertex and index bytes at each draw, deterministic, inline) found that the bytes almost never
change: in heavy 4.607 of the 4.610 MiB of vertex bytes a frame, and every index byte, were the bytes the same range
held at its previous draw; in Dogenzaka Hill 1.856 of 1.858 MiB a frame; garage and the talk the same. Every range that
did change had been locked (`D3DVertexBuffer_Lock`) since its previous draw: no write without a Lock in any route. The
Xbox's own GPU read these buffers where they lay, and the game obeys its rule that a Lock waits for the GPU
(`BlockOnResource`). So a stream-0 vertex buffer that is not being written is a resource, as a texture is: the frame
names its bytes in guest memory instead of carrying a copy, and the GPU reads them there.

*The rule.* A draw's vertex run is **resident** when all of these hold; otherwise it is copied as before:
1. the renderer reads resident memory (`xd3d8::set_resident_vertices`, `--d3d-resident on|off`): gxm with the guest
   block mapped for the GPU, and the null backend (`--d3d-resident on` with another renderer is exit code 2; the GLES2
   and SDL GPU backends refuse a resident frame, `rhi::refuse_resident_vertices`, until the GLES2 parity task below);
2. the draw reads stream 0's vertex buffer (not a `*UP` draw, not Begin/End);
3. that buffer has gone two whole frames without a Lock since its last one (a buffer the game rewrites each frame is
   never resident).

A resident run is not compacted (the back's gather is a copy), and its indices are copied and rebased as before. The
packet carries the run's address, not its bytes; the back makes the draw's `ArenaRange` a resident one; the frame list
holds no copy. Index data stays copied: its writes are not seen (the index buffer's Lock is inline XDK code).

*What a Lock waits for.* `D3DVertexBuffer_Lock` (and the release of a vertex buffer, whose memory the game frees next)
on a buffer whose bytes a recording may still read:
1. **Earlier frames.** When the last frame that named the buffer is two or more frames back and the frame queue has
   recycled every recording up to it (`FrameQueue::recycled_through`), nothing waits (`skipped` in the counters). Otherwise
   the front drains the ring (the back runs every packet sent, the freeze among them) and waits until the queue has
   recycled every pushed recording (`FrameQueue::wait_until_drained`): stronger than waiting for that frame alone, and
   as rare (the D4.11 study: Locks of named buffers come at loads). A recycled recording is one the GPU has finished
   (M17-D5a). It does not deadlock: those frames' packets, Present included, are in the ring already, and the back and
   the render thread never wait for the game thread. xd3d8 ignores the Lock's flags: the original's Lock (0x001997C0)
   skips its waits for D3DLOCK_READONLY and NOOVERWRITE (0x10, 0xA0), but a resident buffer's Lock always freezes, waits
   and restarts its two quiet frames, which is conservative and exact. A Lock through a header whose Data lies inside a
   named buffer (not at its start) is that buffer's Lock (`ResidentBuffers::before_write`'s span lookup).
2. **The current frame.** Draws earlier in this frame named the buffer and nothing has read them yet. The front copies
   the span they named into an immutable block (as D4.2 converts texture levels) before the Lock returns, and sends a
   freeze packet; the back repoints the current recording's resident ranges in that span to the block.

The buffer is then copied until it again goes two frames without a Lock.

*What else changes.*
- rhi: `ArenaRange::resident` (null: the arena) and `FrameList::bytes(range)`, through which every consumer reads a
  range. `--record-frames` and the frame digest write a resident range's bytes as an arena range (D4.9's identity
  holds between runs with the same `--d3d-resident`).
- gxm: the guest block is mapped READ at device start (`sceGxmMapMemory`, 4 KiB-aligned; `USER_RW` memory is coherent
  with the GPU, which snoops the CPU caches, SDK Graphics guide §3), and a resident run is read in place (or from its
  copy, D4.13). The bounds scan and the lowering proof of a resident run are kept by (address, vertex count, layout)
  and all dropped when `rhi::resident_epoch()` moves (any named buffer was written), so a buffer that stays resident is
  scanned once.
- Counters: `d3d resident: runs <n> (<MiB>), lock waits <n> (<ms>), skipped <n>, freezes <n>` in the recorder's lines
  (resident runs and their bytes; copied runs are the gxm `runs copied` line's).

*GLES2 parity (after M18; the user's ruling of 2026-10-18: no vitaGL change and no GLES2 run until M18 and the hot
paths are done).* The GLES2 backend gets the same two levers through vitaGL's own API (VitaSDK `vitaGL.h`), changing only
`libs/rhi/src/gles2/`, never vitaGL:
1. Its per-draw `glBufferData` (an allocation and a copy of each run, `draw_buffers.h` with `patches_vertex_offsets`)
   becomes zero-copy: the frame arenas come from `vglAllocFromScratch` (GPU-mapped, from vitaGL's circular scratch pool,
   guaranteed for 3 frames, as the FrameQueue's three recordings are), and each draw binds its run with `vglBufferData`
   (a buffer object over pre-mapped memory, no copy). Advice from vitaGL's author, relayed 2026-10-19.
2. Resident runs: the guest arena mapped for the GPU, and `vglBufferData` over the resident run, with this section's
   Lock freeze and wait unchanged (they are the front's).
`rhi::refuse_resident_vertices` then leaves GLES2, and `--d3d-resident on` accepts `--renderer gles2`.

*Expected.* Heavy's front loses its run copy (about 17 ms of the ~19 ms of D4.10 item 1) and the back its ring-to-arena
copy (about 11 ms); the render thread its per-draw scans of uncached runs. The device A-B decides it (pass rule 3).

**D4.12 The render thread's per-draw checks move to the recorder (2026-10-19).** The Razor CPU capture of heavy on the
D4.11 build put `rhi::validate` at 6.5% of all samples and `VertexDrawData::resolve_lowering_proved` at 4.6%, both on
the render thread (busy 81.6%); Dogenzaka's had them at 3.3% and 0.9%. Each reads uncached memory once more per draw:
`validate` every index back from the frame arena, `resolve_lowering_proved` every bound constant row. Both now take a
value the recorder thread computed while it already held the bytes:
1. `FrameList::draw(call, largest_index)`: the recorder gives the largest index it wrote (the NEON index scan over its
   staged or converted indices, or the rebasing loop's maximum), and `validate` compares that one value with the
   draw's vertex count. A producer that gives none (`kLargestIndexUnknown`, the one-argument `draw`: a replay, a
   test) is scanned as before, and an absorbed draw keeps its value. `validate` thereby trusts the recorder's count,
   which it computes from the very bytes it writes.
2. `VertexDrawData` checks its bound constants against the bounded program's magnitude bound once, when it is made
   (the constructor for owned rows, the pool slot after it copies its rows: the recorder's thread), and
   `resolve_lowering` / `resolve_lowering_proved` read that verdict. The decision is unchanged.

**D4.13 The resident mirror (2026-10-19).** Razor GPU live metrics (`--gxm-gpu-live`, group 1, on the GPU-timing
build of 1ff23cc2, fast_route213) with `--d3d-resident on` against `off`, per frame:

| Window | GPU active on / off | vertex jobs on / off (summed over the cores) | USSE vertex busy on / off |
|---|---|---|---|
| heavy 1171-1441 | 33.8 / 22.1 ms | 95.2 / 38.7 ms | 13.9% / 34.3% |
| garage 1531-1621 | 16.1 / 15.3 ms | 23.8 / 12.1 ms | 23.1% / 45.5% |
| gameplay 1681-2941 | 13.7 / 13.7 ms | 15.4 / 8.6 ms | 19.7% / 35.3% |

The GPU fetches vertices from the guest block (ordinary cached main memory, mapped READ by D4.11) about 2.5 times more
slowly than from the uncached frame arenas, and fragment jobs slow down beside it; but `off` copies every run every
frame on the CPU (heavy's frames took 72 ms). A resident run cannot change while it is named, so the gxm renderer
copies each run once into a 24 MiB CDRAM pool (`resident-mirror`, of the 32 MiB the renderer leaves free) and draws from
the copy (`gxm/m17/resident_mirror.h`, in `DrawEmitter::place_vertices`):
1. A copy is keyed by the run's address and length; a move of `rhi::resident_epoch()` (some named buffer was written,
   D4.11) drops every copy.
2. Copies are placed one after another. The pool starts over only when the GPU has passed the vertex notification of
   the last frame that read it, and no draw of the frame being built has used it; until then a run needing a new copy
   is drawn in place, as D4.11 did. At most 4 MiB is copied a frame (heavy names about 5 MiB of runs a frame).
3. `--gxm-resident-mirror=off` restores D4.11's in-place draws. Kept by pass rule 3 on the device.

**D4.14 Draws whose fragment work changes nothing run without a fragment program (2026-10-19).** Razor GPU live
metrics (group 2) put the garage at 10.6M pixels a frame before hidden-surface removal and 4.9M shaded (gameplay 9.4M
and 4.4M), 14 to 16 per pixel of the 640x480 back buffer, with the GPU active 16.1 of 17.0 ms: fragment-bound. Its one
pass (`--replay-describe` of a recording of frame 1581) draws stencil shadow volumes twice each (draws 52-55 and 95-96:
no texture, no alpha test, depth test without write, stencil increment and decrement, blend ZERO/ONE ADD), then a
full-screen quad under the stencil. M17 kept every zero-mask draw's program, because a zero colour mask disables it and
would lose a discard (`notes/2026-10-10-m16-gxm-raster.md`). A program that cannot discard loses nothing, so
`fragment_work_unobservable` (`gxm/m17/state_shadow.h`) disables the fragment program of a draw that keeps every colour
(a zero mask, or blend ZERO/ONE with ADD) and cannot discard (a stage program with no alpha test; never register
combiners); the ISP runs its depth and stencil alone. The output is unchanged; kept by pass rule 3 on the device.
*Result (2026-10-19, w6 against w5, GPU live metrics):* no change (garage fragment jobs 45.65 against 45.66 ms a frame,
4.91M shaded pixels in both). The shadow volumes keep the alpha test on (`Greater`; `--replay-describe` now prints the
colour mask and alpha test), so their programs may discard and still run. The rule stays (exact, and free); making it
reach the volumes needs a certificate that every vertex alpha passes the test against its reference, worth building
only once a measurement shows the volumes' share of the garage's fragment time. (Built on 2026-10-20 as D4.15.)

*The volumes' share (2026-10-20, a measurement-only build of 4fd1e2cc that skips every stencil volume draw, never
committed, against w6, GPU live metrics on fast_route213):* the garage's GPU active time 10.45 against 14.67 ms a frame
(fragment jobs 28.69 against 45.61 ms summed over the cores; 2.76M shaded pixels), so the volumes are about 29% of its
GPU time. But the garage's rate moved only from 57.88 to 58.46 fps: 90 of its 91 frames are display-bound with or
without them (submit to fragment 9.8 against 14.9 ms, under the 16.7 ms frame), and the shortfall is one long frame
in the window, not GPU throughput. The certificate was not built then: it would not make the garage faster. The user asked for it on 2026-10-20 to free the GPU time (D4.15). Gameplay's
volumes cost the same share (active 9.86 against 12.14 ms) and it is at 59.94 fps either way.

**D4.15 The shadow volumes' alpha test is certified, so D4.14 reaches them (2026-10-20).** D4.14 left the volumes
their fragment program because their alpha test (GREATER) may discard. A replay of the title's frame 1300 and the
garage's frame 1581 (`--replay-describe`, plus a diagnostic of each draw's alpha path that was not committed) shows why
it never does: every volume draw (36 a title frame, 6 in the garage) blends ZERO/ONE ADD, binds no texture, selects
DIFFUSE for its alpha (stage 0 SELECTARG1, stage 1 off or passing CURRENT through), and tests GREATER against ALPHAREF 0,
and its diffuse alpha is 1.0 at every vertex. The 32 + 2 fixed-function volumes (FVF 0x042, unlit) carry D3DCOLOR
alpha 255 in every vertex of their runs; the 4 + 4 NV2A volumes run a 21-instruction program that never writes
oD0.w, so its alpha is the NV2A default, 1 (xshader `VertexOut`; the GPU lowering starts `nv_d0` at (0, 0, 0, 1) in
`glsl_vertex.cpp` and clamps it to [0, 1] at the end). Interpolating one value between vertices gives that value, the
GPU keeps COLOR0 as unsigned bytes (SDK graphics guide 5.5), and both stage-program forms pass alpha 255 for GREATER
with a reference byte up to 254 (`alpha_test.glsl` rounds the reference; `native_cg_alpha_test` keeps
`alpha >= threshold`, the smallest alpha that rounds above the reference), and for GREATER_EQUAL. So no fragment is
discarded, and the draw's depth and stencil results are the ISP's alone, as for a D4.14 draw.

`rhi/diffuse_alpha.h` holds the rule, renderer-agnostic: `colour_kept`, `stage_alpha_one_when_diffuse_one` (each active
stage's alpha leaves CURRENT, selects DIFFUSE or CURRENT, or modulates two such arguments; register combiners and any
texture alpha are refused), `alpha_test_passes_one` (GREATER up to reference byte 254, GREATER_EQUAL; nothing else), and
`alpha_test_certified`, which also needs the diffuse alpha proved 1.0 at every vertex. The proof comes from the draw's
state where it can: `VertexProgramSnapshot::writes_diffuse_alpha` (decided once per program, from its instructions'
output masks), or a lit fixed-function draw's material alpha of at least 1 (`fixed_vertex_cg.cpp`:
`saturate(material_diffuse.a)`). An unlit fixed-function draw's alpha is in its vertex bytes, which the producer
reads: `prove_diffuse_alpha` sets `DrawCall::diffuse_alpha_one` when every whole vertex of the run has D3DCOLOR alpha
byte 255, and it scans only a draw the rule could use (`wants_diffuse_alpha_proof`: colour kept, alpha from DIFFUSE, a
test that passes on 1.0), which keeps the scan to the volumes. `xd3d8`'s back runs it where it records the
fixed-function run, on bytes that are in its cache (the resident guest block or the packet's view); the renderer
would read the arena copy uncached (84 KB a title frame, about a millisecond on the Vita's render thread). The field
sits in `DrawCall`'s padding after `prim`, so a draw keeps its size. A recording does not store it: the reader
proves it again from the recorded vertices (`frame_record.cpp`), so the format stays version 1. The GXM rule
(`fragment_work_unobservable`) takes a certified test as it takes no test, and the renderer counts both in
`GXM fragment-free draws: <n> without a fragment program, <m> of them alpha-certified`. The output is unchanged, as
for D4.14; kept by pass rule 3 on the device, with probe images of the volumes compared against the build before.

*First device run (2026-10-20, p28gpu 77b840fa against p26gpu 47a3ea38, GPU live metrics group 1, fast_route213):*
GPU active fell 14.78 to 11.29 ms a frame in the garage, 12.17 to 10.74 in gameplay and 20.33 to 18.64 in the title
(fragment jobs 45.62 to 30.84, 44.99 to 31.02, 44.18 to 37.64 ms summed over the cores), with 36,840 draws run
without a fragment program, all alpha-certified. But the probe images were wrong: the stencil shadows were gone (68% of
frame 1300's pixels and 49% of frame 1581's differ; two p26 runs are identical to each other). The volumes still bound
their alpha-test program, disabled. The SDK's rule is about a program that *holds* a discard, not one whose discard
never fires (graphics guide: do not disable a program that discards); the GPU takes the draw's pass type from the bound
program, and a disabled punch-through program lost every fragment, stencil update included. D4.14's draws were safe
only because none of them had a test. So a draw run without a fragment program now binds the magenta miss program
(`ProgramCache::fragment_free`), which never discards, reads no interpolant and needs no fragment block or texture;
the libgxm shim test checks the binding and fails without it.

*Result (2026-10-20, p29gpu 9a1c997b against p26gpu in the same session, GPU live metrics group 1, the D4.15 bank
staged beside fc5's as `ux0:data/jsrf/gxm-bank-d415.bin`):* both probe images equal the p26 run's pixel for pixel
(frames 1300 and 1581; the shadows are drawn). Two p26 runs on different sessions differ from each other at these
frames, so a probe is compared only within a session. GPU active fell 14.73 to 11.31 ms a frame in the garage (fragment
jobs 45.72 to 30.89 ms summed over the cores), 12.16 to 10.74 in gameplay (45.00 to 31.10) and 20.28 to 18.66 in the
title (44.19 to 37.73). The title's rate is unchanged (24.27 against 24.23 fps: its CPU threads bound it); the garage
went from 34.13 to 36.16 fps in this GPU-timing build. Group 0 on p28gpu: no partial render in any window, the
parameter buffer's peak 3.4 MB of 16 MB (title). Kept.

**D4.16 The culling test (2026-10-20).** The SDK's GPU checklist warns that the GPU culls a triangle only after it has
shaded its vertices, so a draw wholly off the screen costs its vertex shading and the render thread's work for
nothing. The census measures it (`FrameCensusCulling`, the report's `culling` objects): a triangle draw whose every
vertex lies outside one plane of the clip volume (x > w, x < -w, y > w, y < -w, z < 0, z > w; a triangle whose
vertices share one half-space lies in it whole, whatever the signs of w) draws no pixel. Positions are a
pre-transformed draw's own, a fixed-function draw's (x, y, z, 1) times WORLD x VIEW x PROJECTION, and an NV2A draw's
from the CPU path (`lower_native_vertex_draw`); every vertex of the run is checked, a superset of those drawn. On
fast_route213 (deterministic, `--renderer null`), all 445,344 triangle draws had positions (none unknown):

| Window | Draws a frame | Wholly outside | Vertices shaded | By the outside draws |
|---|---|---|---|---|
| intro 121-1111 | 5 | 0.2 | 513 | 55 (10.8%) |
| heavy 1171-1441 | 573 | 73.5 | 166,485 | 13,924 (8.4%) |
| garage 1531-1621 | 79 | 24.9 | 35,307 | 7,847 (22.2%) |
| gameplay 1681-2941 | 72 | 12.0 | 33,805 | 2,668 (7.9%) |

The GPU's share is small where the GPU is not the limit (the title is bound by its CPU threads). The render thread's
share is larger: 73 of 573 heavy draws is 13% of its per-draw work. A renderer can skip such a draw only from a bound
it can afford per draw, which an NV2A draw's positions are not (they need its program), so culling is not built
until the census shows which programs' positions are an affine transform of v0 that a cached bounding box can carry.

**D4.17 Scene and pass-type switches (2026-10-20).** The SDK's GPU checklist names two kinds of switch that cost the
GPU. A scene ends with a store of its surfaces and the next begins with a load. Inside a scene, a primitive that does
not discard, drawn after one that does, makes the ISP flush all: a stall until the flushed pixels are shaded.

*Scenes.* On fast_route213 every frame is one pass on the back buffer (census `scenes_per_target_size`: 4,494 passes in
4,494 frames, no render target), so the GXM renderer runs two scenes a frame: the game's on the 640x480 back buffer,
then the present (M17-D13), which scales it into the 725x544 rectangle of the 960x544 display. That hand-off is the
frame's only switch. It cannot go without moving the scaling: drawing the game straight into the display buffer means
drawing it at 725x544, 1.28 times the pixels in the game scene where the present shades 394k once, and the display's own
scaler takes only 480x272, 640x368 or 720x408 buffers (SDK Display reference 7.2), whose 4:3 picture is smaller than
640x480. Its price is now measured: the GXM GPU window line gives the last scene's fragment time, the present's
(`gpu_live.cpp`). Every frame also begins with no clear ("clearing nothing" in `--replay-describe`): its tiles start
from the background object, which loads the last picture, and hidden-surface removal removes that wherever an opaque
draw covers the pixel (SDK graphics guide, "background object"), so the load is the game's own choice and stays.

*Pass types.* The census counts them with the renderer's own decisions (`FrameCensusPassTypes`, the report's
`pass_types`): a draw is masked when its compiled program discards (the fragment key's `certified_alpha` is not
Always: M17-D20's certificate did not hold), without a fragment program under D4.14 and D4.15, blended when its blend
reads the target, and opaque otherwise; a flush all is a masked draw followed in its pass by an opaque or blended one.
On fast_route213, a frame:

| Window | Opaque | Masked | Blended | No fragment program | Flush alls | Sorted |
|---|---|---|---|---|---|---|
| heavy 1171-1441 | 0 | 540.5 | 0 | 36.0 | 0 | 0 |
| garage 1531-1621 | 22.6 | 52.2 | 0 | 4.4 | 2.4 | 0 |
| gameplay 1681-2941 | 22.0 | 45.8 | 0 | 4.0 | 4.1 | 0 |

The game keeps its alpha test (GREATER 0) on for nearly every draw, blended ones included, so the switches are few and
reordering draws would remove at most 4 a frame. The title's draws keep their test for a real reason: in frame 1300,
209 fixed-function draws pass M17-D20's material and vertex checks and fail only on their textures, which hold
transparent texels (cut-outs), and its 240 NV2A draws are outside the certificate. Nothing here is built.

**D4.18 What is left on the title's game thread (2026-10-20, measurement only).** The p30/p31 Razor captures of main
(heavy 1171-1441, 41.2 and 39.6 ms a frame) split the game thread into translated code 12.7 ms over 631 functions (the
hottest 0.5 ms: 0x00159650, a dispatcher of five virtual calls through the device wrapper at 0x00265110), native hot
paths 7.7 ms, decompiled functions 6.8 ms and the D3D front 9.4 ms (`plan_draw` 2.4 ms, of which about 1.5 ms waits on
the first load of each draw's index list; the head prefetch does not hide it, and the range cannot be remembered across
frames because the XDK's index-buffer Lock is inline, so a rewrite is invisible). The decompiled matrix functions wait
on their input loads, not on arithmetic. Clocks are already at their maximum (ARM 444, GPU 222, crossbar 166 MHz).
`__udivsi3` and `memcmp` in the game thread's library share belong to the mixer, the recorder and the renderer
(rank.py classes library functions by name). A count of translated calls (a counter in a build directory's generated
header, never committed; fast_route213 deterministic, run-for 20 against 24 s, about 240 heavy frames) gives about
26,000 direct and 7,900 indirect calls a heavy frame; each spills and reloads the eight registers through `Cpu` on both
sides, about 30 to 40 cycles, so register passing between translated functions is worth about 1.5 to 2.5 ms of the 40,
at the cost of every override, bridge and native hot path's signature. Nothing is built from this section.
That bound is lower on the Vita: the ARM procedure call standard passes four integer arguments in registers (r0-r3) and
returns two (r0-r1), so with `Cpu&` in r0 at most three of the eight x86 registers could cross a call in machine
registers (EBX, ESI, EDI, EBP and ESP would still go through `Cpu`). Of each call's 16 spills and reloads and the
callee's 16 loads and stores (49,137 call sites and 8,982 entries in the translation), about a third would go: roughly
0.5 to 0.8 ms of the title's 40 ms game thread, too little for a change to every function signature. It is not
specified further.

*The other cores slow the game's own code (2026-10-20, device, p31cpu, one session).* With Direct3D recording as normal
the title ran at 23.91 fps; with `--d3d-discard` (the game runs the same code; the front returns after its counters, so
the recorder, the render thread and the GPU have almost nothing to do) at 34.16 fps, the draw phase 35.51 against 18.39
ms a tick. The front's own share explains about 7 of the 12.5 ms a frame. The rest is the game's code running faster:
per frame, all translated functions together took 18% fewer samples (5,724 against 4,672), the native collision gather
26% fewer, 0x00159650 28% and 0x0006E130 26% fewer, 0x00154360 4% (Razor PC samples over the 3 s captures, divided by the
frames each captured). So about 4 to 5 ms of the game thread is interference from the work on the other cores. The GPU
reads CDRAM for textures, the resident mirror, the parameter buffer and the display, and main memory only for the
uniform slots (about 0.9 MB a frame) and indices (about 0.5 MB), too little bandwidth for 18%; the likelier cause is the
recorder's and the render thread's working sets evicting the game thread's from the shared L2. Unconfirmed: the ARM
performance counters (scePerfArmPmon, per thread) would count the game thread's cache refills per frame in both modes.
A `--renderer null` run is no control (7.05 fps: without the gxm renderer the NV2A programs run on the CPU).

*The game thread's PMU (2026-10-20, device, a diagnostic snapshot 646a8e34 never committed: the census selected six ARM
PMU events on the game thread and read them at the heavy window's ends).* Normal against `--d3d-discard` in one session
(23.66 against 36.09 fps): data-cache stall cycles 3.60M against 1.54M a frame, about 4.6 ms of extra stall at 444 MHz,
which is the interference above; linefills from another core's cache 1,751 against 1,089 a frame, too few to matter.
The normal run read 0 for the L1 refill, access, memory-linefill and eviction counters (the Razor sampler likely shares
the PMU; the discard run read 54,062 refills, 4.04M accesses and 59,119 memory linefills a frame). So the extra stalls
are memory misses, not core-to-core sharing: the other threads' data displace the game thread's in the shared L2, or
their traffic slows DRAM. The largest cached stream known is the NV2A constants: about 750 KB a heavy frame copied by the
recorder into `VertexDrawDataPool` slots and again by the render thread (`copy_run`) into the GPU's uncached slots. A
design that writes the rows once, from the recorder, into GPU-readable uncached memory freed after the GPU's fence,
would remove both cached copies and the render thread's 4 ms copy. It is the next candidate; the pool's slots cannot
simply move to uncached memory, because they also hold the `shared_ptr` control block, whose counts use exclusive
loads and stores.

*The constants are not the cause (2026-10-20, device, a diagnostic snapshot d5829c81 never committed: neither the
recorder nor the render thread copies NV2A constants; wrong picture, timing only).* Against p31cpu in one session the
game's translated code took 5,583 against 5,740 samples a frame, 3% fewer, of the 18% the discard run removed (the rate
fell to 17.10 fps: the garbage constants made the GPU's work explode, 20 ms a frame of fence waits). So the 750 KB of
constants are a small part of the interference, and the direct-to-GPU design above is not justified by it. What the
discard run also removes, and this one does not: the recorder's packets and `DrawCall`s (about 0.7 MB a heavy frame of
cached records the recorder writes and the render thread reads), the render thread's own tables and keys, and the
GPU's work. Which of them displaces the game thread's data is narrowed below.

*Not the render thread, the GPU or the ring (2026-10-20/21, device, p31cpu against snapshots in one session each).* With
`DrawEmitter::draw` returning at once (snapshot b8a51103, never committed: the render thread does no per-draw work, 3.88
against 27.88 ms a frame, and the GPU draws nothing; the recorder records as normal) the game thread stayed at 39.26 ms
a frame and its translated code took 3% fewer samples (5,559 against 5,760), the same as the constants check. The
recorder ring at 512, 128 and 64 KiB (`--d3d-ring`) gave 23.83, 23.80 and 23.52 fps and a game thread of 41.38, 40.44 and
40.51 ms, the smaller rings only making the front wait for room (42, 1,216 and 2,806 waits). What remains of the 18% is
what `--d3d-discard` removes on the game thread's own side and on the recorder's: the front's reads of each draw's index
list and vertex views, its packets, and the recorder thread's reads of the same guest bytes and its `FrameList` records.

**D4.19 Fixed-function draws wholly beyond a side of the screen are not drawn (2026-10-20).** D4.16's census found
93% of the title's wasted vertex shading in fixed-function draws (40 of 327 a frame wholly outside the clip volume, 12,900
of their 126,800 shaded vertices), whose clip position the renderer can compute: the fixed program's clip x, y and w are
(x, y, z, 1) times WORLD x VIEW x PROJECTION as row vectors, passed through unchanged (`fixed_vertex_cg.cpp`). The GXM
renderer (`DrawEmitter::culled`, `gxm/m17/fixed_cull.h`) skips such a triangle draw of a resident run before any key,
program, uniform, texture or GPU work: the object-space box of the run's positions (kept, as the bounds scans are, until
`resident_epoch()` moves; the mirror's 664 copies for 595,363 resident runs on fast_route213 say the runs stay put) has
all 8 corners with w above 2^-10 and beyond the same side plane by 2^-10 x (|x| + |w|) + 2^-20. x - w and its kin are
affine in the position, so every vertex is beyond the plane too, and a triangle in that half-space shows no pixel on
the Xbox (D3D clips to the viewport the clip volume maps to). The near and far planes are not used, nor any corner at or
behind the camera (GXM's W clamp, M17-D4), nor a run with a non-finite position, an arena run (its bytes are uncached)
or an NV2A draw (its positions need its program). `GXM culled draws: <n> wholly beyond a side of the screen` counts
them.

*Result (2026-10-20, not kept):* exact on the device (probe images at frames 1300, 1400 and 1581 equal to the build
before, pixel for pixel; 23,212 draws culled over the route), but no measured gain. Render thread 31.06 against 30.40 ms
a frame (Razor CPU builds p32cpu and p31cpu, one session: the box test on all 327 fixed-function draws costs about what
skipping 40 saves); GPU live metrics (p32gpu against p29gpu, one session): the title's vertex jobs 31.54 against 32.24
ms a frame summed over the cores and its GPU active time 18.50 against 18.66, the garage and gameplay unchanged within
noise. Pass rule 3 keeps nothing that small, so commit 02ddf4c7 was reverted; the design above stands if a heavier
fixed-function scene needs it.

### M18-D4a: remove recording work before moving it (Task T2a)

The frame-prep review concluded "prefer levers that remove work rather than move it" (L1167). The previous revision
built each candidate only when run e predicted at least E in a goal window. Run e was not made on the device; T0b's PC
dry run of the counts build and S15 decide the list instead [profile §9, §10]:

1. **Allocation-free `VertexDrawData`** (T2a.1). The `shared_ptr` node, the object and the constants vector of each
   NV2A draw (`libs/rhi/src/vertex_payload.cpp:153-180`) come from a pool instead of newlib's heap.
   - S15 priced the three allocations at 3.17 µs a draw, and the M17 census counts 244 NV2A draws a heavy frame and 18
     in gameplay: 0.77 and 0.06 ms a frame, below E in the goal windows. It is built because D4's back may take nothing
     from newlib's heap on the draw path after frame 600 (D4.6), so it is held to pass rules 2 and 4, as D5 is.
   - A draw's `VertexDrawData` outlives its recording's reset: the FrameQueue moves a dropped frame's target passes,
     draws included, into the next frame (`FrameList::absorb_resources`), and a renderer may keep one. So the pool is not
     rewound with a recording. Its slots are reference-counted through `std::allocate_shared`, and the last owner, on
     whichever thread, returns a slot to its class's free list, a lock-free stack that any thread pushes and only the
     producing thread pops (no ABA: a node is popped only by that thread, and slots are never freed).
   - Two classes of slot: up to 32 constant rows, and up to 192. T2a.1 measures the rows per draw on the PC routes
     before it sizes them. A draw the pool cannot hold falls back to the heap and is counted.
   - T2a.1's measurement (jsrf-native, deterministic, GPU vertex recording, `fast_route213.txt` and
     `rokkaku_stage.txt`): NV2A draws bind 11 rows (20,480 draws), 13 (288) or all 192 (414,099: the programs that
     address the constants relatively), and at most 212 small and 810 full draws are alive at once. The pool holds 1.5
     times that, 320 small and 1,216 full slots, reserved at CreateDevice: 4,096,000 bytes on the Vita (640 and 3,200
     bytes a slot, the control block, the object and its rows). That is about 4 MB, not the 1 MB this section first
     expected, because most NV2A draws bind all 192 rows; it replaces the heap's own peak of about 2.6 MB of live draws,
     so the heap's margin shrinks by about 1.5 MB (`host_native/vita/budget.h`).
   - One slot holds the shared_ptr's control block, the `VertexDrawData` and its rows (`std::allocate_shared` with the
     pool's allocator), so a pooled draw makes no allocation. The returned slots go onto a lock-free stack that the
     producer empties whole with one exchange when its own list runs out, so no node is ever popped one by one.
   - `VertexDrawData::constants()` returns a view with `data()`, `size()`, `front()`, `operator[]`, `begin()` and
     `end()`, so its readers, `libs/rhi/src/gxm/m17/uniform_plan.cpp` among them, compile unchanged and no
     emitter-digest input (`libs/rhi/cmake/gxm_build_identity.cmake`) changes: the format-4 bank stays valid.
2. **A faster shadow compare** (T2a.2). `same_bytes` (`libs/xd3d8/src/draw_snapshot.cpp:16`) compares the 1,096 shadow
   bytes in 2.23 µs a draw (S15): 0.16 ms a tick in gameplay, 0.19 in free roam, 0.25 in garage skating and 1.29 in
   heavy. It stays on the front under D4, which compares to decide whether to send a snapshot, and the back takes the
   generation from the packet instead of comparing again (D4.1). On ARMv7 it becomes a NEON compare, 16 bytes a load,
   with an exit at the first differing 64-byte block; elsewhere the portable loop stays. If the NEON loop reaches about
   0.7 µs (unmeasured), it saves about 0.1 ms a tick in gameplay and 0.9 ms in heavy, below E outside heavy. It is held
   to pass rules 2 and 4.
   - The block compare is a template over its four lane operations (`snapshot_blocks_equal`, `draw_snapshot.h`): NEON
     lanes on ARMv7 (`vld1q_u8`, `veorq_u8`, `vorrq_u8` and a fold), portable lanes in the tests, so every host tests
     the logic the Vita runs at every offset and alignment. This WSL has neither qemu-arm nor an ARM Linux cross
     compiler (T2a.2), so the NEON lanes are checked in the Vita object's disassembly (four unaligned `vld1.8` loads,
     three `veor`, three `vorr`, the fold and one branch per 64-byte block, then the 8-byte tail) and on the device by
     T3.8's microbenchmark.
3. **Within-frame run dedupe: not built.** The PC counts put the duplicate raw-run bytes at 0.022 MiB a tick in
   gameplay, 0.038 in free roam, 0.056 in garage skating and 0.045 in heavy: 0.07-0.18 ms at 3.2 ms/MiB, below E in
   every goal window. Those counts ran vertex programs on the CPU, so they leave out the device's NV2A runs; T5's counts
   on the T4 build may reopen it. The previous revision's design (raw runs only, keyed by stream Data, lo, hi and
   stride, reset at Swap and at the tick check, with its own tracer gate and `--dedupe-check`) is in this file's
   history and in `notes/2026-10-18-m18-design-review.md`.

4. **The recorder trim (M22-D1).** The Razor census of the title's heavy window (p46cpu, 2026-10-23) puts the recorder
   thread at 14.2 ms of the 17.5 it is scheduled for. `rhi::copy_run` (2.65 ms) is the render thread's (the gxm
   renderer's slot copies; `tools/razor/thread_rules.csv` listed it under the recorder by name), so the recorder's own
   rows are the ones below; each change is exact (frame digests and hash logs equal to the old code's on the PC, in
   `inline`, `deferred` and `thread`, with `--renderer null` and with `--renderer gles2 --gpu-vertices`):
   - **The rebasing index copy** (`rebase_indices`, `index_range.h`): a direct indexed draw whose smallest index is not 0
     was rebased one index at a time through a stack buffer (`write_indices`, 1.64 ms). Now 32 indices a step in NEON
     lanes, stored in order in 64-byte pieces straight into the arena, with the largest result kept in lanes.
   - **Batched release and publication** (`RingChannel::back_loop`, `PacketRing::release_deferred` and
     `flush_released`): `release` and `back_published` cost five barriers a packet (`PacketRing::release` 0.78 ms,
     `Handshake::back_published` 0.66). The back now gives packets back to its own copy and publishes the ring position
     and its progress once every 16 packets, when it runs out of packets, when the front waits for its progress
     (`Handshake::front_waiting`, a relaxed read), and before the two packets that wait on the frame queue
     (OpenFrame, Present). A stale position only understates the room the producer sees, and every wait the front can
     be in is covered by those four points, so a front waiting for room or for the end waits at most 16 packets more.
   - **One pass over a draw's constants** (`rhi::gather_constant_rows`): the pool slot's rows are gathered with NEON and
     the bounded verdict (`note_rows`, 1.04 ms) is taken in the same pass, with the destination lines hinted ahead (a
     slot is cold: about 8 us a draw for 160 rows). The generation does not repeat enough to share rows: of 112,000
     NV2A draws of `fast_route213`, 11% have the shader and constants of the draw before (measured on the PC).
   - **Tried and not kept: constant rows as deltas against a shared base** (2026-10-24, local branch
     `claude/rt-delta-parked`). A draw named a shared copy of the register file and carried the rows that changed since it
     (13.7 on average on the PC route, a base every 11 draws), with the rows laid out per thread on the render side. On the
     device (heavy window, overlap) the recorder did not move (`gather_constant_rows` 2.65 ms became
     `create_deferred_delta` 2.79: a new base is 61 cold lines to write, and the title's heavy scene needs one far more
     often than the route's average) and the render thread rose 28.4 -> 30.2 ms (laying the rows out from a base the
     recorder had just written: 3.3 ms, 58% on the base's loads, cross-core lines). `copy_run` fell 1.1 ms, as the
     renderer's block copy then read hot rows. What a draw's 2.5 KB of constants cost is the lines that cross from the
     recorder's core to the renderer's, and fewer draws' worth of them did not cost less.
   - **`--gxm-validate=on|off`** (default off): the gxm renderer validated every frame (`rhi::validate`, 1.15 ms a frame
     of the render thread); the frames the recorder makes pass it, which the null renderer and the tests check. Device:
     render thread 28.35 -> 26.93 ms, core 0 96.7% -> 93.6%, 29.29 -> 30.16 fps (heavy window, overlap, p54cpu against
     p58cpu).
   - **Indices written once: already so.** The gxm renderer draws an index run where it lies in the frame arena
     (`IndexSource::ArenaIndices`, draw_vita.cpp), the GPU-read uncached memory the recorder writes, so there is no second
     copy to remove; the 2.3 ms is the uncached write itself (87% of `rebase_indices_blocks` samples sit behind its stores).
     Identical index lists within a frame are 14% of draws and about 1.5% of bytes, not worth a dedupe.
   - **The fixed-function matrix memo**: 89% of 172,000 fixed-function draws have WORLD0, VIEW and PROJECTION equal
     to the draw before's, so the two 4x4 products are kept (`fixed_function_program`, 0.58 ms).
   - **A moved draw** (`FrameList::draw(DrawCall&&)`): the call is moved into the frame list, so a vertex program's
     `VertexDrawData` is not copied (and destroyed) with two atomic operations a draw.

The eager copy is not a D4a item: it moves work, so it is part of D4.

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
| game: the guest thread whose start routine is `0x00147FB4`, which runs the main loop `0x00013F80` (the XBE entry thread creates it and then waits: 0.00 ms a frame in T0b's census) | 96 at Xbox NORMAL, 80 at HIGH, 64 at TIME_CRITICAL (inside CRI's lock), 120 at LOW | one CPU, G: CPU0 or CPU1 (`--game-cpu`), because CPU2 holds libgxm's display queue (M17-D14). T0b's census cannot split CPU0's foreign load from CPU1's while nothing is pinned [profile §5], so T3's device runs choose | individual |
| render: created by `main` with this placement (below) | 96, set after SDL and audio start (160 before) | the other of CPU0 and CPU1 | individual |
| timer/DPC | 112, as today (`libs/xkrnl/src/ke_timer_dpc.cpp:228-236`) | CPU2 | individual |
| timer/DPC with `--draw-thread overlap` (spec M19-D5) | 72 | the game thread's CPU (the draw thread has CPU2: 96, alone) | individual |
| timer/DPC with CPU3 (`--cpu3`, the CPU3 amendment below), overlap or not | 112 | CPU3 | individual |
| libgxm display queue | libgxm's | CPU2 | |
| every other guest thread: CRI vsync, ADX server, save threads | TIME_CRITICAL 129, HIGH 140, NORMAL 160, LOW 180 (LOW was 191) | all | common |
| xkrnl's 1 kHz tick thread | 160 | all | common |
| SDL audio | 159 | all | common |
| D3D recorder | 191, the lowest, also while the front waits on it (T4.6: a boost to 128 made the mix clock late); a desktop raises LOW to NORMAL then (D4.6) | all | common |
| D3D recorder with CPU3 (`--cpu3`) | 191, and it never spins | CPU3 | common |

**The CPU3 amendment (2026-10-27).** The user: "We have 4 cores we can use. We have capunlocker. Make use of the 4th
core." This reverses the cores-0-2 steering [facts §8] and the "a fourth core" row of the rejected table.

- CPU3's mask bit is VitaSDK's `SCE_KERNEL_CPU_MASK_SYSTEM` (`0x00080000`, `psp2/kernel/cpu.h`). A stock kernel refuses it
  to an application when the thread is created. CapUnlocker (GrapheneCt, v1.4, a `*KERNEL` taiHEN plugin) makes
  SceKernelThreadMgr's affinity check return 0 (`main.c`, `isIllegalAffinity_patched`). `xplat_cpu_usable(3)` creates a
  dormant thread with that mask to ask, and deletes it.
- `--cpu3 auto|on|off`, PS Vita only, with m18. `auto` is the default there: CPU3 is used when the kernel allows it.
  `on` requires CPU3 and stops the run (exit code 2) when the kernel refuses. `off` keeps the three-core layout.
  `resolve_cpu3` (cli.h) decides before boot, and the log names the outcome (`thread layout: CPU3 ...`).
- Two rows move, overlap or not:
  - The timer/DPC thread runs at 112 on CPU3. Under overlap it then stops preempting the update on the game thread's
    CPU, and CPU2 stays the draw thread's alone.
  - The recorder runs at 191 on CPU3, below the DPC thread, so it no longer takes the idle time of CPU0-2.
- The recorder never spins on CPU3. MH3's notes say why: the system's network stack runs there, and a busy thread on
  core 3 stalled an online login for about two minutes [facts §8; `m18-mh3` notes, "Core 3 needs CapUnlocker"].
- Every other row stays. The common queue's threads keep mask 0 (CPU0-2), because the probe asks only about CPU3's own
  mask. `--recorder-cpu` still pins the recorder where it says.
- Kept by the device: an ABA of `--cpu3 auto` against `--cpu3 off` within one session, serial and overlap, on the
  Razor thread table.
- **Device result (2026-10-27, `c1cpu`, the Razor sampling build, sessions c3-s62 and c3-s63, ABA in each, catch-up 3):**
  - The log showed `thread layout: CPU3 in use`. The census put the timer/DPC thread (1.97 ms a frame) and the
    recorder (2.84 ms) on CPU 3.
  - Frames 1171-1441, which at catch-up 3 are a light scene (72 draws): 59.9 / 48.0 / 59.9 fps (on / off / on). With
    CPU3 off the render thread waited 9.56 ms a frame for its frame, and 0.15 / 0.34 ms with it on.
  - The heavy flyover by ticks (t1350-1620), serial: 13.1 fps at 38.3 ticks/s / 13.5 at 34.1 / 15.3 at 38.3.
  - The same window under `--draw-thread overlap --overlap-skip-draw on`, at the default tick budget (one tick a job):
    19.6 / 13.3 / 17.3 fps.
  - Kept, `auto` by default.

What follows from it:

- Game and render are never preempted by anything in the common queue, and they never share a core with each other.
- The ADX server, now at 180, preempts the recorder. This answers the frame-prep review's blocker: a LOW stage sharing
  a non-preempting queue with the ADX server (`notes/2026-10-17-m17-frame-prep-design.md:1168-1170`).
- When the game thread blocks, its CPU runs common-queue work, the recorder included, until the game thread wakes and
  preempts it.
- The kernel keeps each thread's Xbox increment (`ThreadContext::base_priority`, `ps_thread.cpp:40-46`), and the guest
  reads priorities only through the kernel. Only the host level changes, so nothing the guest can read changes. T3
  checks this with a doctest over `KeQueryBasePriorityThread`.
- The previous revision named the XBE entry thread as the game thread. T0b's census shows the entry thread idle and the
  main loop on the thread it starts at `0x00147FB4` [profile §5]. The host passes that start routine to xkrnl, because
  the game's addresses are the host's knowledge, as `kGameObjectPointer` is (`host_common/pacing/draw_tick.h`).

**Changes.**

- `xplat_thread_create_placed(fn, arg, stack, name, xplat_placement)`: a role becomes a priority and a mask through
  `sceKernelCreateThread` on the Vita, called by xplat itself, because SDL's Vita thread creation passes priority 0 and
  mask 0 (`SDL_systhread.c:74-82`). Desktops create through SDL, map the level and ignore the mask. xplat records every
  UID it creates, for the census.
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
- `--game-cpu 0|1` (Vita, with `--thread-layout m18`) picks G; the render thread takes the other of CPU0 and CPU1.
- Without `--thread-layout m18`, every thread keeps today's priority and CPUs (the render thread as above), the
  recorder's idle spin is off, and `--d3d-recorder thread` is refused on the Vita (D4.5).

**Thread log.** This is T3's device check, replacing the table above as a claim.

- At boot and in every census window, the host logs `thread <name>: priority <p>, cpus <mask>, queue <individual|common>`
  for every thread xplat created (the render thread among them), the process main thread and SDL's audio thread.
- The values are read with `sceKernelGetThreadInfo` (`currentPriority`, `currentCpuAffinityMask`).
- Threads the process cannot name, such as system threads, show only as per-CPU busy time beyond our own threads' run
  time.

**Audio counters and thresholds.** They are committed in T0a, so base has them. Pass rule 5 uses them.

| Counter | Source | Threshold |
|---|---|---|
| Late mix ticks | The mix clock DPC's due time, against when it runs (`libs/xdsound/src/mix_engine.cpp:22`, `:98-111`) | No tick later than the larger of 10 ms and the latest tick among base's runs of the same session, on any route. T3.8's base reached 10.75 ms on fast_route213 (`notes/2026-10-19-m18-t3-device.md` §3), so the previous revision's flat 10 ms failed base itself, as the ADX maximum's did. |
| Underruns | SDL's get-callback asks for more bytes than are queued (`additional_amount > 0`), after the first 2 s of output | 0 on every route. |
| ADX wake-to-run latency | The kernel's timestamps at the server's `NtResumeThread` and at its return from `NtSuspendThread` (D1) | p99 within 1 ms of base, and max at most the larger of 16.68 ms (one field) and the largest max among base's runs of the same session. T0b's base runs reach 21-28 ms, against 1.2-1.6 ms with recording discarded [profile §7], so the previous revision's flat 16.68 ms failed base itself. |

**Device.**

- T3 measures this layout against today's (rules 2 and 5), with the game on CPU0 and on CPU1 (`--game-cpu`), all in
  one build. Its first session also measures base's σ in garage free roam and gameplay (five base runs each, pass rule
  3) and finds the device's frames for the garage window (M18-D0).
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

*Amendment (2026-10-19): function ordering first, from Razor samples.* The Razor capture of the Dogenzaka stage (w3,
eae7c7b0) put 22.6% of the translation's samples on the first eight bytes of functions (a fifth of all samples are the
translation's), the 742 functions it ran (1.07 MiB) spread over 5.4 MiB of text: instruction fetch at calls, which the
fallback above addresses without a profile build. So it comes first, and needs no libgcov: `tools/recomp/hot_list.py`
ranks the translated functions of Razor PC-sample captures, `recomp.py --hot-list` (`JSRF_RECOMP_HOT_LIST`) writes the
listed ones as `JSRF_RC_HOT` (`.text.hot.jsrf_recomp`, which GNU ld places ahead of `.text`), and `TRANSLATION_FORMAT`
is 8. The list stays outside the repository. Kept by pass rule 3 against the same commit's translation without it.
`JSRF_RECOMP_HOT_O2` (CMake, off by default; `scripts/vita_build.sh` passes it) is the second arm: the listed functions
also compile at `-O2` (GCC's `optimize` attribute, the level only), where the whole translation at `-O2` lost 5.4%.
*Result (2026-10-20, w7 against w7c: 19113a92's translation with and without a 551-function list from w3's heavy and
Dogenzaka captures, interleaved on the devkit):* heavy 23.59, 23.68 and 23.52 fps against 23.38, 23.49 and 23.52; the
Dogenzaka stage's frame 31.73 against 32.01 ms and its game thread 30.90 against 31.37 ms a frame (-1.5%). Small and in
the same direction in every pair; kept (it costs nothing at run time). The `-O2` arm (w8 against w8a, 6324159b,
interleaved): heavy 23.14, 23.02 and 23.23 fps against 23.73, 23.71 and 24.05, about 2.5% slower: the larger hot code
costs more instruction fetch than it saves. Rejected; `JSRF_RECOMP_HOT_O2` stays off. The same series measured the
collision gather's NEON qualification scan (c8e804ce; w8a against w7): heavy 23.73, 23.71 and 24.05 against 23.59,
23.68 and 23.52, kept.

*Clang (2026-10-20, measurement only, never built by the repository):* the same commit's translation (63acf26a, the hot
list placed) compiled by clang 18 at `-O2` (Thumb-2, NEON, hard float, `-fshort-enums` to match arm-vita-eabi-gcc's
one-byte enums, `-munaligned-access`, no frame pointer, `-ffp-contract=off`; no NEON or fused float arithmetic in its
objects) and linked with the GCC-built rest, against GCC `-Os` (w10l against w10c, interleaved): heavy 23.86, 23.99 and
24.07 fps against 23.79, 23.79 and 23.93; the Dogenzaka stage 31.27 against 31.41 ms a frame, its game thread 30.76
against 30.85. About 0.4%, inside the noise: the compiler alone is not MH3's gain, which came with ThinLTO and a
profile. Not adopted; a profile (this section's `use` arm) is the remaining compiler lever. The clang build was exact:
deterministic fast_route213 runs of both SELFs on the devkit, from the same warm snapshot, wrote identical hash logs
(10,791 frames; only the header's build identity differs). A device-to-device hash compare of two builds of one commit
is how a compiler arm (clang, a profile) is checked for pass rule 4.

*The profile and LTO arms, probed (2026-10-20, measurement only).* VitaSDK's libgcov is built without libc (its
`__gcov_init` and `__gcov_dump` are a bare `bx lr`, and it has no value profilers), so `-fprofile-generate` writes
nothing on the Vita. GCC's freestanding interface does work: `-fprofile-info-section=gcov_info` (with
`-fno-profile-values -fno-profile-reorder-functions`, whose helpers the library lacks) and, at the exit,
`__gcov_info_to_gcda` over `__start_gcov_info`..`__stop_gcov_info` with our own file callbacks wrote all 33 of the
translation's profiles (920 KB) from a Dogenzaka-stage run, and both `-fprofile-use` arms built from them without a
mismatch. They were not timed: the user stopped A/B series on 2026-10-20 for a profile-optimize loop (the hottest
game-thread functions from Razor captures, fixed and re-captured). LTO on the decompiled game code, the native runtime,
the D3D front and back and the final link (the translation left out) moved the title flyover's game thread from 40.79
to 40.39 ms a frame in one capture each, inside the captures' ±1 ms: not adopted. The profile's use arms, captured
on the title (docs/superpowers/notes/2026-10-20-m18-profile-loop.md): `-Os` 9% slower (the profile grew the code
10-13%), `-O2` out of memory before the title; GCC made no hot/cold split for this target in either. Rejected.

### M18-D7: runtime costs that T0b must confirm (Task T5)

Each item is built only past G3: its calls a tick (run e), times its per-call cost measured once on the device with
S15's harness, must be at least 0.3 ms a tick in a goal window.

- **Emulated TLS.** With VitaSDK GCC 15.2.0, `thread_local` compiles to `__emutls_get_address`. The sites are
  `libs/xkrnl/src/thread_context.cpp:17-21`, `libs/xkrnl/src/ke_dispatcher.cpp:19`,
  `host_native/runtime/guest_calls.cpp:46`, `libs/xd3d8/src/draw_recorder.cpp:302` (removed by D4.1) and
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
    - T6.5's row is superseded by its port's own measurement (D8's amendment of 2026-10-19): 0.06-0.14 ms a tick in
      the stage, 0.01-0.03 in heavy, under 0.01 in talk and free roam (estimates).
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
    - Resolved by T5.2's review (commits "Start guest code host code calls with fixed registers on both hosts" and
      "Write 0 over a host call's saved EAX and EDX on both hosts", M14-D10 amended): the input was host addresses.
      The hybrid host's call_guest switch started the routine with its own ESI (the host argument array, a host stack
      address that differs between runs) and other host registers, which the CRI glue's SetThreadPriority (0x00147CC0)
      pushed or left in a guest entry's save area, and 0x00067B60 copied that stale stack into the heap; the save
      area's EAX and EDX held what the last host function left, which differs between the hosts (M4b-R6). Both hosts
      now start such a routine with EAX its address and the other registers 0, and write 0 over the save area's EAX and
      EDX. On the merged tree (branch `claude/wt-m18-hotpaths`, 2026-10-19) jsrf-native matches the hybrid host's
      `--recompiled all` run of `save_game.txt` on all 5,995 frames, and `integration_native` now runs the route.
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

*Amendment (2026-10-19): two runtime library calls the Cortex-A9 pays for.* The Razor capture of the Dogenzaka stage
(on `fc6s`, the D4.11 build) showed the ARM EABI's division routines (`__udivsi3`, `__udivmoddi4`, `__aeabi_uidivmod`:
1.5% of the game's samples) and newlib's `rint` and `trunc` (0.5%). The A9 has no divide instruction and VFPv3 no
round-to-integral one. Both are now computed without the call, with the same results:
1. The translation's `div32` and `idiv32` (`game/recomp/ops.h`) divide in 32 bits when EDX is zero or EAX's sign, as
   after XOR EDX,EDX or CDQ (236 of the translation's 240 DIV and IDIV sites); otherwise in 64 bits as before.
   `tests/game/test_recomp_divide.cpp` checks both against the 64-bit arithmetic.
2. `game::round_to_int32` (the translation's CVTSS2SI and the decompiled code's) rounds with the 2^52 addition instead
   of `std::nearbyint`, and `truncate_to_int32` (CVTTSS2SI) with the cast inside its range check instead of `std::trunc`
   (`game/convert.h`, M10-D3's seam; a compiler with excess precision keeps `std::nearbyint`).
   `tests/game/test_convert.cpp` checks them against both functions on 40,000 doubles, and against the instructions on
   x86.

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

*Amendment (2026-10-19, plan T6.5): the task-tree walks, a candidate until pass rule 3.* The T6 profile called the
three functions recursive tree walks; only the update walks (`0x00011070`, `0x00011D00`) recurse. The draw walk
`0x000110A0` walks a run list, 17 calls a tick visiting 12,416 tasks in the stage and drawing 1,359, and with argument
bits 0x1110 keys, sorts and draws its tasks a second time in key order (`notes/2026-10-19-m18-task-walks.md` section
1). What was built:

- the sort list's four helpers, which close, are decompiled rows (`task::clear_sort_list`, `first_sorted`,
  `append_sorted`, `sort_descending`; 332 rows);
- the three walks are native hot paths installed as M16-D16's (`host_native/runtime/task_walk.h`): the rows they call
  bound at compile time after `game_row_matches`, the recursion and the translated `0x00011B90` through their slots,
  the task methods through `call_indirect`, each walk installed on its own. The draw walk reads a run-list task's next
  task before its tests and its stack arguments once between calls; both are the same dwords, because nothing in
  between stores.

It is exact by unit tests (the bodies against hand-worked sequences, and against the same bodies over the generic
bridges), every-call A/B of the four rows, the stage's scrubbed hash compare of every row against the original code,
`integration_native` and the hybrid host's `fast_route213.txt` and `save_game.txt` hash logs. Measured on the PC, the
native draw walk spends 2.7-5.6% less own time than its translation, the update walk 0.4-4.2% less and the late update
walk up to 9.5% more (about 1 us a tick): about 9 us a tick less in the stage. Expected on the device (estimate):
0.06-0.14 ms a tick in the stage, 0.01-0.03 in heavy and under 0.01 in garage talk and free roam, against the 1.60 ms
D7's re-priced table carried and G5's 0.48. That table priced a native port at half its translated time; this one's
translated time is the run list's memory latency, which an exact port keeps. The estimate is below pass rule 3's E
(0.64 ms in the stage), so the plan A-Bs it in one arm with T6.2 and keeps or reverts both by that arm.

*Amendment (2026-10-19, plan Task T6.2): the billboard group, and what a native hot path must remove now.* Since T5.1
every translated caller reaches a decompiled row through a typed bridge, so a native hot path no longer gains by
typing its helpers' crossings: a first T6.2 body that called the six helpers through their typed bridges, with the
registers written to the Cpu and read back around every call as the translation does, executed as many instructions
as the translation (callgrind, 588 against 584 a child) and ran slower on the PC. What a native body can still remove
is the crossing's round trip through the Cpu: its registers stay in locals, reach the Cpu only around the calls guest
code or another body can see (indirect calls, `0x000C29C0`) and at the return, and a helper row's typed bridge runs on
the locals themselves (`run_unobserved_typed_game_row_on`, `typed_game_row.h`), leaving the guest stack and the
registers as the bridge on the Cpu does; the helpers call no guest code, so the Cpu's stale registers meanwhile are
never seen. Two calls skip `call_indirect`'s lookup: `0x000C2FE0` calls `0x000C29C0` through its slot, and
`0x000C3A60` compares each child's +0x30 target with `0x000C2FE0` (all of them in the PC counts) and calls that entry's
slot, read at each call, which is what `call_indirect` runs for it. The three bodies are installed together, all or
none. Like every D8 port it is kept only by pass rule 3 in its target window, the stage; the PC measurements and the
estimates are in the T6 profile note's section 12.

### M18-D9: deterministic mode, `--ab`, hash logs and `integration_native`

M18 changes neither what guest code runs nor its order:

- D4 and D4a move or remove only host recording;
- D5 changes host priorities;
- D6 changes compilation;
- D7 changes the host runtime;
- D8 adds replacements under the usual exactness rules.

So every M18 mechanism is allowed under `--deterministic` and is checked there. Two exceptions:

- `--game-phase-timers` is normal mode only, because it installs the draw-tick game patch, and only runs without that
  patch are byte-identical (`draw_tick.h:22-23`);
- `--d3d-discard` is refused there.

**Why the recorder stays deterministic.**

- It is a host thread outside the run token, which admits only the guest threads the kernel starts
  (`libs/xkrnl/src/run_token.h:11-12`).
- It never needs the token: it calls neither the kernel nor guest code, and it reads no guest memory (D4.4).
- The front's waits (D4.3) wait only for the back's progress, and the back needs no token, so every wait ends. A wait
  moves no virtual clock and changes nothing the guest reads.
- `deferred` mode, with `--skip-draw-every`, runs every packet at the latest moment D4.3 allows.

**Other checks.**

- The M4b-D8 hash taken in Swap hashes guest memory only (`host/boot.cpp`'s `on_frame_presented`), which the back never
  writes, so it needs no wait for the back.
- `--ab` is unchanged, because xd3d8 is not a game row. D8's rows go through A/B as usual.
- `integration_native` runs in both `inline` and `thread`.
- D4a's trims change neither frame lists nor hash logs.

Lockstep cannot see the recorder's real lag or the effects of priorities. Pass rule 5 checks them, with D10's
counters and the audio counters.

### M18-D10: options, statistics, documentation

| Option | Rule | Default |
|---|---|---|
| `--d3d-recorder inline\|thread\|deferred` | `deferred` needs `--deterministic` (exit code 2). On the Vita, `thread` needs `--thread-layout m18` (exit code 2, D4.5). On desktops `thread` runs with the back's idle spin off. | Vita: `thread` with a GPU-vertex renderer (gxm, or gles2 with `--gpu-vertices`) under `--thread-layout m18` (T4.6 passed). Elsewhere: `inline`. |
| `--frame-digest-log <file>` | `--deterministic` only, both hosts (exit code 2 otherwise, or when the file's folder does not exist): a line per finished frame, a digest of the bytes `--record-frames` writes for the frame itself, taken before the FrameQueue so a dropped frame still has its line; the identity check of D4.9 (plan T2a.0) | off |
| `--d3d-ring <KiB>` | the packet ring's size: a power of two from 64 to 16384; used by `thread` and `deferred`; exit code 2 outside that range | Vita: 512 (T4.6's sweep: `notes/2026-10-19-m18-t4-device.md`). Desktops: 16384 |
| `--d3d-copy prefetch\|plain` | the front's copy of a packet's views in `thread` and `deferred` (D4.10): NEON with a PLD 256 bytes ahead on ARMv7, or memcpy; the same bytes either way, and memcpy for both off ARMv7; exit code 2 otherwise | `plain` (D4.10's device result) |
| `--d3d-resident on\|off` | draws name quiet vertex buffers in place (D4.11); `on` needs `--renderer gxm` or `null`; exit code 2 otherwise | Vita with gxm: `on`. Elsewhere: `off` |
| `--recorder-cpu any\|0-3` | PS Vita, with `--d3d-recorder thread`: pin the recorder thread to one CPU (the user installed CapUnlocker so that CPU 3 is usable; `xplat_cpu_usable` probes it), or let it float (`any`); exit code 2 otherwise | `any` |
| `--gxm-gpu-live <0-3>` | Razor GPU live metrics (2026-10-19, the user's rule that every device build gets a CPU and a GPU profile): a GPU-timing build with `LIVE = 1` in host0:hud_settings.ini collects `sceRazorGpuLiveSetBuffer`'s results once a frame and reports each `--gxm-scope-windows` window's GPU frame time, active time, vertex and fragment job time, scenes and the group's counters (`gxm/m17/gpu_live.h`) | off |
| `--gxm-resident-mirror=on\|off` | resident vertex runs drawn from copies in a CDRAM pool (D4.13) | `on` |
| `--game-phase-timers` | normal mode only (exit code 2 with `--deterministic`) | off |
| `--d3d-discard` | measurement only; refused with `--deterministic`, `--probe-frames` or `--record-frames` (exit code 2) | off |
| `--thread-census <windows>` | Vita only (exit code 2 on a PC build); from M17's F0 | off |
| `--thread-layout default\|m18` | Vita | `m18` (T3 passed: plan Task T3.8, `notes/2026-10-19-m18-t3-device.md`) |
| `--game-cpu 0\|1` | Vita, with `--thread-layout m18` (exit code 2 otherwise): the game thread's CPU; the render thread takes the other | 1 (T3.8: the better free-roam median) |
| CMake `JSRF_VITA_PGO=off\|generate\|use`, `JSRF_VITA_PGO_DIR`, `JSRF_VITA_PGO_OPT=os\|o2`, `JSRF_VITA_LTO` | Vita build | `off` |

New log lines:

- every 600 frames and at exit, in every mode (a count the mode does not have reads 0):
  `d3d recorder: <mode>, ring <KiB> KiB, packets <n> (<MiB> MiB), check points <n>, waits: room <n> (<ms> ms), oversize <n> (<ms> ms), lag <n> (<ms> ms); boosts <n> (<ms> ms), timeout wakes <n>, log drops <n>, back block peak <bytes>, scratch peak <bytes>, vertex pool peak <small>/<full>`;
  The front is the only writer of its counts (packets, bytes, room, oversize and lag waits), so they are plain integers
  it increments, published to the line's reader with relaxed stores once a Swap: an atomic read-modify-write per
  packet is an `ldrexd`/`strexd` loop on ARMv7, and heavy sends about 5,200 packets a tick. Packets go to `send` by
  reference and are copied once, into the ring;
- every 600 frames, at every census window's edge and at exit, how the two sides woke each other (D4.10), as of the
  frame the last Swap published, so a window's counts are the difference of the lines at its edges:
  `d3d recorder wakes: frame <n>, check points <n>, posts <n>, held posts <n>, back sleeps <n>, front waits <n> (<ms> ms), timeout wakes <n>, oversize <n> (<MiB> MiB)`;
  the other two recorder lines are logged at the windows' edges too;
- every 600 frames and at exit, the must-be-zero counters (D0 rule 5):
  `d3d recorder faults: lost wakes <n>, foreign entries <n>, back heap allocations after frame 600 <n> (pool <a>, scratch <b>, block <c>)`;
- with `--frame-digest-log`, one line a frame in its file: `frame <n> <16 hex digits>`;
- the recorder thread registers with the census as `d3d recorder`, and the census's `game acquire` waits are the
  producer's: the recorder's in `thread` mode (D4.1);
- when each thread starts, and in census windows: `thread <name>: priority <p>, cpus <mask>, queue <q>`;
- every 600 frames and at exit:
  `audio: late mix ticks <n> (max <ms> ms), underruns <n>, adx wake p50 <a> p99 <b> max <c> ms`;
- with the timers: `phases: ...` (D1);
- per window: `scene <window>: draws <n>, runs <MiB>, file <path>`;
- the pacing line gains `, tick <k>` (`host_common/frame_stats.cpp:41`).

The README documents each option and log line, and the PGO build.

AGENTS changes:

- "Never call run() from any thread but the game thread" becomes "the recording thread";
- "Workers only read the draw's guest vertex bytes" becomes "the draw's vertex bytes through its view" (direct or
  staged, D4.2);
- `libs/xd3d8/src/vertex_workers.h:34-35` is updated to match;
- a new xd3d8 rule covering the split (the front decides, the back produces), the ownership table, packets and views,
  `xd3d8_back` and its include fence, immutability (D4.4), the back's logging through the front, its pools, scratch and
  private allocator, the FrameQueue's lock only while boosted, and that the back reads no guest memory and writes
  nothing the game can read;
- the thread table and its priorities, and that on the Vita the render loop runs on a thread `main` creates (D5).

### M18-D11: what M18 does not do

- **The pipelined guest draw, the guest worker, parallel object draws, renderer levers.** Renderer levers are M17-D12
  and D23.
- **Exact catch-up.** That would mean running the game's draw on skipped ticks and dropping only the recording. D4
  makes it a small step: on a skipped tick the front would still make every decision and send every packet except the
  draws' own, so the back's state, the texture and target bookkeeping and the FrameList's textures stay in step with the
  guest. Dropping a texture packet would desynchronize them, and rhi already requires that texture commands are always
  moved (`libs/rhi/include/rhi/rhi.h:110-114`). The facts note shows that running the draw keeps every write on
  the game side (`notes/2026-10-16-m16-full-speed-facts.md:160-169`). It would cost the draw's guest time on every
  skipped tick, so it is left for a later milestone.

## Plan tasks

| Task | Work | Tests | Device | Needs |
|---|---|---|---|---|
| **T1** | **Done**, on main at `8a45369`: D3's table-jump rules, the demoted starts, the host's skip, the coverage guard, and the routes `tests/integration/inputs/garage_free_roam.txt` and `rokkaku_stage.txt` (which stays in the garage: now `garage_skate.txt`, and the stage route is `dogenzaka_stage.txt`); `notes/2026-10-18-recomp-table-coverage.md` | D3's fixtures and translator tests; the routes by hand on the PC (D3, "Verification") | Moved to T0b | |
| **T0a** | **Done**, on main at `da091d8`: D1's committed instruments: the census, GPU-limit signals, `--game-phase-timers`, `--d3d-discard`, the audio counters and CRI timestamps, the scene signature, the pacing line's tick; both committed routes in `integration_native`. | CLI tests and refusals; census aggregation on synthetic samples; `FrameQueue::wait_stats`; timer accounting on a fake clock; the audio counters on synthetic due times and callbacks; `integration_native` on both routes | none | D5a landed |
| **T0b** | **Stopped by the user after nine runs** (2026-10-18): S15, a calibration run, round 1 of runs a-c; run e's counts build as a PC dry run; `notes/2026-10-18-m18-t0b-profile.md`; G1. Not made: T1's device check, rounds 2-5, runs d and e on the device, U, σ | | S15 and nine runs | T0a |
| **T2a** | The frame digest log and the identity baseline (T2a.0); D4a's two trims: the `VertexDrawData` pool, the NEON shadow compare | Doctests; frame digest logs and hash logs identical to T2a.0's baseline on the six routes | With T3.8's session: against base, pass rules 2 and 4 | T0b |
| **S14** | **Skipped** on the user's ruling (M18-D1) | | | |
| **T3** | D5: placement in xplat, xkrnl roles, the render thread that `main` creates on the Vita, SDL audio's callback, the thread log, `--thread-layout`, `--game-cpu` | Role-mapping doctests; `KeQueryBasePriorityThread`; the Vita frontends against SDK shims; the callback's priority and UID on a desktop stand-in | This layout against today's (rules 2 and 5), game on CPU0 and CPU1, in one build; base's σ in free roam and gameplay; the garage window's device frames; the thread log matches the table; the render thread's input and display | T0b |
| **T2** | D4.1-D4.5 and D4.7-D4.9 without the thread: the layouts header, `xd3d8_back` and its fence, `ShadowView` and `BackState`, the packets and the ring, the split of every entry into its front and back parts, the texture and target bookkeeping on the front, the frame's lifecycle on the back, the back's logging and the retire path, `inline` and `deferred` mode, `--d3d-ring`, the entry check | Doctests; byte-identical hash logs, probes and frame lists against base on the six routes, in `inline` and in `deferred`, plain and with `--skip-draw-every 2` and `3`; the include fence | `inline` against base: rule 2 | T2a, on the user's ruling |
| **T4** | D4.5's `thread` mode and D4.6: the recorder thread, the handshake and its counters, the boost, the back's pools, scratch and private block, the log lines | D4.9 in full, the stress test under qemu-arm where installed | `thread` against `inline` with D5 on, pass rule 3 in garage free roam; the ring sweep; the counters at 0; a sampled run for T5 and T6 | T2, T3 |
| **T5** | D7 items above G3, from run e's counts on the T4 build | Unit tests where code changes | A-B per item | T4 |
| **T6** | D8 ports, one sub-task each, ranked from a sampled run of the T4 build (heavy's update and draw ranked separately) | AGENTS decompile rules; A/B; `integration_native` | A-B per port | T4 |
| **T7** | D6: S16, `generate`, training, `use`, both `PGO_OPT` arms, the LTO arm | `tests/cmake/vita_pgo/` | The device hash log against the PC's; A-B per arm | the rest |
| **T8** | D0 on the final build; README, AGENTS, spec status | Full suite on both presets, portable check, Linux and Vita builds | D0's runs; the whole-branch `sdd-reviewer` review | all |

## Expected gains (all estimates)

Revised after T0b. The base row is T0b's measured base frame (median fps of the base runs [profile §6]). The recorder
row is the indicative prediction for eager in `thread` mode [profile §10]: its low end copies the runs at S15's cold
rate, its high end at the warm rate. Garage skating has no X (its discard run was stopped), and the stage has no route.
Ports are at 10% of their sample shares. PGO is shown as its range, but planned at 0.

| Lever | Gameplay | Garage free roam | Garage skating | Heavy |
|---|---|---|---|---|
| Base, T0b | 20.87 ms (47.91 fps) | 24.84 ms (40.25 fps) | 25.61 ms (39.05 fps) | 94.6 ms (10.57 fps) |
| D4a: the `VertexDrawData` pool, the NEON compare | about −0.15 ms | about −0.2 ms | about −0.2 ms | −1 to −1.7 ms |
| D4 recorder (eager, `thread`) | −3.2 to −6.0 ms | −3.2 to −6.1 ms | not estimated; its 3.30 ms of waits for recording storage move to the recorder | −22 to −36 ms; the recorder then needs 38-48 ms a tick |
| D5 placement | 0 to −0.5 ms | 0 to −0.5 ms | 0 to −0.5 ms | about 0 |
| D7 runtime | 0 to −0.5 ms | 0 to −0.5 ms | 0 to −0.5 ms | 0 to −2 ms |
| D8 ports | −0.2 to −1 ms | −0.2 to −1 ms | −0.2 to −1 ms | −0.5 to −3 ms |
| D6 PGO (planned at 0) | 0 to −1.5 ms | 0 to −1.5 ms | 0 to −1.5 ms | 0 to −6 ms |
| **Result, game thread** | 12.7-17.3 ms | 16.5-21.2 ms | | 52-71 ms, or the recorder's time if longer |
| **Shown, with the render thread's 15.7-16.6 ms a frame** [profile §5] | 58-60 fps | 47-60 fps | | 14-19 fps |
| With `--catch-up 3` | full speed | full speed | full speed (base's 25.6 ms frame is inside S ≤ 34-38 ms; unmeasured) | about 23-29 ticks/s (an unpresented tick costs at least heavy's 24 ms update) |

Pass rule 1 in gameplay needs about the upper half of the recorder's range and the render thread at most 16.68 ms a
frame. In garage free roam it needs the recorder's upper end plus about 1.5 ms from D5-D8, and the render thread's
16.5 ms leaves almost no margin. The user's direction of 2026-10-18 (14:50) keeps heavy as a game-thread target for
later ports [profile, header].

## Risks

- **A cold copy on the front.** If the vertex runs are in no cache at the call, the front's copy costs S15's cold rate
  (3.69 ms/MiB, 3.8 ms a tick in gameplay) and the recorder moves only the low end of its range [profile §10]. Today's
  append reads the same bytes, so this is no worse than today; the copy prefetches 256 bytes ahead, and T4 measures the
  front's draw phase.
- **The recorder's CPU time.** The recorder is one thread. In gameplay and free roam its 6-8 ms a tick fit CPU2's idle
  time; in heavy it needs 38-48 ms and becomes the limit unless it also finds CPU0 and CPU1 idle. The one-frame lag lets
  it use the next update's time, the common-queue placement and the boost give it any free CPU, and the front never
  spins (D4.6). T4 measures it (the census's `d3d recorder` row and the `lag` waits).
- **The render thread is the next limit.** G1's first condition held: the render thread executes 15.7-16.6 ms a frame
  in gameplay and garage free roam [profile §5]. However fast the game thread gets, those windows show at most the
  render thread's frame rate. Renderer levers are M17-D12 and D23, outside M18 (D11).
- **One frame of latency.** The one-frame lag lets a frame reach the render thread up to one frame later than today
  (D4.3). It is the price of drawing frame N while the front end handles frame N+1.
- **Bus interference.** The recorder's uncached appends slow the game thread's memory-latency-bound code: S6 measured
  +44-103% on a pointer chase while copying ran flat out. Run c measured no game-thread cost at real volume in gameplay
  and the garage [profile §4]; heavy is unmeasured, and T4's device runs measure the real back.
- **A packet that is not self-contained.** A packet that kept a pointer into front state or guest memory would change
  a frame's picture, never the game's state. `xd3d8_back`'s include fence rules out guest memory, and `deferred` mode on
  the six routes, which runs every packet a frame late, checks the rest (D4.4, D4.9).
- **Priorities and shared locks.** A role mapping could delay CRI or audio, and a recorder preempted while it holds a
  lock another thread needs would stall that thread. The audio counters must hold (pass rule 5), T3 measures the layout
  before the recorder uses it, the boost keeps a waiting game thread from sitting behind a low-priority recorder, and
  the recorder takes only the FrameQueue's lock, boosted, and no heap on its draw path (D4.6).
- **The render thread off the main thread (Vita).** SDL, the renderer and input move to a thread `main` creates (D5).
  SDL takes the first thread that initializes it as its main thread, and T3 checks input and display on the device
  before the layout becomes a default.
- **Scene alignment.** A device run can land in a different scene than the PC's. The scene signature rejects such
  runs. It rejected T0b's garage window (frames 1531-1621), which T3.8 re-selects, and no committed route reaches a
  stage (M18-D0).
- **PGO tooling on the Vita.** gcov paths, counter races and memory. The probe comes first, and function ordering is
  the fallback.
- **Untested routes.** Police, bosses and multiplayer may reach code the PC routes never ran. D3's live-row default
  reaches any table row, and the coverage guard fails the build for a target reached through data with no
  translation. The cases the guard does not require are listed in `notes/2026-10-18-recomp-table-coverage.md`.
- **Devkit state.** Every comparison follows the measurement note: reboot first, and interleave the runs in one session.
