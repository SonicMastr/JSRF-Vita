# VitaGL owns the active renderer and profiling

The user ruled that the RHI should use vitaGL, its flags and public workarounds.
GXM wrappers and manual GXM intervention are deferred until excessive draw
counts and OpenGL usage are fixed. This updates the M16 design authority;
older capture/transfer notes describe historical trials.

The GLES2 build no longer links the initialization/scene/queue profiling
wrapper, the transfer wrapper, the compressed-upload wrapper or the internal
temporary-pool alignment wrapper. `JSRF_VITAGL_LIBRARY` selects an explicit
driver archive. Profiling requires built-in HAVE_DEVKIT/HAVE_RAZOR imports;
CPU archives additionally require HAVE_CPU_TRACER, and GPU archives omit it.
The driver owns heartbeat and capture support. The context owns only the
application's CPU profiling lifecycle and normal public GL/vgl calls.

The native host retains optional automated SGX collection through the
documented Razor next-frame request API, after N successful render callbacks.
This is a capture request in the host, with no GXM/RHI interposition or second
module owner. Zero disables it; positive values require a GPU-only build.
Eight behavioral checks and strict ARM objects pass. Capture validity still
requires actual driver output and Razor inspection.

The pinned unedited GPU and CPU archives build warning-free. Exact serializer
machine bytes and named relocations match the trusted original for both
checksums recognized by CMake. Each archive retains a distinct full cache
identity. A bounded rekey validates framing, compiler settings and metadata,
preserves payload bytes, and retains the runtime SDK checks before import.

Actual GPU148 runs the public GLES2 renderer with the built-in profiling
archive for 30 game seconds. It reaches run-for, leaves the application absent
and restores configuration/HUD exactly. Three startup shaders hit validated
cache records. The 96 MiB PMON still fails native job-active correlation and
contains zero type0x61 packets under the installed schema. Driver-owned
profiling has therefore not fixed this failure. This short window is not a
late-title performance or compressed-upload qualification.

Actual GPU149 uses the same driver and public renderer with a host request
after 200 successful renders. The next-frame SGX completes during a separate
60-second run with HUD tracing disabled and no CPU watcher. Run-for, application
absence and configuration/HUD restoration pass. Its native loader logs zero
errors/warnings; GUI/replay remains unverified. The raw SGX, matching SELF/ELF
and logs are in Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v149-20261013.

The public-API compressed-upload candidate owns aligned mapped input through
provided vglMemalign/vglFree, drains upload work through provided vglReadPixels,
and uses TEXTURE_UPLOADS_SPEEDHACK only with an exact flagged archive. It keeps
the existing scratch geometry flag. This replaces the driver's copy with one
application-owned copy; it is not a measured copy elimination or FPS gain.
The integrated candidate passes 37 behavior cases with both GCC and Clang,
nine recipe/ownership checks and strict ARM checks for the affected sources.
Tiny tails require bounded whole-texture RGBA storage; unsupported rectangular
chains and exhausted budgets fail before upload. Its first device pilot keeps
the transient mapped source cap at 1 MiB and the RGBA storage share at zero,
within the existing heap. Actual-game qualification remains pending.

The flagged pinned driver initially fails GCC15 warnings-as-errors on six
locals that discard const from its source parameter. The bounded compatibility
fix changes only those declarations to const void*, matching the installed
transfer API. No transfer arguments, GXM behavior or memory limits change;
no diagnostic is disabled. This is driver flag build compatibility, not
application GXM intervention. The warning-free archive has SHA-256
7f118305a3c538ae711e7961839168519b6e6ff9a51d0898d0468e4ca3dc7a4b.
Only gpu_utils.o differs from the GPU-only scratch archive; the profiling
object and all 15 cache serializer bodies/relocations retain their checked
identity. Selecting this archive without the public-vgl ownership/completion
adapter fails configuration. Actual JSRF150 builds without warnings and uses
that adapter. Its 180-second audio-active route completes, restores
configuration/HUD exactly and logs no upload errors. The driver writes an SGX
after the next frame requested at 2,401 successful host renders. Native load
logs zero errors/warnings; GUI/replay and per-draw timing remain unqualified.
This establishes route completion, not exact pixels, physical bandwidth or an
FPS improvement. The inactive GLES2 transfer/upload wrappers and their unused
status implementation have also been removed from source.

