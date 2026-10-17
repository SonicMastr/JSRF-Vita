# Game-thread priority and actual JSRF296

The user directs all current optimization toward the game thread. Packed
renderer-upload work is deferred. Existing CPU/GPU capture workflows and
artifacts remain available; this ruling does not change the zero automatic
CPU vertex fallback contract.

The PFT analyzer now retains native ThreadId and ProcessThreadId in separate
function aggregates. Repeated `xbox thread` names no longer hide which thread
owns a function cost. Existing process aggregates, unresolved records and
native loader diagnostics remain. Two behavioral tests initially failed, then
passed with the implementation; all 38 Razor tests pass. A read-only check of
the older185 export preserves its 7,911 named records and 18 loader errors.

Actual296 uses the unchanged frozen288 SELF/ELF and the exact prepared292
shader pair. The requested180seconds complete with91,287GPUdraws and zero CPU
vertex fallbacks. CPU39df cache-hit telemetry is present. The monitor's Razor
software-breakpoint exit is retained and followed by actual run-for completion;
the application is absent and original options/HUD restoration is verified.

The max-buffer PC1000ms request records477,697 process samples over1,055.023ms.
The game thread1073807923 is scheduled644.295ms, roughly61.07% of the interval;
renderer1073807363 is scheduled396.189ms. Process PC shares remain store32
4.85%, native::run_game_row3.41%, native collision2.66%, call_indirect2.45%, and
matrix::transformed_point1.98%. These are process samples, not attributed
game-thread parent-subtree costs. The game-owned vertex-preparation scope has
560 complete calls and30.634ms recorded scheduled overlap across this window.
This does not account for the rest of game-thread activity.

The subsequent max-buffer PFT100ms request exports531 named timed records over
191.090ms. It is unsuitable for ranking game routines: the game thread retains
only five semaphore/condition/mutex function names, despite104.847ms scheduled
activity. Official native loader diagnostics report17 dropped fragments for
tid0x40010233, including104.104709ms exclusive. The one frequency warning and
18 loader error lines remain in the report. Missing callgraphs do not prove
that the game is idle; no missing parent costs are reconstructed from PC hits.
The completed offline audit identifies structural root mismatches at
SDL_WaitConditionTimeoutNS. The originating defect remains unproven; zero
overflow and12 illegal events do not justify increasing the buffer further.
No documented CLI repair switch exists. A follow-up analyzer attaches each
native loss total to its thread and deduplicates INFO/ERROR replays. All39Razor
tests pass, including a failing-first loss-attribution test. Coarse game-region
markers297 now measure returning regions independently of rejected PFT graphs.

The scalar matrix path was inspected because it is sampled, but earlier finite
transform and global NEON experiments already exist. The finite path has a
31.03% local result without a qualified whole-game gain; global NEON remains
rejected. Do not repeat either experiment as a new discovery. Whole native
game routines remain the intended larger target once caller cost is established.

Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v296-20261015 retains
raw PC/PFT, matching SELF/ELF, per-thread reports, caller coverage diagnostics,
closure proof and a SHA inventory, including the offline audit and thread-loss
follow-up. No new FPS saving is claimed.

The preceding GPU295 run is closed and sealed separately:103,024GPUdraws,
zero CPU vertex fallbacks, exact GPU9f cache hit and a100,664,012-byte high/high
PMON. Its correlation and hardware timings are unverified; analysis is deferred
for game-thread priority. Raw files, associations and matching symbols remain
available. Merely retaining this trace does not repair earlier invalid traces.

## Actual297: first complete native game region

A private diagnostic copies three generated shards and adds five coarse scopes;
removing the include and declarations reconstructs each original byte exactly.
The marker wrapper preserves incoming errno and floating-point state on push
and pop, including arithmetic effects produced inside the region. Nesting and
failed pushes pass the host test across all four rounding modes. Actual ARM
disassembly confirms FPSCR save/restore around libperf. The build is warning-free;
the renderer source and selected driver remain unchanged.

The180second actual JSRF run completes with91,683GPUdraws/zeroCPUvertexfallbacks,
the prepared shader cache hit, verified application absence and restored options/
HUD. The max-buffer1000ms PC request records484,028process samples over1,043.581ms.
Game thread1073807923 is scheduled650.688ms; renderer1073807363 is scheduled
396.390ms. These are capture occupancy, not production utilization.

The0x0005F0F0 model/animation preparation root has322complete calls,67.006ms
inclusive wall time and66.991ms recorded scheduled overlap (union), averaging
0.208ms per call. Its complete intervals cover about10.30% of the game thread's
recorded CPU activity in this window. This is measured parent-region context,
not its tiny direct instruction share. The region includes child traversal,
native matrix/math, dispatch and handlers; it does not assign all that cost
to the traversal's own instructions. No FPS improvement follows from timing it.

The other four labels have zero exported bars in this capture. Their costs
remain unknown; they are not ranked as zero. In particular0x00013F80 is a
nonreturning parent loop, so it cannot supply a complete-call mean. No297 PFT
was requested and this run does not repair296's rejected callgraphs.

The next investigation splits the measured model-preparation family at its
recursive0x0005E9B0 traversal and handler boundaries, retaining parent ownership
and complete Cpu/stack/ordering semantics. This distinguishes work a whole native
rewrite can remove from existing native math and draw callbacks. Do not revive
global store inlining, global NEON or a matrix cache without new evidence.

Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v297-20261015 retains
raw CPU capture, matching SELF/ELF, regions.md/json, exact private source/inverse
proof, completion and66-file SHA inventory. No background run or agent remains.

