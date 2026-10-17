# Attachment simulation: measured native boundary

Actual JSRF diagnostic355 completed180seconds through host0 on the devkit,
with88,911GPU draws and zero CPU vertex fallbacks. The maximum-buffer CPU
capture contains505,008process samples over1048.463ms. Fourteen complete
game updates contain28complete9E910calls. Only the owning Xbox thread's
scheduled intervals on cores0-2 are counted, within complete frames, updates,
late passes and target-function calls.

| Scope | Complete calls | Inclusive scheduled CPU ms/update |
|---|---:|---:|
| Late update pass11D00 |14|2.987380|
| Function9E910 |28|2.257028|
| Attachments9FF29..A0008 |28|0.963520|
| Simulation15520 at9FFE1 |56|0.869902|
| Model preparation9FC1B..9FC6A |28|0.422225|
| State9EBC3..9EF77 |28|0.307638|
| Pose9FC6A..9FCD8 |28|0.240467|
| Primary9EF77..9F0E1 |28|0.160431|
| Spatial pairA0083..A00B3 |28|0.032197|

Subtracting the union of measured child intervals leaves0.130551ms/update
inside9E910. The attachment call is nested under the attachment region;
inclusive rows cannot be added. Diagnostics are included. This is attribution,
not another optimization gain, production FPS or cumulative CPU percentage.

The13static layer callsites targeting5E7B0/5EAF0/5EC20 produced no exported
bars in this window. Their cost is unknown. A broad layer scope would be
invalid: the raw switch at9EBF6 jumps into its middle at9F87B and9F94C.
The private source instead scopes individual original call macros. An exact
inverse restores raw shard07 byte for byte. The all-goto check covers225gotos,
155labels and21scopes, with no illegal entries; unsafe-entry and rewritten
return-address negative controls are rejected. The Vita compiler also accepts
the unchanged branches. Eleven static ASCII labels are four-byte aligned in
the actual ELF. Deep sound353 markers are removed from this diagnostic.

Select full attachment simulation15520 for native implementation before the
smaller pose batch or spatial-query duplicate elimination. Its measured cost
includes19already-native math/matrix/RNG helper targets, so0.869902ms is an
upper bound on this boundary's contribution, not promised removable time.
Keep target preparation, integration, along-chain and cross-chain corrections,
queued constraints and history updates in their original sequence. Do not
skip points, updates or RNG advances. Qualify complete Cpu, guest memory and
stack residue, ordered helper entries, aliases and numeric state against the
original generated body before an actual JSRF comparison with identical scopes.

The private356 candidate now implements the whole function as structured
phases, with compile-time helper calls and the original guest frame/residue.
It passes188fixtures under both generic and specialized helper-call policies
in Clang and GCC with address/undefined-behavior sanitizers. Comparisons cover
complete Cpu,3MiB guest memory including stale stack bytes, ordered helper-entry
Cpu and host exception flags; all19helper targets and37static callsites execute.
Cases include reset/normal updates, independent descriptor totals, different
chain/segment/entry counts, stack alignments, overlapping descriptor/matrix
outputs, zero/non-finite/subnormal inputs, four rounding modes and repeated
updates. A deliberately empty candidate fails the stack/return contract.

The candidate requires a null write hook and the exact selected helper mappings.
The private installer now passes seven host test groups with GCC, Clang and
GCC ASan/UBSan: all19 omitted selections,133 adapter/shape/kind/ownership
mismatches, observer/custom-owner gates, invalid dispatch records, registry
failure/reset/idempotence and four installed-entry fixtures using the real
helpers. Selection checks run at startup; calls use typed helper entries without
repeating those checks or a generic dispatch lookup.

Actual357 also passes the188-fixture comparison inside JSRF on the Vita, with
both call policies and complete ARM FPSCR comparisons. It restores xmem base,
write hook, errno and the FP environment and releases fixture storage before
guest allocation. A host wrapper test verifies restoration on success and a
deliberately rejected candidate. The subsequent90-second gameplay run completes
with39,647 GPU draws and zero CPU vertex fallbacks. The replacement is not
installed during that qualification run; this establishes correctness rather
than a speedup. The subsequent performance pair below does not support adoption.
Clang's sanitizer runtime is absent;
the sanitizer result comes from GCC, without downloading anything. An earlier
repeated-update fixture omitted the caller's ECX/ESP setup and crashed; that
fixture was corrected before the passing188-case runs.