Actual151 is the original-call control with the existing joined native vertex
workers. Actual152 enables both exact program/pipeline state caches and the
narrow flat-domain four-material pilot. Both audio-active 180-second routes
complete and restore configuration/HUD. In each recorded frame2401-2403,
152 skips 398 program binds and 541 pipeline blocks (5,920 setter calls).
The flat pilot merges zero draws, so the earlier 170-draw model is not an
observed saving. Normal-run FPS remains near5; no sustained gain or isolated
cache/batching timing is established. Both own SGXs load with no native errors
or warnings, but GUI/replay and identical-input pixel qualification are open.

The CPU profiling driver retains the same six const fixes and upload flag,
adding only HAVE_CPU_TRACER. Exact SHA-256 is
2cfcb43d4e8625bd4bdfe84a2d28eab0b0c25120cf9e39b865c684be813fdcb5;
only gxm.o differs from7f and the serializer checks pass. Its ownership adapter
is still mandatory. Both bare direct GPU/CPU configurations are rejected.
Marker-free CPU controls now use JSRF_VITA_RAZOR_SCOPES=OFF without removing
PERF setup, driver frame sync, symbols or capture APIs. The native CPU153
build completes without warnings. The read-only host0 seed trial is running
with 118 full-identity records staged locally in 2.758 seconds, with zero
target seed transfers. It tries UX0 first, uses host0 only on a bounded read
failure and retains the same framing, source/driver identity and SDK checks.
No cache promotion, seed writes or memory-limit change is involved. Actual
runtime records 32 validated host0 hits. CPU153's 210-second audio-active route
reaches run-for, leaves the application absent and restores configuration/HUD
exactly. Razor's software breakpoint ends the launch monitor with -1; the
owned runner retains the game until those independent completion checks pass.

The separate 500 ms requested PC capture records 670.7 ms, 443,761 samples and
1,419 named functions at 333 MHz with matching SELF digest and runtime module
fingerprint/segments. There are 38,440 unresolved, 7,640 ambiguous and 76,280
module-only samples. Binding scans and interval proofs still account for
14.52% of direct game-process PC samples, store32 for 5.44% and the game-row
bridge for 4.00%. Application occupancy is 56.26%, 73.61% and 71.31% on cores
0, 1 and 2. These are captured sample/scheduler observations, not inclusive
function durations or production utilization. Detailed automatic markers are
absent by design; this PC trace is not a timed function timeline.

CPU153's raw trace, matching SELF/ELF, source, driver, seeds and 1,232 artifact
hashes are available under Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v153-20261013.
Frame2401 logs 5.22 FPS; no isolated GL-cache or sustained speedup is qualified.

Current implementation work replaces the old upload compatibility with public
API handling, builds the driver profiling archives, and implements ordered
material batching. The captured two-texture route permits candidate counts
of 170 fewer submissions with four materials or 198 with eight, from 575.
Those counts are planning evidence; merged pixels and game speed are unproven.

The previous GPU145 GPU-only run completes and restores configuration/HUD,
but its PMON still fails job-active correlation. The ring is available at
display60 and full at2400. A short GPU147 trace from the same frozen executable
also fails, so wrap alone does not explain correlation failure. No new SGX is
expected from that short PMON-only diagnostic.

Read-only raw141 diagnosis finds zero type0x61 packets in the complete common
stream, with successful embedded metric registration and admitted job metrics.
The missing row stream is clamped with the populated sample stream to zero,
then no event timing descriptors are emitted. Producer omission versus a
host/target schema difference remains unresolved. Host Razor is3.60 and target
software reports SDK3.65; the versions alone are not cause evidence.