## Actual298: marker-label integrity blocks the callback split

The next actual180second JSRF run and maximum-buffer PC capture completed.
The database contains3,714 correctly named recursive walker bars and324 root
bars. It also contains14 handler-like bars with a corrupted exported name;
several other game labels likewise have their four-byte chunks reversed.
The absent expected handler label is therefore not evidence of no callbacks.
No contained handler partition is accepted from this capture.

Loaded ELF bytes explain a concrete distinction: root0x0005F0F0 and walker
0x0005E9B0 label addresses are four-byte aligned and export correctly; all four
other diagnostic literals plus the handler label are unaligned and export
corrupted names. This is an observed association, not yet proof of the SDK's
internal failure mechanism. Keep raw native names; do not rename them by guess.
The original297 absent labels may have the same cause, so their costs remain
unknown rather than zero. Its correctly exported root timing remains usable.

Private299 replaces literals with aligned static arrays and checks their actual
loaded ELF addresses. The check fails on298 and passes on299. Numeric-state and
seven interval-partition tests pass. Repeat actual JSRF before using the split.
Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v298-20261015 retains
raw CPU/symbols, closure, marker-integrity.json and a69-file SHA inventory.

## Actual299: aligned labels and a contained animation partition

The aligned static arrays pass checks against loaded ELF addresses. The repeat
actual180second JSRF run completes with89,812GPUdraws/zeroCPUvertexfallbacks;
the original options/HUD are restored and application absence is verified.
The maximum-buffer1000ms request records498,821PC samples over1,047.739ms.
All returning game labels and the handler label export correctly; the
nonreturning0x00013F80 parent has no complete exported bar. No heuristic label
repair is applied to298.

Game thread1073807923 records697.581ms scheduled CPU. The animation root has
328complete calls;3,778recursive walker calls and14handler calls are individually
contained in complete same-owner parents, with no partial or orphan bars in
this selected family. Recursive calls are unioned before subtraction and the
result is intersected with recorded application-core scheduling:

| Observed portion | Scheduled CPU ms | % recorded game CPU |
|---|---:|---:|
| Root outside observed walker | 7.107 | 1.019 |
| Walker outside observed handlers | 88.044 | 12.621 |
| Observed handlers | 1.244 | 0.178 |

The portions sum to96.395ms root CPU. Instrumentation increases this region's
cost relative to lighter297, so this is a within-capture partition, not a
before/after performance comparison. The walker remainder includes existing
native matrix/math, translation, adapter crossings and diagnostic cost. It is
not all removable. This evidence supports the native traversal candidate;
handlers are not the dominant part of this animation family in this scene.

The broader0x000110A0 object traversal records456.364ms scheduled union and
0x00041BF0 material dispatch140.157ms; both overlap parent/child regions.
Do not add them or label their inclusive totals as their own instruction cost.
The frame/update0x00013A80 has15complete scopes and687.969ms scheduled overlap.
These scope boundaries finally establish game-thread context beyond process PC
helpers, but further contained splits are needed for their own native rewrites.

The private native0x0005E9B0 prototype passes3,158cases under GCC, Clang and
ASan/UBSan, comparing full Cpu,3MiB guest memory, ordered writes and helper-entry
state. All five deliberately broken variants fail after correcting a scale-slot
alias fixture. Vita compile is warning-free; candidate-specific text is1,028
versus1,232bytes. No game CPU saving follows from this size result. It retains
installed math slots; transient Cpu-observing hooks and live recursive-slot
replacement are outside its normal-native integration contract. Main owns the
private300 actual integration/measurement.

Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v299-20261015 contains
raw CPU, matching SELF/ELF, animation-partition.md/json, marker-integrity.json,
alignment red/green evidence, closure and76-file SHA inventory. No299 PFT or
new GPU timing trace is claimed.

## Actual300: native control flow alone does not help

The native walker candidate completes180seconds in actual JSRF with90,478GPU
draws and zero CPU vertex fallbacks. The prepared shader hits; options/HUD are
restored and application absence verified. Maximum-buffer CPU captures495,342
samples/1,038.959ms, with correctly exported aligned scopes.

The animation root has322complete calls/98.689ms scheduled CPU, versus328calls/
96.395ms in299. Mean root CPU rises from0.293887 to0.306488ms, **4.287% higher**.
The same-count workload buckets also mostly rise; their counts are proxies,
not proof of identical numeric inputs. Do not call lower total game occupancy
in this different-length window a saving. The candidate remains unadopted.
The compact ARM body and passing correctness harness did not yield a CPU win.

This candidate still crosses the same installed matrix/math adapters. The next
bounded implementation fuses compile-time helper calls for the eight already
native matrix/lerp helpers, reusing286's exact keeper/switch specialization.
It must compare real helper Cpu/guest-memory behavior before actual JSRF testing;
it is not a repeat of the rejected whole318-row/text-growth experiment. The
larger0x000110A0 traversal also needs callback-target attribution: its456ms
inclusive scope is not proof that its own linked-list loop is expensive.

Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v300-20261015 retains
raw CPU, matching SELF/ELF, sealed private prototype and source, the contained
partition and comparison299-300.json with all bucket populations and limits.
No production adoption, FPS improvement or GPU timing qualification is claimed.

## Actual301: fused native matrix calls lower local animation CPU

Actual JSRF completes180seconds with90,550GPUdraws and zero CPU vertex
fallbacks. Prepared shader39df hits; the owned app closes and original options
and HUD are verified restored. The maximum-buffer capture contains313complete
animation-root calls/87.574ms scheduled CPU. Mean0.279789ms is4.797% below299's
0.293887ms. The largest same-count bucket (16walker entries, no handlers)
improves4.346%;13-walker and2-walker buckets improve10.238% and10.712%.
The small1-walker/1-handler bucket increases1.579%. All counts, distributions
and independent-window limits remain in comparison299-301.json.