The private qualification harness initially exceeded the unchanged executable
layout. Its final image omits only older, already-qualified private bucket,
index and collision startup corpora; it retains their game implementations.
Matched359/360 timing images restore the index/collision startup corpora and
omit the old8KiB bucket microbenchmark in both images: adding the installer to
the complete original startup exceeded the fixed layout by about3KiB. The bucket
game implementation remains unchanged. VitaSDK's default
Thumb-2 code generation for ARMv7-A is unchanged. An attempted freeze initially
assumed ARM instruction encoding instead of the compiler's actual default;
that check was corrected from compiler-option/disassembly evidence before the
successful freeze. Failed attempts are preserved outside Git.

ARM357 evidence: `Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v357-20261015`,
including `RESULT.md`, `qualification.json`, exact SELF/ELF, game log, private
source/build records and installer host tests. Its seal is
`97eb077a6eb731779c3a367dca0939eacf4325d53a5d01f2ef565133a30a864d`.

### Matched actual JSRF359/360: first revision

Both180-second runs complete with zero CPU vertex fallbacks:87,940 control GPU
draws and90,587 candidate draws. Each max-buffer1000ms requested CPU capture
contains13 complete updates,26 late functions and52 simulation calls. Count
only scheduled time on the owning game thread on cores0-2.

| Scope | Control ms/update | Candidate ms/update |
|---|---:|---:|
| Game update |9.840385|9.826537|
| Late update |3.077005|3.107032|
| Function9E910 |2.316052|2.357761|
| Attachments |0.996800|1.050892|
| Simulation15520 |0.900714|0.948399|
| Model preparation |0.438653|0.429432|
| Pose |0.244622|0.252100|

Simulation is5.29% higher; the whole update differs by only0.14%. Within-capture
simulation medians are0.903559/0.942486ms. One capture per image does not establish
repeatability, and adjacent updates are correlated. No useful saving supports
adoption. Correctness qualification alone does not make this rewrite faster.
Inclusive rows overlap and must not be added. Do not infer whole-project CPU
reduction from this experiment.

The first359 capture failed because the open Razor CPU GUI held its process
lock. Preserve that failed run. After the user closed Razor, retry362 reused
the exact frozen359 SELF/ELF and route in a fresh output directory; capture,
export and symbol report succeeded. Both owned applications are absent and
original options/HUD restored. No GPU trace was taken in this CPU investigation.

Under `Desktop/jsrf-razor`, the control folder is
`JSRF-Razor-GLES2-gpu-only-measurement-v359-repeat362-20261015` and candidate is
`JSRF-Razor-GLES2-gpu-only-measurement-v360-20261015`. Each retains raw
`CPU-pc-sample/cpu.rzr`, database, exact SELF/ELF, source/build identity and
closure. `Attachment-359-360-comparison.md/json` records the matched source,
boot and route checks; `Attachment-359-360-per-update-spread.json` records the
within-capture spread. Control seal:
`283b80e1b051de21b72ffa0425db6e89c6193dc8b49073f75b19321ae63fbfdd`.
Candidate seal:
`2f816c9f4013733aeead59cd8794758eb47681a7580e51ed5986fa169b164117`.

### Regression follow-up365/368/369

Retain the structured rewrite and investigate its overhead. In the exact360 ARM
body, the compiler emits21 out-of-line push-lambda calls, repeated generic
observer-aware stores and9 `memset` calls while preparing helper frames. These
are static callsite counts, not dynamic timings or exclusive CPU attribution.

Body365 uses the existing null-observer invocation contract to write directly
through memcpy and inline the push/pop operations. It still resolves the guest
base at each store and preserves every original read, write, helper and RNG
operation in order. Its188-fixture GCC ASan/UBSan and Clang comparisons pass;
a missing-store negative control fails. Preboot366 passes the same188 cases
on the Vita with full FPSCR. A Windows preparation script initially converted
mixed line endings incorrectly; an exact-source hash check rejected that copy
before deployment. The final LF body is
`5016aa40b99722041deca12dbc68e94f15ed7ac8068f3046727f5c1175a55996`.

Bridge363 projects arguments with the existing adapter Layout/conversion rules
and invokes each owned native helper by its actual signature. It preserves the
M14-D10 keeper, copied arguments, switch bytes, post-call callee-pop zero and Cpu
publication order, including output/stack aliases. Known return types eliminate
GuestFrame construction and its unused-field initialization. The original
startup observer, selected-helper/shape, registry and custom-owner gates stay
exact. Three host configurations pass2413 helper comparisons, all188 attachment
fixtures and seven installer test groups. A negative control with identical Cpu
but missing stack residue fails. Bridge SHA256:
`7335bf862c235cc5a334e8dd6846d6b1db717f66b71f4eb98e5f3ed84194a4e9`.