The native CLI's zero SGX load errors do not establish GUI replay validity.
The user reports invalid captures; keep them explicitly unqualified until
Razor's full load/replay and actual timing rows succeed. All raw evidence,
matching symbols and current limits remain under Desktop/jsrf-razor.

The installed checker for150–152 invokes PSP2Occam's CPU dataset export on an
SGX model. It exits1 with “This model type cannot be exported”; the retained
status excludes that classification error. Consequently its zero data-error
count establishes only that no data error was logged during model loading.
It does not exercise referenced-resource, shader or replay validation. No
GPU capture validity is established by this check. Installed CLI help has no
supported offline replay validator; documented Replay uses Razor's connected
DevKit replay SELF. Internal replay service names in the DLL do not supply a
safe callable ABI. Existing native Razor logs are the next diagnostic source;
no application GXM workaround is proposed.

## Public cache reconciliation and current CPU evidence

The public renderer now contains the opt-in program-binding and complete
pipeline caches. `JSRF_GLES2_STATE_CACHE` defaults OFF on every platform.
Invalidation covers frame/pass/clear, probe, present/swap, observable errors,
program admission/deletion and owner reset. Uniforms, sampler bindings,
geometry, program selection and numerical rules are unchanged. The actual
public Programs and GLES2 backend compile in the standalone GL call-sequence
fixture; default, ON and OFF each pass both tests. This establishes call
suppression and invalidation, not actual JSRF pixels or a production speedup.

The read-only host0 seed option is also public. Its default is empty/disabled;
the current UX0 read precedes the optional bounded seed read. A readable corrupt
UX0 record cannot be bypassed with a seed. The seed retains complete source,
driver, profile, binary and SDK validation and never writes/promotes a record.
The private shader records remain outside the repository.

CPU154 tests a private static-constant upload candidate. Static GLSL declares
exactly the already compact K used registers as one array and performs one
public Uniform4fv call from the existing owned vector. Public GetActiveUniform
must report the expected vector type and an extent at least K; rejection keeps
the original CPU fallback. Relative-address programs keep their existing
192-register path. This removes calls, not an additional constant-memory copy.
The new shader source has a distinct cache key: the first cold launch can queue
these pairs for the next startup. CPU154 therefore does not yet prove that the
new upload executed, nor establish an FPS gain.

Its 210-second audio-active JSRF route completes with application absence and
exact config/HUD restoration. Its own-symbol PC trace records 727.931 ms at
333 MHz, 493,932 samples and 1,504 named functions. There are 128,662 unknown,
7,878 ambiguous and 67,306 module-only samples. The binding/range-proof direct
sample share is 11.30%, store32 4.57%, game-row bridge 3.31% and indirect dispatch
1.95%; these are neither inclusive costs nor paired optimization results.
Frame2401 logs 5.34 FPS. Its raw trace, own SELF/ELF and 1,286 artifact hashes
are retained in Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v154-20261013.

The coverage audit verifies each trace against its own executable digest,
runtime fingerprint and ordered segments. 128,660 of CPU154's 128,662 unknown
samples lie outside the verified SELF segments. The small ambiguous population
comes from real overlapping ELF aliases. No large game-symbol mapping error was
found, and those low addresses are not assigned to a guessed system function.
The public CPU capture script now adds optional `runtime_modules` for every
module enumerated in the matching PID/loaded path, preserving the existing
`runtime_module` executable identity exactly. Installed-interop compilation,
actual serializer fixtures and duplicate/missing/null/PID/path gates pass.
Live module enumeration remains for the next CPU capture.