The private candidate fuses eight explicitly owned matrix/math helper mappings
into the native walker. Dynamic handlers and the5D3B0 slot remain dynamic;
guest stack residue and arithmetic order remain intact. Real-helper validation
passes2170walker cases and12288helper comparisons with GCC, Clang and
sanitizers, rejecting four deliberately broken variants. The normal native
contract excludes transient Cpu-observing hooks and changes to owned mappings.
The same-binary repeat also completes180seconds,90,406GPUdraws/zeroCPUfallbacks,
with options/HUD restored and app absence verified. Its322complete roots use
89.870ms scheduled CPU, mean0.279099ms:5.032% below299. The largest16-walker
bucket improves3.256%, the small handler bucket increases0.639%. Both windows
lower local animation CPU; integration review remains pending. Neither is
production adoption nor a whole-game FPS qualification.

Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v301-20261015 contains
the raw CPU capture, matching SELF/ELF, exact private source and helper proofs,
partition, comparison and150-file SHA inventory. No new GPU trace belongs to301.
The adjacent v301-repeat folder retains the second raw capture, matching
binaries, all distributions, closure and153-file SHA inventory.

## Actual302 repeat: object callbacks dominate the traversal

The baseline299 algorithm receives five diagnostic virtual-call scopes inside
0x000110A0. Labels use permanent4-byte-aligned storage, with explicit overflow
classification; invocation retains push-return-before-target-read ordering.
Tests cover full Cpu/memory, target/return aliasing and numeric-state effects.
The first302 run completes but has no CPU capture: the route became ready
before the required prepared-shader hit. It remains explicitly marked as such.
The retry waits for both conditions, without changing capture budgets/timeouts.

The repeat maximum-buffer capture records496,479samples over1,053.289ms.
Its254complete traversal calls occupy479.379ms scheduled CPU; the contained
callback union occupies469.587ms, leaving9.792ms outside observed callbacks.
There are no excluded callback bars or unclassified targets in this window.

| Callback entry | Complete contained calls | Inclusive scheduled union ms |
|---|---:|---:|
|0x00082770|150|287.430|
|0x00074CB0|89|154.031|
|0x000B5EB0|15|25.004|

Target totals may overlap and must not be added. These are diagnostic inclusive
costs, not removable instruction costs. The exact translation manifest verifies
82770 as a found entry: its17-byte wrapper tests self+E50 against1B and otherwise
tail-jumps to81860. The wrapper measurement motivates inspecting81860 but does
not independently time that callee.74CB0 dispatches rendering passes to six
methods. The next large game-thread target is their model/material work;
rewriting only the outer linked-list traversal would miss most observed cost.

Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v302-repeat-20261015
retains raw CPU, matching symbols, target rankings, exact diagnostic source and
85-file SHA inventory. No speedup is claimed for added diagnostic scopes.

## Actual304: choose larger material/model work over the small record loop

Actual JSRF completes180seconds with91,107GPUdraws/zeroCPUvertexfallbacks;
prepared shader hits, owned app absence and original options/HUD restoration
are verified. Maximum-buffer CPU contains525,844samples over1,110.131ms.
Nine added child-function labels are correct, with no partial child bars;
all16static diagnostic labels have verified four-byte-aligned loaded addresses.
The algorithm and renderer remain the302 baseline;301 is a separate candidate.

| Child method | Complete contained calls | Scheduled union ms |
|---|---:|---:|
|81860 object/pass path|150|300.587|
|74CB0 pass dispatch|89|157.705|
|6B6A0 material/model traversal|14|119.662|
|6A7C0|15|18.843|
|7EA80 recursive record updates|720|11.150|
|6C360|15|8.397|
|6BA80|30|7.067|
|6B8F0|15|2.680|
|4EA70 within complete traversal|30|0.128|

These costs overlap. Individual containment places156.776ms of74CB0 inside
its six observed methods, leaving0.929ms outside them. Within81860, the
existing41BF0 material and5F0F0 animation scopes occupy222.415ms union,
leaving78.172ms outside those two families.7EA80 occupies only11.150ms;
rewriting it cannot remove81860's remaining289.437ms.6B6A0 has only1.947ms
inside observed5F0F0, leaving117.714ms including other unscoped downstream work.
Remainders are not exclusive instruction costs or promised removable work.

The305 whole-record prototype passes1,159cases per GCC/Clang/sanitizer run,
rejects eight deliberate regressions and compiles for ARM, sealed62files.
Device integration is deferred behind larger measured costs. The next private
306 implementation targets whole6B6A0 with dynamic callbacks and qualified
typed push/store/load/pop helpers. Main audits the shared41BF0 material program;
its2,476original bytes/676instructions match every generated instruction comment.
Decompiler register-recovery artifacts prohibit a blind pseudocode conversion.
No cache lifetime or redundant-callback ownership proof is inferred.

Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v304-20261015 retains
raw CPU, own SELF/ELF, contained child/callback reports, private diagnostic source,
closure and91-file SHA inventory. This diagnostic establishes no speedup.

## Actual308: follow the material callbacks

The game-thread-only diagnostic wraps all24 indirect call sites in6B6A0 and
81860, preserving return-push-before-target-read order. Actual JSRF completes
180seconds with91,521GPUdraws and zeroCPUvertexfallbacks. The maximum-buffer
CPU capture records500,605samples over1,049.568ms. Matching SELF/ELF, original
options/HUD restoration and owned application absence are verified. The94-file
sealed package is Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v308-20261015.