Combined368 passes188 cases inside JSRF on the Vita, comparing complete Cpu,
guest memory/stack, ordered helper entries, host exception flags, full FPSCR and
errno. Its wrapper restores the original environment before game allocation.
The short30-second follow-up ends during early loading and establishes no
positive-draw counter or gameplay rendering qualification. These are correctness
results; the subsequent369 image restores the matched359/360 startup corpora
for the full180-second gameplay comparison. Its installer text is8954 bytes,
against9654 for360, and its native body has no helper-frame memset calls.

Qualification-only artifacts366 and368 remain under Desktop/jsrf-razor with
matching SELF/ELF, exact source, game logs and closure. Their seals are
`539fa1ec988227fdc0f2ed097384335f78b99bcf03d4d8a51734c592923a2eba` and
`707cd9e2d25f957d735edf38d00552c4d23132a8e21bf92c11c52957174db031`.
Actual369 completes180seconds with88,822 GPU draws and zero CPU vertex fallbacks.
Its max-buffer1000ms requested CPU capture contains15 complete updates,30 late
function calls and60 simulation calls. Against the matched359 control:

| Scope | Control ms/update | Revised369 ms/update | Observed reduction |
|---|---:|---:|---:|
| Game update |9.840385|9.647918|1.96%|
| Late update |3.077005|2.752022|10.56%|
| Function9E910 |2.316052|2.063168|10.92%|
| Attachments |0.996800|0.716924|28.08%|
| Simulation15520 |0.900714|0.614872|31.74%|
| Model preparation |0.438653|0.436183|0.56%|
| Pose |0.244622|0.262450|-7.29%|

The changes reverse360's measured regression; they do not skip simulation work.
The first comparison has one capture per image. The same-image repeat below
confirms the local saving; the pose row still shows variation outside the changed
routine. These inclusive savings are
not additive and establish neither total device CPU usage nor production FPS.
The startup inverse matches after removing the installer include/call and
normalizing its single version-only comment; all other source/route checks pass.
The owned app is absent and original options/HUD were restored. Raw CPU,
database, matching SELF/ELF and closure are in
`Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v369-20261015`;
the seal is
`635a08d90b994cc49bc61c022a725cf77709794b6b818ffd0c5b6a6fd91e0160`.
`Attachment-359-369-comparison.md/json` records the first comparison.

Same frozen image repeat371 completes180seconds with88,192GPUdraws and zero CPU
vertex fallbacks. Its484,703 samples span1088.289622ms and contain14 complete
updates,28 late calls and56 simulations. Simulation measures0.638743ms/update
(29.08% below359); attachments0.755770ms (24.18% lower); whole update9.569394ms
(2.75% lower). Thus both candidate windows support a local simulation reduction
of29.08-31.74% and whole-update reduction1.96-2.75%. The control retains one
window, and neighboring updates are correlated; these are observed matched
window results, not population confidence bounds or project-wide CPU savings.

Repeat artifacts are in
`Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v369-repeat371-20261015`.
Its SELF/ELF match369 byte for byte. Raw CPU, exported database, source evidence
and restoration closure are sealed by
`94114475c78d0e6a984b58c49a8c2d8ee2e90d32a7f5cd577c286d40cf1ca832`.
`Attachment-359-369-repeat371-comparison.md/json` records the comparison.
The owned app is absent; prior options and HUD are restored and read back.

### Further wrapper follow-up370-381

The retained370 candidate inlines x87 load/store wrappers without changing the
source arithmetic. Compile-only ARM removes42 calls, but real ARM372 fails a
focused underflow probe: stored bytes and exception bits agree while NZCV differs
(8000001a versus2000001a). Disassembly identifies commuted operands in the final
floating comparison. Load-only375 then passes its focused operations but ARM376
fails full-body fixture53 (8900009f versus2900009f). Inlining also changes the
routine's own FCOM operand scheduling, so retaining the store call is insufficient.
These versions remain preserved for optimization and were never installed for
gameplay; no timing or adoption is claimed for them.

The combined376 runner had a separate reporting defect: after the first phase
returned zero, a thrown second-phase failure left its result zero. Its explicit
FAIL log blocks qualification. Guard381 extracts that exact runner fragment and
reproduces the false-success result; setting a failure result in both handlers
passes seven status/standard-exception/nonstandard-exception/phase-skip sequences.
Future combined runners use the corrected handlers. Original settings/HUD were
restored and read back after both device attempts, and the owned app is absent.
The failed artifacts and exact binaries remain in Desktop/jsrf-razor versions372
and376, sealed respectively by
`8dc9348dd3a89ae7d7ffdbdf3dbb592253a10ae54e5ca96f932d37725d0d8d60` and
`2ac2341722cc8e8782b13f86ec448dc629c59aa68303610e5b8e61e586903662`.