Warm CPU158 now exercises that enumeration with the exact frozen154 executable:
16 own-process modules and31 ordered segments. Its trace records355,790 PC
samples over548.505ms at333MHz, with33,675 unresolved,6,783 ambiguous and59,671
module-only samples. Every unresolved sample lies outside all recorded module
segments; none is assigned to a guessed function or rebase. Binding scans and
interval proofs remain14.95% of direct PC samples. The native-uniform branch
has49 sampled PCs, proving CPU execution of that branch, but not a nonempty
packed-static upload or GPU correctness. Frame2401 logs5.30FPS; no paired gain
is established. The210-second run completes and restores configuration/HUD.

The native Razor logs distinguish the old missing-USSE/resource error from
later PMON job-active correlation failures. The resource error names an old
GXM capture whose original file has been deleted; it cannot be attributed to
150–152 by filename resemblance. No GUI log names those newer captures. The
native UI connection is unavailable in this session, so full connected Razor
replay is still unverified. No speculative USSE-placement change, GXM wrapper
or private replay-interface invocation is made.

## Fixed-function bank in actual JSRF

The flat pilot's eligibility error is now established: frozen143's modelled
packets are original fixed-function28-byte vertices, whereas that pilot
required transformed112-byte packets. Fixed-bank v3 preserves the original GPU
vertex transform, adds two material-tag lanes, and selects four stage0 textures
plus the exact shared stage1 through public VitaGL shaders/samplers. It retains
the existing admission limits and uses existing backing capacity for repacking.

The warning-free frozen155 build uses the GPU profiling archive7f. Its first
launch fails before boot because its option-file probe path contains literal
quotes; the failed artifacts and exact restoration are preserved. Corrected
run156 uses the same immutable SELF/ELF, an unquoted host0 path and an explicit
probe frame. It finishes the180-second audio-active route and restores both
config and HUD. Frames2401–2403 each see575 draws,262 eligible and261 queued;
the cold bank defers, so there are zero merged draws and57 admission replays.
A fresh native driver SGX is retained with its own symbols/source and2,066
artifact hashes. It remains unqualified for full Razor resources/replay/timing.

Warm run157 reuses that exact executable. Each measured frame combines225
original draws into57 submissions, with36 eligible draws replayed individually
and no admission/repack failures. This removes168 submissions, reducing the
observed575 to407 (29.22%). Repacking peaks at216,132 bytes within219,240 bytes
of existing arena capacity. One budget rejection retains original rendering.
The actual late FPS diagnostic falls to about3.64–3.70, versus about5 in the
cold route; the comparison is unpaired and includes diagnostic work. Draw-count
reduction therefore establishes neither a speedup nor default adoption.

Both runs' identical-FrameList replay refuses frame2401 with class3:
`InitialClear`, specifically a missing initial full color/depth clear. The
observer does not invent a clear or overwrite retained attachments. Their
ordinary probe images have the same perceptual hash but different color counts;
these separate-run images are not identical-input pixel proof. Warm157 ends at
run-for before the host's2401-successful-render SGX trigger, so no fresh SGX
exists and none is copied from156. Its1,232-hash package explicitly records
that absence. Both routes finish with the application absent and config/HUD
readback exact. The bank remains a private, unqualified candidate.

The longer warm159 run uses the same frozen155 SELF/ELF for280 seconds. It
repeats57 submissions for225 original draws,36 individual replays and zero
admission/repack failures in frames2401–2403. Frame2401 logs3.74FPS; the
identical-FrameList replay still refuses `InitialClear`. The successful-frame
capture trigger is reached and a fresh27,107,340-byte SGX is retained, SHA256
`1c451542554b65503e72832b0e5454a8747fd1538dcbba0312fd4eb148709559`.
Its2,066-hash package retains matching source/symbols and exact restoration.
Razor resources/replay and draw-correlated timing remain unqualified. The
bank's five unconditional texture lookups versus the original program's two
are a source-level cost hypothesis, not a GPU timing result or adoption case.

## Public-renderer upload census in JSRF

