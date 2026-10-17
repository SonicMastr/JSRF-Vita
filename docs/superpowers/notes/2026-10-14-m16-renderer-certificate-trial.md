# Renderer-only whole-draw certificate experiment

This is a private investigation into eliminating grouped admission passes,
motivated by CPU214's 78.599 ms mean inclusive admission scope in the dense
scene. It changes neither the default proof nor guest arithmetic. Stable
60 FPS remains unachieved.

## Numeric boundary and evidence

Audit216 inspected the owned-frame handoff, main render loop, guest-thread
initialization, downstream GLES2 calls and pinned VitaGL/ShaRK source. Its
41 input hashes were rechecked before this trial; all match. The frozen
CPU214 ELF independently shows `__errno` calling `__getreent`, which obtains
the current thread's reentrancy record through TLS slot137. The renderer
and translated guest run on separate host threads. The queue carries owned
numeric inputs, not FPSCR or errno.

VitaGL's shader preprocessor does read errno, but clears it immediately before
each relevant strtol/strtoll conversion. Driver GL errors use their own state.
No downstream decision on inherited cumulative exception flags or stale errno
was found in the audited renderer code. This is bounded source/disassembly
evidence, not an exhaustive proof about opaque SDK code, asynchronous tools,
handlers, indirect calls or future callers.

