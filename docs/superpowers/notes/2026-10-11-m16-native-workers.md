# Vita renderer fallback worker measurements

The user's three-core steering applies to application cores 0-2. M16-D4
requires measured partitioning, independent scratch, immutable inputs,
disjoint output ranges and joined lifetime before adopting worker/affinity
changes. These experiments remain private; production scheduling is unchanged.

## Exact fallback packets and isolated costs

A frozen current serial fallback is compared with a persistent blocking
worker on core 0, caller on core 1, both at priority 160 and ARM 333 MHz.
The worker uses a 256 KiB stack, independent batch workspace/input/output
scratch, and the caller's FPSCR for each job. Source/constants are read-only;
output and point vectors are sized before publication. Parts split on whole
32-vertex batches. The caller joins before resetting storage, appending
indices or returning. Draws below 256 vertices remain serial. There is no
idle spin and no additional full output arena or CDRAM copy.

The same-code control passes 928 exact packet checks and fails the existing
five-percent performance gate: 3,288,097 versus 3,274,779 us. The candidate
passes the same checks for all 29 actual captured bindings, four packet
layouts, points, shortened tails, unaligned input and both FPSCR.FZ settings.
Packet bytes, indices, layout, first/count, point bits, reasons and source
bytes match. Its explicit dispatch count is 1,188.

Three alternating rounds of 100 calls on each of the four remaining RCC-era
CPU bindings include publication, wake and completion waits:

| Binding | Vertices | Serial us | Worker us |
|---|---:|---:|---:|
| 17 | 840 | 938,725 | 503,834 |
| 20 | 788 | 1,688,928 | 886,440 |
| 23 | 286 | 627,687 | 370,251 |
| 27 | 16 | 37,026 | 35,553 |

Aggregate 3,292,366 versus 1,796,078 us is a 45.4% local reduction. The last
binding stays serial. This is an isolated owned-fallback measurement, not
whole-game FPS or proof that all remaining CPU work is parallelized.

Packages and frozen sources are retained under `Desktop/jsrf-razor`:
`JSRF-Razor-native-worker-control-v1-20261011` and
`JSRF-Razor-native-worker-candidate-v1-20261011`. Initial test compilation
exposed an oversized memcpy bound; an explicit corpus bound fixes it. A
Ninja log recovery warning from overlapping private build observations is
retained; the final sequential build recheck is warning-free. Do not use that
initial warning-bearing build as warning-free evidence.

## Actual JSRF trials

Both private actual-host candidates complete through frame 2398 with 49,371
GPU draws / 7,047 CPU fallbacks and the same guest arena peaks:
100,737,024 reserved / 93,237,248 committed, highest end `0x08640000`.
Application absence and exact restored configuration readback are verified.
The deliberate Razor breakpoint monitor exit `-1` is recovered; the game's
process exit code is unobserved. Devkit Size profiling does not qualify the
final Console Size host memory budget.

The v12 candidate pins the rendering caller to core 1 and worker to core 0.
Its late-title scheduler interval is 363.198 ms: the main thread has
216.349 ms on core 1, the worker 16.635 ms on core 0, and a busy guest thread
63.403 ms on core 0 / 92.768 ms on core 1. Core 2 is largely idle. Pinning
only the renderer/worker does not establish the desired three-role placement.
Its native PFT retains 152 timed named records / 46 names, three unresolved,
a frequency warning and ten native errors. Large rendering fragments are
dropped, so retained function timings cannot support a whole-frame comparison.

The v13 private wrapper additionally pins guest callbacks named `xbox thread`
and `xbe entry` to core 2, at their existing priority. It changes neither
audio/timer/driver masks nor production APIs. In the late-title 371.188 ms
interval, the main thread runs 218.506 ms on core 1, the busy guest
157.595 ms on core 2, and the worker 16.841 ms on core 0. Game occupancy is
4.65%, 58.87%, 46.03% across cores 0-2. The source explicitly sets these masks;
the scheduler bars independently confirm the recorded core residence.

V13 retains 522 named timed records / 231 names, two unresolved, a frequency
warning and ten native errors. Its retained admission calls consume
14.139 exclusive ms plus 6.202 ms of intermediate checking; these are partial
instrumented records, not a complete timing budget. The late-title slowdown
persists in both runs. Neither placement nor the local fallback gain proves
a whole-game improvement; no public worker/affinity adoption is claimed.

Matching actual CPU packages:

- `JSRF-Razor-GLES2-GPU-vertices-v12-20261011`: SELF
  `2E0F7E844D242DFCB47747DFEEB945B9D479397ABA5803D0FC15AB9850E43882`, ELF
  `74E60E1E73578D4E92DC27CB901D235715AA9EE3ABE96F53B5133AF941477B54`.
