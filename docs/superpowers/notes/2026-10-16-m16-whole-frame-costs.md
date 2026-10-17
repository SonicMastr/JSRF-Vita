# M16 whole-frame CPU priorities

Actual JSRF382 retains the qualified377 attachment body and GPU-only VitaGL
rendering. The 1081.686 ms maximum-buffer CPU capture contains complete
owner-thread markers and scheduling on application cores0-2.

| Scope | Complete instances | Scheduled CPU total | Mean per instance |
|---|---:|---:|---:|
| Game frame13A80 |15|732.776 ms|48.852 ms|
| GLES2 frame execute |15|441.525 ms|29.435 ms|
| Opaque vertex scan |660|162.808 ms|0.247 ms|
| Frame validation |15|26.517 ms|1.768 ms|
| Draw submission |1526|36.225 ms|0.024 ms|
| Audio mixer render |103|122.117 ms|1.186 ms|

These use each scope's own complete instances, not a shared frame set. Scopes
are nested and game/render threads can overlap; do not add costs into frame
latency. Profiling overhead is included. This is not uninstrumented FPS or a
project-wide improvement claim. Full-speed gameplay remains unproven.

The main game thread consumed785.254 ms of scheduled CPU, renderer449.294 ms,
and timers/DPCs196.155 ms during the window. Aggregate PC samples lack thread
and timestamp attribution and cannot identify individual timer-thread callees.
Audio mixer markers account for122.117 ms, but their cost alone does not justify
altering audio timing, quality or callback behavior.

Priorities: resolve the current object-preparation residual with383's bounded
markers; optimize the opaque-stage scan without losing its GPU alpha-test
savings; qualify offline O3 fragments for the newer GPU-only shader pairs.
Retained device cache entries for three projected-combiner keys match O1
payloads. The older matching O1 donor code differs only in its program GUID.
O3 replacements preserve vertex payload and pair identity and rebuild uniform
reflection; numerical rendering and hardware timing qualification remain open.

Evidence: Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v382-20261015/
whole-frame-cpu387.json and .md, with CPU-pc-sample/cpu.db and matching ELF/SELF.
Database SHA256: d96e9b365e13649828f84bcb063b5a28dd6a918b065a8885699935826fef2cca.
The private frame-cost387-v1/analyze.py clips scheduler intervals to capture
bounds, checks non-overlapping execution per thread, unions each marker family,
and intersects it with the owning thread's cores0-2 intervals.


## Current object preparation attribution383

The180-second actual JSRF run completed with91,505 GPU draws and zero CPU
vertex fallbacks. Config and HUD restoration/readback and application absence
passed. Capture:520,928 samples,1016.834 ms,15 complete frames and140 complete
81860 calls. Source369 retained, only33 diagnostic scopes added.

Outside the contained draw-entry union,81860 costs9.747192 ms/frame. Its
selected child-group union accounts for8.823172 ms; residual is0.924020 ms.
Largest observed groups (nested; do not sum):

| Group | Calls | CPU outside draws, ms/frame |
|---|---:|---:|
| Material41BF0 |168|3.966288|
| Preparation15F90 |56|1.995838|
| Model preparation47970 |140|1.897061|
| Animation69E10 |56|0.654513|
| Part preparation7EA80 |336|0.572600|

The42750 and427C0 callback envelopes retain only0.041889 and0.147153 ms/frame
outside their observed children and draws. The next native candidate therefore
targets41BF0 material preparation rather than those wrappers or tiny82770.
These are diagnostic inclusive costs with marker overhead, not removable-time
estimates or a performance regression versus369.

Evidence: Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v383-20261016/
object-regions383.json/.md and matching raw CPU capture/SELF/ELF.
Database SHA256:973fff04096e0458791ef2a7f33b442be74571c9df054d325b9b0c6ecebd5218.

## Scan memoization trial391