Within14complete6B6A0 calls,119.527ms scheduled CPU contains116.178ms of
callback union. Callback47690 alone accounts for116.008ms across294calls;
only3.349ms remains outside the observed callbacks. The qualified306 native
outer traversal is therefore deferred. Its715whole-traversal cases and6,144
real-helper comparisons pass GCC/Clang/sanitizers, all10mutants are rejected
and ARM compilation passes, but those proofs establish no device speedup.

Within140complete81860 calls,278.824ms scheduled CPU contains160.108ms
callback union:42750 occupies67.263ms/28calls,427C0 occupies61.232ms/84calls,
and6A100 occupies31.613ms/56calls. The118.716ms remainder includes direct
helpers, not just the function's instructions. Nested totals must not be added.
There are no unclassified complete callback bars in this window.

Read-only Ghidra and the exact translation establish47690 as a46-byte wrapper:
when self+4 is nonzero it pushes a matrix, calls the method selected by
load(self+10) in the table at1F97B4, then pops the matrix. The wrapper's inclusive
cost therefore motivates profiling those selected methods. Diagnostic310 adds
one scope around47690 and wraps its one indirect call, retaining the308 source
for the other five instrumented shards. No renderer change belongs to310.
Only complete same-owner child bars inside individual complete parents are
ranked; diagnostic overhead and scope overlap still apply.

The measured301 animation candidate is separately being promoted into readable
native source. Public headers preserve the qualified private implementation;
GCC, Clang and sanitizers again pass2,170walker cases and12,288real-helper
comparisons. Headers alone do not install a replacement. Dependency selection,
recursive ownership and production integration still require review and testing.

## Actual310/313: selected material work and its draw interface

310 completes180seconds,90,082GPUdraws/zeroCPUvertexfallbacks, with restored
options/HUD and verified app absence. Its maximum-buffer CPU has506,645samples
over1,052.462ms. The47690 parent contains these selected method costs:

| Selected entry | Complete contained calls | Scheduled union ms |
|---|---:|---:|
|496E0|252|113.423|
|488B0|588|16.130|
|489E0|56|10.565|
|48570|56|6.211|

The6B6A0 subset alone contains196calls/105.508ms in496E0. Exact original bytes
show496E0 is244bytes/76instructions: it changes render states and dispatches
records through479D0 with selector4.479D0 is58bytes and traverses108-byte records;
the original1FA1B0 table's selector4 targets5C840. Dynamic table mutation remains
possible; this static path is not a replacement for runtime attribution.

313 instruments all10 dynamic calls and11 direct-helper call sites within
496E0 and5C840. Actual180seconds completes with89,199GPUdraws/zeroCPUfallbacks,
prepared shader hit, app absence and restored configuration. Maximum-buffer
CPU contains507,961samples over1,033.736ms. Inside238complete5C840 calls,
147.305ms scheduled CPU contains112.569ms of observed child union, leaving
34.736ms outside those scopes. Dynamic entry159650 alone occupies92.119ms/
627calls. The matrix point transform1BAB20 is6.745ms/1,487calls; clip-test entry
153C50 is5.938ms/1,487calls;476C0 resource queries are3.971ms/1,799calls.

159650 is a95-byte discovered interface wrapper with further virtual calls.
Its inclusive time cannot be attributed to its few wrapper instructions.
Existing native RHI scopes have no complete same-thread child coverage inside
these calls; their cost remains unknown. Process-wide PC samples have no
per-thread timestamps and do not fill that gap. In particular a prominent
render-thread opaque-vertex scan is not a game-thread optimization target.

Added per-record markers carry substantial overhead.313 and310 are independent
diagnostic windows with different instrumentation; their method totals are not
a performance comparison. Complete containment and scheduler ownership are
required throughout, and nested costs are never added.

The310 and313 desktop folders retain raw CPU captures, own SELF/ELF, exact
private source and contained cost reports. Public301 startup wiring now has
32related native tests/545,150assertions passing, including dependency selection,
wrong ABI/shape, different owners, observer rejection, null-root residue and
reset behavior. A focused source review finds no blocking issue within the
startup-fixed ownership contract. Public integration315 was rejected before
capture: its retained startup overlay did not call the installer. Corrected317
copies the exact public install block into that startup and verifies the compiled
source path, linked telemetry and live enablement log. It completes180seconds,
90,639GPUdraws/zeroCPUvertexfallbacks, app absence and restored options/HUD.
Its maximum-buffer CPU has500,143samples over1,050.942ms;108sealed files include
the exact public source, compiled startup, raw CPU and matching SELF/ELF.
The material diagnostics remain313-equivalent, but the native walker omits the
old translated walker/handler scopes, so317 is not a new equivalent-scope CPU
comparison. No new production speedup is claimed by the wiring or diagnostics.

## Actual319: native draw recording split

319 completes180seconds with89,433GPUdraws/zeroCPUvertexfallbacks, app absent
and configuration restored. Its maximum-buffer CPU has528,561samples over
1,047.593ms.114sealed desktop files retain raw capture, own SELF/ELF, exact
private source and inverse-source/loaded-label proofs. The renderer is unchanged.

Inside672complete159650 calls,136.174ms scheduled CPU contains120.092ms of
native record_draw, leaving16.081ms outside the recorder. The small translated
interface is therefore not the main cost of this branch. All672native draws
there use the fixed-function vertex path; this is scoped runtime evidence for
this window, not a global claim about all game draws.