- `JSRF-Razor-GLES2-GPU-vertices-v13-20261011`: SELF
  `05CECB2D3ECEF4DD537F31740D06C19B837DD1011A1708B489BCE036825C2F66`, ELF
  `F466509C70F0D953CDD14E8837070AE1EA936175078F2283E0BEF29DD278DDB0`.

Each retains raw RZR, source overlays, symbol files, native loader logs and
quality reports. V12's separate `report-cores` reanalysis preserves its
original report; V13's ordinary report includes the committed core analysis.
GPU v9's loadable SGX and older GPU v4's clean PMON remain available with
their own executables; newer PMON failures are explicitly retained.

## Parallel admission prepass

The same persistent worker also partitions independent owned draw admission
checks before shader selection. Storage holds at most 4096 verdicts/reasons;
larger frames use ordinary per-draw checking. Frames with fewer than sixteen
NV2A draws remain serial. Alternating draw indices give each part its own
verdict and string. Publication carries the caller's FPSCR, and the caller
joins before compilation, GL calls or submission. Numeric guards are unchanged.

The same-code control passes 92 exact decision/reason/source checks and fails
the five-percent speed gate: qualified totals 162,270,640 / 162,270,778 us.
The candidate passes 102 checks. Three alternating rounds of 100 calls give:

| FPSCR.FZ | RCC policy | Serial us | Parallel us |
|---|---|---:|---:|
| 0 | Conservative | 3,393,760 | 1,954,232 |
| 0 | Qualified | 8,094,410 | 4,868,969 |
| 1 | Conservative | 3,393,477 | 1,953,574 |
| 1 | Qualified | 8,095,869 | 4,868,758 |

Qualified totals 16,190,279 / 9,737,727 us are a 39.9% isolated reduction.
The control uses ten times as many calls; compare its within-run ratio,
not its total duration against the candidate. Source/constants remain owned
and read-only; the prepass neither copies vertex streams nor touches CDRAM.

A separate hardware boundary probe passes 252 decision/reason/source checks:
all 29 captured bindings as small draws and repeated point frames, both RCC
policies and both FZ settings, mixed fixed/NV2A frames at fifteen/sixteen
programmable draws, empty frames, 4096 draws and the over-budget fallback.
Prepopulated verdicts expose stale results. An injected fault retaining
over-budget verdicts is rejected with `Over-budget verdicts were retained`.
The correct candidate exits successfully. Both binaries, sources and logs
remain under `JSRF-Razor-admission-boundaries-{fault,candidate}-v1-20261011`.

Actual JSRF CPU v14 completes with the same 49,371 GPU / 7,047 CPU draw totals
and guest arena peaks. Its late-title PFT covers 318.202 ms. The main thread
has 153.453 ms on core 1, the worker 80.430 ms on core 0, and the busy guest
156.267 ms on core 2. Recorded game occupancy is 25.39%, 48.22%, 53.28%.
These observations establish that the prepass uses core 0 in the game;
different capture windows cannot establish an FPS gain. Late-title rendering
still takes roughly 290-307 ms in the observed window.

V14 retains 366 named timed records / 124 names, one unresolved, one frequency
warning and ten native errors with dropped fragments. Its partial admission
records consume 78.093 exclusive ms plus 40.770 ms of intermediate checking.
Do not add surviving fragments into a complete frame budget. The frozen
private source identity matches SELF
`ED5445772468141532F74C5449005A7B83F1C41CA1741BDC989D716F7948FC32`
and ELF `207074C309421256C7861902FEA12DCC21D93FAE68B63840A43EE4582A5D55BB`.
No public worker, affinity or prepass adoption follows from this trace alone.

The separate actual JSRF GPU v15 run completes normally with the same draw
totals/guest peaks and exact configuration/HUD restoration. Its 27,408,840-byte
SGX loads in the native Razor model with zero errors or warnings; GUI/replay
inspection remains unverified. SGX SHA256 is
`6DE60F09CD9A44183FFDC3887FAE2C9026681B720B36A252DA871461260B7B66`.
Its PMON still fails correlation because Vertex/Fragment Processing Job Active
metrics are missing. Keep the failed trace; use older v4 for a clean overview.
V15 has its own SELF `A327EB4D4E3C6ECC523D74CF4612448D54AE80809F058637E344C9D3A07F3063`
and ELF `01B35ED3CB42C985E29B073DDB2B149790DF714ABA34E425C3B513A56B101ECB`.
Use those binaries with its SGX, rather than CPU v14's executable.