The private candidate memoizes previously accepted raw xyz triples within one
scan. ARM393 passed 212,416 decision, full FPSCR and errno comparisons before
installation. Trial391 changes only this implementation relative to382; all308
compiled-source settings and other implementation bytes were checked. Its
180-second JSRF run completed with86,663 GPU draws and zero CPU vertex fallbacks.
The maximum-buffer CPU capture spans1018.651 ms. Device options and HUD were
restored and read back after the run.

The comparison uses complete render frames and scans contained in their owning
frame, intersected with the owner's scheduled execution on cores0-2. Common
frame strata have44 scans each; baseline382 has15 complete frames and391 has14.

| Count-standardized measure |382|391|Change|
|---|---:|---:|---:|
| Render CPU ms/frame |29.458684|30.069507|+2.07%|
| Scan CPU ms/frame |10.857076|11.694508|+7.71%|
| Other render CPU ms/frame |18.601607|18.374999|-1.22%|

This is one instrumented window per version. Equal draw/scan counts do not prove
equal geometry, rejection prefixes or memo hit rates. Aggregate PC samples do
not identify the instruction's latency or belong exclusively to these complete
frames. No overall FPS or causal regression percentage is established.

The candidate is retained for refinement. The separate retained-input census
found55.919% memo hits, but the ARM static model adds lookup/miss instructions
and stack traffic. The next bounded experiment removes bitmap occupancy work
using a key value excluded by the existing finite-position classification;
it must retain exact decisions and numeric state and be measured again.

Evidence: Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v391-20261016/
contains CPU-pc-sample/cpu.rzr, cpu.db and matching jsrf-native.elf. Private
frame-cost391-v1 retains the analyzer, per-frame tables and mapped PC evidence.

### Lower-overhead lookup395

The follow-up keeps the original hash and exact xyz equality, replacing the
occupancy bitmap with an integer infinity sentinel in each slot's x word.
Existing position classification rejects that sentinel before lookup. An empty
slot therefore fails x equality before reading its uninitialized y/z words.
The cache still exists only within one scan; shaders and material gates are
unchanged.

The compiled ARM hit path falls from59 to47 instructions and miss paths from
82-92 to70-76. It also removes per-vertex stack reloads of loop bounds and the
hash multiplier. Initialization adds511 modeled instructions per call; small
or early-rejected draws can regress. These instruction counts are not cycles.

GCC, Clang and ASan/UBSan each pass224,549 host comparisons. Actual Vita run395
passes224,512 synthetic comparisons of decisions, complete FPSCR, errno and
unchanged input memory. The37 retained-frame comparisons ran on the host only.
The test-only harness used size optimization to fit the fixed executable layout;
candidate, wrapper and boot objects remained byte-identical to the first build.
No memory budget or production optimization flag changed. Qualification run395
completed and restored device settings; it did not install the candidate into
normal rendering or measure performance. Trial396 installs it for that purpose.

Evidence: Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v395-20261016/
contains the qualification logs and matching binary identity. The candidate
SHA256 is d2ffcbe985aad095f02ad5182380168936f54012f10247151ef05b46151ee4f7.

Trial396 completed180 seconds with90,603 GPU draws and zero CPU vertex
fallbacks. Its1036.296 ms CPU capture includes14 complete render frames and616
contained scans. Across shared three-version count strata (weight11), scan CPU
is10.824562 ms/frame for382,11.651451 for391 and11.664428 for396. The revised
lookup is therefore flat against391 (+0.11%) in this sample and still higher
than382 (+7.76%). This establishes no runtime gain from the lower instruction
count. All prior single-window and scene-matching limitations still apply.

Keep both candidates and the original. The next investigation needs current
runtime vertex counts, memo hit/miss rates and early-rejection distribution;
the older retained input census cannot supply those facts for these windows.
Inspect the arena's memory placement and repeated reads before selecting another
implementation change. The opaque-alpha shader optimization previously improved
garage performance (see2026-10-12-m16-opaque-alpha.md), so its GPU benefit must
remain part of the cost comparison.

Evidence: Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v396-20261016/
retains the native CPU trace, database and exact ELF. Private frame-cost396-v1
contains all three per-frame tables and the comparison script.