CPU160 uses the reconciled public program/pipeline caches explicitly ON, the
public worker implementation and an observer at the actual public-vgl upload
adapter sites. It changes no allocation, synchronization or texture lifetime.
The210-second route completes with exact configuration/HUD restoration and
application absence. Frame2401 logs5.63FPS; this is an unpaired diagnostic.
Its430,036 PC samples span594.5ms at333MHz. Binding scans and range proofs
account for34,783 and33,764 samples respectively (15.94% combined), still a
significant optimization target rather than a measured cache benefit.

Through renderer frame2400 the census records720 successful compressed uploads
(546BC1,174BC2),12,965,904 logical source bytes,720 finishes and1,440 public
readbacks. The per-frame counters sum to115 unique-id observations and605
additional mip uploads;115 is not a globally distinct resident-texture count. There are no
allocation failures, quarantines or id-table overflow. The transient upload
peak stays within the existing1MiB cap. This is not resident CDRAM allocation
or measured bus traffic. Frames2401–2403 each perform zero texture updates,
compressed uploads, finishes, readbacks or upload allocations. Barrier batching
therefore targets startup/loading on this route, not the late-frame bottleneck.

The public ON/OFF/default call-sequence fixtures pass. A fresh public Vita
build with cacheON and a nonempty bounded seed root also finishes281 steps
without warnings. This is cross-build qualification; the new smoke VPK is not
used as a substitute for the actual JSRF tests above.

## Visible native Razor HUD

The devkit run164 uses the unchanged native VitaGL GPU archive7f, with
`ENABLE=1`, `HUD=1`, `TRACE=0` and `LIVE=0`. Its own process loads Razor HUD and
capture modules. The user sees the HUD but reports flicker; visibility is
therefore established by the user's observation, while stable timing lanes
remain unverified. The SDK screenshot command refuses the current video state
(`video not frozen or wrong view type`), so no screenshot is presented as proof.
Run164's console reports run-for; its fetched final log does not contain the
same marker, so that discrepancy is retained. The application is absent and
configuration restores exactly, despite its launch monitor returning1.

The public `scripts/razor_hud_settings.ps1` generates the documented GPU-only
configuration: CPU_HUD0, GPU_HUD1, HUD1, TRACE0 and LIVE0. Its four GPU-core
lanes do not alter CPU affinity. Run165 completes a75-second actual-game
trial with that configuration and exact restoration; it requests no PMON and
does not require an SGX. A successful run alone does not prove flicker resolved.

Private diagnostic166 enables only the public `vglWaitVblankStart(GL_TRUE)`
context option, using stock7f and the current public renderer/workers with the
upload census. Its strict link and warning-free build pass, and1,117 frozen
artifact hashes bind its own SELF/ELF/source before deployment. The75-second
route completes and restores exactly, but the user confirms continued flicker.
Its additional display wait is not adopted into production. Diagnostic167
adds only the public pre-init double-buffer choice; its75-second route also
completes, without a user-visible comparison or a flicker-fix claim.
No manual GXM call, native swap modification or framebuffer budget change is
part of these trials. Native heartbeat/queue source observations remain
unproven cause hypotheses and any manual GXM correction remains deferred.

## Runtime shader source associations

The user identifies upstream vitaShaRK commit
`df24065e65098b2d1ac533760109ad4367573f28`. The installed library and clean local
checkout are its exact parent807cfc6, lacking the new public association setter.
The user authorizes fetching only that exact commit into an isolated build.
The installed SDK and original checkout remain unchanged. The child archive
SHA256 is `61744515a1ba61ce1a44aebc30a77716f5420bd7d1b7b6f1daf6ef9dfd948599`.

The unchanged upstream build passes with its original flags. Separate strict
third-party diagnostics find enum-comparison and potentially unbounded filename
formatting; those checks do not pass and are not described as qualification.
The integration uses a constant35-character path within the filename bound.
Tests of the actual child compiler source verify GUID words, source-length
input/output semantics, namespaced SDB XML and no file writes when disabled.