### Corrected x87 schedule377/380

377 preserves the reference VFP operation schedule in small local ARM blocks:
float narrowing and underflow accounting, plus the four original FCOM sites.
The comparison operands and signaling/quiet behavior match the linked372/376
reference instructions. No saved/shadow FPSCR, flag mask or repair is used.
The same original guest stores and helper order remain. Its exact369 compiler
replay removes42 x87 helper calls; module text grows1286bytes and body text1446.
These static counts alone establish no speedup.

Actual ARM380 passes624 load/store probes,2160 comparison probes and188 complete
simulation cases with both helper policies, complete Cpu/guest memory/order,
errno and full FPSCR. The new linked reference store was inspected before launch.
Its short original-game followup completes during loading and does not establish
rendering or performance. Original options/HUD are restored and read back;
the owned app is absent. Artifact folder
`Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v380-20261015`
has seal `4703bebdbc3a2f0a7ffa29614e05bfe17c022c85922ccefa47b36fba955b498e`.
Candidate header SHA256 is
`1b25961acaad32a1ee3a5b3eefe949b5e8a5f22e34432d42d2f9ec4793cf1660`.
Actual-game timing382 is the next separate measurement.

Evidence is outside Git under
`Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v355-20261015`:
`RESULT.md`, `late-detail.md/json`, raw`CPU-pc-sample/cpu.rzr`, exported database,
matching`eboot.bin`/`jsrf-native.elf`, source inverse, build and alignment records.
The96-file seal is
`685504b97f8be823a76507bfc353892256af6423213f60ed9dcf5df73ba8ee09`.
SELF SHA256:
`65d1500d6a149ec6328a2f5d627f0470aefb080b3fa88f4e5dab6d95ff5749c5`.
ELF SHA256:
`d55e48ac30807b5f9ab26dc6f42cf39bdbb50d475b48bf01bc24590f2f199f51`.

The owned app is absent and the original options/HUD were restored and read
back. The launch monitor's known software-breakpoint exit-1 was accepted only
after normal`run-for elapsed` and confirmed app absence; the game's numeric
exit code was not observed. Existing GPU workflows remain available. No new
GPU trace belongs to this game-thread-only investigation.


### Actual382 completed; larger-cost work in progress (2026-10-16)
Actual382 closed normally: 90,713 GPU draws, zero CPU vertex fallbacks;
application absent and prior config/HUD restored. Maximum-buffer PC capture:
540,404 samples, 1081.686 ms, 15 complete game updates. Matching ELF/SELF and
raw capture remain in Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v382-20261015.
Attachment simulation: 0.617880 ms/update versus original359 0.900714
(31.40% lower). Against369 first/repeat 0.614872/0.638743, it falls between
existing measurements: incremental377 benefit is unresolved, not rejected.
Game update 9.586503 ms versus369 9.647918/9.569394, also between windows.
Do not add nested savings or infer cumulative project CPU/FPS improvement.

383 attribution package reviewed and building in private build383 through
vita_build.sh; active exec handle69439. Agent preparing capture/closure scripts.
384 removes22 save calls with +418 text bytes; host qualification passes,
actual ARM execution/timing pending. Preserve this candidate.
385 audit found retained newer cache envelopes contain O1 fragment outputs,
although policy label says O3; device bytes not yet verified. Existing exact-Cg
O3 outputs estimate50-55 vs71-79 cycles for costly projected combiners.
Agent preparing three corrected private envelopes/reflection proof, not a
measured GPU improvement. Agent386 investigating opaque-stage scan CPU cost.
All work preserves VitaGL, cores0-2, zero CPU vertex fallback, existing clocks,
pacing, memory limits and profiling output location.

## Adoption (fold of build417)

The 369 body is now `host_native/runtime/attachment_simulation.h`, its bridge
`run_unobserved_typed_game_row` in `typed_game_row.h`, installed by
`attachment_install.cpp` and logged as `native attachment: 0x00015520 with
nineteen selected typed helpers`. The private source-hash checks and the `-D`
rename seam are gone; `tests/native/test_attachment_install.cpp` and
`test_typed_game_row.cpp` carry the installer and bridge checks. Installation
rulings are in the native-hierarchy spec ("Adoption in the repository"). No new
device measurement belongs to the fold.