| Recorder phase under159650 | Complete calls | Inclusive scheduled union ms |
|---|---:|---:|
| Fixed-function vertex branch |672|50.187|
| Submit |672|28.727|
| Index min/max scan |672|13.655|
| Index copy, inside submit |672|9.178|
| Texture binding, inside submit |672|6.013|
| Pixel snapshot |672|5.524|
| Setup |672|4.495|
| Frame enqueue, inside submit |672|3.337|

The fixed branch includes raw vertex copying and fixed-function uniform/state
preparation; position transformation already runs on the GPU.320 adds private
scopes to separate that copy from state preparation, and to measure indexed
compaction in the recorder's previously unscoped remainder. No optimization
gain follows from these instrumentation-only changes. Nested totals overlap;
all costs require complete same-thread containment and actual scheduler overlap.

320 retains319's scope names and adds only compaction, fixed vertex-copy and
fixed state-preparation scopes. Actual180seconds completes88,749GPUdraws with
zeroCPUvertexfallbacks;539,167samples over1,088.372ms, restored options/HUD and
app absence.114sealed desktop files retain its matching binaries and raw trace.
Inside672draw-interface calls, vertex copying occupies47.535ms; fixed state
preparation occupies4.203ms. Thus the50ms-class fixed branch was predominantly
copying, not repeated matrix arithmetic. The source audit321 proves useful owned
transform write boundaries, but its lazy matrix-cache idea is deferred on this
measurement. Across110A0, compaction occupies41.058ms/1330calls; only2.032ms of
that lies under these FVF draws. A bounded private323 policy will test bypassing
compaction for likely dense NV2A draws while retaining the original GPU inputs.
These diagnostic totals do not qualify a performance comparison with319.

## Native material traversal322 and dense compaction324

The qualified whole5C840 traversal uses the four existing native push, translate,
point and pop helpers directly. It keeps live queries, callbacks and guest stack
residue. Actual322 and its same-binary repeat finish180seconds with88,695 and
88,318GPUdraws, zeroCPUvertexfallbacks and restored device configuration. Eleven
equal helper/callback-count classes give2.046% and2.580%lower scheduled CPU per
record than320, respectively; outside observed children falls6.539% and6.098%.
Those are local instrumented-window results, without an FPS claim.

Public header326 passes889traversal and18,432real-helper comparisons under GCC,
Clang and sanitizers, including11,520point-helper cases each. Actual public
headers are verified in compiler dependency output; ARM is compile-only. Its
source is the qualified318 candidate with only include/namespace/function names
changed. Public installation and device validation remain separate work.

Private323 bypasses remapping when index occurrence count is at least the raw
vertex span count. False retains the existing raw GPU vertex/index path; it
does not invoke CPU vertex execution. Duplicate-heavy sparse inputs may copy
more bytes, so the full recording cost matters.10,098semantic cases per GCC,
Clang/sanitizer and five rejected mutants cover fetched raw records and ordering.

Actual324 finishes180seconds,88,714GPUdraws/zeroCPUvertexfallbacks, with530,455
samples over1,050.754ms and matching SELF/ELF retained. Against322 and its repeat,
complete indexed NV2A draws use22.222% and18.266%less scheduled CPU per recording
call. Their vertex preparation rises18.713% and20.371%, but compaction drops
88.229% and86.065%. The total across branch mixes, with control weights fixed,
falls10.330% and8.104%; fixed-function calls rise0.836% and1.042%. These windows
match vertex branch/indexed shape, not exact input bytes or object identity.
Nested costs overlap; no GPU-time, sustained FPS or significance claim follows.
The same-image324 repeat completes180seconds/88,732GPUdraws/zeroCPUfallbacks,
with556,067samples over1,109.807ms. NV2A recording CPU falls22.871% and18.948%
against the same controls; the full weighted mix falls11.093% and8.886%.
The bypass is now public; its source differs from qualified323 only in the
comment. A new repeated-index retention test first fails, then passes; the
existing sparse fixture still checks remapped bytes after widening its span.
244recording/native cases pass790,990assertions in a warning-free x64 build.
Public material installer327 separately passes five cases/470assertions under
GCC, Clang and GCC sanitizers, with ARM compile-only. Startup now selects it
and checks original bytes; actual public integration330 is running.

Public330 now closes180seconds with90,083GPUdraws/zeroCPUfallbacks, both native
activation logs, app absence and restored configuration. Maximum-buffer CPU
contains546,727samples over1,101.205ms. Actual compile paths and the exact public
startup fragment are checked; the diagnostic installer copy inverts to public
source. This validates integration, without another equivalent-code speedup claim.

Metadata-only328 census records63complete30-frame windows.129,860eligible packed
indexed FVF draws sum1,417,859,412source-range bytes; none meets2*count<span.
Fourteen late windows contain20,739eligible draws/286,162,284bytes, with the same
zero candidate count. Only54late draws have count<span, all at least half-span.
Byte sums repeat shared ranges and do not measure bus traffic or unique records.
The proposed two-copy gather has no qualifying inputs here, so it is deferred.

The330 CPU split still measures49.124ms in FVF copying,21.182ms in index min/max
and16.273ms in index copying across complete110A0 parents. The next bounded
game-thread candidates are integer NEON min/max with bounded tails, and a
zero-base direct index copy that avoids the existing staging/rebase loop. These
have direct measured targets; no saving is presumed before JSRF trials.

Production-code inspection331 defers the explicit NEON min/max prototype:
the actual O3 recorder already loads each eight-U16 batch once, updates both
NEON reductions, then handles the bounded scalar tail. Explicit intrinsics
remove no memory pass. Its standalone scalar wrapper is not representative
of production inlining. No device run or speedup is claimed for331.