Private168 selects the new archive/header together and calls the public setter
before VitaGL initialization. The separate `shaders-assoc-df24065` cache includes
the exact compiler archive SHA and association mode in its identity, rejects old
records and disables old host0 seeds. Context/cache GCC and Clang ON/OFF tests,
strict ARM compilation, link-selection guards and the31-step actual JSRF build
pass. Native VitaGL GXM calls, guest pacing and public vblank/buffering remain
unchanged. Actual JSRF run168 completes its280-second route after cold shader
initialization, exits its launch monitor with0, leaves the application absent,
and restores the configuration and HUD exactly. The guest exit code is not
observed separately. One cold combiner compilation takes302.365 seconds; the
resulting cache is retained for subsequent runs.

The five retrieved cache records contain ten shader stages. All ten match the
seven generated SDB files by GXP GUID, XML GUID, stage profile and embedded
source; none lack an association. This is cache coverage, not proof that every
shader referenced by the capture is complete. The initial offline verifier
finds no records because the SDK directory copy nests the cache namespace;
the corrected retrieval-layout helper passes without changing any raw input.

An independent analyzer checks the same records with assertions disabled and
passes exact source identities, checksum/framing, GUID/profile/options and
observed output bounds. The largest embedded Cg is17,348 bytes; the smallest
remaining space in the upstream256-KiB association buffer, including its final
NUL, is243,583 bytes. These records use non-strict vertex programs, so the larger
historical strict native-vertex program and future compiler output bounds remain
outside this observation.

The fresh29,262,392-byte SGX has SHA256
`5ecc9ba2b5f546718ec468ca9b67bbc46c7ddd71611269e98d6227ddd8f6af21`.
Razor's native loader reports zero data errors and warnings. GPU SQLite export
is unsupported, so its expected failure is retained separately from loading.
The host must select this run's `shader-associations` directory in Update Cg
Association. GUI Cg association, complete resource replay, pixels and
draw-correlated GPU timings remain unverified. HUD flicker remains unresolved;
this profiling repair establishes no game performance gain.

## GPU timing correlation diagnostics

The user's native Razor GUI rejects the host-triggered169 group45 trace with
"The GPU Trace could not be correlated" and the required vertex/fragment
job-active metrics message. Its closed33,021,388-byte PMON is retained separately
from the interrupted startup group0 request. The startup PMON was not emitted;
that absence does not establish a completed group0 test.

Clean startup171 runs the unchanged frozen168 game on stock GPU VitaGL7f with
TRACE group0, medium sampling/buffer, stop display frame300 and no host override.
The native writer completes its33,555,148-byte PMON; the75-second game route
completes with launch0, application absent and exact config restoration.
Razor still rejects correlation. The bounded native census finds611,136 complete
0x60 records and zero0x61 records. The native minimum-count clamp then yields
zero timing rows and event descriptors. The first required global vertex lookup
returns-1; the other nine final lookups do not execute. Required event definitions
with empty intervals are not successful metric lookup or timing qualification.
No physical GPU duration is reconstructed from these files.

The documented CSVTTY/FILE fallback also produces no hardware duration rows.
170's FILENAME includes a device prefix; the native producer prepends another
host0 prefix and creates an empty colon-named file. Basename-only172 creates
`jsrf-gpu-timing-v172.csv` successfully, but it remains empty after the game exits.
Both actual-game trials complete and restore exactly. Thus correcting the report
path alone does not restore timing output. Razor User's Guide v3.600 pp93/96
supports native CSV reporting; it does not guarantee valid rows from this target.

