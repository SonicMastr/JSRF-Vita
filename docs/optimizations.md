# JSRF optimization guide

This is the central record of what the port changes, why it changes it, and
what the measurements actually establish. It follows the organization of the
[Monster Hunter port's optimization guide](https://github.com/Grarak/mh3-wii/tree/main/docs/optimizations),
using JSRF's own code, contracts and Vita measurements.

Updated: 2026-10-16 (the section below); the history that follows it is from 2026-10-15. Committed snapshot: `codex/m16`, through `ace6cb6`;
native decoder/key-search implementations below are current working candidates.
The current working change removes GLES2 NV2A numeric admission and automatic
CPU vertex fallback at the user's request. Focused tests pass. Exact host shader
preparation resolved the observed cold-compile stalls for24captured pairs;
actual JSRF274 renders the title scene and reports16557GPUdraws/0CPUfallbacks.
The sampled CPU trace exposes remaining recording/submission/validation costs.
Native-uniform caches276/278 regressed actual CPU scopes and were removed;
constant-classification bookkeeping removal remains in clean280. Its actual135s
run completed with71979GPUdraws/0CPUfallbacks; native-uniform scope23.312ms/1701calls
returns to baseline. Separate renderer means70.353vs72.534ms are not an FPS gain. Focused106tests/39298assertions pass. GPU271 high/high
retains152.914ms and has zero correlated frames. Separately, official Razor HUD
live CSV279 measured late mean vertex/fragment job sums0.664/20.864ms across27
reports; these include HUD jobs and are not additive frame latency or per-draw
timings. No FPS improvement is qualified.
See [GPU-only result270](superpowers/notes/2026-10-14-m16-gpu-only-result.md).

## Production build and full speed (2026-10-16)

The production Vita build is now the repository alone. The private build417
chain (the repository plus about 18 hash-pinned CMake overlays) is folded into
readable source with tests, and its pins, probes, counters and private markers
are dropped (spec M16-D13 to D16). Measured on the devkit in the warm
fast-route213 window unless noted; each change is compared with the build
before it, so the percentages do not add.

| Change | Spec | What it saves | Measured |
|---|---|---|---|
| Translation reaches memory directly (`DirectMemory`), `Cpu&` restrict, loop barriers | M16-D9 | Reloads of the guest base and write hook after every guest store; the out-of-line hook-checking `store32` | Game thread 48.895 -> 45.230 ms a frame (-7.5%); with restrict 44.836 and 45.520 ms (-8.3%, -6.9%). Hash parity: `integration_native`, Linux GCC and Clang |
| Translation at `-Os` on the Vita | M16-D13 | Instruction-cache and code-memory pressure: text about 9.8 MB against 12.5 MB at `-O2` | `-O2` measured 47.269 against 44.836 ms (+5.4%): rejected |
| Clocks 444/222/222/166 MHz, set after the renderer | M16-D10 | The GPU ran at 111 MHz and paced the frame | Warmed 17.45 -> 29.49 fps (+69%); game thread -20.7%; render-thread wall 78.5 -> 20.9 ms a frame |
| Dispatch page index | M16-D9 | The binary search over 8,942 entries on every indirect call | Game thread -3.8% and -6.1% (two pairs); `call_indirect` 2.52% -> 1.10% of samples; 3.8-4.0x faster lookups on the desktop (`tools/dispatch_bench`) |
| Swap waits for flip n-2, as the original | M16-D11 | Up to a field of pacing wait per frame (10-11.8 ms on the game thread) | Production build: warmed gameplay 29.97 (the old two-field cap) -> 34.23 fps; intro and menus 44.8 -> 59.92 fps (full speed) |
| The fold: production vitaGL archive (`build_vitagl.sh production`), direct compressed uploads, shader-cache namespace, state cache on, native collision 0x000163D0 and attachment 0x00015520, radix pass 0x00012A20 as game code | M16-D14 to D16 | The private chain's 25.5 s preboot collision probe and its instrumentation | Stage B on the device: all four native installs log, clocks 444/222/222/166, boot to the native installs in about 3.9 s |

Gameplay at 34 fps still plays at about 57% speed: JSRF runs one logic tick
per presented frame (the [full-speed facts](superpowers/notes/2026-10-16-m16-full-speed-facts.md)).
Logic catch-up restores the speed but changes the game: the draw steps
RNG2 and gates particle spawns (spec M16-D12). The user approved it on
2026-10-17, and it is implemented as `--catch-up <n>` (default 3 on the Vita,
off with `--deterministic`); the on-device effect on game ticks a second is not
yet measured.

Stage B's first run on an empty shader cache compiled the generic combiner
interpreter pair for about 300 s at renderer start, and a gameplay pair later
stalled the render thread for 35 s, which tripped the game's own fatal-error
path (`JSRF_FATAL.ERR`). A production install ships, seeds
(`JSRF_VITA_SHADER_SEED_DIR`) or warms its cache before play (spec M16-D15).
No warmed frame-rate baseline of Stage B is recorded yet; it differs from the
measured private build in its archive, shader optimization level and Razor.

Also in the tree, not yet measured on the device:

- Draw recording (`libs/xd3d8`): the per-draw accessors are inlined, a draw's
  state snapshot is reused when the guest bytes 0x0019DEE0..0x0019E327 and the
  host inputs compare equal (68% hits on the PC title run; versions bumped by
  setters are never trusted), the frame's data is gathered straight into the
  frame arena in one copy, and `Shadows::in_region` no longer accepts an
  address that wraps (0xFFFFFFFE passed before).
- `JSRF_GLES2_NONDEPENDENT_READS` (spec M16-D2b, default OFF): offline
  psp2shaderperf counts the two retained direct combiners at 53 and 44 cycles
  instead of 79 and 71; `GLES2 generic fragment draws: <n> of <total>` counts
  the draws still on the interpreter.
- `JSRF_FAST_VERTEX_LOWERING` (spec M16-D3a; default ON for the Vita, OFF on
  the desktop presets): bounded NV2A arithmetic behind a per-draw finiteness
  proof on the render thread, 3.4x fewer compiled vertex instructions at O1 and
  6.1x with O3
  ([vertex cost note](superpowers/notes/2026-10-16-m16-gpu-vertex-cost.md),
  [default switch](superpowers/notes/2026-10-17-fvl-default.md)).

Adopted in the fold, from the private trials below: index validation 288
(`libs/rhi/src/index_bounds.h`), zero-base index recording 333, the collision
stores 342 (native collision gather 0x000163D0), the attachment simulation 369
(native 0x00015520), and the radix pass 186 as decompiled game code
(`task::radix_pass_descending`, row 318).

## Latest measured and qualified work (2026-10-16)

Native material preparation388 passes364 synthetic cases on the Vita:92 lookup,
128 native-helper and144 whole-function cases, including40 external callsites
and full ARM FPSCR comparisons. It fuses18 resource-query seams and5 helper
seams in41BF0. First matched timing shows1.15% less material CPU outside draws and1.02%
less scheduled game-thread CPU per frame. One pair does not establish a
repeatable gain; see [timing and limits](superpowers/notes/2026-10-16-m16-native-material-timing.md). Evidence: Desktop/jsrf-razor folders
JSRF-Razor-GLES2-gpu-only-measurement-v394-printf-whole-20261016 and
JSRF-Razor-GLES2-gpu-only-measurement-v394-seams-20261016.

The opaque-alpha scan398 preserves all225280 Vita numeric comparisons and
reduces repeated position checks while retaining per-vertex UV validation.
Actual input census397 identified cache hits and costly early-rejection setup.
Against the retained slower396 candidate, two instrumented comparisons measure
13.57-15.58% less scan CPU and3.16-6.13% less render-thread CPU. Frame wall time
is1.92-3.79% higher, so no FPS gain is claimed. Counts do not establish identical
geometry. Candidate398 is now integrated byte-for-byte from the Vita-qualified,
measured source; prior candidates remain preserved.
See [whole-frame costs and repeat limits](superpowers/notes/2026-10-16-m16-whole-frame-costs.md).

Three O3 fragment programs match original pixels in four exact-input prefix
replays, but visible contributions cover only2,10 and8 pixels respectively.
This is narrow correctness evidence, not general shader qualification or a
performance gain. See [prefix results](superpowers/notes/2026-10-16-m16-o3-prefix-qualification.md).

## Current game-thread target attribution351/352

Two completed JSRF hardware diagnostics identify the remaining update work.
The late0009E910 body costs2.266ms/update, including0.455ms model preparation
and0.263ms for its fixed21-point pose loop. The early sound-manager path costs
1.298ms, concentrated at the001185C8 virtual call(1.269ms); its scalar
parameter-update loop is only0.0066ms. These inclusive diagnostic costs select
the next investigation; they are not further optimization gains. Different
marker coverage prevents a production comparison. Both raw maximum-buffer
CPU captures and their matching images are retained in Desktop/jsrf-razor.
See [task-update attribution](superpowers/notes/2026-10-15-m16-task-update-attribution.md)
for exact scope, source semantics, results and artifact identities.

[Sound publication353/354](superpowers/notes/2026-10-15-m16-audio-publication.md)
resolves the manager and measures deferred commit at0.686ms/update. Preparing
voice states before one mixer-lock acquisition fixes partial old/new committed
groups;47 audio tests/780 assertions pass on both desktop architectures. Actual
JSRF354 completes with zero CPU vertex fallbacks. Commit measures0.669ms in the
first comparison, but larger variation in other scopes prevents a repeatable
performance claim. Raw CPU, matching symbols and the comparison remain on
Desktop/jsrf-razor. No cumulative original-versus-current CPU reduction has been
measured; the separate stage percentages below must not be added.

[Attachment attribution355](superpowers/notes/2026-10-15-m16-attachment-simulation.md)
selects full simulation15520 for the next native rewrite:0.870ms/update inside
0.964ms attachments, against0.422ms model preparation and0.240ms pose. Fourteen
complete updates are ranked on the owning game thread. The extra layer-motion
calls were unobserved, not free. Actual JSRF completes180seconds with zero CPU
vertex fallbacks; raw CPU and matching symbols remain in Desktop/jsrf-razor.
These inclusive diagnostic costs are not another performance improvement.

The complete native attachment candidate passes188 host/ARM fixtures, including
guest stack, helper order and full FPSCR. Its matched actual JSRF comparison
359/360 does not support adoption: simulation costs0.901ms/update in the control
and0.948ms in the candidate; total game update is9.840 versus9.827ms, effectively
unchanged in this one capture per image. Both include13 complete updates with
identical scopes and route. The candidate stays private. The control capture
succeeded after the open Razor CPU window released its process lock. Both raw
captures, matching symbols and the comparison remain under Desktop/jsrf-razor;
see the attachment note for exact evidence and limitations.

The regression led to specific fixes: inline original stack pushes/stores under
the existing null-observer contract, then call the nineteen owned native helper
signatures directly without constructing GuestFrame. Every guest stack byte,
argument/output alias and numeric operation remains covered. Combined368 passes
188 full-state comparisons on the Vita, including full FPSCR and errno. Actual
369 then reduces simulation to0.615ms/update (31.74% below control) and whole
update to9.648ms (1.96% lower) in the first comparison. Its180-second JSRF run
completes with88,822GPUdraws/zeroCPUfallbacks. Repeat371 uses the identical
SELF/ELF and completes with88,192GPUdraws/zeroCPUfallbacks. Its14 complete updates
measure simulation0.639ms/update (29.08% below control) and whole update9.569ms
(2.75% lower). Across the two candidate windows the local simulation reduction
is29.08–31.74%, and whole-update reduction1.96–2.75%. The control still has one
capture window; these inclusive CPU savings are not cumulative device usage or
FPS gains. Raw captures, matching symbols and comparisons remain available.
**Adopted (2026-10-16):** 369 is the native attachment simulation 0x00015520 in
`host_native/runtime/attachment_*`, installed at boot (spec M16-D16).

The [exact missing-pair follow-up291–293](superpowers/notes/2026-10-15-m16-shader-stall-identity.md)
captures the later cold shader's genuine identity and prepares it offline with
the existing translator/compiler and verified arithmetic options. Actual293
loads it from cache, advances through frame2041 and completes180seconds with
91719GPUdraws/zeroCPUvertexfallbacks. No whole-game shader coverage or FPS gain
is implied. Its later-scene max-buffer CPU trace has matching SELF/ELF in
Desktop/jsrf-razor; GPU timing qualification remains separate.
The target is stable 60 FPS on the Vita. **That target has not been achieved.**
Recent normal-scheduled late-title profiling runs report roughly 5–6 FPS;
earlier garage measurements use different routes and cannot be substituted
for the difficult title scene. Short probes, compiler cycle estimates and
instrumented captures are not production frame-rate qualifications.

## Largest measured costs now

The latest native draw split320 identifies raw FVF vertex copying (47.535ms
across672draw-interface calls) and indexed NV2A compaction (about39ms outside
the FVF branch) as larger targets than fixed-state matrix preparation (4.203ms).
The qualified native5C840 record traversal reduces local per-call CPU2.046%
and2.580% in322 and its repeat. Dense compaction bypass324 reduces NV2A recording
CPU18.266–22.222% per call against those controls; total recording across the
control-weighted draw mix falls8.104–10.330%. Its extra vertex preparation cost
is included. The same-image repeat gives18.948–22.871%lower NV2A recording CPU
and8.886–11.093%lower across the weighted draw mix. The bypass is now in source;
244recording/native cases pass. Public330 validates both native activation paths
in JSRF with90,083GPUdraws/zeroCPUfallbacks and restored device configuration.
Its metadata census finds no conservative two-copy FVF gather candidates among
129,860eligible draws; that proposal is deferred. Zero-base index recording333
removes staging, rebasing and payload initialization before overwrite. Actual334
and its same-image repeat reduce index-copy CPU42.5–43.1% for FVF draws and
81.5–82.3% for NV2A draws; full control-weighted draw recording falls6.9–8.5%.
The change is now in the public recorder, with245recording/native tests passing
(adopted).
Production already vectorizes index min/max, so explicit-NEON331 is deferred.
These are
instrumented local CPU results, not FPS or GPU-time improvements. Raw captures
and own SELF/ELF are retained. Pointer-only FVF snapshot reuse is unsafe because
writable Data aliases have no complete version tracking; measure draw density
before choosing a raw gather. Detailed evidence follows in the game-thread note.

Frame attribution338 identifies update123E0 as the largest observed cost outside
object drawing. Its child split339 ranks collision1D920 at5.069ms/update,
object11D00 at3.075ms and object11070 at2.702ms, including descendants.
Collision split340 then attributes98.6% of that collision CPU to static geometry
163D0, at5.077ms/call. Source mapping341 points to packed-triangle stores and
coordinate gathering; its aggregate samples are hints, not source-line timings.

Private342 removes repeated absent-write-observer checks from the packed loop.
Every scratch/output write remains, and an installed observer retains its
dynamic per-write checks. Both implementations pass356 oracle cases under GCC,
Clang and ASan/UBSan, including full guest memory/state and hook mutation.
Actual343 and its same-image repeat reduce observed geometry CPU11.0% and8.3%,
to4.518 and4.655ms/call. The complete update falls5.7% and4.6%, to10.598 and
10.719ms/call, against340's11.235ms. Both JSRF runs complete with zero CPU vertex
fallbacks, matching images, raw CPU traces and restored device configuration.
**Adopted (2026-10-16):** 342 is the native collision gather 0x000163D0 in
`host_native/runtime/collision_gather.*`, installed at boot (spec M16-D16).
Independent gameplay windows differ in geometry population, so these CPU means
do not qualify a production FPS gain.

Matrix investigation344 finds that this Vita build uses scalar Float4/VFP.
Its compile-gated NEON prototype changes no active code and has no measured
gain. Global NEON activation would change subnormal arithmetic. Batch-only
scalar arithmetic345 with final NaN repair passes51,172 arithmetic/full-FPSCR
and420 alias/stride comparisons in actual JSRF346 on the Vita. It removes
repeated per-step payload selection while preserving grouping, all four lanes
and numeric status. Actual JSRF347 and its same-image repeat then reduce full
update CPU to9.894–9.980ms, a direct11.17–11.94% reduction against340's11.235ms
with both342 stores and345 matrix arithmetic active. Geometry falls from5.077ms
to3.821–3.828ms, or24.61–24.74%. Relative to the already faster343 controls,
the matrix stage reduces update CPU5.83–7.70% across the four window pairings.
Both180s runs complete with zero CPU vertex fallbacks, raw CPU traces, own
SELF/ELF and restored device configuration. Keep345 for subsequent private Vita
trials; public integration remains. These are observed update-path CPU costs,
not a combined overall-device CPU percentage or production FPS result.

Promotion348 puts that exact batch arithmetic into the main matrix source,
with comments changed for permanent use. Four new regression cases cover49
assertions for bit patterns and writable aliases. The forced-scalar matrix
runner passes11cases/148assertions and rejects cached matrix rows, canonical
NaNs and an explicitly fused first add. The portable check passes GCC, Clang,
the FMA-capable build and ARMv7 compilation; AArch64 is skipped because its
toolchain is absent. The production Vita build is warning-free and produces
the exact same SELF and ELF as both347 hardware runs, so existing raw captures
and ARM qualification apply to the promoted executable. No redundant third
hardware run or additional performance improvement is claimed.

All current optimization work targets the game thread. The latest contained
callback capture302 attributes469.587of479.379ms in object traversal110A0 to
virtual methods, leaving9.792ms outside them. Entries82770 and74CB0 have the
largest inclusive costs (287.430and154.031ms); these overlap and are not added.
The next large target is their model/material preparation and draw traversal.
The narrower native animation/math fusion301 lowers mean animation-root CPU
4.797% versus299 in independent diagnostic windows; the same-binary repeat
improves5.032%. The largest same-count bucket improves4.346% and3.256%.
Integration review remains pending; neither result qualifies a whole-game gain.
Raw captures, own SELF/ELF and limitations are retained on Desktop/jsrf-razor.
See [game-thread investigation](superpowers/notes/2026-10-15-m16-game-thread-costs.md).
The next304 contained split narrows the choice:81860's shared material/animation
children occupy222.415of300.587ms; the small7EA80 record routine is only11.150ms,
so its tested rewrite is deferred.6B6A0 occupies119.662ms including downstream
callbacks and only1.947ms inside animation. Actual308 follows those callbacks:
47690 alone occupies116.008ms beneath6B6A0, leaving3.349ms outside callbacks.
Defer the outer-loop rewrite; follow47690's table-selected material methods
and the shared41BF0 material program. These nested diagnostic
totals overlap and are not estimates of removable instruction cost.
310 selects496E0 as the dominant table method:113.423ms/252calls.313 follows
its per-record5C840 work into draw interface159650, which occupies92.119ms/
627calls in that instrumented window. Its downstream virtual calls still need
attribution; rewriting a small wrapper cannot claim those savings. Public
animation-walker startup guards pass32related tests. Actual315 was rejected
before capture because its retained startup did not enable the walker. Corrected
317 verifies activation in actual JSRF and completes180seconds with90,639draws
and zeroCPUvertexfallbacks. Its raw CPU capture and matching SELF/ELF are retained
on Desktop/jsrf-razor. This validates integration; it is separate from the
earlier301 CPU comparison.

The main game CPU path is the leading measured limit in the late-title scene.
The control CPU283 records the main guest thread scheduled for 93.320% of its
1,112.8 ms capture interval; the render thread is scheduled for 46.380%. These are separate
thread occupancy measurements on a multicore CPU, not percentages of frame time.

| CPU283 named helper | Share of process PC samples |
|---|---:|
| Translated `store32` | 6.03% |
| `native::run_game_row` translation/native bridge | 4.75% |
| RHI frame-list validation | 3.34% |
| Translated indirect-call dispatch | 2.94% |

These helper samples are not full caller-subtree costs. Replacing whole hot
loops with native code can remove repeated stores and crossings together, but
the capture does not attribute all helper samples to a single game subsystem.
Renderer scopes still average 71.441 ms across seven complete scopes. The separate
GPU279 live reports measure vertex/fragment job sums of 0.664/20.864 ms; those
sums include HUD jobs and overlap, so they are not GPU frame latency. High-rate
GPU271 still has no correlated frames and cannot rank individual draws.

[Native collision investigation](superpowers/notes/2026-10-15-m16-native-collision-cost.md)
identifies repeated selector validation inside the private native collision
candidate. Trial283 completed with 77,642 GPU draws and zero CPU vertex fallbacks;
its six sampled frame bars average 171.206 ms versus 173.728 ms in281. The native
function's PC share falls from 1.524% to 1.094%. These independent short windows
do not establish an FPS gain, and the candidate remains private. That local
reduction does not by itself solve the broader translated CPU cost.

[Exact frame-validation source profiling](superpowers/notes/2026-10-15-m16-frame-validation-cost.md)
locates 19,182 of its 22,080 samples (86.875%) in the repeated index scan. The
existing compiler already emits NEON for aligned input; scalar code accounts
for 66.019% of validate's samples. Alignment frequencies are not established.
Resource-table copies are a separate cost outside this function. None of these
source associations is a projected FPS saving.

The working index-validation candidate288 replaces the alignment-gated scan
with bounded unaligned NEON loads and one maximum reduction, retaining structural
checks and skipping scans only when every possible uint16 index fits. Actual
JSRF288 completed135seconds with78878GPUdraws/zeroCPUfallbacks. Its initial
validation scope averages6.380ms versus9.941ms in283 (6versus7complete scopes);
renderer averages67.511versus71.441ms. Frame bars174.485versus171.206ms establish
no overall FPS gain. Focused143664assertions, ASan/UBSan143620assertions and
actual ARM143620comparisons pass. Repeat290 completes135seconds with77814GPUdraws
and zeroCPUfallbacks, validation6.464ms/7scopes and renderer67.854ms/7scopes.
Its six frame bars average168.966ms. Both candidate runs repeat the lower CPU
validation cost; overall FPS improvement remains unqualified. Text grows1858bytes
including the startup probe, with unchanged .bss and initializer placement.
**Adopted (2026-10-16):** the bounded NEON scan is `libs/rhi/src/index_bounds.h`,
checked by `test_index_bounds` in the portable tests (AArch64 under qemu and the
ARMv7 compile); the startup probe is dropped.

The separate specialized-entry286 experiment has a usable CPU287 title capture,
but its extended run stalled at a new runtime shader compilation. Its generic
bridge name disappears while specialized entries/helpers still consume4.099%
of samples. Code grows152326bytes, and no net FPS improvement is established.
The owned app was stopped and configuration restored. Later stop-synchronization
capture diagnostics are explicitly invalid. These experiments do not replace
the need to remove larger translated CPU loops and repeated draw preparation.

## Reading the statuses

| Status | Meaning |
|---|---|
| Implemented | Present in the committed source. Its stated tests/measurements apply; this does not imply whole-game 60 FPS qualification. |
| Conditional | Implemented behind an experimental option or backend-specific eligibility guard. |
| Private trial | Frozen outside the repository, with its own binaries and evidence; not the default implementation. |
| Rejected | Failed the performance, correctness or lifecycle requirement. Kept here to avoid repeating it. |
| Tooling | Improves measurement or iteration; not a game FPS optimization. |

The active Vita renderer is **vitaGL/GLES2**. The user's 2026-10-13 ruling
defers native GXM work and application GXM wrappers until draw counts and GL
usage are fixed. Profiling uses the driver's HAVE_DEVKIT/HAVE_RAZOR support;
CPU archives also use HAVE_CPU_TRACER. GPU vertices remain experimental:
the current `--gpu-vertices` path executes NV2A draws on the GPU and reports
missing programs explicitly; it no longer routes rejected draws to CPU execution.
Application cores 0–2 are the available CPU budget. No optimization here
requires core 3. Since spec M16-D10 the Vita runs at 444/222/222/166 MHz;
measurements before 2026-10-16 ran at the device's default clocks and compare
only with runs at the same clocks.

Jump to [native CPU work](#recompilation-and-native-cpu-code),
[shader work](#rendering-and-moving-cpu-work-to-shaders),
[memory and copies](#geometry-memory-and-bandwidth),
[threading trials](#threading-and-overlap-current-private-experiments),
[rejected experiments](#rejected-and-deferred-work), or
[iteration and profiling](#iteration-and-profiling-improvements).

## Current priorities

All current optimization focuses on the game thread. Numeric admission and
automatic CPU vertex fallback remain removed. Native game loops and repeated
translation/native call boundaries are the target; renderer-upload work is
deferred. [Actual JSRF296 and per-thread attribution](superpowers/notes/2026-10-15-m16-game-thread-costs.md)
retain the new CPU captures and explain why dropped game-thread PFT callgraphs
prevent a current parent-function ranking. Process PC shares alone cannot
assign those costs to a subsystem. CPU/GPU profiling workflows remain available.
Coarse game-region diagnostic297 now measures322complete model/animation
preparation calls at0x0005F0F0:66.991ms scheduled overlap out of650.688ms game
thread CPU, about10.30% in the sampled window. Its child traversal, native math
and callbacks need separate attribution before claiming a whole-loop saving.
This is tooling evidence, not an optimization gain.
Diagnostic299 fixes unaligned-label export corruption and measures the contained
split:88.044ms scheduled CPU in the walker outside handlers,1.244ms in handlers,
7.107ms in root setup outside the walker. This includes marker overhead; it is
not directly comparable to297's lighter instrumentation. Every walker/handler
fits a complete same-owner root. Native prototype0x0005E9B0 passes3,158 full-state
cases under GCC/Clang/sanitizers and rejects five deliberate regressions. Its
ARM text is204bytes smaller; actual CPU qualification is still pending. It keeps
installed math helpers, so their adapter costs remain. See the
[native hierarchy design](superpowers/specs/2026-10-15-m16-native-hierarchy.md).
Actual300 completes with90,478GPUdraws/zeroCPUfallbacks but its animation-root
mean rises4.287% against299 (independent diagnostic windows). The control-flow
candidate stays unadopted; compact native text alone did not help. Next is
compile-time fusion of its eight existing matrix/lerp adapters, with real-helper
full-state tests, plus attribution of the broader object traversal's callbacks.
GPU memory policy is uncached main RAM for directly streamed GPU input and CDRAM
for persistent resources; CPU-only preparation remains cached. Placement must
follow actual VitaGL allocation/ownership, not assumptions from GL usage hints.

The detailed admission experiments below are historical evidence. They describe
the former proof/fallback route and do not authorize restoring it.
The earlier [end-to-end admission investigation](superpowers/notes/2026-10-14-m16-admission-investigation.md)
documents the superseded routing. It maps guest recording, immutable shader
and per-draw ownership, frame validation, numeric gates, grouped interval proof,
GPU-pair selection, CPU fallback and VitaGL uploads. Actual-packet audit246
identifies all four fallback program categories: an unconsumed exceptional
constant lane, two grouped normalization-proof failures, and consumed NaNs.
These are distinct causes. Actual-JSRF measurement 251 now supplies the original
component costs: over eight completed frames, interval proof is 52.02% and input
range construction 26.41% of admission time. Median costs are 46.093 ms and 23.036 ms;
separate medians are not additive. Constant checks/range tables account for
another 18.79%. About 90.64% of proof time belongs to accepted draws, so fixing
fallback eligibility alone leaves most proof cost intact. The unused-lane P0
family consumes 17.929 ms/frame of CPU fallback on average; that is gross work,
before replacement admission/upload/GPU costs. See the investigation for exact
groups, accounting, numerical qualification and observer overhead. The detailed
console reporting deliberately perturbs whole-frame timing; no FPS gain or
rewrite adoption follows. Matching PC/PFT and ELF are in
`Desktop/jsrf-razor/JSRF-Razor-GLES2-admission-v251-20261014`; PFT remains limited
by native callgraph errors. The next design must eliminate repeated preparation
and proof on accepted draws, rather than treating certificate hit rate as speed.

Latest actual JSRF214 measures the dense scene with public CPU scopes and the
unchanged serial VitaGL renderer. Five complete frames contain 577–579 draws.
Mean inclusive wall times are 185.700 ms for execution, 78.599 ms for vertex
admission, 26.391 ms for native CPU vertex fallback, 21.644 ms for draw-buffer
uploads, 11.118 ms for validation and 10.581 ms for draw submission. Present
averages 0.546 ms, including 0.224 ms in vitaGL swap/GPU waits. Nested scopes
are not additive; these instrumented costs are not production FPS. The fresh
maximum-buffer PC window resolves substantially more samples than the earlier
diagnostics: 9.59% remain unresolved, without address correction.

**First remove repeated admission work; next reduce fallback and upload work.**
Further thread placement and GL setter tuning have a smaller measured ceiling
in this scene. Private215's lazy per-draw constant-block unions pass host
parity and improve host complete-helper timings, but Cortex-A9 trial217 is mixed:
2251 regresses0.379701% while2851 improves8.507794%, against identical-code
controls of+0.019532%/+0.062149%. All8,928 required parity comparisons pass;
the finite probe takes23.376620seconds. No broad adoption or game FPS gain is
established. Shared218 restores the marker-free public serial build in12
warning-free steps, with no217 probe linked; this is build-only evidence.
The earlier straight-line proof specialization remains rejected. Native producer
ownership and whole-mesh palette handling remain larger architectural opportunities,
without a currently qualified implementation. See the
[215–218 evidence](superpowers/notes/2026-10-14-m16-owned-preparation-result.md#constant-blocks215217-mixed-cortex-a9-result-no-adoption).

The next whole-draw certificate219/222 also gives a mixed A9 result: heavy2251
loses2.620592%, while2851 saves16.292479%; identical-code controls save0.146299%
and0.301479%. All19,360 verdict, first-reason, required-control and source checks
pass. Independent testing found and fixed three earlier correctness holes;
finite passing tests do not establish universal soundness.128 cases differ in
some whole-environment or errno value, without individual raw values to distinguish
NZCV from cumulative status or errno. The narrowly scoped private numeric trial
does not change the public contract. There is no renderer adoption or game FPS
claim. Shared223 restores the marker-free serial build in11 warning-free steps.
Coarse-class census224 finds25 successful within-frame reuses in2251, avoiding
31 groups, and none in2851. Fresh input quality materially splits otherwise
matching classes; dropping it is unqualified. Actual228 now captures eight
consecutive dense JSRF frames:1,963 owned NV2A draw records,16.3MB. The standalone
226 census finds33 accepted previous-frame certificate reuses per transition,
avoiding37 original proof groups; these are exact variants already present in
the preceding frame. Geometry repeats much more broadly:1,715 of1,718 draws after
the first frame have identical represented vertex data under the same full
program and declaration;1,337 change constants alone. Original index streams are
absent from these packets. This establishes locality, without resource versions
or safe persistent GPU ownership.

Offline229's guarded program envelopes certify10 of16 definitions and cover
212 of266 eligible draws in the two retained samples, removing313 of481 original
proof calls. Private230 turns those envelopes into a complete-helper candidate:
warm HOST savings are24.26%/35.50%, with19,360 verdict/reason/control/source checks
passing. The tested host matrix inherits DAZ and x87 controls; it is not229's
full control matrix.1,601 raw effect differences are MXCSR PE only, with equal
errno, under the private renderer-only exception. The signed-zero containment
fix changes comparison keys only. These are frozen-table opportunity and helper
results, excluding oracle construction and cold loading. A9 trial233 saves9.95%
and33.06% in the retained helpers, with184ms table loading measured separately.
Corrected235 raw records show Z or Z+inexact differences only, equal errno and
required bits. These helper gains do not survive the old table's actual route:
live237 versus same-binary control238 raises median admission78.583→83.848ms and
execute182.450→188.871ms across five contained frames each. That configuration
is rejected. Its table reaches only51 guarded hits per dense frame.

The actual-only240 table addresses the coverage failure:1,605 of1,963 captured
draws hit, avoiding2,219 of3,050 original proof calls, versus408/448 with the old
isolated table.62,816 host checks pass; A9 audit241 passes26,176 checks on actual
1321/1328 data. These are training-corpus coverage and helper qualification,
without held-out scene or adaptive-cache guarantees. Live243 uses the same
renderer binary with the new external table, avoiding another rebuild. It also
regresses: median admission78.583->83.365ms (+6.09% cost) and
execute182.450->187.207ms (+2.61%), five contained frames per run. This route is
rejected. Improved coverage did not establish improved CPU performance. Shared244
restores the marker-free serial public build. No renderer adoption or game FPS
gain is established. Further cache variants wait for the component investigation.
See the [certificate trial and its limits](superpowers/notes/2026-10-14-m16-renderer-certificate-trial.md).

The earlier-input diagnostic route reaches this scene around frame1300 and
uses120 game seconds instead of the older280-second profiling route. It changes
input timing, so its FPS cannot be compared with that route. Raw CPU214 and its
exact SELF/ELF are in `Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v214-20261014`.
GPU212 separately extracts five native GPU205 boundary periods:16.733,41.809,
8.556,16.331,42.798 ms. Those early-scene periods include gaps and do not identify
draw cost or the dense CPU214 frames. See the
[current preparation and profiling evidence](superpowers/notes/2026-10-14-m16-owned-preparation-result.md).

The active GLES2 build has removed application GXM profiling, transfer and
internal pool interposition. Actual JSRF150–152 use vitaGL-owned profiling and
a bounded public-vgl upload adapter. The flagged archive needed six const-local
compatibility fixes, without changing transfer calls or memory limits.
New actual JSRF176/177 PMON files pass native required-metric/frame correlation
after idle-devkit reboots. The earlier files remain invalid. Trace177 now has
independently reviewed sampled activity timing: over509.66 Razor-native ms,
vertex activity on any GPU core is35.58%, fragment38.45%, and their union73.78%.
These intervals do not identify individual draw costs or complete game frames.
Offline-cache trial180 also completes and passes native correlation. Its own
509.66ms sample has vertex19.13%, fragment37.75%, and union56.63% activity.
This is an unpaired observation; late gameplay remains5–6FPS, with no adoption.
GUI/replay and SGX/PMON same-frame pairing remain unverified.
[Timing and O3 experiment](superpowers/notes/2026-10-14-m16-gpu-activity-o3.md).
The150–152 checker exits1 for unsupported GPU export after model loading and
does not validate replay resources. Those files remain explicitly unqualified.

Actual152 skips 398 redundant program binds and 5,920 pipeline setter calls in
each measured late frame. FPS remains around 5–6; isolated cache timing and
identical-input pixels remain open. The narrow four-material pilot merges zero
draws. Its earlier 170-submission model does not establish eligibility of the
actual prepared packets. The frozen143 metadata identifies those modelled
packets as original fixed-function draws with28-byte vertices; the flat pilot
required transformed112-byte packets and excluded that domain. The revised
private fixed-function bank keeps the original GPU transform and ordered
indices, with four material choices through public VitaGL samplers. Its cold
admission may defer to the next startup; actual warm merges and identical-input
pixels remain required. Preserve existing memory, numeric, shader and pacing
limits. The reconciled public GL caches remain explicitly opt-in/defaultOFF.
Actual warm157 now combines225 draws into57 submissions:168 fewer per575-draw
frame. Its late FPS diagnostic regresses to about3.6, and identical-input replay
refuses the missing initial full clear. No default adoption or speedup is
claimed; its run ends before the successful-frame SGX trigger and retains no
stale capture. [Fixed-bank evidence](superpowers/notes/2026-10-13-m16-vitagl-only.md#fixed-function-bank-in-actual-jsrf).
The longer warm159 run reaches that trigger and retains a fresh SGX with exact
frozen155 symbols/source. It repeats the168-submission reduction and logs3.74
FPS at frame2401. The bank remains unadopted: its shader has five unconditional
texture lookups versus two in the original fixed program, and full replay/GPU
timing remain unverified. Source lookup counts do not prove executed GPU cost.
See the [VitaGL-only ruling and evidence](superpowers/notes/2026-10-13-m16-vitagl-only.md).

The user's current direction prioritizes large whole-frame reductions over
isolated helper improvements. Small key-search capture work remains queued.
The fused-attribute scanner passed strict Vita equivalence, but its 2.04%
combined admission/fallback saving failed the unchanged 5% gate and is not
deployed. Current structural work targets the vertex shader's emitted integer/predicate
work and exact program-specific admission. Runtime O3 trials178/179 failed during
startup compilation within the unchanged heap budget. Trial180 instead imports19
offline O3 NV vertex binaries and2 explicit unchanged O1 compiler-error fallbacks
through VitaGL's public program cache. Runtime compilation and other stages remain
O1; compiler policy is part of cache identity. The real-game route completes, but
different compiler builds require rendered-pixel/numeric qualification and a
paired performance comparison before adoption. Expanded and compact typed-fetch
CPU proof prototypes failed their unchanged5% gates (24.6–31.1% and43.6% slower
host timings respectively) and remain private rejected experiments.
The first streaming scheduler has actual CPU139/GPU140 evidence but is slower
(pre-diagnostic mean 4.385 versus control133's 5.6325 FPS, unpaired) and is
not adopted. A bounded follow-up lets the renderer do queued proof work while
waiting for a required worker result. Observer138 finds only 43 exact-compatible
edges per 575 draws, so bulk batching is a secondary opportunity on this route.
The broad declaration-envelope bypass failed correctness checks; its safe
variant has no captured hits, so it is not queued for device timing.
Direct owned-frame geometry has actual CPU135/GPU136 run evidence and logical
copy counters, but no game gain or production qualification. A narrow renderer
comparison-flags contract permits a complete hot-proof specialization rerun.
All four controls/candidates pass 59,104 semantic cases each, but the production
candidate is about 6.85% slower and fails the unchanged 5% performance gate.
It remains rejected, with no JSRF deployment. The earlier comparison-order fix
also remains rejected. [Contract and results](superpowers/notes/2026-10-13-m16-rhi-fpscr-contract.md).
Both retain existing fallback, numerical limits and lifetime requirements;
their acceptance metric is actual JSRF frame time with protected behavior.

1. Reduce the actual cost of vertex binding scans, interval proofs and CPU
   fallback. CPU123 spends about 103.47 ms in admission/setup per complete
   captured frame; render execution averages 189.26 ms in that window. Its
   local cache gain did not establish a game gain; comparisons with CPU121
   use unpaired windows and different draw counts.
   Admission is the safety check that decides whether a vertex program can
   run on the GPU; rejected draws execute native CPU fallback. These are
   inclusive wall scopes, with worker waits and overlapping setup.
   Latest CPU129 has mean prepass92.227 ms, render172.451 ms and combined
   binding/proof16.818% direct PC samples. These unpaired observations do not
   establish a speedup over earlier runs. The broad declaration certificate
   failed FP/errno checks; its conservative variant has zero fast hits. The
   one-program native proof passes the revised renderer-only contract but
   fails the performance gate; the bounded fix remains rejected.
   Current trials preserve that proof while overlapping remaining admission
   with submission; a bounded observer measures actual consecutive draw
   compatibility before batching or setter reuse. [Structural evidence](superpowers/notes/2026-10-13-m16-structural-optimization.md).
2. Keep the producer and renderer overlapping. A shorter render scope can
   make the game slower if workers take time from frame production.
3. Remove copies and repeated state resolution where ownership allows it.
   Actual upload destinations observed so far are uncached main RAM, not CDRAM.
4. Port hot translated functions and optimize call boundaries using measured
   targets and explicit x86 contracts. The MH3 techniques are inspiration;
   PowerPC EABI assumptions cannot be applied to this Xbox binary.
5. Qualify successful candidates in JSRF with separate CPU/GPU captures,
   then check images, guest state, audio, production memory and sustained FPS.

## Recompilation and native CPU code

Current private collision281 executes97.266%of its observed calls natively but
shows no net frame gain yet. Source attribution finds58.157%of its native-run
samples in repeated six-selector preflight validation. Follow-up283 preserves
that domain and tests an exact bitfield replacement;1114112decoder checks plus
174+11whole-state checks pass, actual profiling pending. See the
[native collision investigation](superpowers/notes/2026-10-15-m16-native-collision-cost.md).

### Static translation and native replacements — implemented foundation

The Xbox executable originally executes x86 instructions and calls Xbox
kernel/XDK services. The Vita build translates discovered game functions to
portable C++ ahead of time. Decompiled C++ overrides selected functions;
kernel, D3D8, DirectSound and input services use native implementations.

This removes the need for an instruction interpreter or JIT in the game
runtime and lets the host compiler optimize ordinary C++. It also makes
larger native subsystem replacements possible. A translation or replacement
still pays for guest register, memory and call-boundary semantics.

Guest memory is one addressable block with a host base addition, rather than
a software page-table lookup on every access. Guest-visible pointers remain
32-bit values; host objects stay outside guest records. This is an architectural
foundation, not a newly measured FPS gain.

Code: [recompiler](../tools/recomp/), [CPU accessors](../game/include/game/recomp/cpu.h),
[native runtime](../host_native/runtime/), [native overrides](../game/overrides/).
Contracts: [M13](superpowers/specs/2026-10-07-m13-vita-port-design.md),
[M14](superpowers/specs/2026-10-07-m14-native-runtime-design.md).

### Native game math and SIMD — implemented foundation

The decompiled matrix stack and math library replace translated guest
register traffic with ordinary C++ and typed inputs. Packed operations use
the shared Float4 seam, mapping to SSE or NEON while keeping the required
Xbox estimates, conversion and x87 behavior. Game code builds optimized even
in desktop Debug because it replaces optimized real-time code. These earlier
foundations have differential/hash checks; no isolated Vita FPS gain is
attributed to them here. [Portable core](superpowers/specs/2026-10-06-m9-portable-game-code-design.md),
[native math](superpowers/specs/2026-10-06-m10-math-library-design.md).

**The matrix fast path (spec M18-D8) — a candidate: exact, not yet measured on
the device, kept only if pass rule 3 passes.** The T6 profile puts the matrix
library's self time at 7.90 ms a tick of the heavy window's game thread, 2.31 of
garage talk's, 3.31 of free roam's and 6.22 of the stage's, much of it
M15-D13's NaN rule after every scalar `Float4` operation. The functions that
compute rows (not the scales), and the math library's sums of squares and
normalizations, now compute with `Float4Unchecked`, test what they store for NaN
once and recompute with the rule only on a NaN. Results are bit-identical: unit
tests over special values on x86, x64 and an emulated Cortex-A9, run also with a
vector type whose NaNs are wrong so that a missing recomputation fails on every
target; A/B over the routes with no difference; hash logs equal to the build
before on every route; jsrf-native equal to the hybrid, also built with the
scalar `Float4` (the Vita's backend) on Linux, on every route but the save
route, whose frame-5033 difference between the hosts the build before has too. Ordinary-path instructions on ARM
(arm-vita-eabi-g++ -O3): point transforms about 230 to 63-77,
`translate_back_by` 218 to 77, `transform_vector` 142 to 56, the rotations 231
to 100, the 3x3 step 495 to 142; VFP-to-core transfers 24 to 3-8. GCC's SLP
vectorizer is off for `transform.cpp` and `rotate.cpp` on ARM, where it stored
rows through the stack. The gain is unmeasured, and instruction counts are not
cycles: the ceiling is the changed functions' self time, 7.48 ms heavy, 2.21
talk, 3.16 free roam and 5.56 stage, and the integrator's device A-B decides
(the [note](superpowers/notes/2026-10-19-m18-matrix-fast-path.md) has the run).
[Matrix README](../game/src/matrix/README.md).

### Native NV2A CPU kernels — conditional

The reference vertex interpreter decodes operands and executes NV2A
instructions at runtime. The AOT emitter instead generates explicit C++
operations with literal register selectors for each exact program. The
compiler can remove unused writes and operand dispatch. These kernels also
serve owned CPU fallback when GPU admission rejects a draw.

The generated kernels use the reference arithmetic helpers and retain
instruction order, masks, dual issue, relative addressing and clamps.
Game-derived source and binaries stay private. Native kernels do not establish
that the entire graphics pipeline or every game function is native.

Evidence: [native NV2A paths](superpowers/notes/2026-10-10-m16-native-nv2a.md),
[vertex operations](superpowers/notes/2026-10-10-m16-vertex-ops.md).

### Guest store and bridge work

| Change and status | What was expensive / what changed | Why and evidence |
|---|---|---|
| Batch native-call stack residue — implemented | Register-save words and copied arguments used separate guest dword stores. With no write observer, contiguous private spans now use memcpy; tracked calls keep the original write order. | 46.0% lower cost in the paired Vita bridge loop. Actual garage FPS was essentially unchanged. Stack residue and callback stack floors are required behavior, so they were preserved. [Evidence](superpowers/notes/2026-10-12-m16-native-stack-writes.md) |
| Outline the tracked ARM store32 path — implemented | The null-hook store helper still paid for note_write. The tracking body is separate; ordinary writes use the current guest base directly. | Public device loop: 24.40% lower local cost, only 318 bytes of actual text growth. Hooks can move the guest base, so resolution remains after the callback. [Evidence](superpowers/notes/2026-10-12-m16-outlined-stores.md) |
| Native repeated-byte REP fills — implemented | Forward untracked fills repeatedly invoked guest element stores. Eligible fills use native memset with the same final registers. | 95.95% lower synthetic fill cost. Short, reverse, non-repeated, wrapped and tracked cases retain the original loop. This is not a 95.95% game gain. [Evidence](superpowers/notes/2026-10-12-m16-rep-fills.md) |
| Keep the CRI idle statistic dormant on Vita — implemented | An unused idle-counter thread kept spinning after its last unlock; suspending an already-running foreign guest thread is unsupported. Vita leaves it at its suspended start gate. | Idle-loop PCs fall from 62,219 to zero; about 0.887 recorded core equivalents reclaimed. Garage FPS stayed essentially unchanged. The statistic is documented as unused. [Evidence](superpowers/notes/2026-10-12-m16-cri-idle-counter.md) |
| CPU-keyed indirect dispatch metadata — private trial | Repeated calls binary-search the translation table. A bounded cache uses the existing CPU identity, retains live override reads and invalidates on registration; exhaustion falls back. | CPU121 indirect-call PC share is 1.15% versus CPU119's 2.48%, but logged FPS is effectively unchanged. Local timing has same-code placement bias and streaming regressions; no default adoption. [Evidence](superpowers/notes/2026-10-13-m16-indirect-dispatch-cache.md) |
| Indirect-call table at the call site (M18 T5.3) — a candidate: exact, not yet measured on the device | `call_indirect` still took 2.38 ms of heavy's tick and 1.63 of the stage's after M16's page index: about 46 instructions and eleven loads a hit, through one shared branch. `set_dispatch` now also builds a hash table of slot pointers over every entry, and each translated site checks its target's home bucket inline (13 instructions, four loads) and calls from the site; the slot is read at each call, so overrides need no invalidation. +254 KB of Vita text, +256 KiB of bss. | `tools/dispatch_bench`: 4-6x cheaper calls on the PC over the windows' targets. jsrf-native equal to the hybrid on every route, fast_route213's hash log equal to the build before's. An upper bound from instruction counts, not a prediction: heavy 1.2-1.7 ms, the stage 0.8-1.1 ms a tick. M16's dispatch cache halved `call_indirect`'s samples on the device with no frame-rate gain, the per-site branch prediction the inline site is for is unmeasured (the bench times one site), and the text's instruction-cache cost is not estimated; the whole-tick device A-B decides, never the profile's `call_indirect` line. [Spec M18-D7](superpowers/specs/2026-10-18-m18-game-thread-design.md) |

These paths preserve unaligned access, raw bits, hook-before-write ordering,
guest stack layout and calling conventions. Global fast-math, blanket
always-inline hints and dropping guest stack residue are not adopted.

### Floating-point work: preserve the Xbox result

The Vita's default floating-point state flushes denormals and chooses different
invalid-result NaNs. Guest threads initialize the required state, and portable
SSE helpers preserve Xbox operand priority and indefinite-result bits. The
translated x87 path and SSE estimate profiles also retain their specified
behavior. These are correctness requirements around optimization, not speedhacks.

Evidence: [Vita floating-point control](superpowers/notes/2026-10-10-m15-floating-point.md),
[x87](superpowers/notes/2026-10-09-m15-x87.md).

The native QPC log scales the same monotonic clock used for host timing to
733,333,333 Xbox ticks/second. Drift below 0.005% prints as 0.00%. It checks
conversion consistency, not independent game-clock correctness or frame pacing.
The hybrid host samples the patched game's QPC entry instead.

## Rendering and moving CPU work to shaders

### Owned GPU vertex execution — conditional

The ordinary CPU path interprets/transforms vertices and uploads the outputs.
The experimental path records immutable program, constant and raw vertex
snapshots, then emits native GLES2/GXM vertex programs. Eligible draws perform
the transform on the GPU. Rejected draws use owned CPU fallback, so delayed
rendering never borrows changed guest data.

This targets interpreter dispatch, gathering, transformed-output copies and
worker synchronization together. It is not a recreation of fixed-function
NV2A hardware. Raster state and resources map through RHI; shader code handles
programmable and fixed-function arithmetic where supported.

Evidence: [vertex emission](superpowers/notes/2026-10-10-m16-vertex.md),
[domains and ownership](superpowers/notes/2026-10-10-m16-vertex-domains.md),
[native NV2A coverage](superpowers/notes/2026-10-10-m16-native-nv2a.md).

### Make the common shader inexpensive

| Change and status | Original cost / replacement | Why and evidence |
|---|---|---|
| Direct register-combiner specialization — conditional | A generic fragment program interprets combiner selectors from uniforms. Exact structural keys select direct shader equations, retaining numeric uniforms. | Removes shader-side selection work while keeping bounded caches and generic fallback. [Native paths](superpowers/notes/2026-10-10-m16-native-nv2a.md) |
| Texture-stage specialization — implemented GLES2 path | The generic stage program samples/evaluates selectors even when a material needs less work. Exact stage/alpha keys generate direct expressions. | 94.32% of the opening-route census uses texture stages. Actual shader cost estimates are 19–26 versus 260.5 generic cycles; these are compiler estimates, not GPU time. Warm garage windows rose to about 13.3 FPS in that earlier route. [Evidence](superpowers/notes/2026-10-12-m16-stage-specialization.md) |
| Certified opaque alpha-test removal — implemented guarded path | The dominant two-modulate material still tested alpha even when textures and vertices guarantee opacity. A conservative all-mip/material/vertex certificate selects Always comparison. | Actual GXP estimate: 24 to 10 fragment cycles, with the same two texture reads. All RGBA math, blending, order and other state stay unchanged. [Evidence](superpowers/notes/2026-10-12-m16-opaque-alpha.md) |
| Packed opaque certificate scan — implemented | The certificate itself became a major CPU sample share. The exact common 28-byte layout now uses integer-bit NEON classification; clip-w arithmetic remains scalar and ordered. | 29.11% lower local scan cost with exact decisions across 26,321 cases. Other layouts retain the general scan. [Evidence](superpowers/notes/2026-10-12-m16-opaque-scan.md) |
| Snapshot-first vertex-pair lookup — implemented | Cache hits repeatedly compared generated shader strings. Retained immutable identity plus complete layout/pixel/point keys is checked first. | 64.18% lower local lookup cost. Distinct snapshots still require exact source equality; ownership prevents address-reuse matches. [Evidence](superpowers/notes/2026-10-11-m16-gles2-cache-performance.md) |
| Verified shader binaries and bounded warmup reuse — implemented | Cold compilation disturbed runs, and completed requests occupied warmup slots. Validated exact-profile binary records permit reuse and retirement of completed requests. | Shortens startup/iteration while preserving checksum, source/profile/layout identity, failure retention and existing live/pending limits. [Stage evidence](superpowers/notes/2026-10-12-m16-stage-specialization.md), [cache contract](superpowers/notes/2026-10-11-m16-vitagl-optimization-reference.md) |

The shared eight-specialization and 32 native-pair bounds are retained.
Different materials must not share a program merely because they look alike.
Cold, failed or saturated compilation keeps the defined fallback path.

The production baseline also disables vitaGL's extra display-vblank wait
because the host already handles pacing. Removing a duplicate wait avoids
driver serialization without changing the game's vblank or pacing contracts.
[Baseline measurements](superpowers/notes/2026-10-10-m15-performance.md).

### Reduce GPU admission cost without weakening its proof

| Change and status | What changes | Why and evidence |
|---|---|---|
| NEON binding classification — implemented on ARM | Classify float encodings and byte attributes without FZ-sensitive scalar classification; keep exact padding, bounds and scan order. | Cuts CPU scanning while preserving subnormal/nonfinite rejection and unaligned inputs. [Source admission](superpowers/notes/2026-10-11-m16-vertex-source-admission.md) |
| Validate only consumed source operands — implemented | Stop copying/validating unused A/B/C vectors; validate existing float endpoints directly instead of redundant double round trips. | 8.17% lower qualified admission cost. Result arithmetic and outward rounding stay unchanged. [Evidence](superpowers/notes/2026-10-11-m16-vertex-source-admission.md) |
| Qualified finite RCC enclosure — conditional VitaGL trait | Enclose signed clamped reciprocals when an RCC interval crosses zero instead of rejecting before the clamp. | Captured eligibility changes from 17 GPU/12 CPU to 25/4. RCP/RSQ and later intermediate guards remain. Direct GXM does not inherit the opt-in. [Evidence](superpowers/notes/2026-10-11-m16-rcc-gpu-admission.md) |
| Bounded small-draw refinement — conditional GPU path | Failed draws of 5–32 vertices retry at most eight four-vertex proofs. | Recovers one captured safe draw without per-vertex production proofs or wider bounds; qualified corpus coverage becomes 26 GPU/3 CPU. [Evidence](superpowers/notes/2026-10-11-m16-small-draw-coverage.md) |
| Definite SLT/SGE intervals — implemented | Ordered separated ranges determine comparison outcomes; subnormal endpoints keep both possibilities. | Removes false choices from subsequent arithmetic, preserving FZ safety. Large correlated RSQ draws can still reject. [Evidence](superpowers/notes/2026-10-11-m16-native-admission-experiments.md) |
| Draw-local constant range queries — private trial | Relative reads repeatedly fold the same immutable constants across vertex groups. Cache exact raw ranges within one draw, leaving exceptional rows and one-row reads uncached. | 10.30% lower local admission replay cost; 92,926 ordinary and 102,802 extended checks pass. Actual CPU123 averages 189.26 ms render / 103.47 ms admission, logged 5.27 FPS; no game gain or default adoption. [Evidence](superpowers/notes/2026-10-13-m16-constant-query-cache.md) |
| Four-vertex grouped bit scan — private trial | Classify four records together while preserving each lane's original min/max and signed-zero ordering. | 27.74% lower local scan cost and 5.52% lower combined admission/fallback cost. CPU98/GPU99 retain actual-game evidence; not a default. [Evidence](superpowers/notes/2026-10-12-m16-draw-census-and-four-vertex-scan.md) |
| Exact hot-proof specialization — current variants rejected on Vita | Select an immutable program once and execute its proof without runtime opcode dispatch; unknown definitions stay generic. | Original strict and production candidates change FPSCR condition flags. The bounded ordered-comparison fix also fails strict equivalence (0x62400018/0x22400018); controls pass. No fixed production timing or JSRF deployment. JSRF137 remains built/frozen and unrun; CPU135/GPU136 remain the latest game captures. [Evidence](superpowers/notes/2026-10-13-m16-structural-optimization.md#exact-hot-proof-specialization-host-passes-current-variants-rejected-on-vita) |

Finite bindings alone do not prove finite intermediates. Admission still
checks complete instruction metadata, arithmetic headroom, relative addressing,
point outputs and backend-specific behavior. The ordinary group size remains
128. No result tolerance or numeric threshold was widened for speed.

## Geometry, memory and bandwidth

The active placement policy distinguishes lifetime and access: directly streamed
GPU input uses CPU-uncached MAIN, persistent GPU resources prefer CDRAM, and
CPU-only preparation stays cached. Pinned VitaGL already follows this for
streamed vertices/indices/uniforms versus textures/targets/static VBOs. Allocation
fallback can change physical residency. Persistent USSE pools, dynamic command
rings and immutable index tables have documented exceptions. The public USSE
hint also changes a per-frame ring; do not enable it blindly. A private patch
that adds manual GXM mapping is deferred under the user's VitaGL-only rule.
See the [source-backed placement map](superpowers/notes/2026-10-15-m16-gpu-memory-placement.md).
No placement gain or on-device residency qualification is claimed by that audit.

### Primitive coverage and compact point outputs

Native point sizes have their own owned output rather than inflating every
ordinary vertex. GLES2 uses the explicit point-output contract; fallback and
native GPU probes keep matching pixel checks. [Point outputs](superpowers/notes/2026-10-11-m16-point-output.md),
[GLES2 points](superpowers/notes/2026-10-11-m16-gles2-points.md).

The shared recorder assembles line loops, quad strips and convex polygons
into owned indices instead of skipping them. Sparse compaction applies after
assembly, preserving every index occurrence. This closes rendering coverage
and avoids an extra vertex rewrite; it is not a measured FPS optimization.
Flat/non-solid and nonconvex cases retain their documented limits.
[Primitive qualification](superpowers/notes/2026-10-12-m16-primitive-coverage.md).

### Recording and upload changes

| Change and status | What changes | Why and evidence |
|---|---|---|
| Sparse indexed-vertex compaction — conditional GPU recording | Copy only referenced vertices in first-use order, remapping indices exactly. Dense draws keep the bulk path. | Cases using 278/788 and 42/286 vertices need much less proof/fallback work. Reusable helper: 25.06% lower combined local cost; all 29 device RGB replays exactly equal. [Evidence](superpowers/notes/2026-10-12-m16-indexed-vertices.md) |
| Direct packed CPU fallback — implemented | Write the selected packed layout from batch results, avoiding a second complete VertexOut arena and copy. | Reduces output traffic; point sizes and full/combiner/textured layouts retain explicit contracts. [Native paths](superpowers/notes/2026-10-10-m16-native-nv2a.md), [point outputs](superpowers/notes/2026-10-11-m16-point-output.md) |
| Single construction of appended frame bytes — implemented | Append previously zeroed the entire allocation and immediately overwrote it. External payload insertion now initializes only alignment padding. | 23.66% lower device corpus copy cost. Owned arena slices retain the safe allocation/offset path across growth. [Evidence](superpowers/notes/2026-10-12-m16-frame-append.md) |
| Bounded arenas, owned texture snapshots and reuse — implemented | Limit fresh recordings and growth; retain immutable texture updates across queued/dropped frames and reuse cleared storage. | Fit the fixed Vita heap and avoid repeated reservations while preserving delayed ownership. [Memory evidence](superpowers/notes/2026-10-09-m15-memory.md), [production baseline](superpowers/notes/2026-10-10-m15-performance.md) |
| Restore discarded recording allowances — implemented | A second returned frame could be discarded without returning its recording allowance. Recycling now returns exactly one allowance when discarding that owner. | Prevents the pipeline shrinking into alternating record/execute. Three-recording budget, protected frames and largest spare are unchanged. [Evidence](superpowers/notes/2026-10-12-m16-queue-recording-slots.md) |
| vitaGL scratch stream storage — private trial | Stream/dynamic uploads use the existing rotating mapped pool instead of separate per-draw allocation/free. | Draw upload scope falls from about 53.24 to 33.48 microseconds in earlier captures. Copies remain; pool size and reclamation policy do not change. [Evidence](superpowers/notes/2026-10-12-m16-vitagl-stream-buffers.md), [pipeline](superpowers/notes/2026-10-12-m16-producer-and-scratch-pipeline.md) |
| One original-frame upload with draw views — private trial | Upload owned arena bytes once into driver storage; draw-local views select offsets through the existing vitaGL pointer API. CPU fallback uploads remain separate. | CPU104 draw uploads average 5.58 versus CPU98's 32.55 microseconds; whole-frame upload still costs about 18.77 ms. Separate captures are unpaired. [Evidence](superpowers/notes/2026-10-13-m16-upload-views.md) |
| Direct owned-frame geometry — actual private CPU135/GPU136 trial | Bind immutable mapped arena views and retain existing owners through real GXM completion. CPU fallback uploads remain separate. | Final GPU136 totals: 2,880 borrowed frames / 2,221,465,384 bytes, eight copied frames / zero bytes; package qualification records 813 verified artifact hashes. Logical copies avoided, not measured physical traffic eliminated. CPU135 logs 5.40 versus CPU133 5.43 FPS, unpaired/no gain. GPU136 loads with zero native errors/warnings; GUI/pixels and production remain unverified. [Evidence](superpowers/notes/2026-10-13-m16-structural-optimization.md#direct-owned-frame-geometry-actual-cpu135gpu136-private-trial) |

### What the copy census actually found

Private fragment184 imports32 O3 fragment pairs through the existing VitaGL
cache, retaining one O1 fallback and all GPU180 vertex payloads/numeric flags.
Actual JSRF completes; native-correlated509.66ms sample has fragment128.43ms,
vertex91.56ms, union218.68ms. Final uncaptured windows report8.5–8.6FPS;
capture-affected3.84FPS is excluded. GPU180's separate192.42ms fragment window
is unpaired, so no attributed gain or production adoption is claimed.
[Offline fragment184](superpowers/notes/2026-10-14-m16-offline-fragments.md).

CPU185 profiles the exact GPU184 payloads in a separate CPU-frame-sync build.
The actual route completes; later standalone captures retain382,471 PC samples
and7,911 named timed PFT records. The PFT has a frequency warning and dropped
callgraphs, so only retained partial records are usable. Fixed-frame watcher
captures failed before acquisition; original failures and separate direct-capture
closure remain preserved. PC shares identify interval proofs9.68%, binding
admission7.63%, opacity scans5.73%, and native fallback kernels119/25 at4.62%/2.91%.
They are not removable elapsed costs or predicted gains. Own symbols, raw traces,
warnings, cache/build evidence and checksums are linked by the Desktop capture
index. [CPU185 current-shader evidence](superpowers/notes/2026-10-14-m16-current-shaders-cpu185.md).

New CPU182 records628.7ms,451322PC samples and1391 named functions with the
same shader payloads as GPU180. Historical kernel offsets with matching module
fingerprint/size qualify memcpy11.96374% and memset1.95537% of those samples;
current kernel bytes/symbols are unverified. These are PC shares, not bytes or
time. The single-entry snapshot cache is rejected by the complete-path speed
gate; synthetic repeats are not production evidence. A VitaGL uniform-buffer
source consumer passes host/ARM checks but has no actual integration; binary import of the uniform block is
unsafe because the current serializer loses its reflection metadata. The
identical-two-texture bank route is stopped at3/575 potential merges.
[CPU182 evidence and limits](superpowers/notes/2026-10-14-m16-cpu182-copy-and-uniforms.md).

Eight actual frames contain 371,411 memcpy calls and 113,768,076 copied bytes.
Upload callers account for 39.87% of bytes; frame append accounts for 32.93%.
Every observed upload destination is **uncached main RAM**, memory type
`0x0c208060`, rather than CDRAM `0x09408060`. This is measured mapping evidence,
not an assumption based on virtual-address ranges. The sampled source is
cached main RAM.

The kernel memcpy already uses grouped integer/VFP transfers and prefetch.
Generic replacement loops lose on the relevant mapping. Structural copy
removal is the stronger target. The devkit's mapped pool size is not permission
to raise a retail memory budget. [Caller census](superpowers/notes/2026-10-13-m16-copy-caller-census.md),
[kernel copy experiments](superpowers/notes/2026-10-13-m16-kernel-copy-hotspots.md).

The direct-view trial requires an extra 4,096 mapped bytes after the used arena.
This is an experimental restriction, not a verified SDK overfetch constant.
GPU reads still consume bandwidth. Normal GPU136 completion and copy counters
do not establish default adoption, production memory qualification or stable 60 FPS.

### Native GXM resource work — diagnostic backend

These changes support the alternate backend, rather than the active vitaGL
performance build. They retain explicit budgets and ownership:

| Change | Why / qualification record |
|---|---|
| Offline vertex/material banks and strict shader profiles | Avoid runtime compilation and interpreter-style fragment selection. [Vertices](superpowers/notes/2026-10-10-m16-cg-vertices.md), [materials](superpowers/notes/2026-10-10-m16-gxm-materials.md) |
| Native fixed-function vertex bindings and packed fallback | Move transform/lighting/texgen to native shaders and reduce input/output traffic. [Fixed vertices](superpowers/notes/2026-10-11-m16-gxm-fixed-vertices.md), [pretransformed vertices](superpowers/notes/2026-10-11-m16-gxm-pretransformed-vertices.md) |
| Retain BC1/BC2 compression and owned mip updates | Avoid expansion to RGBA8 and preserve queued partial updates/filtering. [Compression](superpowers/notes/2026-10-10-m16-gxm-compressed.md), [mips](superpowers/notes/2026-10-10-m16-gxm-mip-ownership.md), [samplers](superpowers/notes/2026-10-11-m16-gxm-samplers.md) |
| Native render targets and direct target sampling | Avoid introducing CPU readback for GPU-produced surfaces; preserve attachment lifetimes and scenes. [Targets](superpowers/notes/2026-10-10-m16-gxm-targets.md), [resources](superpowers/notes/2026-10-11-m16-gxm-resources.md) |
| Share immutable source registrations and bounded texture backing | Avoid duplicate source records and account for actual native allocation rather than nominal texture bytes. [Shared sources](superpowers/notes/2026-10-11-m16-gxm-shared-sources.md), [texture budget](superpowers/notes/2026-10-11-m16-gxm-texture-budget.md) |
| Contiguous main-memory fragment code, depth and vertex storage | Preserve native-host headroom and reserve scarce CDRAM for resources that need it. [USSE](superpowers/notes/2026-10-11-m16-gxm-usse-memory.md), [depth](superpowers/notes/2026-10-11-m16-gxm-depth-memory.md) |
| Measured pair capacity and strict fragment O2 | Size bounded banks from live demand and qualify compiler changes against reference pixels/cost. [Pair capacity](superpowers/notes/2026-10-11-m16-gxm-pair-capacity.md), [combiners](superpowers/notes/2026-10-10-m16-gxm-combiners.md) |
| Native submission, line assembly and point outputs | Use bounded geometry slots and native point sizes instead of general CPU expansion. These qualify coverage, not game speed. [Submission](superpowers/notes/2026-10-10-m16-gxm-vertices.md), [lines](superpowers/notes/2026-10-11-m16-gxm-lines.md), [points](superpowers/notes/2026-10-11-m16-gxm-points.md) |
| Conditional depth-history traffic | Preserve back-buffer depth/stencil but skip load/store when unused; an initial full clear skips loading old history. [Raster state](superpowers/notes/2026-10-10-m16-gxm-raster.md) |
| Native viewport transforms and attachment clipping | Accept oversized/offset viewports without CPU image traffic. [Viewport](superpowers/notes/2026-10-11-m16-gxm-viewport.md) |
| NEON admission and qualified strict full-fragment O2 | Captured-binding admission benchmark improves 11.0–11.1%; the strict full fragment reduces a local device workload by 6.40%. Neither is whole-game FPS. [Measurements](superpowers/notes/2026-10-11-m16-gxm-admission-performance.md) |
| Live program-bank capacity | The captured programs require a 128 KiB vertex-code pool after exhausting 64 KiB; simultaneous headroom/texture checks bound the change. This is capacity qualification, not a speed gain. [Live bank](superpowers/notes/2026-10-11-m16-gxm-live-bank.md) |

Full-game GXM parity remains open. Synthetic passes, offline banks and a
successful SGX load do not prove native renderer production readiness.
[Game parity](superpowers/notes/2026-10-11-m16-gxm-game-parity.md).
The [initial investigation](superpowers/notes/2026-10-10-m16-gxm.md) records
why native GXM was explored and the limits of its memory-traffic evidence.

## Threading and overlap: current private experiments

The actual experimental renderer runs on core 1, with blocking native workers
on cores 0 and 2. Proofs read immutable frame data and write disjoint verdicts.
Fallback reserves outputs before splitting contiguous whole batches. Every
job is joined before drawing, appending indices, recycling or unwinding.
Workers retain private scratch and their own FPSCR/errno state. No idle spin,
guest code or GL call is permitted inside worker computation.

| Trial | Reason | What the evidence establishes |
|---|---|---|
| One-worker owned CPU fallback | Large fallback batches can run without guest or GL access. | 45.4% lower local cost with 928 exact packet checks; early actual placement leaves core 2 idle, so this is not a three-core game win. [Evidence](superpowers/notes/2026-10-11-m16-native-workers.md) |
| One-worker admission | Proof work can run independently of GL. | About 49.05% lower local wall cost; actual trigger/failure limits retained. [Evidence](superpowers/notes/2026-10-12-m16-parallel-admission.md) |
| Two workers plus owner, dynamic whole-draw assignment | Draws have different proof costs; static equal partitions leave a straggler. | About 60.72% lower local wall cost, exact verdicts and failure recovery. CPU82/84 summaries are archived; selected later actual traces remain available. [Evidence](superpowers/notes/2026-10-12-m16-three-core-admission.md) |
| Overlap admission with texture/setup/upload | Independent renderer setup otherwise waits until proofs finish. | CPU106 mean complete render 154.50 ms; scheduled worker/upload overlap is explicitly measured. Separate FPS observations remain unpaired. [Evidence](superpowers/notes/2026-10-13-m16-admission-setup-overlap.md) |
| Reuse workers for large native CPU fallback | Idle proof workers can share remaining nonpoint native batches. | Exact packet/FP/errno tests pass, but CPU108 initially regresses because workers enter late. [Evidence](superpowers/notes/2026-10-13-m16-fallback-workers.md) |
| Scoped worker 159 priority | Reduce late starts without boosting idle/admission work. | Worker starts improve, but caller 160 can wait roughly 39.2 ms after workers finish; rejected as default. [Evidence](superpowers/notes/2026-10-13-m16-scoped-fallback-priority.md) |
| Scoped caller+worker 159 priority | Keep the caller runnable through joined fallback completion. | Diagnostic CPU116 captures short tails, but CPU112's exit3 branch was unknown. Not production-qualified. [Evidence](superpowers/notes/2026-10-13-m16-caller-fallback-diagnostics.md) |
| Extend 159 through admission/setup | Admission workers spend considerable time unscheduled at 160. | CPU117 render falls to 108.09 ms/prepass 31.42 ms, but logged game FPS falls to 4.96. GPU118 later fails worker 160/read 159 restoration. Not adopted. [Evidence](superpowers/notes/2026-10-13-m16-admission-priority.md) |
| Restore priority on workers before completion | GPU118 identified a failed remote 160/read 159 guard after join. | Local 928 packet cases, 126 extended checks and 1,212 exact self-restores pass. CPU119/GPU120 complete without named guard failure; broader qualification remains open. Admission stays 160. [Evidence](superpowers/notes/2026-10-13-m16-worker-completion.md) |
| Native stereo nibble decoder | Remove translated instruction/stack work from the integer audio predictor. | 1,423 actual-game A/B comparisons and hashes pass; 2,282 Vita comparisons pass with 83.58% lower isolated cost. CPU129 confirms native execution, without an established FPS gain; GPU130 loads cleanly but its saved device log is partial. [Decoder evidence](superpowers/notes/2026-10-13-m16-native-nibble-decoder.md) |
| Native key interval search | Replace recursive translated x87/stack operations with ordinary C++, retaining mixed precision and search order. | 72,785 actual-game A/B comparisons and hashes pass; portable checks pass. Vita timing and actual Vita game qualification remain pending. [Key-search evidence](superpowers/notes/2026-10-13-m16-native-key-search.md) |

CPU119's two complete frames have 565 uploads each and mean render 179.16 ms,
prepass 96.81 ms and passes 71.49 ms. Fifteen parallel fallbacks have maximum
parent 2.792 ms and maximum after-last-worker tail 0.321 ms. Its logged frame 2401
rate is 5.61 FPS. These observations do not establish an isolated restoration
speedup or stable 60 FPS. The underlying kernel cause of GPU118's readback
mismatch and the exact earlier CPU112 branch remain unproven.

## Rejected and deferred work

| Experiment | Why it is not adopted | Evidence |
|---|---|---|
| Component-consumer pruning alone | Output checks pass; production pair shows negligible garage gain and only 1.33% title change, with repeatability/parity still open. | [CPU trials](superpowers/notes/2026-10-10-m16-cpu.md) |
| Shared constant broadcasts; smaller 16-lane tile | Working-set reduction does not establish a net game win; smaller tile loses measured title/garage performance. | [CPU trials](superpowers/notes/2026-10-10-m16-cpu.md), [iterations](superpowers/notes/2026-10-10-m16-iterations.md) |
| Blanket dword-store inlining | Earlier actual text grows 21.38% without FPS improvement. Keep the small outlined null-hook optimization instead. | [Dword stores](superpowers/notes/2026-10-12-m16-dword-stores.md) |
| Finite point-transform fast path | 49,282 exact checks and 31.03% local gain, but actual throughput is unchanged. | [Matrix trial](superpowers/notes/2026-10-12-m16-finite-matrix.md) |
| Default-white/unlit shader pairs | Lower compiler cost or local work does not establish meaningful actual-game gain; candidates remain private. | [Fixed pairs](superpowers/notes/2026-10-12-m16-unlit-fixed-pair.md) |
| Remove opaque certificates entirely | Eliminates a CPU scan but matched garage FPS falls 12.45%. | [Alpha experiment](superpowers/notes/2026-10-12-m16-opaque-alpha.md) |
| Successful interval-proof cache | 33.37% local gain, but real-game reuse is too low and comparisons add work; actual regression. | [Proof cache](superpowers/notes/2026-10-12-m16-vertex-proof-cache.md) |
| AOT/compact interval metadata; broad reusable envelopes | Code size or lookup overhead offsets work saved; broad bounds do not certify the captured programs. | [Admission experiments](superpowers/notes/2026-10-11-m16-native-admission-experiments.md), [draw/proof census](superpowers/notes/2026-10-12-m16-draw-census-and-four-vertex-scan.md) |
| Outward integer steps; NEON source-vector validation | About 2.20% gain is below the existing 5% gate; vector validation is about 1.68% slower. | [Admission experiments](superpowers/notes/2026-10-11-m16-native-admission-experiments.md) |
| Singleton constant fetch; quadrant interval products | Singleton fetch is 1.16% slower; product rewrite also fails the local gate. | [Fetch](superpowers/notes/2026-10-12-m16-domain-fetch.md), [admission experiments](superpowers/notes/2026-10-11-m16-native-admission-experiments.md) |
| Ordered NEON relative fold; lazy eight-row blocks | Fold is 10.74% slower; block cache gains 1.80%, below 5%. | [Relative proof trials](superpowers/notes/2026-10-12-m16-producer-and-scratch-pipeline.md) |
| Hoist immutable instruction metadata checks | Both private variants pass 93,118 behavior checks but run 4.66% / 5.37% slower. Compiler bounds assumptions do not rescue the trial; neither enters JSRF. | [Metadata trials](superpowers/notes/2026-10-13-m16-prevalidated-metadata.md) |
| One-program proof specialization, renderer NZCV contract | Full strict/production corpora pass 59,104 semantic checks per variant, but the production candidate takes 3,102,663 us versus 2,903,767 us for its control, about 6.85% slower. No adoption. | [Contract and results](superpowers/notes/2026-10-13-m16-rhi-fpscr-contract.md) |
| Exact-constant, declaration-aware broad proof | Extended tiny-normal cases yield 768 FP/errno mismatches; widening RCC envelopes can also change rejection. Conservative integration passes 18,560 comparisons but has zero captured fast hits and is not queued for timing. | [Rejected certificate](superpowers/notes/2026-10-13-m16-structural-optimization.md#broad-declaration-certificate-rejected) |
| Generic memcpy replacements | Kernel implementation is already optimized; candidates lose on actual uncached-main upload storage. A CDRAM-only microbenchmark win does not apply. | [Copy experiments](superpowers/notes/2026-10-13-m16-kernel-copy-hotspots.md) |
| Explicit mapped nonpoint fallback output | Removes a frame packet copy: local combined cost improves 11.30% and actual combined scopes 6.12%, but logged game FPS is worse. Standalone probe also faults after its pass marker during shutdown. No adoption. | [Mapped output](superpowers/notes/2026-10-13-m16-mapped-fallback-output.md) |
| Emulated-TLS indirect lookup cache | Exact behavior passes, but hot/mixed cost is 25.63% worse and streaming cost more than doubles. The CPU-keyed variant remains a separate private trial. | [Dispatch experiments](superpowers/notes/2026-10-13-m16-indirect-dispatch-cache.md) |
| Pin the recording producer to core 0/core 2 | Logged rates regress; core 2 placement also has unresolved immediate affinity-restoration behavior. Producer remains unpinned. | [Placement trials](superpowers/notes/2026-10-12-m16-producer-and-scratch-pipeline.md) |
| Global worker boost; coarse replacement markers | Scheduling/instrumentation regress actual runs. Use bounded detailed scopes and measured phase-specific trials. | [Draw/proof census](superpowers/notes/2026-10-12-m16-draw-census-and-four-vertex-scan.md) |
| Broad draw batching | Actual compatible list edges represent only 7.17% of observed submissions; strips and state changes cannot be blindly merged. Census is implemented, batching is not. | [Draw census](superpowers/notes/2026-10-12-m16-draw-census-and-four-vertex-scan.md) |
| Narrow flat four-material batching | Actual152 merges zero draws; the model's 170 fewer submissions are not an observed saving. Prepared geometry ownership and the eligible numeric domain require a revised pilot. | [VitaGL-only evidence](superpowers/notes/2026-10-13-m16-vitagl-only.md) |
| Additional vitaGL speedhacks | Full pinned review covers 58 flags / 62 choices. Actual corrected-array DRAW_SPEEDHACK trial is slower: mean 5.12875 versus 5.6325 FPS before diagnostics. No adoption. Compressed-upload copy removal is the next mapped-source bundle; no new pool or single-buffer lifetime shortcut. | [Flags and whole-work removal](superpowers/notes/2026-10-13-m16-vitagl-flags.md) |

## Iteration and profiling improvements

| Tooling | Why it exists |
|---|---|
| SELF-only build and host0 launch | Build/deploy the actual game without repeated VPK packaging or slow installation. Freeze executable, ELF and metadata before running. [Workflow](superpowers/notes/2026-10-10-m16-iterations.md) |
| Persistent exact shader cache and separate warmups | Avoid recompiling known pairs inside performance windows; preserve the candidate's own profile and cache provenance. [Stage workflow](superpowers/notes/2026-10-12-m16-stage-specialization.md) |
| Separate actual JSRF CPU/GPU runs | GPU HUD uses PerfMon; concurrent CPU profiling can corrupt or block capture. Retain usable raw traces even when a later game run fails. [Razor](superpowers/notes/2026-10-10-m16-razor.md) |
| Hardware GPU timing separate from SGX | After idle-devkit reboots,176/177/180 pass native required-metric and frame correlation.177/180 each contain50,967 paired samples with qualified sampled processing-activity durations. Previous169/171/173 remain invalid and CSV175 remains empty. The exact stale-state cause is unknown; individual draw durations, GUI/replay and FPS gains remain unqualified. Keep each raw file and own symbols. [Current diagnostics](superpowers/notes/2026-10-13-m16-vitagl-only.md#gpu-timing-correlation-diagnostics) |
| Retain CPU function/mapping symbols in optimized SELF | Thread-only timelines were insufficient. Matching SELF/ELF, runtime fingerprints and native exports establish what can be resolved. [Razor](superpowers/notes/2026-10-10-m16-razor.md) |
| Bound capture duration/buffer transfers | Large transfers fail or perturb runs. Report actual duration, dropped/unresolved data, clock warnings and partial PFT explicitly. [Razor](superpowers/notes/2026-10-10-m16-razor.md) |
| CPU analysis with core 0–2 scheduler intersections | Separate wall scopes from recorded execution and waiting; avoid adding overlap twice. [Scheduled overlap](superpowers/notes/2026-10-12-m16-marker-scheduled-overlap.md) |
| Production-free renderer markers and initial phase observers | Split actual validation, uploads, admission, fallback, uniforms, draws and presentation. Production compiles the scopes out; inclusive totals need scheduler/overlap analysis. [Renderer phases](superpowers/notes/2026-10-12-m16-renderer-phases.md), [initial observers](superpowers/notes/2026-10-10-m16-profile.md) |
| Marker-free actual-game control — measured | Keep Razor capture/frame sync and matching symbols, compile detailed scopes out consistently. CPU133 retains 386,940 samples/1,362 functions; frame2401 logs 5.43 versus CPU129 5.67 FPS. No speedup established. [Structural work](superpowers/notes/2026-10-13-m16-structural-optimization.md) |
| Public marker-free CPU option | JSRF_VITA_RAZOR_SCOPES=OFF retains PERF setup, driver frame sync, symbols and explicit capture APIs while removing automatic operation markers. CPU153 uses this mode for a new actual JSRF sample. [VitaGL-only evidence](superpowers/notes/2026-10-13-m16-vitagl-only.md) |
| Own-process module metadata | Add ordered runtime modules while preserving the executable identity, digest and PID/loaded-path gates. Actual CPU158/160 enumerate16 modules with31 segments. CPU158's unknown PCs remain outside those module ranges; no guessed function names are assigned. [Coverage limits](superpowers/notes/2026-10-13-m16-vitagl-only.md#public-cache-reconciliation-and-current-cpu-evidence) |
| GPU-only native Razor HUD | Make the devkit GPU job/buffer display visible using native VitaGL profiling and documented settings. GPU-only165 completes; the user confirms flicker persists with the public vblank option in166. The double-buffer diagnostic167 has no recorded visual verdict. Neither option is adopted. Visibility, stable lanes and replay/timing qualification are separate checks. [HUD evidence](superpowers/notes/2026-10-13-m16-vitagl-only.md#visible-native-razor-hud) |
| Runtime shader source associations | Select the exact isolated vitaShaRKdf24065 archive/header through VitaGL's public association API and a fresh compiler-specific cache. Actual JSRF168 produces seven SDB files matching all ten stages in five cache records; its fresh SGX loads with zero native errors/warnings. GUI association, capture resource completeness, replay and draw timing remain unverified. No FPS gain is claimed. [Association evidence](superpowers/notes/2026-10-13-m16-vitagl-only.md#runtime-shader-source-associations) |
| Read-only host0 shader seeds | Stage full-identity shader records through the served filesystem instead of repeated target transfers. UX0 remains first; seed reads retain size, identity and SDK checks, with no promotion or larger pool. CPU153's 118 local records stage in 2.758 seconds and produce 32 validated runtime hits; its route completes with exact restoration. [VitaGL-only evidence](superpowers/notes/2026-10-13-m16-vitagl-only.md) |
| Complete same-owner frame analysis | Count only contained child scopes; exclude partial edge frames when comparing uploads/prepasses. [Overlap analysis](superpowers/notes/2026-10-13-m16-admission-setup-overlap.md) |
| Copy, material, proof and adjacency censuses | Choose structural optimizations using actual callers/bytes/keys/reuse, rather than assuming a hot helper's traffic. [RHI census](superpowers/notes/2026-10-11-m16-rhi-census.md), [copy census](superpowers/notes/2026-10-13-m16-copy-caller-census.md) |
| Reuse identical probe kernel objects | Latest RED/GREEN test shares the generated native-kernel object after checking source/macro identity, while candidate/tests recompile. This saves repeat compilation; it changes no game code. |

All private profiling output is under `Desktop/jsrf-razor`, with its
`JSRF-Razor-Index-20261011.md`. Each available raw capture retains its own SELF,
ELF, source, vitaGL archive, shader cache and hashes. Preferred CPU92/GPU93,
latest unchanged-binary control CPU125/GPU126, recent CPU123/GPU124, copy census
CPU103, unresolved CPU112/GPU118 and earlier CPU5/GPU4 evidence remain available.
Current decoder CPU129/GPU130 and mapped-output CPU127/GPU128 comparisons retain
their own matching artifacts. GPU130's console/file completion discrepancy and
the mapped standalone probe's teardown fault are explicit qualification limits.
The 2026-10-13 user-requested cleanup retired superseded raw packages and
duplicate build/log payloads; compact results and historical manifests remain
under `retired-evidence`. Older notes describe the evidence available when they
were written; the desktop index is authoritative for raw files still present.
Original retired manifests do not imply that deleted files are available.
Future retention keeps preferred/control/active comparison pairs and unresolved
diagnostics, then archives compact results when raw payloads are superseded.
GPU native loading with zero errors is not GUI replay or pixel validation.
PC samples are not a timed function timeline; inclusive user scopes are not
exclusive function cost.

## Acceptance and maintenance

A candidate needs an independent original/control, behavioral checks, a
warning-free build and the applicable local gate before actual-game promotion.
The earlier local performance gate was 5%; some earlier lookup experiments use
their documented 10% gate. A local pass alone does not permit default adoption.

Keep numeric domains, result tolerances, stack residue, ownership, resource
lifetime, memory budgets, queue limits, pacing and watchdog requirements.
Protect complete-frame image/hash/audio behavior and qualify sustained
performance in the relevant scenes. [Binding M16 spec](superpowers/specs/2026-10-10-m16-cortex-a9-design.md).

The [device validation procedure](superpowers/notes/2026-10-09-m15-device-validation.md)
and [M15 review/fix record](superpowers/notes/2026-10-09-m15-review.md) retain
the earlier production checks and limits. Every current M15/M16 investigation
note is linked from this guide; those notes preserve the detailed chronology.

Update this file in the same change as an optimization or a ruling that changes
its status. Add what the original path paid for, what replaces it, why, the
actual measured workload/platform, evidence links and limitations. Retain failed
experiments. Generated game code, microcode, geometry, art, VPKs and traces stay
outside version control.

### Native byte partition: CPU186 trial, adopted as game code

**Adopted (2026-10-16):** 0x00012A20 is decompiled as `task::radix_pass_descending`
(`game/src/task/radix_pass.cpp`), a THISCALL row in `game/overrides/task.inc` with
the `radix_pass_sorted` footprint (`each_or_clusters` over the nodes' links), so
both hosts run it; the real rows go from 317 to 318 (spec M16-D16).

Read-only Ghidra identifies0x00012A20 as integer linked-list byte partitioning.
Replacing its translation with a readable native loop passes323 whole-memory,
stability and shift comparisons on host and Vita. Synthetic full-pass Vita saving
is7.790%; actual JSRF PC samples confirm execution. This does not establish an
FPS gain or production adoption. Final uncaptured8.60–8.88FPS windows are unpaired.
Four own-symbol CPU traces are available; shorter late PFT retains4,395 records,
with frequency warning and dropped graphs. Admission and vertex fallback remain
larger sample costs. [Evidence and limits](superpowers/notes/2026-10-14-m16-native-buckets-cpu186.md).

### Current selection and profiling preference (2026-10-14)

The user explicitly supersedes the5% local acceptance threshold: smaller verified
CPU-work reductions may be retained. Report measurements and identical-code noise;
a small positive timing alone does not prove reduced work. Correctness, numeric,
memory, ownership and existing game pacing gates remain binding. Historical
rejections/results above remain unchanged as evidence, with threshold-only
candidates eligible for reconsideration.

New CPU traces use maximum buffers. Occam3.60 exposes no CPU sampling-rate option;
use native PC sampling and full hardware PFT without inventing a rate setting.
New GPU traces use high rate/high size (1M samples/second,96MB) and retain the
required Vertex/Fragment Processing Job Active metrics. Large transfer stalls and
dropped callgraphs are recorded, rather than silently falling back to low settings.

Authoritative CPU185/186 Ninja/renderer snapshots use the public serial proof;
the historical private three-core/overlap renderer is not linked in those builds.
Private188 attempted whole-proof scheduling around the current proof and renderer.
Although verdicts matched,56 of128 required numeric-state comparisons failed,
including16 errno differences. It is not qualified for integration. Private190
instead transfers only integer geometry scans to a worker and keeps floating-point
normalization and interval propagation on the owner. The expanded serial and
synchronous-worker checks each pass8,928 comparisons; a bounded two-slot pipeline
passes9,056 host comparisons and compiles warning-free for ARM. The synchronous
per-group transport and bounded pipeline both regress host timing, so neither is
enabled in the public renderer. Actual JSRF196's pre-boot core0-worker/core1-owner
comparison now passes9,056 checks on Cortex-A9 with zero full-word differences.
Six alternating pairs reduce complete-helper time8.2584%, versus a -0.1060%
identical-code control difference. This is retained-input proof timing, not game
FPS. Private197/198 complete the actual renderer trial with identical pinning and
storage in serial and ring modes. Five matching late reports before198's PC
capture average9.58 versus7.646 logged FPS, about20.19% lower with the ring. This
single route pair does not establish a precise causal difference, but the candidate
is rejected. Shared199 restores the unpinned serial renderer with a warning-free
build; no new device performance claim is made for that restoration. Both raw PC
traces and own symbols remain available.197's PFT is partial;198's PFT request
failed after the application ended. Native process exit bypasses the renderer
destructor, so on-device destructor cleanup is not claimed. The
[thread result and structural priorities](superpowers/notes/2026-10-14-m16-thread-ring-and-next-structural-work.md)
describe the next preparation/reuse work and the current trace limitations.
The completed200 ownership audit finds no safe API-level content generation:
vertex Lock exposes writable guest memory and an original wrapper also returns
raw index bytes. The first structural experiment targets frame-owned raw geometry:
combine required capture with integer preparation, then measure exact range
sharing with lookup/equality costs included. Per-draw proof/numeric effects stay
in their original order. Native model/pose/material preparation offers the larger
ceiling, but its complete writer/reader and invalidation boundaries remain to be
established. That experiment is now closed: actual JSRF201's pre-boot comparison
passes8,928 parity checks, but A9 complete capture/preparation/proof cost increases
28.25% and62.92% on the retained frames, against0.23%/0.29% identical-code differences.
No adoption or lookup retuning. The public serial renderer continues unchanged.
The [preparation result and native producer selection](superpowers/notes/2026-10-14-m16-owned-preparation-result.md)
record the rejected version, an unobserved packing producer and an observed
hierarchy with small direct CPU share. Private207 removes dense constant-table
construction, preserving arithmetic/effects. All8,928 host/A9 parity comparisons
pass, but complete-helper timing saves1.995% on2251 and loses4.932% on2851,
against0.179%/-0.139% identical-code controls. The smaller saving is eligible;
the regressing workload prevents broad adoption. No actual-game FPS gain or
constant lookup retuning is claimed. Shared208 restores the serial build.
The historical threading measurements are not185/186 coverage.

Fresh207 maximum-buffer PC/PFT captures are retained with their own SELF/ELF.
The PC export has209,276 samples/193,536 unresolved(92.48%), outside all recorded
TM module segments. The vendor HitCount table contains those low addresses;
no guessed rebase or renormalized renderer share is used. SELF/runtime identity
checks pass. PC-first/PFT-last does not eliminate this symptom. PFT has83 named
timed records/30 names, a frequency warning and18 native loader errors/dropped
graphs; it supplies partial hierarchy only. This window cannot select the
largest current optimization from its known-function ranking.

The smaller-savings ruling also reopens the earlier fused scan, whose historical
Vita combined-work saving was2.04%. Private194 applies only its three scan hunks
to the current serial renderer. The admission body matches the historical
candidate, but current helper implementations differ, so the old hardware pass
alone does not qualify it. Fresh host and Cortex-A9 group checks each pass101,376
comparisons covering endpoints, padding, required numeric state, errno and source
bytes. The private actual JSRF build is warning-free and its device trial reached
`run-for elapsed`; the application is absent and prior configuration was restored
with exact readback. Its maximum-buffer PC capture retains390,266 process samples,
matching SELF/ELF and unresolved/module-only diagnostics. Input admission and
interval propagation account for8.73% and8.91% of process samples in that window;
these are not frame durations or a demonstrated removable cost. No paired current
FPS or CPU saving is established. The initial standalone
test lacked link relocation records and faulted in newlib initialization; its
corrected run and the original failure remain outside the repository.

The [geometry reuse census and actual186 core occupancy](superpowers/notes/2026-10-14-m16-admission-geometry-reuse.md)
support testing reusable geometry bounds and one scan worker. The retained packets
are historical: duplicate geometry does not prove reusable complete admission or
a current-build saving. The public CPU analyzer now distinguishes recorded idle,
unknown coverage and idle/active conflicts, with thread IDs for duplicate names.

The [owned constant validity255 trial](superpowers/notes/2026-10-14-m16-owned-constant-validity.md)
tracks exact validity at register writes and carries it with immutable draw
snapshots, eliminating repeated consumer scans without changing bindings or
fallback. Host parity passes312,064 comparisons plus15,168 factory checks;
actual JSRF PC/PFT and matching symbols are retained. A fresh original256 control
without component observers measures admission81.193 to75.501ms and complete
renderer188.138 to182.276ms. Producer preparation increases0.749us/call; setter
sampling rises. Configuration matches, but host-frame/vertex populations are
unpaired and PFT remains limited. Candidate retained for further trials, with
no production FPS or full A9 numeric/image adoption claim. The original10.400ms
category is not the net saving. Repeated proofs remain the larger target.

High-rate/high-size GPU189 retained96MiB of raw samples but failed native Razor
correlation with "GPU Trace is too small". Its activity diagnostics are not valid
per-draw timing. GPU192 repeats the same frozen application with overview group0
at high rate/high size; acquisition completed but native correlation also failed
with the same trace-too-small error and zero qualified complete frames. Its
152.914ms recorded window and hardware activity intervals are diagnostic only.
Overview does not provide individual-draw correlation. Raw evidence and own symbols
remain in their separate Desktop/jsrf-razor packages.

Earlier-phase GPU205 keeps frozen184/group45/high1M/high96MiB and stops the HUD
trace at240. Native required roles and final correlation pass, one process/five
complete frames, in152.908ms. GUI/replay, individual draw timing and the later
slow-scene workload are unverified. Sampled any-core vertex/fragment activity is
5.361/50.312ms, with53.026ms overlapping union; this is not total GPU busy time or
per-frame/per-draw cost. Raw PMON and exact symbols remain available through the
desktop index. [Current structural results](superpowers/notes/2026-10-14-m16-owned-preparation-result.md).

### Exact small-draw CPU route (258, private trial)

Actual JSRF now compares complete native CPU lowering against repeated GPU
admission for ten16-vertex draws/frame, using one executable with explicit
modes. Selected draw-body medians fall9.915 to2.668ms in the later PC scopes,
including conversion, upload and submission. Whole-renderer medians are181.983
to176.668ms in independent unpaired windows. This is a measured opportunity to
remove repeated work, not a production FPS or total-process CPU-saving claim.
The smaller whole-frame percentage is not a5% acceptance veto.

All80 device CPU-route state samples change FPSCR60000014 to80000014; control
samples remain60000014. Other observed bits and errno match, but sticky bits
were already set and complete caller state is unqualified. The proof-only NZCV
exception is not extended to CPU fallback. Public routing remains unchanged
pending actual-input A9 numeric and rendered-output qualification. Both max-buffer
PC/PFT captures, exact ELF/SELF and raw observations are retained under the
small-control/native-v258 Desktop folders. [Results and limits](superpowers/notes/2026-10-14-m16-small-native-draw-result.md).

Follow-up259 passes2,560 complete native/interpreter comparisons on80 actual
Vita draws, including their live indices and texture scales, with exact full
FPSCR/errno/output agreement. All80 complete CPU-route draw calls preserve the
observed incoming state; the earlier258 status difference was measured only at
the lowering boundary. This is not a paired original-GPU-route qualification.
Actual command/state census finds two compatible five-draw runs per frame,
providing a ten-to-two submission experiment without crossing command gaps.
No batch is implemented or image-equivalent yet. Max-buffer CPU traces, own
symbols, raw qualification and a title-menu probe are retained in the259 Desktop
folder. New trace coverage is poor and supplies no performance claim.
[Qualification and limits](superpowers/notes/2026-10-14-m16-small-native-qualification.md).

### Complete native-route census (260, rejected broad policy)

One executable now measures all20 supported vertex categories through current
GPU admission versus existing complete native CPU lowering in actual JSRF.
Broad native routing loses: diagnostic complete draw means128.022 to178.744ms;
CPU lowering26.950 to151.740ms, replacing75.380ms of admission. Later independent
complete renderer scopes average195.717 to243.322ms. Populations differ in five
category/frame records; nested measurements are not added or projected into FPS.
Large accepted geometry stays on the GPU. G18 again benefits9.536 to2.293ms;
already-falling-back G11 benefits11.004 to7.016ms by avoiding unsuccessful proof.
Neither route is adopted by this performance test.

The pinned VitaGL source confirms an intermediate CPU-output copy can be removed
using a bounded lowerer destination and fresh public mapped/scratch VBO storage.
This needs implementation and actual testing; it supplies no measured saving yet.
Both modes retain max-buffer PC/PFT traces, own symbols, raw observations and
title probes under Desktop/jsrf-razor. PFT and dynamic group-marker labels remain
limited; caller status and independent images are not parity-qualified.
[Results, rejected categories and next implementation surface](superpowers/notes/2026-10-14-m16-native-route-census-result.md).

### Exact constant-query reuse (261, qualified private candidate)

Admission repeatedly unions the same unchanged constant rows within a proof.
An eight-entry exact-query cache removes those repeats while retaining ordered
unions, singleton reads, arithmetic and fallback. Actual JSRF recorded scheduled
admission overlap falls76.854 to74.414ms/frame (2.440ms,3.175%); independent short
windows are not sustained FPS or full-process CPU measurements. No5% floor
discards this CPU saving. Renderer wall time189.188 to182.897ms includes other
variation and cannot all be attributed to the cache.

Host324904 comparisons and actual A9 97792 paired comparisons pass, the latter
with full observed FPSCR/errno agreement across32 seeds/eight frames. One title
probe is byte-identical. Public generic admission/constructor code stays original;
the private renderer path starts after its existing owned-constant validity gate.
All final runs and configuration restoration close successfully. Max-buffer CPU
captures, matching symbols and raw qualification remain under Desktop/jsrf-razor.
Public integration and sustained validation remain; stable60 is unmet.
[Implementation, results and limits](superpowers/notes/2026-10-14-m16-exact-constant-queries.md).


### Consumed constant gate and complete Draw follow-up (262/263, not adopted)

The full admission audit identified32 draws whose CPU fallback was triggered by unused constant97.w. An exact program/layout/constant guard preserved the original lane and admitted those32/1963 retained draws. Host47,924 guard checks pass. Actual A9 qualification covered1024 lowering/admission comparisons; the only state difference was FPSCR condition flags. Following lookup revealed a missing GPU pair, which the normal startup warm-up then compiled. A second full Draw run genuinely used GPU execution in32/32 candidate samples; all32 condition-flag differences survived the caller, with one first-use errno difference. The original route remains selected under the existing numeric contract. No performance saving or new numerical exception is claimed. See [the investigation result](superpowers/notes/2026-10-14-m16-consumed-constant-result.md). This closes a concrete hypothesis instead of repeatedly treating the unused lane as an unmeasured potential win.

### Duplicate interval products (264/265, not adopted)

The complete admission census found that79.76% of interval multiplies had a
bit-identical point operand, allowing two rather than four ordered products.
Host qualification and timing supported a Vita trial. Actual JSRF admission
scheduled overlap instead measured76.707 to77.278ms/frame across five complete
independent windows per arm; no saving supports adoption. One candidate window
has one fewer admission, and the probe images differ, so neither exact paired
cost nor output parity is claimed. Numeric mode2 was not run. Matching CPU
captures/symbols and all outliers remain available. The original multiplier
stays selected. [Evidence and limits](superpowers/notes/2026-10-14-m16-point-interval-result.md).

### Maintainable query-cache integration (266, not adopted)

One shared templated proof avoided maintaining two copies of its rules, but
changed generated comparison instructions. Actual JSRF plus independent cases
completed201216 paired comparisons: all live inputs matched;48 independent
rounded-MAD samples changed NZCV only. The explicit public full-state contract
fails, so this integration stays out. Next is one shared source with the generic
preprocessed program and emitted instructions preserved, rather than flag repair.
The earlier261 CPU saving remains private evidence. [Qualification and artifacts](superpowers/notes/2026-10-14-m16-query-integration-result.md).

## GPU-only vertex execution270 (implementation complete; device qualification pending)

User direction removes entire categories of admission work: numeric vertex scans,
interval propagation and automatic CPU vertex expansion in the GLES2 NV2A draw
path. Owned source inputs go directly to GPU programs; missing programs fail
explicitly. This supersedes the proof/cache candidates rather than combining
with them. GPU arithmetic edge tests and point binding fixes accompany removal.

Focused verification: 103 cases and 39,274 assertions pass; warning-free Vita builds.
Initial JSRF trials exposed cold shader stalls and shared-heap exhaustion.
Exact host translation, PC compilation and validated VitaGL cache records now
prepare24captured pairs. Actual274 imported them, rendered the title scene and
reported16557GPUdraws/0CPUfallbacks. Its sampled trace contains1442resolved
function names;7complete renderer scopes average72.534ms inclusive wall, with
9.854ms frame validation. Captured title pacing remains about6FPS. The PFT
trace dropped fragments and is diagnostic only; the full run did not complete.
Separate GPU271 hardware trace fails native correlation as too small despite
high rate/high size and the required metrics. No FPS gain, whole-game
shader coverage or complete rendering qualification is claimed.
See [GPU-only result270](superpowers/notes/2026-10-14-m16-gpu-only-result.md).