The333 zero-base index-copy candidate passes4,352semantic cases per GCC,
Clang and GCC ASan/UBSan using actual FrameList code. At513reserved indices,
the old loop makes two staged memcpy calls; append makes one vector-insert
transfer. Source inspection also shows allocate zero-initializes the full
payload before overwrite, whereas append constructs bytes directly. The
two-line fast path keeps original source_count, other bases and conversions.
Actual334 closes180seconds with89,919GPUdraws/zeroCPUfallbacks. The same-image
repeat closes with90,659GPUdraws/zeroCPUfallbacks. Both app exits, original
options and HUD restoration are verified. The captures contain524,927 and
518,807samples with maximum buffers and their own matching SELF/ELF files.

Against330, both windows contain1,330complete draw entries with identical
branch/indexed-shape counts. First/repeat fixed-function index-copy means fall
43.116%/42.512%; NV2A index-copy means fall82.300%/81.546%. Full control-weighted
draw recording falls6.919%/8.483%, including the surrounding work. Independent
inputs are not proven byte/size-identical, and other phase variation contributes
to the full result; these are diagnostic local CPU reductions, not FPS, GPU-time
or significance claims. Both raw CPU captures and analyses are on Desktop:
`jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v334-20261015` and
`jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v334-repeat-20261015`.

Public336 keeps the exact qualified function body, with an explanatory comment.
A recording test checks both zero/nonzero bases, incomplete triangle counts,
512-index chunk boundaries, alignment and ownership after guest-source mutation.
It passes on the old recorder, preserving the behavior the optimization must
retain. The qualification's staging-count requirement separately observed red
before333. After promotion,245recording/native cases/791,093assertions pass in a
warning-free x64 build. The same function body already ran in both Vita trials.

A larger remaining attribution gap is also explicit: in330,14complete13A80
frame calls occupy757.333ms scheduled CPU;221complete individually contained
110A0calls cover534.514ms, leaving222.819ms outside those observed object scopes.
This uses containment, rather than subtracting aggregate totals from different
windows. The remainder includes downstream calls and diagnostics, not exclusive
frame-loop instructions. Read-only Ghidra13A80 calls13930 for rendering, whose
131F0 callee traverses linked objects in multiple flag-selected passes. Dynamic
calls, scene setup, optional text and presentation remain to be attributed;
their static presence does not assign this222.819ms to any one target.

Actual338 adds71bounded callsite scopes in12categories. The larger163-site337
build never deployed: Vita packaging needed4,892bytes where only2,872remained
before the fixed initializer segment. Existing Scope methods already compiled
out of line. Reducing diagnostic coverage preserves initializer0x81A70000 and
all memory limits. The exact selected-wrapper inverse restores frozen334.

338 packages warning-free, verifies all actual ELF label alignment, then
completes180seconds with90,515GPUdraws/zeroCPUfallbacks. App absence and original
options/HUD restoration are verified. The raw CPU has544,664samples and its
own matching SELF/ELF under
`Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v338-20261015`.

Fourteen complete13A80 scopes contain749.453ms scheduled CPU. Individually
contained110A0 object scopes cover520.701ms, leaving228.752ms. The123E0 update
call occupies154.457ms across14calls (11.033ms/call), all outside observed object
scopes:67.5%of that remainder. Scene13930 occupies556.857ms inclusive, but only
36.157ms outside objects; other13A80 virtual calls occupy27.934ms. These nested
totals overlap. Present-slot2C measured0.065ms of scheduled CPU; this excludes
descheduled waits and does not describe GPU latency.

Read-only123E0 decompilation shows timing reads around subsystem updates and
two flag-selected traversal phases. It is a container for downstream work,
not154ms of removable wrapper instructions. Next attribute its child calls
before selecting a rewrite. Omitted property/text/matrix/pass virtual markers
stay unknown residual cost. No optimization or FPS comparison uses338.

Read-only lifetime audit325 rejects pointer-only reuse of FVF snapshots: raw
Data pointers escape, header/payload aliases remain writable, and no content
generation closes all writes. FrameList already performs one payload copy.
The328 metadata census already rules out the proposed two-copy gather in the
observed route; do not assume those47ms are redundant or safely cacheable.


## Actual339 update child attribution closed

Actual339 completes180seconds with90,335GPUdraws/zeroCPUvertexfallbacks.
The retained closure verifies application absence and original options/HUD
restoration. Maximum-buffer CPU contains555,821samples over1,115.197ms;
its own raw capture, SELF, ELF and symbols remain byte-identical.
Evidence: `Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v339-20261015/`
(`closure-verified.json`, `update-children.json`, `update-children.md`).

Fifteen complete same-game-thread123E0 updates, individually contained in
complete13A80 frames, occupy166.883ms scheduled CPU on cores0-2, or11.126ms/update.
The direct-child ranking is1D920:76.030ms total/5.069ms per call;
11D00:46.128ms/3.075ms;11070:40.534ms/2.702ms, each across15complete calls.
These are inclusive costs containing descendants and diagnostic markers;
they do not identify exclusive wrapper instructions or removable cost.
The observed child union covers165.245ms, leaving1.638ms outside observed
children. Unobserved branches retain unknown cost. No speedup, FPS gain or
GPU elapsed-time comparison follows from this attribution run.

This ranks1D920 first for further child attribution, followed by11D00 and11070;
it does not qualify a rewrite. Public336 qualification in this package also
retains the existing isolated actual-public draw_recorder.cpp Vita compile:
production O3/Werror flags, exit0, empty warning-free log and matching object.
That evidence is compile-only, with no additional device performance run.