[AAPCS32 section6.1.2.1](https://github.com/ARM-software/abi-aa/blob/main/aapcs32/aapcs32.rst#6121--vfp-register-usage-conventions)
distinguishes volatile cumulative exception/comparison flags from controls.
That ABI rule corroborates the boundary; it does not alone justify eliminating
observable operations or suppressing enabled exceptions.

For this **private GLES2 renderer-only trial**, the combined certificate and
possible original fallback may leave different final NZCV, cumulative
exception bits0–4/7 and renderer-thread errno. Every other FPSCR bit remains
exact, including controls and QC. No production masking, clearing, setters,
fabricated effects or replay is permitted. Unsupported exception-enable or
legacy vector controls bypass speculation before arithmetic. Qualification
may install test seeds and must restore the complete original owner state.

The existing default contract still applies to all public implementations,
guest-side shader snapshot construction, guest arithmetic, other backends,
integer selectors and worker environment transport. A preboot helper probe
does not qualify downstream rendering. Actual renderer integration additionally
needs a frozen prewarmed program set, original handling for cold/unknown paths,
subsequent output/route/pixel checks and CPU/GPU evidence.

## Certificate219 and the RCC counterexample

A broad interval's acceptance does not imply that every narrower interval
passes the procedural admission algorithm. With RCC zero clamping enabled,
[-256,256] passes while a single minimum-normal value can fail reciprocal
headroom before clamping. The earlier broad-only observer therefore remains
unqualified, independently of its status/errno differences.

Private219 retains all existing metadata and constant guards. For a nonpoint
draw spanning more than one128-vertex group, it scans fresh owned input bits
once, checks the finite normal/zero declaration envelope and derives a
conservative float endpoint lattice. One private interval pass also tracks
nonzero-magnitude bounds through the program. RCC certification must rule out
tiny nonzero narrower operands; otherwise the original grouped algorithm runs
and retains its first reason. Transcendental effect classes remain uncertified.
No result persists beyond the draw and no guest bytes are borrowed.

The first deliberately unguarded variant fails the minimum-normal RCC test.
The guarded host implementation passes19,296 complete-helper comparisons over
retained game draws, declaration/padding/exception cases, retry boundaries,
rounding/FZ/sticky modes and both RCC policies. Verdict, first reason, controls
and source bytes match. This corpus observes no status/errno difference, but
does not reinstate that requirement or establish universal containment.
An independent narrower-domain property investigation found a second concrete
nonmonotonic case after these retained-corpus checks: multiply0.5 by the minimum
normal, compare the subnormal result with1, then take its reciprocal. The original
comparison deliberately widens to[0,1] whenever an endpoint is subnormal; a wider
normal interval can instead yield a definite comparison. The first221 A9 binary
was frozen but withheld from deployment. Passing the retained corpus alone was
insufficient.

Revision3 rejects certificate comparisons unless all possible nonzero operand
endpoints are normal. Separate deliberately unguarded RCC and comparison variants
fail their targeted tests. The guarded complete-helper corpus passes19,328 cases.
Independent subset testing and A9 qualification remain separate gates.

Initial host timing is mixed: the heavy2251 workload loses5.008% and2851 saves
15.455%. It removes154 original grouped passes across65 draws in2251 and15
passes across two draws in2851, including all attempted certificate setup in
the complete-helper timings. These host results authorize no default adoption
or game FPS claim. A revised integer scan collects minimum nonzero magnitude
once per lane, using NEON on A9. Its revised host result is still mixed:
2251 loses1.996% and2851 saves18.267%; identical-code controls are-0.269% and
+3.598%. This is not a device or production performance claim.

Exact-constant reuse is limited in these retained frames:2251 has111 adjacent
same-program/declaration pairs but only six with identical constant bytes;
49 draws match some earlier exact constant set.2851 has one adjacent exact
match and seven earlier matches. This opportunity census neither qualifies a
cache nor supports assuming most draws share a reusable exact proof.

## Corrected v5, independent tests and actual Vita222

Independent investigation220 found two further quality-tracking errors after
the comparison fix. The subnormal exponent helper treated all subnormals as
exponent-127; bit-scanning the mantissa instead preserves values down to-149.
RCC upper clamping could leave a claimed minimum exponent above the actual
clamped result; v5 clamps that bound to[-64,64]. Both have legal257-vertex
complete-helper reproducers. Earlier passing corpora missed these cases.

Corrected v5 passes19,360 main complete-helper checks. Independent host testing
passes45,322,496 narrower-domain checks,160 minimal checks and64 refinement
checks. Main additionally runs128 complete-helper counterexample checks.
These are finite tests, not a proof of soundness. Final host mixed timings are
-1.915206% for2251 and+18.413405% for2851, including certificate setup.

Actual JSRF222 runs the corrected helper in a finite preboot probe while ordinary
rendering retains the public implementation. All19,360 verdict, first-reason,
required-control and source checks pass. The26.529711-second probe restores
the full incoming owner state and affinity within the unchanged40-second budget.

| A9, six alternating pairs of six complete retained-frame passes | Original us | Candidate us | Saving |
|---|---:|---:|---:|
|2251 identical-code control|3,460,730|3,455,667|+0.146299%|
|2251 complete helper|3,460,935|3,551,632|-2.620592%|
|2851 identical-code control|389,414|388,240|+0.301479%|
|2851 complete helper|388,842|325,490|+16.292479%|

There are128 whole-environment or errno difference cases. Individual raw values
were not logged, so this count cannot distinguish NZCV-only differences from
cumulative status or errno differences. Full environment parity and complete
numeric qualification are not established. This mixed experiment is not adopted;
there is no game FPS, downstream pixel or new CPU/GPU trace claim.

Initial221 was withheld from deployment after the comparison counterexample.
The first222 build failed SELF conversion at the existing segment boundary.
The corrected build compiles only qualification code for size; timed helpers
retain their original optimization. No heap, pool, clock, stack, image boundary
or time budget increased. The ordinary30-second game route then completes;
app absence and exact config/HUD restoration pass. Guest exit code was not observed.

Shared223 restores the marker-free public serial build in11 warning-free steps;
no certificate probe is linked and no223 device run is claimed. Its independently
checked restoration proof is `P/post-certificate223-v1/restoration-proof.json`.
The Desktop package `JSRF-Razor-GLES2-GPU-vertices-v222-20261014` contains the
matching SELF/ELF, source identity, qualification logs, result JSON and hashes.

## Coarse constant classes224: limited within-frame reuse

The terminal standalone census uses signed power-of-two constant enclosures and
full program, declaration, control and input-quality keys. Every draw freshly
classifies owned input bits. The separate constant-quality initializer uses both
interval endpoint magnitudes; the earlier point-only initializer is invalid for
negative nonpoint ranges. No production cache is installed.

Heavy2251 requires225 class builds for250 eligible draws.25 successful reuses
have changed constant bytes and avoid31 original proof groups:11 for small,
eight for medium and12 for large draws.2851 has16 builds and no intra-frame
reuse. Exact input quality splits2251's164 coarse classes into225 and2851's
10 into16. Dropping that quality from a key is not qualified.

All8,768 retained verdict/reason/control/source comparisons pass.544 final
status/errno difference cases are individually raw-logged. Three targeted
counterexample families also pass. This remains finite host-only evidence;
canonical-key construction, allocations and setup exceed removed host work in
the diagnostic census and do not predict a bounded implementation's cost.

Two isolated retained frames do not measure temporal locality. Private225/228
therefore captures eight consecutive owned JSRF frames, using bounded streaming
file I/O and the unchanged public rendering algorithm. The first45-second run
ends at reported frame901 and misses the1321 trigger. The same frozen binary
on the established120-second route228 captures1321–1328:1,963 NV2A draws and
16,326,661 bytes. Every packet's full field structure, EOF and source/copy hash
passes. Actual console I/O records show these newly created files.

The renderer's buffered printf records were not flushed by native exit. Individual
save return codes and incoming FPSCR words are unobserved; manifests explicitly
use null rather than inventing state. This does not qualify actual numeric owner
transport. The file-I/O frames and their changed scheduling are excluded from
performance comparisons. Both runs close native0, reach their run-for limits,
and restore app absence and exact configuration/HUD state. Guest exit codes are
unobserved. Shared227 restores the marker-free public serial build in27
warning-free steps. No packet observer remains linked there.

Separate226 completes all16 host modes with both RCC options on the actual eight
frames. In the default RCC-enabled case each of seven transitions accepts33
previous-frame classes, avoiding37 original proof groups. Every accepted class
has an exact variant in the preceding frame; there is no newly demonstrated
coarse-only constant variant reuse. Geometry is identical for1,715 of1,718 draws
after the first frame, with378 also sharing constants/target and1,337 changing
constants alone. Three change both. Raw equality does not establish immutability,
write versions, safe GPU residency or resource lifetime. Large diagnostic full
keys and raw effects are losslessly compressed only after decompressed hashes
and lengths pass, reducing roughly553MB to11.6MB of retained compressed data.

Offline229 constructs a union per exact program/declaration/control, preserving
constant quality separately when bounds cross zero.10 of16 definitions certify,
covering212 of266 eligible draws and removing313 of481 original proof calls.
All8,768 host verdict/reason/control/source comparisons pass;4,208 raw MXCSR
status differences remain recorded. This is a whole-corpus oracle, without an
adaptive convergence, preparation cost or renderer performance qualification.

Private230 uses the exact exported table behind the original complete helper's
metadata guards, full program/declaration matching, fresh constant containment
and fresh input class/quality checks. Misses retain the original helper. The
first revision overrestricted signed-zero containment and regressed host time;
the second makes only the integer containment comparison key equate both zeros,
matching229 numeric comparisons without changing actual values.19,360 complete
comparisons pass. All1,601 individually logged host effects differ only in
MXCSR PE, with equal errno. This matrix varies MXCSR rounding/FTZ/sticky seed
and RCC, with inherited fixed DAZ and x87 controls. It must not be presented as
229's broader matrix.

Warm complete-helper host savings are24.259991% for2251 and35.495975% for2851;
identical-code controls are0.429130%/0.931494%. Oracle preparation, table loading
and initial proof construction are excluded from these warm timings. Review231
finds no admission counterexample on the intended immutable single-owner path,
but catches a cache copy/move pointer hazard and a regeneration header error;
both are corrected. The table reader assumes the fixed, generated metadata
artifact, not arbitrary untrusted files. A9 trial233 measures load and cold
complete-helper work separately, logs raw effects and leaves the actual renderer
unchanged. No renderer adoption or game FPS gain follows from host results.

Actual233's finite preboot A9 test passes19,360 required checks and restores the
complete original state/affinity in30.306152s. Six alternating pairs of six
retained-frame passes save9.945136% in2251 and33.058189% in2851; identical-code
controls are-1.519508%/-2.211515%. Table loading costs184.017ms. First complete
candidate passes cost96.540ms/9.683ms including16/4 cold proof builds, excluding
table loading and packet decoding. The entry vector is213,440B on ARM, excluding
program objects and allocator/process overhead. Separate host231 allocation
instrumentation measures578,940B of live C++ payload plus88B Cache, with621,955B
peak during loading; this excludes libc/allocator/process memory and decoded
frames. Neither figure qualifies the device's peak memory.

Vita libc fprintf malforms the raw233 %zu counter and shifts subsequent fields;
that file is invalid evidence, retained without repairs. Corrected235 uses %u
with an explicit bounded unsigned counter and repeats19,360 checks. All3,200
raw differences parse:1,600 differ in FPSCR Z only and1,600 in Z plus cumulative
inexact. Required FPSCR bits and errno match. This is the private exception,
not full-state parity.235 restores the original state/affinity in12.612004s,
without repeating the benchmark. Both ordinary game runs close native0, reach
their run-for limits and restore exact configuration/HUD state. Their own
matching binaries, source identity, raw records, results and checksums are in
Desktop/jsrf-razor. Shared234 restores the public serial build in11 warning-free
steps before the next private renderer trial.

Applying the old isolated229 table to actual228 is much less effective than its
isolated helper coverage:408 of1,963 draws hit, avoiding448 of3,050 original
proof groups. Each captured frame has51 hits/56 groups avoided.1,907 draws match
the full program/declaration/control key, but only408 pass all fresh value and
quality guards. The copied complete helper independently matches the census
on every draw, with zero verdict/reason/control/source failures at the tested
default host controls. These are operation counts, not predicted time savings.

Private237 therefore tests the prepared helper inside actual serial VitaGL
execution, with238 as the original-helper control in the same frozen binary.
Both pay the same metadata/prewarm startup work. Preparation happens once on
the renderer owner; a sealed cache never builds a new proof during admission.
Unknown programs, changed controls or failed membership fall back to the
original helper. Review231 passes16 matching-program guard cases and six
sealed-cache cases, including control changes and zero subsequent builds.
Maximum-buffer PC and PFT capture workflows accompany the actual runs. This
remains a private renderer experiment until its own results establish a gain.

Actual239 analysis rejects237's old-table configuration. Five complete contained
PC frames per run give median admission83.848ms candidate versus78.583ms control
(6.70% higher cost), and execute188.871ms versus182.450ms (3.52% higher). Every
selected frame has242 admissions and17 CPU fallbacks; upload counts/windows
differ. Scheduled admission also rises, so wall scheduling alone does not
explain the helper regression. These are separate instrumented distributions,
not paired frames or production FPS. Both PC/PFT files and matching ELF/SELF
are retained in the Desktop packages. PFT has named functions but remains
limited: frequency-change warnings and18/15 native model errors/dropped graphs.
Its hierarchy is not an authoritative timing partition.

Actual-only240 retains the same proof and fresh guards, derives15 envelopes
from all eight actual228 packets and certifies nine under RCC. It covers1,605
of1,963 draws and avoids2,219 of3,050 original groups, versus408/448 with the
old table; all old hits remain.62,816 host comparisons pass across four rounding
modes, independent FTZ/DAZ settings and both RCC policies. This uses its complete
training corpus, without held-out coverage, adaptive convergence or speed claims.
The PE30 artifact is210,450B, SHA256
`ed3bc9f6edb91bdc89dd2327ff8c6a74b327b1c472c2c1f6f834aacd227a609f`.

241 reuses the exact corrected235 A9 probe binary with declared runtime aliases:
retained_2251.bin contains actual1321, retained_2851.bin actual1328, and the table
is240. Source/copy/device readback hashes are exact; aliases are filenames,
not asserted frame identities.26,176 required checks pass in16.978549s, with
full state/affinity restored. All6,096 raw differences parse:3,048 Z only and
3,048 Z+inexact, equal errno and required bits. The preboot matrix inherits
unvaried controls outside its tested fields; it is not universal owner-state
qualification. No benchmark or renderer is changed in241.

The first new-table live run242 stages the wrong mode filename after a runner
copy renamed mode237.bin to mode242.bin. The immutable renderer still reads
mode237.bin, left at0 by238. Actual init/frame telemetry and direct runtime-file
readback establish mode0. Preserve the raw requested-mode1 metadata and capture
phase labels as wrong;242 is not a candidate gain. A separate correction record
documents the discrepancy.243 explicitly stages and reads back mode237.bin=1;
the capture script additionally requires actual init mode1/15entries/sealed1
before capture. Final245 analysis rejects243 as well: admission median83.365ms
versus23878.583ms (+6.09% cost), execute187.207ms versus182.450ms (+2.61%),
five contained frames per run. Increased201-hit dense-frame coverage does not
translate to a CPU win. Scheduled costs corroborate the direction; windows are
independent and no FPS or adoption claim follows.243's matching CPU-PC/PFT/ELF
and rejection report are packaged in Desktop/jsrf-razor. Shared244 restores the public
marker-free serial build in169 warning-free steps; no prepared overlay is linked.

The user's subsequent ruling requires an entire-admission investigation before
another speculative rewrite. The [end-to-end investigation](2026-10-14-m16-admission-investigation.md)
records the complete path, ownership, original scope/sample evidence and all four
actual fallback causes. Original-path per-program/component costs remain open.

Frozen sources, RED/GREEN logs, retained inputs and the bounded numeric audit
are outside the repository under `jsrf-m16-profile-20261010/draw-certificate219-v1`
and `renderer-effects216-v1`. Existing actual CPU/GPU packages remain in
`Desktop/jsrf-razor`; no new renderer trace is implied by the helper trials.