## Wider initial enclosure

A separate serial comparison isolates scan cost from existing worker gains.
The reference is the frozen public 128-vertex guard, compiled under a distinct
symbol. The candidate first scans a whole draw into one conservative enclosure;
a successful proof avoids repeated propagation. On failure it replays the
original 128-vertex guard, preserving its exact result and failure reason.
No interpreter operation, bound, approximation margin or point check changes.

The initial v1 preserves 102 captured decisions/reasons/source checks and cuts
qualified serial totals 16,189,044 to 13,912,144 us, but regresses conservative
policy totals by about 2.37 times. That version is not adopted. V2 runs the
wide proof only with the qualified RCC policy and only for programs requiring
interval propagation; the binding-only path remains direct.

Three alternating rounds of fifty calls, with publication/worker work absent
from both timed functions, give:

| FPSCR.FZ | RCC policy | Original us | Wide-first us |
|---|---|---:|---:|
| 0 | Conservative | 1,693,792 | 1,672,897 |
| 0 | Qualified | 4,036,189 | 3,474,059 |
| 1 | Conservative | 1,693,530 | 1,671,701 |
| 1 | Qualified | 4,037,124 | 3,472,755 |

Qualified totals 8,073,313 / 6,946,814 us are a 14.0% isolated reduction.
Coverage remains 25/4 qualified and 17/12 conservative. The broader 252-case
boundary harness also passes against the independent original guard, including
all captured points under both policies/FZ settings. Sources, executables and
logs are frozen in `JSRF-Razor-admission-wide-{candidate,boundaries}-v2-20261011`.
Initial reference-only builds failed warnings-as-errors because fallback layout
helpers were unused; those helpers are omitted from the narrow reference.
The final sequential build is warning-free. The two initial failed logs remain
available; they are not qualification evidence.

The combined actual-host v16 route completes with unchanged GPU/CPU draw totals
and guest arena peaks. However, its startup capture fails before producing an
RZR: native Razor reports `Unknown Packet was found at 168171 : 2`, missing
scheduler events and `Cannot convert capture data to RZR format`. Logs and
matching SELF/ELF are retained; this run does not supply a function timeline.
Application absence and restored configuration readback are verified. A separate
fifty-ms PFT trial uses the same frozen executable to test a shorter trace,
rather than replacing or relabeling the failed hundred-ms capture.

That shorter v18 trial completes successfully with the same draw totals and
guest peaks, verified application absence and exact restored configuration.
Startup has 1,429 named records / 486 names with ten native errors. Late title
has 334 named records / 152 names, no unresolved records, one native illegal-PFT
error and one frequency warning. The measured late capture length is 105.856 ms,
not the requested fifty ms. Both function timelines and their matching symbols
are available; they do not qualify complete frame costs or production FPS.
V16's failed conversion remains separate. The v18 ELF/SELF are byte-identical
to the frozen v16 executable, and the source identity is retained with both.

## Strict ARM32 bounds comparisons

The v19 actual-JSRF PC capture identifies admission scanning as 21.58% of
260,204 game-process samples; interval propagation accounts for 5.69%.
These are sample shares, not elapsed durations. Matching SELF fingerprint,
segment digest and function extent map the hot runtime PCs to the frozen
ELF. Disassembly shows scalar VFP comparisons and spills in the FLOAT bounds
loop: GCC scalarizes the NEON floating comparison intrinsic under strict FP.

Keep the existing integer normal-or-zero classifier and compare/select tie
behavior. After classification, ARM32 uses an explicit `vclt.f32` comparison;
the assembler encodes this as `vcgt.f32` with exchanged operands. AArch64
retains its intrinsic. No fast-math, FMA, FPSCR setting, load extent, numeric
bound, group size, point check or shader profile changes. NEON's denormal
behavior is irrelevant here because denormals are rejected before comparison.
Comparison masks retain the first value on ties, including signed zero.

An independent bounds harness compares exact endpoints and rejection results
for FLOAT1-4, offsets 0/1/3, counts 0/1/2/127/128/129/4096, signed-zero ties,
normal endpoints and exceptional inputs under both FPSCR.FZ settings.
All 384 checks pass. The same-code control fails the five-percent speed gate
as expected (8,461,142 / 8,462,226 us); the changed comparison passes
(8,458,231 / 3,345,533 us), a 60.4% isolated scan reduction at ARM 333 MHz.