The frozen396 allocation audit resolves one suspected cause: the scan receives
FrameList's standard-vector arena, whose linked newlib heap requests cached
USER_RW (0x0c20d060). The linked glBufferData subsequently copies that source
into separately owned VitaGL storage. An uncached upload destination therefore
does not make the scan source uncached. Cached backing does not establish cache
residency or explain the measured regression; a live memblock query remains
pending. The audit uses frozen396 ELF 7d84e7ce0424581f5273cc0912ab9b45baea79e8f76c700d7694a03294adeeeb,
including reserve_frame_arena -> operator new -> malloc -> _sbrk_r and
_init_vita_heap's sceKernelAllocMemBlock call. Private
opaque-runtime-census396-v1/MEMORY.md records addresses and disassembly.
## Actual input census397

The diagnostic completed five executed frames1501-1505 in JSRF. Its counted
shadow matched the production decision, full FPSCR, fenv and errno on every
observed call. Timing is excluded because shadow execution and input saving
perturb scheduling. It completed91109 GPU draws with zero CPU vertex fallbacks,
restored options/HUD with readback, and left no game application running.

Frame1501 has43 eligible packed scans:27 accepted and16 rejected early. Of22278
available vertices,17944 are visited:9836 cache hits and8108 misses. Misses
comprise2370 empty entries and5503/177/58 first unequal x/y/z words. Twelve calls
visit at most42 vertices, although only three input ranges contain at most42.
This distinguishes early-rejection overhead from merely small input ranges.
Frames1502-1505 have similar counts, with14-16 early rejections per frame.

None of the43 complete input ranges is repeated by ownership/layout or exact
range bytes. Across visited records there are6794 distinct raw XYZ triples,
but17882 distinct full28-byte records out of17944. These observations support
investigating position-only reuse and short-scan setup cost; they do not support
whole-draw reuse or skipping per-vertex UV validation. No next-candidate gain is
implied. Five adjacent frames do not represent every scene.

The live first/last arena-byte memblock queries both report USER_RW0x0c20d060
within the same64MiB block, confirming cached backing. The arena contains1434672
bytes with3145728-byte capacity. Cached backing still does not measure cache
residency or memory stalls.

Evidence: Desktop/jsrf-razor/JSRF-Razor-GLES2-opaque-census-diagnostic-v397-20261016,
including census397-lines.txt, closure397.json and scan-inputs/census.json.
The bounded input capsule and offline integer counter replay both passed.
Warm texture history is absent: this capsule is scan evidence, not a complete
rendering replay.

## Scan398: Vita numeric qualification, timing pending

The next candidate classifies the first vertex before initializing the position
cache, and skips repeated position classification on accepted-position cache
hits. Every hit still validates all four UV values. Empty cache slots are checked
before reading their remaining coordinates; misses retain the original W test.

On the Vita, all225280 synthetic baseline/candidate comparisons passed, including
complete ARM FPSCR, errno and immutable input checks. The qualification run then
completed its30-second game interval; settings/HUD restoration and a shell-only
process listing were verified. The candidate was exercised only by the oracle,
not installed into gameplay. No rendering or performance gain follows from this
qualification. Actual-input comparisons remain host-only.

Evidence: Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v398-20261016,
console.log and qualification.json. Candidate SHA256:
fc13cbeae48b89ab71f96497e788a40e478bec2758cf526a253137e30cdf65b5.
The next test is an installed, matched gameplay timing run against the retained
slower396 candidate and original382 baseline.

## Scan398: first installed timing window

The installed180-second JSRF run completed with91613 GPU draws and zero CPU
fallbacks; configuration/HUD restoration and shell-only cleanup passed. The
1066.404ms CPU capture contains14 complete render frames and616 contained scans.

Shared workload-count strata (weight11;44 scans/frame) give:

| Scheduled CPU ms/frame | Original382 | Previous396 | Candidate398 |
|---|---:|---:|---:|
| Scan |10.809389|11.663763|9.846028|
| Render thread, including scan |29.103254|30.294827|28.437326|
| Other render work |18.293865|18.631064|18.591299|