All427original hashes and sizes passed before extension. The new442-file seal
includes analysis, sealing script and updated public336 qualification; the
original manifest is retained as SHA256-before-update339.json. Only RESULT.md
among the original files was extended. SHA256.json SHA-256:
`73f3897088265e2b79c8dee02aaa8df13d6d003220c52ae47b73725d8f5f7717`.

## Collision stages and source mapping (340–341)

Actual340 completes 180 seconds with 90,605 GPU draws and zero CPU vertex
fallbacks. The owned application exits and its original options/HUD are restored.
The maximum-buffer CPU capture has 519,091 samples over 1,024.392 ms, with its
own SELF and ELF retained. Fourteen complete same-thread update calls contain
157.293 ms of scheduled CPU; the collision wrapper accounts for 72.116 ms.

| Collision stage | Calls | Inclusive scheduled CPU | Mean per call |
|---|---:|---:|---:|
| Static geometry gathering, `163D0` | 14 | 71.083 ms | 5.077 ms |
| Object candidates, `1D570` | 14 | 0.724 ms | 0.052 ms |
| Dynamic pairs, `1D6D0` | 14 | 0.047 ms | 0.003 ms |

These child spans are individually contained in complete collision/update/frame
calls on the game thread, intersected with its core 0–2 scheduling intervals.
Static geometry is 98.6% of this observed collision CPU. Another 0.263 ms lies
outside those three children. This is attribution, including descendants and
diagnostics; it is not a speedup or a claim that the wrapper's cost is removable.
Evidence is in `Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v340-20261015/`.
The 435-file seal is `af1b22be4543295ced671c1f399bd878d07b78231cd8900b5bcf07f9a1a864e4`.

Offline341 adds source hints without another device run. A debug-only compile
has all eight executable object sections byte-identical to production. Linked
text also matches after masking explicit ABS32/THM_CALL relocation words. The
loaded symbol's `0x56000` relocation slide is accounted for before source lookup.
This identifies 11,196 of 12,789 aggregate samples directly inside native `run`
with its packed-triangle body, versus 1,231 with qualification. Out-of-line
callees are excluded. HitCount has no timestamps or thread attribution, so these
counts cannot be converted into the timed stage's source-line milliseconds.

The hottest source edges are the four-byte write helper and five-coordinate
gather loop. A line covers several instructions; all its cost is not removable
write-observer overhead. Candidate342 therefore tests one absent-observer
decision per packed-loop invocation while preserving the dynamic observed path,
all scratch/output writes, numerical behavior and existing qualification. Full
oracle checks and an actual same-scope JSRF comparison are required. The source
mapping and its limitations are retained in `Desktop/jsrf-razor/CPU-collision-source-analysis341-20261015/`.

## Packed-triangle write dispatch (342–343, repeat complete)

Private342 selects the absent-write-observer path once per packed-loop
invocation. The observed path keeps its dynamic check before every write, so
self-disabling/replacing hooks retain their original behavior. Every original
scratch/result write, coordinate reload and x87 operation remains. Validation
and metadata ownership are unchanged. The unobserved loop has no guest callbacks
that could install an observer midway through it.

The old baseline and candidate each pass 356 comparisons under GCC, Clang and
GCC ASan/UBSan. Tests include complete guest memory, CPU/x87 state, real helper
calls, before-write bytes and eight dynamic hook cases. Negative controls catch
an omitted scratch write and a cached nonnull hook. Isolated production-flags
ARM compilation confirms the intended fast loop; its required x87-store hook
check remains. Executable object growth is 496 bytes. These checks qualify
behavior and generated code, rather than proving a performance improvement.

Actual343 then completes with 90,335 GPU draws and zero CPU vertex fallbacks;
532,494 CPU samples retain the exact340 callsite scopes. Its existing ARM
collision preboot probe passes, and the owned application exits with options
and HUD restored. Static geometry averages 4.518 ms across 15 complete calls,
versus 5.077 ms in340, an observed 11.0% reduction. Full update averages
10.598 ms versus 11.235 ms, an observed 5.7% reduction. Other update work is
included in that full cost. Different warm gameplay windows are not matched
by geometry bytes or exact per-call workload; this is not a production FPS or
causal significance claim.

Evidence: `Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v343-20261015/`.
The 564-file seal is `d04f61f6a1811a33ddff610a883947d063abe83e1c6a020f5c27f3349339fed6`.
The same-image repeat also completes:90,407GPUdraws, zero CPU vertex fallbacks,
516,129CPU samples, owned application absent and options/HUD restored. Across
13 complete updates, geometry averages4.655ms/call (-8.3% against340) and the
complete update10.719ms (-4.6%). Both windows therefore support keeping342 for
subsequent private Vita trials. Public integration and milestone review remain;
this is not a production FPS claim. The immutable premeasurement qualification
records still say pending; the later decision is recorded separately in
`P/collision-selection342-v1/selection.json`.

Repeat evidence: `Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v343-repeat-20261015/`.
Its 564-file seal is `481ae32d9637853ccaa60797ccfcd1b35719129978ec253e8ff9d4e07e80abb3`.
Both windows use SELF `1a2bcfa364643bbb0dfe95239539a991a98b48afef03c91ef60ee872da2cb3a8`
and ELF `03319931c82a1302adefdf7625432035996c7482d57c01025cf2556e89cd5912`.

## Matrix arithmetic preparation (344–345)