The combined private wide-first candidate also passes 102 captured admission
checks and 252 boundary checks against the independent original serial guard.
Qualified-policy totals are 8,067,410 / 3,789,889 us, a 53.0% local reduction;
conservative-policy decisions and reasons remain exact. This combined result
must not be added to the separate component percentages. Private worker,
affinity, prepass and wide-first changes remain unadopted.

A separate actual VitaGL pixel replay changes only the comparison helper
against the public libraries. All 29 captured cases pass 614,843 assertions:
zero RGB differences, 25 GPU draws and four CPU fallbacks. Source, binaries,
build logs and hashes are retained in `JSRF-Razor-GLES2-neon-live-v1-20261011`
and `JSRF-Razor-admission-neon-{candidate,boundaries}-v1-20261011` under the
Desktop `jsrf-razor` directory. The first pixel build failed because the
fixture source was missing; the corrected sequential build is warning-free.
Only that corrected build supplies rendered qualification.

Actual JSRF CPU v20 uses the frozen combined private candidate. The route
reaches `run-for elapsed`, preserves 49,371 GPU / 7,047 CPU draws and the
100,737,024 reserved / 93,237,248 committed guest peaks, and restores the
configuration byte-for-byte after application absence. Startup has 77 named
records / 32 names and two unresolved records; late title has 559 / 212 with
none unresolved. Their actual lengths are 108.933 and 153.097 ms for 50-ms
requests. Native Razor reports ten and nine errors respectively, including
dropped callgraph fragments. Keep these qualified partial function timelines
with their own SELF/ELF; they do not establish full-frame or production FPS.
The separate v21 GPU package has its own GPU-enabled binary and symbols.
Its actual JSRF route exits normally with the same draw totals and guest peaks;
application absence, exact configuration readback and HUD restoration pass.
The fresh 27,433,448-byte SGX loads with zero native errors/warnings, while
the 100,664,012-byte PMON still fails Vertex/Fragment Job Active correlation.
Both raw files, shader cache, matching SELF/ELF, sources and native loader
reports are retained. SGX GUI replay remains unverified; PMON is not usable
as a performance overview. The older clean v4 overview remains separate.

The public admission helper now uses the tested ARM32 comparison. Its normal
GLES2 host build is warning-free and disassembly confirms vector comparisons
in all four FLOAT specializations. Targeted Windows x64 checks pass
18 cases / 4,723 assertions; GCC and Clang each pass 75 / 34,762.
No scheduling or wide-first behavior is included in that public change.

## Next measured work

Qualify the combined private prepass/wide-proof candidate in actual JSRF with
matching CPU/GPU symbols, then use matched observer-free production windows
before deciding adoption. Broaden admission regression cases before any public
scan change. Full native NV2A coverage, production FPS,
memory, pixels/hash/audio qualification and milestone review/PR remain open.
## Current serial wide-proof refresh

The current public reference includes the later small-draw retry. An isolated
serial wide enclosure retains that retry and replays the original 128-vertex
proof on enclosure failure. Captured decisions/reasons match: 26 GPU / 3 CPU
qualified bindings and 18 GPU / 11 CPU conservative bindings. The bounded
main and boundary probes pass 102 / 252 checks, including both FZ policies.
Qualified local medians are 5,679,946 / 3,979,063 us (29.9454%). No fresh
identical-code RED control was run for this refresh; older controls are not
presented as current controls. This trial adds no parallel prepass or workers.

Private actual CPU v56 and separate SGX v57 complete fifty virtual seconds
with unchanged 86,227 GPU / 9,575 CPU / 11,000 opaque draws and guest peaks
100,737,024 reserved / 93,237,248 committed bytes. Configuration restoration
and application absence are recorded. CPU garage windows are 15.19/15.77/15.27
FPS; uncaptured GPU windows are 15.40/15.28. No sustained frame-rate gain is
established, so the wide proof stays private. The title PC interval has 88.1%
unresolved samples and cannot establish title cost. Garage has 224,139 samples
over 568.972 ms, 7,214 unresolved and 1,246 resolved functions; own-SELF native
export is clean. Fresh filenames avoid the earlier repeated-log-copy failure.

The initial GPU build fails because its 4,688-byte RX/RW gap cannot hold
4,804 bytes of SCE metadata. Its failure log is retained. A private capture
link option moves `.init_array` to `0x81a51000`, increasing the gap to 8,784
bytes without changing code/data/BSS contents or game memory limits. This
hardcoded capture correction is not public policy; ordinary public v59/v60
builds already fit. The corrected 15,349,464-byte SGX loads with zero native
errors/warnings; GUI/replay is unverified. Packages retain matching binaries,
source, cache provenance and hashes in Desktop/jsrf-razor. All full production
and stable-60-FPS gates stay open.