A bounded SDK TMAPI Attach(0)/GetMemory/Detach(0) observation during172 reads only
two source-bound VitaGL boolean bytes. No Suspend or target-memory write is
called. It observes system_app_mode0 and has_razor_live0 at that instant. Normal
application mode and an inactive VitaGL Live collector are therefore observed,
rather than assumed causes of the failure. The SELF loader places code/data
segments independently; the helper binds their actual module segments and the
ELF data-relative symbol offset before reading. Earlier fixed-layout/path guard
failures remain in the package and provide no memory observations.

The reason the producer omits the required stream remains unresolved. Changing
buffer size, metric group, shader associations or display wait has not established
a repair. Native GPU timings, draw correlation and HUD stability remain
unqualified; this investigation claims no FPS improvement. CPU160 remains the
current measured CPU optimization evidence. Keep failed PMON, empty CSV, native
errors and each run's own SELF/ELF under Desktop/jsrf-razor.
Complementary173 uses documented TRACE group43 (vertex/global draw analysis),
medium sampling/buffer and stop300 with the same frozen executable. The route
completes and restores exactly; native qualification again fails with zero0x61
records,611,135 complete0x60 rows before the clamp and zero timing rows after it.
No further metric-group change is justified as a fix by these three failures.

During173, SDK memory reads retrieve bounded loaded code for SceRazorHud/SceGxm,
a64-KiB Razor data prefix and the1,836-byte GXM data segment. Matching manifests
retain process/path, actual segment addresses and hashes. These single-pass
snapshots are neither original PRX files nor atomic memory snapshots; the Razor
data suffix is unobserved. They enable producer analysis beyond import stubs
without replacing the driver, patching GXM or adding application metrics calls.
The diagnostic includes these brief SDK attachments and is not an FPS benchmark.
Offline173 producer analysis resolves the native export/import bindings from the
captured module tables. RazorHUD LiveSetMetricsGroup (NID6FD64DE6) rejects TRACE
mode2 before its writing/backend call; it does not unconditionally replace trace
sampling. The recorded context has mode2 and group43 selection bytes. GXM's
heartbeat callback-version word is0x10005 and its callback points into RazorHUD,
so that gate passes at the snapshot. These observations do not prove successful
hardware stream production or the earlier API-call history.

The captured release GXM implementation returns0 from IsDebugVersion. The
recovered Razor caller writes that value into process metadata and continues;
it does not disable the traced writer path. The SDK graphics guide recommends
profiling release GXM. No debug-driver change follows from this result. Captured
module SDK export words are0x03650011; those are build words, not a measured
firmware version or proof of incompatibility with the installed host tool.

The remaining producer boundary calls ScePerfInternal GPU registration/buffer
routines and SceGpuEs4User setup requests. Their numeric request selectors do
not establish raw packet-class semantics. Further bounded code retrieval is
for diagnosing this boundary, with no native API hooks or RHI changes.

CSV trial174 retrieves fresh bounded RazorHUD, Perf and GpuEs4User code/data
through SDK memory reads. Its native mode getter returns captured context+0xBC:
mode4 (HUD), flags0x35. The native settings code automatically promotes NONE to
HUD when output flags require it. Thus the earlier HUD0 configuration did not
leave174's native collector in NONE mode. Genuine installed `razor_hud.h` names
NONE1, TRACE2, LIVE3 and HUD4; CSVTTY is a separate format bit. The recorded PA
active/prepared/module-loaded bytes are all1. These non-atomic state observations
do not establish produced timing rows or a complete API-call history.

The fresh producer bindings reach kernel PA registration/buffer setup and the
GPU kernel bridge. One unchecked result remains: after successful PA start,
Razor invokes GPU setup with selector0xD/value3, then returns the saved successful
PA result instead of the GPU setup result. Its active flag therefore does not
certify that GPU setup succeeded. Static code establishes the discarded result;
it does not establish a failed request, packet-class encoding, or a repair.
No kernel/driver patch or application metrics wrapper follows from this finding.