Actual production flags select Float4Scalar on VFP: ARMv7 NEON requires a
separate opt-in define that this build does not set.344's gated NEON prototype
leaves all16 default-configuration functions byte-identical and is not active.
It passes its portable model and isolated compile, but has no measured gain or
ARM runtime qualification. Turning on NEON globally would flush subnormal
inputs/results and can alter status even when the final value is finite.

345 instead targets the existing scalar batch path: retain the original
multiply/add grouping and VFP rounding, compute raw scalar lanes, and perform
SSE payload repair only when the final result is NaN. A NaN cannot become finite
in this expression. All matrix reloads, overlapping writes, strides, w output
and full FPSCR still require comparison against the original on ARM before a
device performance trial. Other matrix functions and backend flags remain
outside this candidate's scope. The shared matrix helper's process-wide sample
count includes other callers and does not establish batch-only milliseconds.

Qualification346 now runs that comparison in actual JSRF on the Vita:51,172
arithmetic/full-FPSCR cases and420 alias/stride cases pass, corpus fingerprint
`993c243c231d264a`. The production matrix .text exactly matches the independently
compiled candidate. The test fixture/control uses Os to fit the unchanged
executable layout; both compared math implementations retain production O3.
This qualification image omits phase340 scopes and the older preboot-only
bucket benchmark, and does not provide a performance comparison. Normal JSRF
reaches frame361 and exits after its requested30seconds; options/HUD are
restored and the owned application is absent. GPU-only policy is logged, but
this short run emits no draw/fallback totals; those totals are unobserved.

Evidence: `Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v346-20261015/`.
Its137-file seal is `c9991d68c69dc607fd1146c66bbe2162240861d1df2dd6275857ddba1c6be0b3`.
Trial347 restores exactly343 diagnostic scopes and startup, removes the new
preboot oracle, and requires identical production matrix .text. Only this later
image can provide a comparable CPU performance measurement.

The first347 performance window completes180seconds with90,263 GPU draws,
zero CPU vertex fallbacks and525,364 CPU samples. Fifteen complete updates
average9.894ms of scheduled game-thread CPU. Against both343 control windows,
the update is6.64–7.70% lower and geometry163D0 is15.42–17.90% lower at3.821ms.
Other large update children remain near3.010ms (11D00) and2.701ms (11070).
The347 image retains the same scopes, selected342 stores and qualified matrix
.text; the new preboot oracle is absent. Independent input/geometry populations
limit interpretation, and a same-image repeat is pending before selection.

Evidence: `Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v347-20261015/`.
Its638-file seal is `8c54638961d6cd84f669c4faeb4e983c153f9457e65d91aa54b5f7cc00878459`.
SELF `a6e0f7b0b4f68c673c5ba803ddfa09edf890832727760dc3a0235e775485b361`,
ELF `8edb066c718b7f2164ad7056fdaac3040e6fad69b5900fdb7add6a8ad2e1f551`.

The same-image347 repeat also completes:90,605 GPU draws, zero CPU vertex
fallbacks and518,074 CPU samples. Thirteen complete updates average9.980ms,
with geometry at3.828ms. That is5.83–6.89% lower update CPU and15.28–17.77%
lower geometry CPU against the two343 controls. Across both347 windows, direct
comparison with340 gives11.17–11.94% lower update CPU and24.61–24.74% lower
geometry CPU. This compares measured full costs; it does not add stage savings.
The other collision child1D570 rises to0.0588ms in this repeat, versus0.0509–
0.0532ms in343; that small absolute variation is included in the full update.

An independent bounded read-only candidate review finds no concrete semantic
issues. Its noted coverage limits include untested combinations of DN/FZ with
nondefault rounding, finite alias corpus/layout coverage, and trapping/fault
order. This review does not replace the milestone whole-branch review. Keep345
with selected342 for subsequent private Vita trials; public integration remains.
The later decision is separate from immutable premeasurement records:
`P/matrix-selection345-v1/selection.json`. The user-facing direct comparison is
`Desktop/jsrf-razor/Matrix345-selection.md`.

Repeat evidence: `Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v347-repeat-20261015/`.
Its638-file seal is `2da419551d25ff08c9da56ed13000ef8de30c40186f5fb4bdc1570bbf6feb528`.
Both347 runs have completed and the owned application is absent with options
and HUD restored. Independent windows and diagnostic overhead still prevent
an overall CPU-percent, production FPS or causal-significance claim.

## Matrix promotion348

The qualified batch arithmetic is now in `game/src/matrix/transform.cpp` with
only comment changes from345. `tests/game/test_matrix_batch.cpp` adds four
permanent cases (49 assertions) for grouping, unfused rounding, subnormal and
signed-zero bits, NaN payload/invalid-result bits, row overwrites, later-input
dependencies and descriptor overwrite. They pass the unchanged original first.
A forced-scalar runner with the existing transform tests passes11cases and148
assertions. Three private negative controls fail the expected assertions:
cached rows (4), canonical NaNs (12), and explicit first-add fusion (4).
The preimplementation345 raw-only model failure remains part of qualification.

`portable_check.sh` passes GCC, Clang, FMA-capable GCC and ARMv7 compilation.
AArch64 is explicitly skipped for its missing compiler. The production Vita
build uses the public matrix source and no private345 source/oracle. The full
production .text matches qualified345, and the resulting SELF/ELF hashes are
identical to both347 hardware runs. Repeating an identical image would add no
integration evidence; keep those two raw maximum-buffer CPU captures and their
matching symbols. This promotion establishes no further performance gain.
Build/source/image-equivalence evidence lives in `P/matrix-public348-v1/` and
regression/negative-control evidence in `P/public-matrix348-v1/`.