The scan is15.58% lower than396 and8.91% lower than382 in these windows. Render
CPU is6.13% and2.29% lower respectively. Render-frame wall time instead rises
from68.804761/70.134963 to71.481908ms, so no FPS improvement follows.

This is one instrumented contiguous window per build. Matching workload counts
does not establish identical geometry, material decisions or scene identity;
frames are not independent replications. A reverse-order repeated comparison is
needed before treating the reduction as repeatable. All slower candidates remain
preserved. The398 compiled image changes only the scan implementation, with all
other source bytes and flags matching the comparison builds.

Evidence: Desktop/jsrf-razor/JSRF-Razor-GLES2-opaque-scan-timing-v398-20261016;
private frame-cost398-v1/REPORT.md and result.json retain weighted frame rows,
source/binary identities and the separate CPU/wall-time calculations.

## Scan398: reverse-order repeat

Both repeat runs completed with zero CPU fallbacks and verified restoration:
398 recorded90603 GPU draws;396 recorded91721. The frozen binaries, snapshot,
route and scope configuration match their first runs. Four-window common
workload-count strata give:

| Scheduled CPU ms/frame | First396 | First398 | Repeat396 | Repeat398 |
|---|---:|---:|---:|---:|
| Scan |11.663763|9.846028|11.496443|9.936184|
| Render thread |30.294827|28.437326|29.516694|28.584778|

The reverse pair measures13.57% less scan CPU and3.16% less render CPU, agreeing
in direction with the first pair's15.58% and6.13%. Equal-window averages give
14.59% less scan CPU and4.66% less render CPU. These are descriptive repeated
measurements, not independent statistical confidence or identical-scene proof.

Frame wall time remains worse:67.597267ms for repeat396 versus70.160882ms for
repeat398 (+3.79%). Keep the CPU reduction and investigate scheduling/waiting
and game-thread costs separately; no FPS gain is established. The candidate
was integrated byte-for-byte into libs/rhi/src/gles2/opaque_alpha.cpp after the
400 qualification image and all source dependencies were frozen. Its SHA256 is
fc13cbeae48b89ab71f96497e788a40e478bec2758cf526a253137e30cdf65b5, identical to the
Vita-qualified and measured implementation. Prior variants remain preserved.

Evidence: Desktop/jsrf-razor/JSRF-Razor-GLES2-opaque-repeat398-396-
{398,396}-20261016; private frame-cost398-repeat-v1/REPORT.md and result.json.

## Where the remaining wall time and game CPU go

Scheduler intersections place the repeat's extra render wall time principally
inside presentation: present off-CPU time rises37.387592 to41.533878ms/frame,
while total render off-CPU rises38.080574 to41.576104ms. The named wait is
SceGxmDisplayQueueComplete. This locates the wait, not GPU execution time or a
causal regression. Inter-execute gaps differ too: repeat396 has2.821185ms off
CPU per interior interval versus0.017875 for398. These populations are not paired
frames, and execute-marker duration alone is not throughput.

Independently contained game frames still use about49ms CPU. Repeat398's
disjoint partition includes16.5579ms in draw entries,18.0673ms in object
callbacks outside draws, and9.4202ms in update children outside those unions.
Do not add inclusive object-family measurements to these disjoint totals.

The next structural investigation is the common draw-recording copy path.
Successful NV2A compaction currently produces temporary compact vertices, then
record_program_vertices appends them again into frame-owned storage. Producing
the compacted data directly in an owned range could remove that second copy.
It must preserve bounds, rollback on failure, vertex/index order, arena growth
and immutable lifetime through render consumption. No guest-pointer cache or
CPU vertex fallback is proposed. Eligible byte volumes and runtime savings
remain unmeasured. This does not remove the separate fixed-vertex copy cost.

Evidence: private wall-game398-v1/REPORT.md, result.json and source-pins.json.
Five read-only capture exports passed hash and SQLite checks; interval unions
reproduce prior frame costs. CPU sampling does not resolve GPU job durations.