Explicit GPU HUD1 plus CSVTTY/FILE trial175 runs the same frozen executable for
75seconds, completes with exact device-configuration readback and restores the
prior HUD file. Its
native CSV still contains zero bytes after application exit. No positive job
duration, draw duration or FPS gain is available from174/175. All raw files,
own SELF/ELF and diagnostics remain under Desktop/jsrf-razor. An idle-devkit
reboot followed by unchanged Overview trial176 tests persistent device state.
The reboot changes no registry setting.

Trial176 completes with launch0,86,415ms execution, application absent and exact
device-configuration readback. Its fresh33,555,148-byte PMON has SHA256
`a643f0035a99727e74b932e64bc512c9528e30392d927b2a154339a7ee5775fa`.
The native decoder completes50,968 class0x61 and50,967 class0x60 records, retaining
50,967 paired samples after its count clamp. Four vertex interval lists contain
7entries each; four fragment lists contain9entries each. The native global
vertex/fragment metric lookups return9/10, and the missing-job-active error no
longer appears. A bounded offline native probe observes correlator return0 and
a populated native model. Exact native RTTI identifies its outer28-byte record
as PmonProcess and nested248-byte record as PmonFrame: one process/one frame,
not one GPU job. All ten required metric lookups succeed; an initial sidecar
parser missed markers concatenated on one line, and its provisional JSON is
preserved with the corrected full-marker result. These observations supersede the earlier empty-model
result for this new trace; they do not repair older raw files or verify GUI,
replay, exact duration units or per-draw analysis. Independent qualification
retains the full probes and source bindings.

The only controlled change from Overview171 is rebooting the idle devkit before
the same frozen168 game and trace configuration. This is an observed recovery,
not proof of which kernel/driver state caused the missing stream. Keep renderer,
clocks, memory settings and trace buffer unchanged. The public settings generator
now explicitly disables CPU HUD/other output modes and selects TRACE last.
The documented GPU workflow includes an idle-devkit reboot before collection.

Trial177 collects actual slow-checkpoint fragment/global draw data with group45,
low100K sampling, the same32MiB ring and stop2400, after a fresh idle-devkit
reboot. Its separate SGX request follows2401 successful rendered frames. PMON
and SGX refer to different captured work; they are not exact same-frame pairs.
The run completes with launch0,291,372ms execution, run-for elapsed, application
absent and exact device-configuration readback; the prior HUD file is restored.
The fresh PMON SHA256 is
`066d074e9920c9651a6aaea4b7942974bbe4b5a4ea086f14a1ec764f5a5b1bf7`.
Native correlation qualification passes:50,967 paired sample rows,16event
descriptors, all ten required vertex/fragment lookups, required-metrics predicate0
and final frame validator0. One native process contains one populated frame.
Its four sampled fragment-batch interval lists contain3106/3296/3247/3024entries;
these are interval counts, not unique draw counts or measured durations. Keep
the report's internal `177_group0` filename-label correction: the actual copied
configuration and raw identity establish group45, and earlier logs are preserved.

The separate fresh SGX is26,567,836bytes, SHA256
`6fa4b6069f1608e190f882a2bf6cc6c76ec0885645a07f6a4855740dbd373731`.
An offline native load reports no other logged errors/warnings; CLI1 again means
unsupported GPU-model SQLite export. GUI association, replay and complete
shader-memory validity remain unverified. The accepted PMON fixes the observed
missing-metric rejection for this new file; older invalid traces remain invalid.

Automated numeric GPU duration extraction remains unfinished. Installed Occam
supports CPU dataset exports through SQLite/XML; both reject the GPU model.
The native consumer has a source-bound milliseconds display converter, but
transporting the retained raw interval timestamps into that converter still
needs an exact unit/field binding. Do not infer milliseconds from the recorded
333M/111M clock words or nominal sampling rate. Low-rate group45 sampling can
miss short draws and round intervals down; the SDK recommends higher sampling
for accurate draw analysis. This run restores usable native correlation without
claiming precise per-draw measurements, GUI verification or an FPS improvement.
