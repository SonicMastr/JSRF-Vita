# M16: Cortex-A9 and Vita rendering performance

- Date: 2026-10-10
- Status: implementation, inline under the user's standing autonomous direction.
- Parent: M13 §3, M15; M15 is merged as PR #20.

## Goal and evidence

Make the opening gameplay route run at the existing 59.94 Hz frame-rate
criterion on actual Vita hardware. Preserve guest hash parity, the fixed
memory budgets, rendering checks and audio behavior. M15 establishes a
working opening route; warm production title/menu windows are 1.62–1.79 fps,
garage dialogue 0.41–0.47 fps and later views 0.77–0.85 fps. These different
views are not an optimization comparison. The M15 performance note records
package identities, cache state, excluded captures and evidence limits.

The suspended-PC sample identifies vertex interpretation/source gathering
as candidates, not exclusive costs. No speedup is claimed from compiler
options, instruction counts, microbenchmarks or GPU theory alone.

## Alternatives and direction

1. Tune the current CPU interpreters alone. This preserves a simple renderer
   and is useful for fallback, but leaves the generic fragment interpreter
   and all NV2A vertex work on the Cortex-A9.
2. Lower the observed NV2A programs to direct GPU programs, retaining CPU
   references and fallback. This follows M13 and removes substantial
   interpreter/state-selection work when the actual hardware accepts it.
3. Rewrite the renderer on raw GXM immediately. This expands the port's
   driver and resource-lifetime scope before costs have been separated.

Use direction 2 with measured CPU fallback/mixer work from direction 1.
Keep vitaGL until evidence requires a separate driver decision. Routine
design and execution choices are already authorized by the user's direction
to finish each milestone inline and PR/merge it.

## Decisions

### Current GPU-only direction (2026-10-14)

The user explicitly requests removal of the proof check AND CPU fallbacks.
For GLES2 NV2A execution this supersedes the older guarded admission/fallback
requirements below, including outgoing host status effects of the removed
proof. The [GPU-only design](2026-10-14-m16-gpu-only-vertices.md) defines the
replacement and its validation. Guest arithmetic, frame validation, resource
ownership, budgets and rendering correctness remain binding. CPU references
remain explicit test/diagnostic tools. Prior numeric rejections stay recorded;
they are not retroactively accepted under this new execution policy.

### M16-D1: measurement before selection

Current user ruling2026-10-14 supersedes the5% local optimization acceptance
threshold wherever referenced below: retain smaller verified CPU-work savings
when correctness and real-game behavior hold, and report benchmark noise.
Existing pacing, numeric, ownership and memory tests are unchanged. Historical
results retain their recorded gates. New CPU traces use maximum supported buffers;
Occam3.60 provides no CPU sampling-rate option. New GPU traces use high rate/high
size (1M samples/second,96MB), preserving required correlation metrics and native
stall/dropped-data diagnostics. Do not silently reduce requested settings.

The user's 2026-10-10 steering prioritizes TMServer host0 deployment and
opt-in optimized Razor CPU/GPU captures, with automated CPU analysis first.
The [Razor integration note](../notes/2026-10-10-m16-razor.md) defines symbol
preservation, runtime fingerprint/segment verification, finite PC sampling,
display heartbeat coverage and real-capture qualification. Capture shares
and scheduler bars remain separate statistics. Keep profiling artifacts
outside committed source and production marker calls disabled.

When PC exports contain UserMarkerBar records, report owned-thread complete
scope durations separately. Start/Stop use the exported timestamp clock;
exclude boundary-truncated calls from means and union overlaps per thread
and label. Scope wall time includes waits/preemption and nested work; it is
neither scheduled CPU time nor timed PFT function cost. Preserve native
exports and source identity when adding analysis to an older package.

The user's 2026-10-11 steering restores VitaGL/GLES2 as the actual-game
iteration baseline while retaining CPU and GPU workflows. Load
`SCE_SYSMODULE_PERF` before CPU markers/custom frame sync, preserving external
module ownership and cleaning up owned loads on initialization failure.
Keep CPU PFT/sampling and HUD GPU tracing in separate actual JSRF runs.
For a bounded iteration, an earlier PC-only phase may share an executable/run
with a later SGX if sampling and export finish before its GPU trigger. Keep
phase timing and own symbol identity, report both independently and exclude
captured windows from comparisons. This does not permit overlapping captures
or qualify a timed PFT/PMON timeline. The v50 title-transition exception and
its substantial unresolved sample limit are recorded in
[unlit-pair evidence](../notes/2026-10-12-m16-unlit-fixed-pair.md).
Preserve the native loader log: a successful SQLite export and named records
can coexist with dropped callgraphs. Report these errors alongside warnings.

The user's 2026-10-11 steering prioritizes Vita execution over desktop/Vita
parity campaigns. Use desktop checks for quick development feedback only;
qualify changed rendering and performance in actual JSRF on the Vita. Retain
on-device CPU references and rendering checks without expanding each change
into a cross-host qualification run.

Use separate immutable profiling and production packages. Record revision,
ELF/VPK digests, toolchain/driver identity, clocks, memory mode, resolution,
cache and fresh warm userdata. Keep the M15 queue, heap and pacing policies.
Use host-monotonic time for vertex preparation (including worker waits),
mixer rendering, GL submission, presentation and GXM waits. Virtual QPC is
not an execution-cost clock. Durations may overlap; do not sum nested or
cross-thread durations as exclusive cost. Record call counts to prove
wrapper coverage and disclose observation overhead. Store instrumentation
outside the guest block and game data outside the repository.

Retain per-phase Razor scopes around actual GLES2 admission, CPU fallback,
opacity scans, uploads, uniforms, submission and presentation. Preserve
ordering and return values; compile all scopes out of production. Report
complete-call inclusive wall intervals separately from PC shares and PFT
functions, including boundary and instrumentation limits. Current evidence:
[renderer phases](../notes/2026-10-12-m16-renderer-phases.md).

Exploratory iterations may build only the native SELF and deploy it through
host0 with matching symbols; VPK packaging remains the default full build.
Use 40 virtual seconds for title windows or 50 for early garage windows,
and compare only identical complete 30-frame windows. Freeze the executable
before overlapping the next build with a device run. Record staging and
execution time separately, and start every trial from its own fresh copy of
the same warm snapshot. These shorter runs select candidates; they do not
replace full-route hashes, protected images, audio or the 59.94 Hz criterion.

Collect a bounded census of actual combiner structural configurations,
vertex programs, draw/vertex counts, texture updates and input layouts in a
separate observer run. The census is not a timing baseline. Hash/probe and
TM screenshot windows are excluded from measured production FPS. Restore
the original device memory mode and preserve the TMServer serving root.

The shared `--renderer null --rhi-census <private-report.json>` observer requests
owned raw NV2A recording without claiming GPU backend capability. Its queue
preserves every recording with at most capacity+1 owners and waits for recycled
storage. The report describes the executed prefix; deadline tail frames can
remain pending. Report first/last frames, gaps and completeness explicitly.
The bounded recording budget counts owners, including the retained cleared
spare. Recycling retains the larger of two spare arenas and returns the
discarded owner's allowance. Keeping that allowance spent would collapse the
pipeline after completed bursts. This repairs ownership accounting without
increasing the configured budget, queue capacity or protected-frame limits
(CPU86 queue-wait trace and completed-burst regression).
Keep the exact-word report outside the repository (AGENTS rule 3), retain no
vertex/constant/image snapshots in census state, and suppress FPS lines.
Bound structural sets to 4096 entries each, programs to 1024 words and texture
identities to 65536; exhaustion must fail rather than silently truncate.
Model GXM textures with three outstanding submissions in a virtual metadata
heap (1 GiB/65536 images), including transient and COW peaks/allocator extent.
This does not enlarge device pools. Unsupported/exhausted models stop peak
accumulation and report incomplete. Apply the existing native numeric guard and
measure expanded CPU fallback draw storage separately; neither preliminary
admission nor a first-error-per-frame histogram proves whole-game GPU coverage.
Model fixed/native vertex pairs from exact source identity, the shared typed
binding plan, normalized GXM blend key and actual fragment selector. Exclude
PreTransformed and numeric CPU fallbacks. Report generic-combiner and hypothetical
all-live-specialized-bank demand separately, with explicit bank assumptions,
lifetime distinct pairs, per-frame and three-submission working-set peaks.
Use bounded metadata; an unsupported/exhausted pair model stops accumulating
and reports incomplete independently of the rest of the census. The window is
not observed GPU completion and cannot authorize eviction of submitted handles.
The [live census note](../notes/2026-10-11-m16-rhi-census.md) records the schema,
measured requirements and remaining adoption gates.

### M16-D2: specialized GLES2 and offline GXM combiners

Add a pure GLSL ES 1.00 emitter over the current draw's combiner configuration.
Its exact structural key includes all general RGB/alpha input/output words,
final words, stage count, behavior flags, input-texture selectors, texture
modes, texture-presence bits and alpha comparison. Numeric stage/final
constants, fog, bump matrices, LOD bias and alpha reference remain uniforms.
Use complete-key equality after hashing; collisions cannot alias programs.

Emit direct expressions with unrolled stages and snapshot every stage's
source registers before its writes. Preserve input/output mapping, dot/mux,
simultaneous destinations, sum/scale/clamps, initial R0 alpha and final-zero
fallback. An Always-alpha variant has no discard. This is an explicit M16
exception to M5's single GPU interpreter rule on GLES2 and offline GXM; SDL GPU retains its
HLSL interpreter. The generic GLES2 interpreter and CPU combiner reference
remain available for comparison and unsupported variants. Unknown behavior
falls back with a reason/counter; it does not silently skip a draw.

The diagnostic GXM path uses the same arithmetic lowering with a native Cg
entry, four explicit TEXUNIT bindings and the qualified point/four-point-float
sampling contract. Compile material sources offline, with strict fragment
flags and SDBs. Embed an immutable bank keyed by all 42 structural words;
numeric colors, bump coefficients, filter/dimension values and alpha reference
are reflected current-draw uniforms, never baked constants. Bound retained
material/blend programs to 32, without eviction; missing or saturated entries
use the counted generic GPU combiner. Native NV2A vertex/fragment pair identity
includes the exact material entry, and patches against the exact vertex GXP.
Register each admitted fragment source once. Drain/unbind before releasing
patched programs and source registrations. This is still a diagnostic budget,
not a qualified game-host memory or performance configuration.

`JSRF_GXM_COMBINER_DIR` supplies the private bank. Verify key/source/GXP/SDB
digests, strict fragment compiler profile and current emitter source identity
before embedding. Regenerate Cg with the current host emitter and compare
bytes; even a re-signed stale source must fail. An unset directory builds an
empty provider. Cache host tools and compiler output only under matching
source/compiler/binary/symbol identities. Keep all generated artifacts private.

Only compile on the render thread. Reuse exact-source/attribute/compiler/
archive identity and validated persistent cache framing. Bound live variants
and compile attempts under measured SGX program budgets. Release GPU program
resources only after references in submitted commands are finished. Retain
draw-relative attribute offsets; program variants must not recreate M15's
USSE exhaustion. Choose the initial live-program limit from the census and
measured allocation results before production integration.

The initial cache admits eight complete keys (four times the two-key title/
garage census), including failed attempts, and never evicts during rendering.
Saturation renders through the generic interpreter with a counted reason;
known keys continue to use their retained programs. Final resource release
waits for GPU completion. This avoids a per-draw fence or unbounded retries;
the devkit probe submits all eight six-stage variants with the full 161 MiB
guest-memory reservation and 7 MiB free user memory before context creation.
The complete native opening route uses two variants without a reported
fallback. Other-level pressure remains untested.

### M16-D2a: exact GLES2 texture-stage specialization

The complete opening-route census uses the stage path for94.32% of draws.
Specialize its two StageKeys and alpha comparison with a complete structural
key. Numeric alpha reference and LOD bias remain uniforms. Preserve the
original operation order, pre-stage CURRENT reads, diffuse initial value,
Disable chain termination, alpha Disable preservation, final clamp and byte
alpha rounding. BlendTextureAlpha remains mix(arg2,arg1,texture.a). Only sample
textures used by active operations. Keep varying declarations in the original
order for vitaGL's semantic translation. Unknown enums reject specialization.

Only FixedFunction stage draws initiate fixed-bank admissions. PreTransformed
draws, including owned native CPU fallbacks, can reuse an already-admitted
matching stage entry; an unseen key uses the generic shader with a counted
policy reason. The first cold run exposed fallback-only keys filling all eight
slots before combiners arrived; its admission policy is rejected.
Stage and combiner fixed variants share the existing eight-entry budget,
including remembered failed admissions; retain generic fallback on rejection
or saturation. Native vertex pairs include the exact stage key and retain the
32-pair bound. Fixed point entries retain their existing generic fragments.
Fixed-stage cold misses on Vita queue bounded owned ShaderPlans, use the
generic current-draw shader, and compile before guest/watchdog startup.
Permit non-strict plans in the existing framed queue without changing its
32-entry limit or driver/source/binding identity validation. Preserve each
plan's compiler profile: fixed vertices remain non-strict; NV2A stays strict.

The first cold run hits the unchanged ten-second watchdog while queuing many
pairs in one frame: repeated directory record scans cost about700ms per miss.
Index the existing32 pending/attempted slots once at renderer startup. Retain
only occupancy and short driver/identity fingerprints, not source strings.
New distinct fingerprints perform no old-record reads. A matching candidate
always requires full framed driver/checksum/identity verification; collisions
cannot alias or suppress requests. Claims update the index before compilation;
malformed files retain occupancy and failed attempts stay remembered. Preserve
the32-slot bound and watchdog. Gameplay-time directory mutation outside the
owning context is not supported by this session index.

At startup and after startup warmup, a completed attempted record may be
retired only when its exact driver/source/binding/profile identity decodes
a checksum-valid binary cache with validated metadata and SDK GXP checks for
both stages. Never retire failed, unexported, unreadable or malformed attempts.
Rebuild the small slot index afterward. The32-slot pending/failed queue cap,
32 retained native pairs and eight fixed variants stay unchanged. This avoids
successful old iterations consuming the entire discovery queue indefinitely.

Qualify key isolation, numeric updates, warmup profile, budget/failure behavior,
all stage operations/arguments and alpha-byte boundaries in rendered pixels.
Then measure warm actual JSRF with own matching CPU/GPU capture artifacts.
Offline cost estimates alone cannot authorize a production speedup claim.
See [stage cost evidence](../notes/2026-10-12-m16-stage-specialization.md).

### M16-D2b: non-dependent texture reads in direct programs

The GPU295 trace is fragment-bound (the 640x480 scene's fragment pipe about
97% busy, about 55 ms a frame). psp2shaderperf over the device's translated
direct programs (offline-fragment184) counts every texture read dependent:
vitaGL turns texture2D with a bias into tex2Dbias, and the combiners divide
by w before sampling. Removing both from those exact Cg inputs makes every
read non-dependent (offline, O1): stage 8be52995 10 to 9 cycles, direct
combiners 18e723b3 79 to 53 and 5e15c41b 71 to 44; removing only the bias
leaves the combiners dependent at 79 and 71. tex2Dproj of the whole varying
is also non-dependent, but differs from M5's w = 0 rule.

Behind `JSRF_GLES2_NONDEPENDENT_READS` (default OFF; `GpuOptions` may force
it in tests), each direct stage and combiner key gains per-stage bits, kept
outside the 42 GXM words and cleared for stages that do not sample:
- lod_free: texture2D omits the bias. Set when the stage's bias is zero, its
  texture is the white fallback, or the GL filters of the texture (those of
  the last stage binding it) sample no mipmap and min equals mag, so the
  LOD cannot change the texel (GL ES 2.0 §3.7.7-3.7.8). The latter covers
  MIPFILTER NONE and the game's partial chains, which `gl_min_filter`
  samples base-only despite LODBIAS -0.8 (facts §8, game parity note).
- unit_q (NV2A combiner pairs only): PROJECT2D reads `frag_uvN.xy` without
  the divide. Set when no instruction writes oTN.w, so it is the initial
  1.0 at every vertex; the CPU reference divides by exactly that 1. Fixed
  vertex coordinates keep the divide: a texture matrix yields w = 0.
Stage-0 BUMPENVMAP divides as PROJECT2D; later bump stages keep their
offset. The numeric bias stays a uniform. OFF emits byte-identical sources,
so pair identities and seeded caches are unchanged; ON changes the
identities of affected pairs, which compile cold once (or are prepared as
seeds offline). NV2A pairs that still link the generic interpreter log
`GLES2 generic combiner fallback: <reason>` once per pair; generic draws are
counted with the vertex counters.

Qualify on the device before enabling: offline psp2shaderperf of the
translated new sources, cold compile or seed preparation of the new
identities, rendered pixels within the M5 2/255 bound of OFF captures, then
a matching GPU timeline. Offline estimates alone do not authorize it.

### M16-D3: GPU NV2A vertices

GPU-pair lookup may first match an owned immutable shader snapshot and the
complete layout/point/pixel key, avoiding per-draw generated-source comparisons.
Retain exact source matching for distinct snapshots and the existing 32-pair
bound, stable handles and remembered rejection reasons. The cached snapshot
must remain owned until its entry is destroyed, preventing allocator-address
reuse from aliasing another program. Measure against frozen code on Vita
captured bindings and qualify the changed cache in actual JSRF.

GLES2 point entries export oPts.x through gl_PointSize, with sizes below one
clamped to one as in the qualified GXM entry. Point and triangle pairs have
distinct bounded cache identities. Owned point CPU fallback writes validated
PSIZE directly after the complete vertex packet, preserving first/index
ranges. Two lazy fixed point programs use a ninth GL attribute location and
require the driver to report at least nine; NV2A entries retain eight inputs.
Disable that extra binding after submission. Qualify point pixels on the Vita
and retain actual-JSRF CPU/GPU profiling under Desktop/jsrf-razor.

Owned NV2A programs supply their own vertex outputs. Inherited fixed-function
lighting, texgen and texture-matrix state must not reject their pixel program
or alter GPU/CPU fallback coordinates. Normalize only the local pixel-admission
comparison; retain the draw and all numeric, pipeline and fragment validation.
PreTransformed coordinate selectors remain meaningful and require their own
mapping. See the post-census admission evidence in the live census note.

Add a pure vertex emitter consuming decoded `xshader::Program` instructions.
GLSL ES and native offline Cg share instruction/source/destination emission
and arithmetic helpers. Native Cg receives used inputs as explicit function
arguments and constants as globals (SDK Graphics guide sections 5.1/5.2).
Backend entry semantics, raster conversion, reflection and full-microcode
bank admission remain explicit integration responsibilities. Preserve the
qualified ordinary GLSL source/cache identity when adding a source backend.
See [native Cg qualification](../notes/2026-10-10-m16-cg-vertices.md).
Treat interpreter reset as authoritative: temporaries and a0 zero, r12/oPos
and output registers (0,0,0,1). Inputs follow `fetch_inputs`: FLOATn pads
(0,0,0,1), packed bytes normalize by 255, and undeclared registers are zero.
Preserve dual-source reads before writes, r12 aliasing, masks, ARL floor,
relative constant bounds and documented zero/clamp/reciprocal rules. Static
constant bindings use only required constants; relative addressing falls
back if the driver cannot support its bounds and uniform budget.

Implement every decoded MAC/ILU operation, including DPH, DST, RCP, EXP, LOG
and LIT, across the reference, batch, native generator and GPU lowering.
Their contracts and portable numeric policy are recorded in the
[vertex-op note](../notes/2026-10-10-m16-vertex-ops.md). Preserve ordered dot
terms and the zero-product rule inside LIT; EXP/LOG have distinct result
components despite reading one scalar. Retained CPU subnormals and library
transcendentals are explicit compatibility choices, not hardware-bit parity.
Qualify actual GPU arithmetic and intermediate domains before adoption.

The initial emitter binds at most eight declared inputs and 96 static
constants by default; its caller can reduce these limits for additional
attributes or uniforms. The explicit GPU qualification path admits a
192-vector uniform array for relative programs, copied in its entirety and
uploaded in one call. Every dynamic load clamps its actual index to 0..191
before selecting zero for an out-of-range guest address. Source snapshots
precede a paired ARL update. Drivers whose compiler cannot accommodate that
array reject to the owned CPU fallback; Vita's reported 128-vector limit is
hardcoded (M15 driver notes section 2), so actual compilation and device
parity must qualify this path. Its preliminary
data check rejects nonfinite/subnormal bound values and magnitudes above
2^62 (headroom for one four-product float32 dot). Classification uses IEEE-754
bits because default Vita FPSCR.FZ defeats comparison-based classification.
These checks are necessary, not proof of safe intermediate values throughout
a program. Driver/profile and intermediate-domain qualification must precede
production admission; GPU vertices remain disabled while that work is pending.

The experimental owned GLES2 draw gate also propagates float32 ranges through
the decoded program once per group of at most 128 vertices. Reject possible
division through zero, overflow and subnormal reciprocal/root/log operands
before GPU compilation/admission; preserve the original owned CPU fallback.
At shader creation, test the complete preliminary binding envelope once:
programs safe over that envelope retain the bit scan without per-draw range
propagation. This engineering guard is not a GPU error-bound proof or complete
denormal/raster-tail qualification. See the
[intermediate-domain evidence](../notes/2026-10-10-m16-vertex-domains.md).

A driver-qualified RCC option may enclose crossing-zero reciprocal ranges
in [-2^64,+2^64], applying the NV2A finite clamp instead of rejecting before it.
VitaGL's strict O1/math0 vertex profile must independently render signed zero,
negated operands and both clamp endpoints correctly before enabling its trait.
Keep the portable default conservative. Preserve RCP/RSQ rejection, binding-bit
limits, group size, source metadata, later overflow and point-size checks.
Shader source/cache identity stays unchanged. Qualify newly admitted actual
bindings against owned CPU fallback on Vita and then in actual JSRF; finite
enclosure alone establishes neither pixel parity nor a whole-game FPS gain.

The experimental owned draw gate may refine a failed intermediate enclosure
for draws of 5-32 vertices into at most eight four-vertex subranges. Each part
runs the complete original binding/intermediate/point proof on immutable bytes;
all parts must pass. Do not retry exceptional bindings or change arithmetic,
numeric limits, the initial 128-vertex grouping or shader/cache identity.
Four-vertex leaves stop recursion after one extra level. Preserve the initial
failure diagnostic if any part fails. These counts bound additional CPU work,
not NV2A hardware limits. Measure the total admission plus native fallback cost
and actual rendered coverage; broader production adoption still needs the
existing performance/parity gates.

An opt-in auxiliary emitter signature returns raw oPts and clamped oB0/oB1
without changing the ordinary entry source/cache identity or CPU VertexOut
stride. This exports the register results only; point-size rasterization and
two-sided selection remain separate pipeline work, with the existing raster
contract retained until explicitly qualified.

An explicit `--gpu-vertices` option enables GLES2 qualification trials;
default recording retains CPU vertices. Publish this immutable renderer
capability before guest threads start. At shader creation, own the decoded
program and declared-input bindings; recording copies raw vertices and only
used constants, without running CPU instructions or workers. Renderer
rejection executes the copied program/inputs through the CPU reference path
with independent draw-relative buffers, preserving queued draw ownership and
subsequent frame arena bindings.
An owned snapshot may retain an immutable native-kernel pointer only after
the full microcode identity matches; its CPU fallback dispatches that kernel
on the copied inputs/constants instead of regressing to interpretation.

The initial experimental cache bounds complete vertex/layout/fragment pairs
and failed attempts to 32. Layout identity includes stride and every compact
slot/type/offset, preventing unbounded vitaGL per-layout patch retention.
Numeric constants and target dimensions do not create variants. Retain pairs
until GPU completion at renderer shutdown. Strict vertex compilation uses O1
with fast-math/fast-precision off; fragment compilation retains its existing
profile, restored after every pair scope. Persistent identity includes the
stage profile and exact layout/source/attribute identity. Count GPU draws and
CPU fallbacks; report each rejection cause once within bounded diagnostics.
This trial limit still needs real-game allocation/coverage measurements.

Vita native-host qualification defers cold strict NV2A pair compilation to
the next renderer startup, before guest threads/watchdog. A miss writes one
of at most 32 driver-specific, checksummed source/binding plans into owned
shader-cache userdata and renders the current draw through CPU fallback.
Startup renames `.pending` to `.attempted` before entering the compiler,
preventing crash/rejection retry loops; attempts occupy their bounded slots
until explicitly removed. Compile/link uses the same O1 stage profiles and
exports the existing validated binary cache. Later gameplay imports exact
cache hits, without changing scheduling or watchdog thresholds. Synthetic
qualification remains immediate so it actually exercises compilation.

The draw payload owns its decoded program identity, constants and copied
raw input bytes before guest recording continues. No guest/UP caller pointer
reaches the render thread. Backend capability chooses lowering; unsupported
programs retain the CPU batch path with explicit reason/counter. Queued and
dropped frame resource ownership remains as in M15.

The XDK tail already makes oPos.xyz window coordinates and keeps clip w.
Apply the CPU path's sign-aware w clamp, 1/16-pixel truncation, target size,
depth scale and GL orientation once. Render-target texel coordinates and
surface lifetime remain binding. A per-draw stage scale normalizes target texel
coordinates after NV2A execution, on GPU or CPU fallback; it never rewrites
copied raw inputs or creates another program variant. Scale only x/y and
preserve projection z/w.
GPU rendering tolerances remain separate from guest-exact CPU arithmetic.
New compiler options and precision policy enter
cache identity; do not assume M15's fragment fast-math profile preserves
NV2A exceptional results. Reject/fallback where actual SDK tests cannot meet
the specified rendering checks.

### M16-D3a: bounded NV2A vertex arithmetic (opt-in)

*Amended 2026-11-06 (spec M27-D2, the user's ruling):* the GXM renderer draws a bounded-qualified NV2A draw with the
native lowering by default (`--gxm-native-vertex-math`, the USSE's products and dot products: the bounds proof stays, the
NV2A's last bits do not); `=off` keeps the exactness below.

The strict GLSL lowering keeps every NV2A product and sum rule in helpers
whatever the data. `xshader::VertexArithmetic::Bounded` is a second lowering
that is exact only for draws whose bound inputs and constants are finite with
`|x| <= 2^24`: it tracks per register lane whether a value is provably finite
(with an exponent bound), NaN-free or neither, uses native products (with the
zero-result select that keeps them separately rounded) and native sums only
where the operands make them equal to the strict helpers, and keeps the
helpers elsewhere (RSQ/RCP/EXP/LOG/LIT results, bounds past 2^127). A draw
selects it only after `rhi::VertexDrawData::resolve_lowering` proves its
bindings (every bound constant, and every float lane of the draw's own arena
bytes, through one inline `rhi::VertexBoundsScan` pass; the GLES2 backend calls
it on the render thread, because the game thread is what the heavy scene is
bound by); every other draw uses the strict program. Bounded pairs
have their own bound of 32 (`kMaxBoundedVertexVariants`) beside the strict 32,
so a bounded pair never takes a slot a strict pair needs: with one shared
bound the attract demo filled it (28 bounded and 4 strict pairs) and failed
its next strict admission, on the PC at 70 s and on the devkit at 239 s. A
bounded draw whose bounded pair cannot be admitted (its bound, a compile
failure, a pair deferred to the next start) draws with its strict pair, which
is exact for the same bindings, and the backend logs the first such reason once.
The CMake option
`JSRF_FAST_VERTEX_LOWERING` (first named `JSRF_GLES2_FAST_VERTEX_LOWERING`)
**defaults ON for the Vita build and OFF on every desktop preset** (decided
2026-10-17 on the devkit qualification below). The equivalence argument,
compiler contraction facts, measurements and qualification plan are in the
[GPU vertex-cost note](../notes/2026-10-16-m16-gpu-vertex-cost.md).

Qualification (DevKit Size, `--catch-up 1`, `fast_route213`, 180 s, zero shader
cache misses, the frame-1329 `ux0:` probe in every run;
[note](../notes/2026-10-17-fvl-default.md)): two causes had kept it opt-in, a
3 to 20% loss in the heavy scene (the proof ran on the game thread) and 3 of 12
heavy-scene deaths from newlib heap fragmentation. The proof now runs on the
render thread, and the three frame recordings are reserved once and never
reallocated (`rhi::FrameReservation`). On that tree 16 interleaved runs (6
strict, 10 FVL) gave, within the same device state (the devkit alternates
between a fast state and one about 6% slower), heavy +0.11 to +0.25 fps, garage
+5.9 to +7.0 and gameplay +4.3 to +5.0 for FVL, the 60 fps intro within noise
(59.70 against 59.75; 59.04 against 58.91), and no death in the 10 FVL runs. FVL
costs 2.2 MiB more newlib heap in use (54.3 MiB peak against 52.1 MiB of the 64 MiB
budget; 12.5 MiB free after the stall in both). Two consequences stay in force:

- **The shader cache.** Bounded pairs are extra program pairs, so a production
  build's cache folder must hold them or the device compiles them cold. The Vita's
  default folder follows the option: `ux0:data/jsrf/shaders-fvl` with the lowering,
  `ux0:data/jsrf/shaders` without it, an explicit `JSRF_VITA_SHADER_CACHE_DIR`
  always winning. A production seed is collected from a PC host built with
  `-DJSRF_FAST_VERTEX_LOWERING=ON` (README, "Preparing the Vita's shader cache
  offline"); the measured seed is the O3-fragment one in `shaders-o3f-fvl`.
- **The bound.** A level that needs more bounded pairs than
  `kMaxBoundedVertexVariants` draws with the strict pair; any later heap work must
  count the extra 2.2 MiB of FVL's pairs against the 64 MiB budget.

### M16-D4: CPU fallback and mixer

Measure `run_batch` input gathering and workspace tiling before changing
them. Preserve `run()` bit parity, including tails, swizzles, relative
bounds and unaligned input. No global ARMv7 NEON, fast-math or FMA switch.
NEON arithmetic needs per-operation exceptional-lane handling: FPSCR.FZ
alone does not prevent NEON flushing. Integer/layout work can improve
without altering arithmetic.

The user's three-core steering targets application cores 0-2 only. Measure
renderer-native fallback partitioning on the Vita with bounded persistent
workers, independent scratch and disjoint output ranges. Count the caller,
game, renderer and audio load when selecting worker count; spare hardware
does not justify spinning on all application cores. Qualify exact packets,
indices, declaration padding, tails and point outputs before adoption.
Choose affinity and priority from scheduler evidence and measured wake/wait
cost, using the SDK's user-core masks; do not use the reserved fourth core.
The RCC trace note records the current unpinned scheduling and core-0 headroom.

Prepared CPU instructions may omit unconsumed result components and their
source gathers. Derive consumers after destination rules: union the actual
temp/output masks, discard paired MAC writes to r1, and treat fog as x.
DP3/DP4 still read every term, scalar RCC/RSQ read source x, and ARL always
reads A.x before writes. Preserve unsupported-op rejection even for dead
results, dual issue's old-value snapshot and float32 evaluation order. Gate
adoption on bitwise reference tests and matched production device windows.

Identical constant slot/swizzle/sign operands may share one broadcast lane
register. Union all consumers' component masks and refresh each unique
broadcast from the current constants on every call. Relative reads do not
share across vertices. Measure working-set changes on the device before
adoption; a smaller allocation alone does not prove a frame-rate improvement.

Vectorize measured mixer conversion/gain/accumulation behind a strict scalar
reference. Preserve voice insertion order, the double cursor formula, ADPCM
history, looping/streaming publication, lock order and callbacks. Scalar
cursor decisions and masked/tail lanes remain explicit; skipped samples do
not gain artificial additions that alter signed zero. First test actual
output samples and fixed-voice benchmarks, then measure device cost with
audio active. Do not adopt an output tolerance after discovering a failure.

### M16-D5: profile-selected overrides and renderer work

Choose game/runtime work from hardware evidence. Read Ghidra/XBE facts
without mutation, cite ABI/address evidence and use ordinary tested override
rows. Guest memory, flags/register returns, stack residue and hash parity
remain exact. GL state caching or a vertex ring requires explicit invalidation
and fence ownership; retain M15's working draw-relative buffers until a
measured, tested replacement improves them.

On the Vita native host, normal CRI lock hooks may leave the unused idle
counter 0x0013B180 at its suspended start gate, as M4b-D6 already does under
the run token. Its statistic 0x0025EFA8 has no readers outside that loop
(M4b survey9.1). Omit its resume and suspend together; preserve per-thread
priority/depth bookkeeping, shared lock depth and the server handshake.
Use VitaSDK's __vita__ compiler guard; other hosts retain their existing
default policy. Reclaimed scheduling capacity does not establish FPS gain.
See [counter evidence](../notes/2026-10-12-m16-cri-idle-counter.md).

The profile-selected native decoder candidate is 0x00144F60: an integer-only
two-channel nibble predictor with no callees. Its eight stack arguments and
plain RET use cdecl; the result is the original EAX block-count bits. Retain
signed-low-word coefficients, low-dword arithmetic wrapping, arithmetic shifts,
sample saturation, unaligned accesses and original read/write ordering under
buffer aliases. Header-marker exits retain earlier PCM writes and do not flush
histories. The alternate decoder at 0x00145210 is outside this replacement.
Use a normal shared override row with both PCM outputs and both histories in
its A/B footprint. Validate against the original and in actual JSRF; direct PC
sample shares do not attribute shared stores or establish a game gain.

The next native helper, 0x000B3E10, searches first-dword keys in 16-byte records.
Its unused ECX value is only forwarded to recursion. A four-stack-word STDCALL
row preserves the original RET 16 and EAX result, with an explicit read-only
footprint. Retain the live unsigned correction at 0x001C4558, exact double lower
key, float-stored upper key, ordered bounds, following-record read before the
endpoint return and left-before-right recursion. Midpoints use wrapped dword
arithmetic, separate double multiply/add with 0x001C4550, one float store and
the existing round_float helper. Unaligned/table-constant aliases remain valid;
readable addresses and terminating calls remain required. Original callee-stack
aliases and unmasked traps are outside the established portable contract.
Apply independent original tests, every-call actual-game A/B/hash, the unchanged
Vita local gate and actual-game profiling before performance/adoption claims.
See [key-search evidence](../notes/2026-10-13-m16-native-key-search.md).

A structural admission candidate may use one conservative declaration-envelope
proof over the draw's exact copied constants, followed by fresh input-bit and
envelope checks, instead of collecting ranges and proving every vertex group.
Keep all current constant/input, metadata, relative-address, point-output and
backend guards. Successful certification must cover every actual input and
preserve the established FP/errno contract. An exceptional constant cannot be
admitted merely because the broad proof succeeds. Uncertified/out-of-envelope
draws use the original algorithm without narrowing the supported domain or
altering its first failure. Speculative failed work must leave original-call
context unchanged. No persistent result reuse, weakened limits or broad-constant
assumption is authorized. The 2^8 exact-constant observer is opportunity evidence,
not a qualification. Prioritize actual whole-frame cost and behavior when
choosing this path over smaller helper changes.

For the renderer-thread grouped proof boundary, final FPSCR.NZCV comparison
flags need not match the generic implementation. AAPCS32 section 6.1.2.1
permits these bits to change across calls, and the audited renderer consumes
the proof's result and reason, with no reader of the preceding comparison
flags. Keep every non-NZCV bit, errno, numeric operations, decisions, rejection
order and output exact. This clarification does not apply to the guest-side
snapshot constructor, guest arithmetic or an integer selector's no-effect
check. It does not remove existing worker environment transport/restore rules.
Log raw flags in qualification tests and require
((reference_fpscr ^ candidate_fpscr) & 0x0FFFFFFF) == 0 after the grouped proof.
Do not mask or rewrite FPSCR in production. A new explicit environment reader
requires a fresh audit. Earlier stopped probes must rerun their entire corpus
and the unchanged combined-cost gate before any actual-game promotion.
See [the renderer environment audit](../notes/2026-10-13-m16-rhi-fpscr-contract.md).

A separate private GLES2 renderer-only certificate experiment may discard final
cumulative exception status bits0–4/7 and renderer-thread errno, in addition to
NZCV, at the combined certificate/original-fallback boundary. This exception
does not change the default contract above. It is grounded in the bounded
caller, downstream driver and thread-local errno audit216, not ABI wording alone.
Preserve every other FPSCR bit, guest semantics, result/first reason, fallback,
vertex/output bytes and all ownership, lifetime and memory limits. Bypass
speculation before arithmetic if exception-enable or unsupported vector controls
are present; never mask traps, install production state or synthesize effects.
The certificate must establish acceptance of every actual grouped proof,
including RCC's nonmonotonic zero/headroom case. Keep guest constructors, other
backends and worker transport unchanged. A successful host/preboot probe cannot
qualify production rendering: require prewarmed-path integration, original cold
handling, subsequent output checks and actual JSRF CPU/GPU evidence before adoption.
See [the private certificate boundary and tests](../notes/2026-10-14-m16-renderer-certificate-trial.md).

A second structural investigation may make owned frame geometry directly GPU
visible and remove its driver upload copy. Verify the exact vitaGL mapped-input
API, memory/cache requirements and real GPU fence retirement before implementing
it. Retain frame ownership until consumption is finished, and preserve bounded
memory, target/state ordering and fallback. Borrowed guest bytes and a producer
reallocation while the GPU reads are forbidden. Existing mapped fallback trials
do not establish this different ownership path's safety or performance.

A separate private renderer candidate writes complete nonpoint native fallback
packets into a bounded mapped destination, preserving the 116-byte VertexOut
layout. Preflight before allocation; obtain fresh driver storage before mapping.
Represent external output explicitly, never as a FrameList arena range. Keep
the existing index path, scratch budget/rotation/retirement, numerical operations,
worker partition and FP/errno behavior. Join workers before unmapping, submitting,
reallocating or unwinding. Points and other fallback routes keep their current
path. Qualify map/unmap/allocation failures and previous-submission retention,
then combined fallback/upload cost on the actual destination pool and actual
JSRF CPU/GPU traces. No extra driver speedhack or buffer lifetime shortcut is
authorized by this experiment.

### M16-D6: shared NV2A representation and native execution

The decoded `xshader::Program` is the vertex semantic representation shared
by the reference, CPU batch path, portable C++ kernel emitter and GPU shader
emitters. Combiners keep their existing structural representation. RHI owns
draw snapshots and platform resource/state translation; CPU execution is
fallback, not a requirement to preserve the Xbox fixed-function pipeline.
Transforms, vertex lighting, texture coordinates and combiners should execute
in GPU shaders when the backend has qualified the complete draw. Texture
formats, sampling, depth/stencil/blend/cull and target lifetimes remain RHI
responsibilities. Compilation alone is not full NV2A coverage or admission.

Ahead-of-time CPU kernels are ordinary C++17 compiled for each target ISA.
Generate them privately from the user's XBE, never commit their microcode or
generated game functions. Scan candidates through the existing decoder;
bind only after full header/microcode equality at shader creation. Unknown
or unsupported programs keep the existing batch path. No runtime machine-code
generation or platform-specific executable-memory requirement is introduced.

Emit explicit float32 operations with no contraction, fast math or estimates.
Preserve old-value dual issue, r12/oPos, masks, fog-x writes, entry defaults,
relative bounds, ordered dot terms and shared arithmetic/clamp helpers.
Declarations, constant updates, workers and window-to-clip conversion retain
their current contracts. The optional `JSRF_NATIVE_VERTEX_SOURCE` build input
is initially an experiment; adoption still requires matched device timings,
fresh phase-specific Razor evidence and full hash/image/audio checks.

Complete native GPU execution is staged by capability and verified coverage:
GLES2/Vita qualification using the existing emitter and owned payload, a
direct GXM RHI target for Vita, and SDL GPU shader lowering with equivalent
tests. Each backend must qualify compiler
precision, intermediate domains, input/uniform budgets and program ownership.
Unsupported opcode/state coverage is explicit; it is never hidden behind a
successful compile or silently approximated. CPU bit parity and GPU image
tolerance remain distinct contracts.

### M16-D8: Native GXM ownership and memory traffic

Implement the Vita renderer behind RHI, leaving libraries independent of
the host/kernel. Use stable, layout-relative shader-patcher attributes and
bind draw stream bases with `sceGxmSetVertexStream`. Measure upload bytes,
successful allocation pools, CPU-copy time and synchronization separately;
frame-arena size and unresolved kernel samples are not bandwidth measurements.
Frequently rewritten geometry belongs in bounded CPU-uncached main-memory
storage; repeated GPU-read textures/surfaces favour CDRAM. Actual Console Size
budgets determine allocation sizes; do not assume an extra multi-frame copy
of the entire arena fits. Avoid per-draw allocate/copy and global finish.

Buffer ownership progresses from CPU-writeable to submitted to completed.
Vertex notifications from scene end or mid-scene flush gate vertex/index reuse, fragment notifications gate
fragment resources, and framebuffer sync objects gate presentation. Preserve
owned queued/dropped frame semantics; returning from `execute` alone is not
GPU completion. No cached-heap pointer may be recycled while submitted work
still reads it. A borrowed vitaGL pointer is only a bounded diagnostic option
until its ownership and retirement contracts pass actual-device tests.

For passes larger than a mapped geometry slot, flush completed vertex work
within the same scene using `sceGxmMidSceneFlush` and its vertex notification.
Preserve reserved default uniform buffers with
`SCE_GXM_MIDSCENE_PRESERVE_DEFAULT_UNIFORM_BUFFERS`, or explicitly renew them;
never infer uniform lifetime from sticky program state. Reject a draw that
cannot fit the bounded slot before submitting any part of its frame. The
synthetic GXM RHI check exercises 6.27 MB through a 768 KiB pool in one pass;
real shader/uniform, target/depth and frame-budget qualification remains
required. The bring-up context's measured 5-6 MiB user-RAM and 22 MiB CDRAM
footprint excludes the game, so it is not an admitted native-host budget.

Texture capacity is an explicit immutable backend budget shared by the CPU
revision planner and its single mapped writable CDRAM block. Keep the diagnostic
default 4 MiB / 128 images. Qualification candidates may request aligned positive
capacities up to 32 MiB / 512 images; reject invalid budgets before GXM setup.
The measured approximately 19 MiB / 230-image prefix motivates a 24 MiB /
256-image candidate, not a production default. Validate planner/backing bounds,
pixels above the old 4 MiB extent, image-count pressure, atomic rejection and
drained restoration on Console Size hardware. This does not qualify the complete
native-host memory budget or live-bank pixels; those remain adoption gates.

Use offline GXP compilation and reflection where the installed compiler is
available, with strict vertex arithmetic and source/debug metadata for Razor.
Generated game shaders remain user-derived build/cache artifacts. Qualify
compiler identity, binary metadata, stage linkage and reference pixels before
admission. Cache registered/patched programs by complete source/profile/layout
and fragment blend/output configuration, balance references, and release only
after completion and unbinding. Reuse the portable NV2A semantics; retain
explicit CPU fallback for unsupported operations or rejected resources.

The native diagnostic bank view is immutable static build data. Own exactly
the XVS header-sized microcode in each queued program, including words after
END, and match every word. IR-only snapshots select CPU fallback. Cache
ownership identity weakly so deleted shader addresses cannot reuse a prior
match or retain large source allocations. Compile canonical referenced
inputs once per microcode; typed compact attributes feed declared inputs,
and a read-only main-memory zero-stride float4 stream supplies undeclared
zeros (SDK guide 4.4). Preserve the 32-byte geometry overfetch guard.

Bound this diagnostic native cache to 32 retained vertex/fragment pairs,
including layout, input/zero mapping, fragment family and blend identity.
Use fixed CPU preflight registries, reflect bindings, link against the exact
vertex GXP for TEXCOORD remapping, reserve owned default uniforms per draw
after any mid-scene flush, and release after context draining/unbinding.
Missing entries, numeric rejections and exhausted keys use counted bounded
CPU fallback; driver failures drain instead of retrying partial handles.
The SDK's default 1e-5 W clamp must be disabled when the NV2A tail clamps W.
(Amended 2026-10-18: wrong, and reversed. The tail keeps w's sign, and the GPU
divides by w before its back-face and off-screen culls, so with the clamp off a
vertex behind the camera lands mirrored and near-camera triangles are culled.
The clamp stays on at its 1e-5 default; spec M17-D4 and the M17 spikes note,
"The W clamp and the vanishing ground", have the evidence.)
Native Cg conversion uses clip Z `2*depth-W` for the diagnostic GXM viewport's
0.5/0.5 depth transform. CPU fallback retains ordinary RHI clip depth; its
fixed GXM vertex entry applies that conversion once. SDK program size excludes
four-byte file padding; validate the reflected size rounded to four bytes.
See [actual native RHI submission qualification](../notes/2026-10-10-m16-gxm-vertices.md).

Offline bank generation scans aligned XVS candidates in the user's XBE and
deduplicates complete words. Scan hits do not admit runtime draws. Before
embedding, verify full word/source/GXP/SDB digests, compiler identity and the
qualified strict profile, plus an identity of the current decoder/lowering/
native entry sources. Regenerate Cg from each exact word sequence with the
current host emitter and compare bytes; a re-signed stale source must fail.
Retain SDBs for Razor. Generated files remain private and uncommitted.
`JSRF_GXM_VERTEX_DIR` supplies the diagnostic factory's static default bank;
an explicit empty bank selects CPU reference, and an unset directory builds
an empty provider. Verify on every bank build. Reuse the host tool and compiled
pairs only when source/compiler/binary/symbol identities match. A cross build
executes a host emitter, never an ARM target binary. This packaging does not
enable game renderer selection or replace the remaining production gates.

GXM blend/mask state is patched into fragment programs, not a dynamic draw
command (SDK graphics guide 4.6). Prepare all missing variants before scene
submission. Normalize inactive factors and MIN/MAX's required ONE factors;
map RHI RGBA write bits to GXM's ARGB mask ordering. Preflight the complete
frame against a fixed program bound before changing cache contents. Reject
budget overflow without submitting an earlier draw, and permit later reuse
of live keys. A driver patch failure stops acceptance and drains on teardown.
Never evict a program still referenced by submitted fragment work. The
diagnostic cache's 32 programs per offline fragment family do not establish a full NV2A USSE budget; a
production composite key must include shader identity, profile and linkage.
Also preserve discard/depth side effects when no color channels are written:
GXM's ordinary zero color mask disables the fragment program.

Keep pass order and target dependencies exact. Reduce redundant scene breaks
and uniform/state work where equivalence is proved; never reorder transparent
or guest-visible draws merely to reduce hardware flushes. Measure parameter
buffer and ring pressure with Razor rather than guessing pool sizes. The
hardware investigation is recorded in the M16 GXM note.

Back-buffer depth/stencil and clear bring-up uses a persistent mapped DF32/S8
surface (the backend's D24S8 representation). Preserve its history across
scenes by forced load/store only when depth/stencil commands use it. Skip a
history load when the pass begins by clearing both planes before any draw;
an ordered later clear cannot justify discarding earlier history. A frame
without such work must leave stored history unchanged. Initial background is
depth one/stencil zero. Clear geometry belongs in the same scene, in exact RHI
command order, and independently writes color/depth/stencil without inheriting
prior draw masks, culling, tests or viewport. Store/load backing must also keep
partial renders correct. Fixed GXM entries convert RHI clip depth with
`2*z-w`; native NV2A entries already perform that conversion, while owned CPU
fallback supplies ordinary RHI depth to the fixed entry. Map all RHI depth and
stencil comparisons/operations, masks/reference and winding/culling. Native
window-space tails use the full target viewport; fixed entries use the draw
viewport and depth range. Reset front stencil/fragment enable and two-sided
state before the presentation pass because GXM state survives scene boundaries.
Device reference checks must prove clear order, masked stencil operations,
depth write disabling, winding, viewport and history across frames, together
with native/CPU vertex parity. This bring-up does not admit production targets
or establish the game-host memory budget.

Native sampled textures use bounded persistent mapped storage, rather than a
kernel block or upload for each draw. CPU uploads copy directly into the GPU
layout once; unchanged textures retain their storage. Fragment completion,
not vertex notifications, gates updates and destruction. If a texture is
updated after an earlier draw in the same frame, or while an earlier frame
still samples it, use a new image revision and retire the old one after its
last fragment use. Preflight resource commands in their RHI order against a
copied allocation state, so budget/format rejection submits no earlier draw
and does not corrupt a live image. A rejected frame leaves live metadata
unchanged and later supported frames can reuse it.

The sampled-texture checkpoint uses a fixed 4 MiB CDRAM texture pool and at most
128 resident image revisions. Sampled RGBA8 level zero starts the native
layout/sampler qualification; BC formats, mip chains, render targets and the
general texture modes and production combiner qualification remain required coverage. Linear image rows use the
eight-pixel implicit stride verified by the 3x2 device readbacks, and the
SDK's 16-byte texture base alignment. Allocate
the pool lazily, map it GPU-read-only, and keep texture bytes separate from
the frequently rewritten uncached-main geometry ring. Track upload/copy-on-
write bytes and fragment waits separately from geometry bytes and game FPS.

The native GXM bilinear filter exceeds the unchanged 2/255 reference bound
on both the asymmetric 3x2 and 2x2 tests. Keep point sampling as one
nondependent query; use a separate offline linear-filter shader that
interpolates four point samples in float. This is a measured compatibility
choice, not a hardware-filter performance claim. The initial level-zero path
required matching min/mag filters and rejected mixed filters, MIRROR on linear
storage, nonzero LOD bias and mips; the extension below qualifies these domains.
Level-zero sampled BC1/BC2
use native UBC1/UBC2 swizzled storage. SDK texture.h disallows compressed linear
storage; SDK sce_texture_core swizzle/gxt_util define power-of-two padding of
the 4x4 block grid, Y-first Morton ordering and rectangular remaining bits.
Reorder encoded blocks only when uploading a dirty revision, never expand
them into RGBA. Keep 16-byte image bases even for a singleton 8-byte BC1 block.
Use the arbitrary swizzled descriptor to preserve logical NPOT dimensions.

The BC device v1 reference exposes UBC2's ascending-endpoint three-color
palette (128 rather than BC2's required 85 red for selector two). Normalize
BC2 color endpoints to descending order and exchange selectors 0/1 and 2/3
losslessly; equal endpoints use selector zero for every texel. Explicit alpha
stays unchanged. BC1 retains its three-color/transparent rule. Validate these
rules against independent reference pixels, including equal BC2 endpoints,
before adoption; never relax the existing 2/255 bound. Source blocks stay owned,
and image copies/lifetimes still follow accepted fragment epochs.
Normal/Razor actual-RHI qualification passes 69 compressed references per
geometry pool and 55 native/CPU parity cases with zero pixel error; evidence
and the remaining gates are recorded in the
[compressed-texture note](../notes/2026-10-10-m16-gxm-compressed.md).
Mip ownership preparation derives contiguous level offsets from padded base
extents (SDK `sce_texture_core/common/gxt_util.cpp`), preserving a minimum 4x4
UBC block and an eight-pixel RGBA linear pitch. Uploads write only their logical
whole level. A queued partial-mip revision copies the unchanged prefix/suffix
from its pinned predecessor and initializes only the replaced level; completed
revisions update in place. Report preserved native mip bytes separately from
source uploads and zero initialization so CDRAM copy cost remains visible.
Ownership preparation alone did not admit mip sampling. The completed sampler
extension shares one authored Cg helper across fixed, generic and specialized
fragments and includes its digest in both offline banks. Preserve independent
min/mag filters, point/linear mip selection, finite floating LOD bias, disabled
mips and wrap/clamp/mirror. Fold each mirror point tap in the shader because
SDK texture.h restricts native MIRROR on linear/arbitrary storage. Retain the
nondependent native point-query fast path without mirror, bias or mip
interpolation. Other configurations query native point samples at explicit
levels and interpolate bilinear/trilinear results in float.

Derive LOD from unfurled projected UV derivatives and logical base dimensions;
clamp to the admitted mip chain. Follow OpenGL 2.0 sections 3.8.8/3.8.9 for the
RHI filter contract: magnification ends at lambda 0.5 for linear mag / point
min with mips, otherwise at zero; nearest mip half ties select the lower level.
Compare squared footprints at discrete boundaries rather than trusting log2
rounding. Native mip interpolation is disabled, native bias is neutral, and
the shader applies the current floating bias without integer quantization.
Do not treat analytic boundary fixtures with inexact native interpolation as
proof of a filter defect: exact-tie tests use binary-exact footprints and M5's
zero-w projection fallback; unit-w/NPOT tests still straddle the boundary.

Normal/Razor actual-RHI runs qualify 639 independent fixed/generic/material
sampler references per geometry pool, including nonconstant NPOT mip levels,
mixed min/mag, bias, mirror borders and queued partial updates. Native/CPU
probes match 109 cases exactly. This removes the diagnostic sampled-mip gate,
not the production renderer gate. See [sampler qualification](../notes/2026-10-11-m16-gxm-samplers.md)
and [mip ownership](../notes/2026-10-10-m16-gxm-mip-ownership.md).
Keep four independent 32-program families (color, point, linear, full
combiner), bounded to 128 fixed patched programs in total. The 32 native
vertex/fragment pair budget remains separate. Full NV2A and shader/resource budgets remain
unqualified. On texture-pool pressure, wait for the latest fragment epoch
once and replan; a frame whose live images still exceed the bound rejects
atomically. Waiting cannot retire images needed by earlier draws in that
same frame.

The full fragment checkpoint implements M5's general/final combiner arithmetic,
FOGCOLOR register contract, four stage modes and two fixed stages in offline Cg.
It accepts the seven-float4 owned CPU fallback layout or a native NV2A entry
linked against the exact vertex GXP. Uniform packing shares the pure float
combiner-input helper with GLES2; there is no GL call or runtime compiler.
The offline full `combiner.frag` alone uses O2 with `-nofastmath`,
`-bestprecision`, `-nofastint` and warnings as errors. Other fixed-bank
programs and direct material/vertex banks retain their qualified O1 profiles.
The fixed-bank verifier rejects stale O1 full fragments, higher optimization
levels and missing precision guards. This changes compiler optimization only;
sampling and combiner arithmetic, cache limits and uniform layout remain fixed.
Device pixel, sampler, combiner and memory qualification must precede adoption;
the local alternating completion benchmark is not a game FPS measurement.
Keep disabled samplers bound to one immutable 4 KiB uncached-main white block,
as the compiler may hoist nondependent queries. Persistent image revisions and
fragment retirement cover all four descriptors, with no per-draw image upload.

Target integration keeps the same bounded resource plan and command-order
validation. Allocate sampled RGBA8 and target RGBA8/D24S8 images within the
existing 4 MiB image budget. Color target storage doubles as its sampling
storage, with no CPU target readback/re-upload. Its pool must be GPU writable
before target rendering is admitted. Keep 16-byte image bases (SDK defs.h),
eight-pixel implicit RGBA8 row pitch, and DF32/S8 depth target backing with
32-sample row pitch and border-tile storage. Depth and stencil pointers each
remain 16-byte aligned. Logical target descriptions retain D24S8.

Every pass plan captures its color/depth image revisions and pins them through
the frame's fragment epoch, including empty and clear-only passes. Destruction
removes the public id in command order, but neither image storage nor native
target objects may retire before their final fragment use. Shared depth ids
retain independent history when color attachments change. Target creation
adds no CPU image initialization/upload; the scene's first-use attachment
clear supplies black/depth-one/stencil-zero as the existing M8 contract does.
Complete preflight must still reject feedback, target uploads, depth sampling,
mismatched attachments and budget exhaustion atomically. Do not expose target
frame admission until native surfaces/scenes, per-pass viewport/dimensions,
direct sampling and retirement are integrated and device-qualified.

Bound native color rendering objects to 32 alongside the image budget; depth
surface descriptors follow the bounded image records independently. Preflight
the object budget before patching programs or allocating new resources. Retire
only accepted destroyed ids after their fragment completion. Use one queued
scene per native target as the initial bounded firmware allocation (SDK
render_target.h); production queue-depth tuning requires profiling. Every RHI
pass opens/closes its own scene, retaining clear geometry inside that scene.
Scope depth work, history loads, viewport and native payload dimensions to the
bound pass. A color target without a depth attachment ignores depth/stencil
clears/tests/writes, as the RHI's optional attachment contract requires.

The draw viewport is an affine transform independent of attachment dimensions
(installed SDK `gxm/context.h`, `sceGxmSetViewport`/`sceGxmBeginScene`; Graphics
Internals guide, viewport and region clipping). Preserve the transform when it
extends beyond the target; the scene's valid region and color surface clip the
result. Retain the finite, positive, 4096-coordinate admission envelope and
native payload target-dimension checks. Never resize an inherited viewport to
fit a smaller target.

This target route is integrated in the diagnostic RHI and qualified by 46
normal/Razor target frames per pool, with zero incremental CPU image traffic.
Owned native/CPU parity covers 49 cases including 17×13 targets. These results
do not close other formats/mips, resource-only frames, production budgets or
real-game gates; see the [target qualification](../notes/2026-10-10-m16-gxm-targets.md)
and [viewport clipping regression](../notes/2026-10-11-m16-gxm-viewport.md).

The vertex USSE reservation is 128 KiB of ordinary uncached main memory. The
actual live-bank replay exhausts the former 64 KiB on its eighth native program
with `0x805B0023` (`OUT_OF_VERTEX_USSE_MEMORY`), after 62,984 allocated bytes.
Eleven admitted live programs require 105,632 bytes with shared registrations.
Qualify the increased reservation with normal/Razor pixel and host-headroom
checks; do not infer later-route capacity from that prefix or loosen the
eight-MiB ordinary-main reserve. See the M16 live-bank qualification note.

The old 64 KiB fragment USSE pool fails linking the second generic combiner.
Use a bounded 3 MiB uncached-contiguous-main fragment USSE reservation for this diagnostic
checkpoint: 32 fixed full variants plus at most 32 native full pairs, along with
the smaller fixed families and patcher tails. Report actual host/buffer/vertex/
fragment allocations through the SDK shader-patcher accounting functions.
The 32-native/32-fixed device pressure check uses 1,197,368 fragment USSE bytes;
this is evidence for that synthetic workload, not a production memory budget.

The fragment patcher reservation uses `USER_MAIN_PHYCONT_NC_RW`, along with
the existing 2 MiB vertex ring and back-buffer DF32/S8 depth backing. Other
rings and vertex USSE remain ordinary uncached main memory. The SDK's
`gxm/memory.h` requires a 4-KiB-aligned USSE address/size; `kernel/sysmem/memblock.h`
defines the CPU-uncached physical-contiguous LPDDR2 area. Keep the same 3 MiB
capacity, mapping, completion-before-unmap lifetime and program limits. Device
checks must verify the exact contiguous-pool charge and drained restoration.
GXM's 4-KiB mapping alignment is insufficient for the kernel contiguous-block
size: Console Size checks reject 4/64/256 KiB and 1.5 MiB, but accept 1/2/3 MiB.
Round contiguous allocations to MiB blocks with checked arithmetic. The
1,536,000-byte depth layout therefore has a 2 MiB mapped block; keep its plane
offsets, format and history. Total reserved contiguous main memory is 7 MiB.
This changes pool placement and required allocation padding, without staging
copies or ring-capacity reductions. The generated-only size candidate must
still pass full-host hash/performance and live-bank checks before adoption.
Do not infer total-main headroom from successful allocation: the signed SDK
`size_user` counter can be negative in the constrained startup model. This
relocation does not admit the complete native host or relax its 8 MiB reserve.

156 independent CPU-reference cases pass per pool on the normal and Razor
builds within 2/255. Generic full-screen costs are nevertheless unacceptable
(about 1.42 s for one stage and 5.33 s for eight, uncaptured submit/retire/readback).
Do not promote the generic path to game rendering. Direct material-specific
code and matched production Razor/image/hash/audio/FPS windows remain necessary.
Evidence and the unchanged unsupported state/target/format limits are in
`docs/superpowers/notes/2026-10-10-m16-gxm-combiners.md`.

Line lists submit as indexed GXM lines. GXM has no line-strip primitive
(SDK context.h / SceGxmPrimitiveType), so expand each strip to adjacent U16
pairs in the existing bounded geometry slot. Preserve the source index order,
nonzero `first`, repeated vertices and degenerate segments; reserve and count
the expanded traffic before submission. Use no per-draw heap allocation and
retain the existing per-slot vertex-completion fence. RHI indices are U16;
generated indices must still fit U16 exactly. Device checks must exercise both
geometry pools, fixed/texture/full fragments, indexed/non-indexed offsets,
raster state and a strip large enough to trigger mid-scene geometry flushing.
Point admission stays closed until the owned CPU fallback preserves oPts,
matching the native NV2A PSIZE output (SDK context.h requires PSIZE for points).
Preserve raw oPts.x through opt-in scalar and batched interpreter exports,
including its zero entry value, partial masks and the dual-issue output mux
(M3b facts section 3/4). Keep ordinary `VertexOut` at 116 bytes. The owned CPU
fallback retains a reusable point-size buffer only for point draws, indexed by
source vertex rather than draw index. Execute each point vertex once with the
batched interpreter; the current AOT kernel ABI cannot export oPts, so use it
only for other primitives until that ABI has an auxiliary-output equivalent.
Reset point output on reuse and rejection. Do not turn raw exceptional or
negative point sizes into a silently accepted constant size. GXM packing and
fixed PSIZE entries require normal/Razor device qualification before point
admission opens. Both builds now pass the point gate described in
`../notes/2026-10-11-m16-gxm-points.md`; production and other-platform gates
remain independent.

GXM fixed point entries add a single raw float PSIZE input after their existing
32/48/112-byte attributes, producing 36/52/116-byte point vertices. Name this
optional RHI attribute PointSize; preserve every existing attribute value and
offset. Fixed points without that attribute have size one, matching the existing
RHI fixed point contract. Expand those vertices directly in the leased geometry
slot, without a temporary per-draw vertex vector. Native NV2A points retain their
compact input bytes and native PSIZE export. CPU fallback points carry the owned
oPts.x buffer through the point layout. Account every expanded byte before
shader/resource creation, and reject nonfinite or negative explicit fixed sizes
atomically. Point, line and triangle polygon modes must be cached independently
and cleared after an ordered clear. Retain all existing memory/program limits.
Finite binding bounds alone cannot admit points: propagate the existing grouped
input/constant ranges through the program and require the final masked oPts.x
range to be nonnegative. Honor the output mux, overwritten outputs and END;
never run the shader per vertex on the CPU merely to admit native points.

Resource-only frames must accept empty submission, owned texture creation,
updates, destruction and absorbed dropped-frame resources without a render
pass. Preserve back-buffer and scan-out pixels, create no RHI scene or leased
geometry, and reject a malformed resource batch without partial mutation.
The display's separate texture pass must restore triangle polygon mode after
point/line draws, including when the following frame has no render pass.
Qualify both memory pools on normal/Razor device builds and keep the existing
image/program limits. Presentation is still GPU work; do not call these frames
zero GPU cost or infer a bandwidth/FPS gain from readback checks.

### M16-D9: the translation reaches guest memory directly in native builds

Every translated function declares `const Memory mem;` after its register
prologue and reaches guest memory only through it (`mem.load32(a)`,
`mem.store32(a, v)`; `game/include/game/recomp/cpu.h`). The generated header
makes `Memory` one of two classes:

- `TrackedMemory` on the hybrid host and in the tests: each access is the
  existing free function, which reads the guest base and `g_write_hook` at
  that moment, so A/B's write log (M13-D11) sees every write;
- `DirectMemory` in a native build (`JSRF_RECOMP_DIRECT_MEMORY`, set on
  `game_recomp` unless it is the hybrid's or `JSRF_RECOMP_TRACK_WRITES` is
  on): the base is read once into a local and each access is one load or
  store, always inlined. A native build never installs a write hook; a
  qualification build that does sets `JSRF_RECOMP_TRACK_WRITES`.

The bytes read and written are unchanged (unaligned little-endian memcpy).
Before this, a store through the global base could alias the base and the hook,
so GCC reloaded both after every guest store and kept the hook-checking
`store32` out of line: 152,853 calls in the Vita build and 9-10% of its CPU
samples (2026-10-12-m16-outlined-stores.md). The free functions keep one
definition in every build (no ODR difference); the fixtures build twice
(`jsrf_tests` tracked, `jsrf_recomp_direct_tests` direct) with the same cases.

A translated function's parameter is `Cpu& JSRF_RC_RESTRICT c` (`__restrict__`
on GCC and Clang). Guest code never holds a Cpu's address: it is host memory
outside guest memory. So a guest store cannot change `c`, and GCC may keep
`c.esp`, `c.xmm` and the x87 fields in registers between calls; callees still
receive and change `c`. The runtime helpers the translation calls without `c`
(`stop`, `atomic_begin`/`atomic_end`, `read_timestamp`, `div32`) touch no Cpu.

Every backward jump passes `JSRF_RC_LOOP_BARRIER()` before its `goto`: a
compiler-only signal fence (no instruction is emitted), 4,888 of them in the
game's translation. With the base in a local and `c` restrict, a loop whose
body makes no call gave GCC no reason to read the polled dword again: CRI's
idle-counter thread 0x0013B180, which spins on a guest flag another thread
sets, compiled to `b .` on the Vita. The barrier restores one read per
iteration and costs nothing else. The fixture `spin_on_flag` (0x00012C00,
`tests/recomp/fixtures.py`) is a call-free spin on a guest flag and fails
without the barrier. Private build scripts called this decision (DirectMemory,
restrict and the barrier) "M16-D16"; it is M16-D9, and M16-D16 below is
another decision.

Correctness: the committed fixtures pass through both classes on GCC, Clang
and the FMA profile, and compile for ARMv7. `integration_native` passes with
a `DirectMemory` jsrf-native against the hybrid's `--recompiled all`
(3,500 frames, both pairings), and Linux GCC and Clang jsrf-native with
`DirectMemory` and restrict match the same hash log on every frame.

Measured on the devkit (matched first runs, warm fast-route213 window,
instrumented game-thread scheduled time per frame; full-speed facts note,
"Measured changes"): the control 48.895 ms, `DirectMemory` 45.230 ms (-7.5%),
`DirectMemory` with restrict 44.836 ms and 45.520 ms in a repeat (-8.3% and
-6.9%). The frame rate stayed at about 17.4 fps at the device's default
clocks, because the GPU paced the frame then (M16-D10). Building the
translation at -O2 instead of -Os measured 47.269 ms (+5.4%) and was rejected
(M16-D13).

The translation's indirect calls find their dispatch entry through a page
index (`game/src/recomp/runtime.cpp`): the table's span is cut into 256-byte
pages, each recording its first entry, so a lookup is one index load and a
scan of at most 21 entries, in place of a binary search over all 8,942. The
index is 27,840 bytes on the game's table. `tools/dispatch_bench` measures it
over the real table: 3.8-4.0x faster lookups on the desktop. On the devkit
the game thread fell 3.8% and 6.1% in two matched pairs, and `call_indirect`
went from 2.52% to 1.10% of the CPU samples.

### M16-D10: production clocks

jsrf-native on the Vita sets ARM 444, bus 222, GPU 222 and GPU crossbar 166 MHz
(`host_native/vita/budget.cpp raise_clocks`), the configuration the mh3-wii
Vita port ships. The default GPU clock is 111 MHz. The GPU bounds the frame:
the GPU295 PMON trace shows ~49 ms vertex and ~55 ms fragment work per frame
on the main 640x480 scene, overlapped across frames, with the fragment pipe
~97% busy, and `vglSwapBuffers` waits 37-41 ms per frame for it.

The clocks are set after the renderer is created (`host_native/boot.cpp`,
before the `after renderer` memory and clock log line), because the GPU clock
reads 0 until vitaGL has powered the GPU. Set before the renderer, every
setter returned success and changed nothing (devkit, 2026-10-16). Each setter
is still checked, and the GPU clock is read back: if it is below 222 MHz, the
host tries the power configuration modes C (0x00010880) and then B
(0x00000800), stopping once the GPU reads 222. The SDK headers available here
carry no values for these modes; both are the community's values, so each
attempt and its readback are logged (`Vita clocks: configuration mode ...`),
and an invalid value only returns an error. Mode B turns WLAN off.

`--stock-clocks` keeps the device's clocks so that a run can be compared with
measurements made before this decision. The "no clock relaxation" rule of
Verification and exit still holds: every measurement records the clocks it
ran at (the `Vita clocks` log lines), and comparisons are made only between
runs at the same clocks.

Measured on the devkit (warm fast-route213 window): the warmed frame rate went
from 17.45 to 29.49 fps (+69%), the game thread's time per frame fell 20.7%,
and the render thread's wall time per frame from 78.5 to 20.9 ms.

### M16-D11: Swap waits for the flip two frames back (normal mode)

What the original waits for (Ghidra, read-only). `D3DDevice_Swap` (0x00198F10)
turns flags 0 into 5 (COPY | FINISH). On the game's path (device word +0x8 bit
0x4000 clear, flag 4 set) it:

1. pushes a fence (`D3D_SetFence(2)`, 0x00191390);
2. reads `fences[(swaps - 1) & 1]`, where `fences` is the two-dword ring at
   device +0x2068 and `swaps` the counter at device +0x2ABC (the value Swap
   returns), and, when that entry is non-zero, calls
   `D3D_BlockOnTime(entry, 0)` (0x00191440): it returns once the GPU's
   completed time (`**(device + 0x34)`) has passed the entry, by spinning or
   by `KeWaitForSingleObject` on the GPU event at device +0x2440;
3. increments `swaps`;
4. pushes the flip (0x00198DC0: the buffer rotation and NV097 methods
   0x12C FLIP_INCREMENT_WRITE and 0x130 FLIP_STALL, which holds the GPU until
   the flip happens at a vblank);
5. stores a new fence, `D3D_SetFence(0)`, into `fences[swaps & 1]`
   (0x00198ED0).

Swap n (`swaps` = n before step 3) reads the entry Swap n-2 wrote in step 5,
so it waits only until the GPU has passed flip n-2, and the first two Swaps
wait for nothing. Every flip stalls the GPU until a vblank, so flips happen
at distinct vblanks, and a game whose frame takes longer than a field runs at
its own frame time, not at the next whole number of fields.

Before this decision the replacement waited for the next field after every
Swap. That rounded a 50 ms frame up to 66.7 ms (four fields) and, on the
Vita, cost the game thread 10-11.8 ms of pacing wait per frame
(survey 417, item 3).

Decision. In normal mode, `Swap` with `PresentationInterval` ONE models the
fence ring on the field clock with an infinitely fast GPU
(`xd3d8::detail::FlipQueue`, `libs/xd3d8/src/vblank.h`). Swap n's flip happens
at the first field start after both its call and flip n-1, and Swap n waits
only while flip n-2 is still in the future. When that flip is already past,
Swap makes no kernel call at all. Rendering backpressure stays in the frame
queue, as before. Only the thread that calls Swap touches the ring; device
creation resets it with the field clock.

Deterministic mode (a kernel with a virtual clock, decided once when the
vblank source starts) keeps the old wait for the next field, call for call.
The virtual clock therefore moves exactly as before, and hash logs, golden
frames and the paced title criterion are unchanged. `PresentationInterval`
IMMEDIATE still never waits, and `BlockUntilVerticalBlank` still waits for
the next field. This amends the architecture spec's Present and timing
amendment and M3a §4.6 (Waiting).

Measured on the devkit's production build at the M16-D10 clocks: warmed
gameplay went from 29.97 fps, the old wait's cap of two fields a frame, to
34.23 fps; the intro and menus from 44.8 to 59.92 fps, which is full speed.

### M16-D12: logic catch-up is not logic-neutral; the draw-tick hook (measurement, and production catch-up)

JSRF runs one fixed 60 Hz logic tick per main-loop turn (0x00013A80; the
full-speed facts note), so a Vita that shows a frame every two fields plays
at half speed. Logic catch-up would run some ticks without their draw and
Present, through the game's own flag game+0x74 (cleared at 0x00013B1C before
every update; with it set 0x00013930 skips the scene draw 0x000131F0 at
0x00013A24 and 0x00013A80 skips Present at 0x00013F1C), to keep 60 ticks a
second at a lower shown rate.

Measured on the hybrid host (deterministic, `new_game.txt`, 120 virtual
seconds; the facts note's "Logic catch-up" section has the evidence), the draw
writes state that later updates read, so skipping it changes the game:

- RNG2 (0x00251F28, the seeded generator of `game/src/random/`, read by the
  BGM variant choice 0x00117350, the particle spawner 0x00062520 and other
  gameplay code) is stepped in the draw by 0x0003E3C0, the draw slot of the
  phased drawing object (vtable 0x001CA490): every third call per object,
  `MOV ECX,0x251F28; CALL 0x66950` at 0x0003E3DE. It is the only RNG2 step in
  the draw (203 steps in the route, all other 13 call sites in the update).
- The particle emitters (vtable 0x001CB000) spawn only when drawn since their
  last update: the draw method 0x00064E30 (slot +0x4C) increments +0x15C after
  the device wrapper's sphere-in-view test (wrapper slot +0x9C, 0x00153C50, CPU
  code) and the range test 0x0005FE80; the update 0x00062F50 (slot +0x44)
  returns without spawning while +0x15C is 0 (0x00062FE3) and clears it at
  0x00063746. Undrawn ticks therefore spawn fewer particles, which changes
  RNG2 again and the heap (0x88 bytes and a trail array per particle).

So the same input gives different particles and a different RNG2 sequence
from the title's attract demo on; the tick structure (loading lengths, menu
timing) and the global generator 0x0022E58C stayed equal over 7,459 ticks.
Logic catch-up was therefore held for the user's ruling. A logic-preserving alternative runs the game's draw
code on undrawn ticks and discards only the Direct3D work; it saves the draw
entries (16.6 of about 49 ms instrumented per Vita frame in the repeat398
partition), not the 18.1 ms of object callbacks around them.

**Ruling of 2026-10-17: the user approved production catch-up** ("I approve
catchup ticks"), reversing the hold above. It is implemented as follows; the
measurements above stay the record of what it costs the game's state.

- Option `--catch-up <n>` (both hosts): the most game ticks per shown frame,
  a whole number from 1 to 4; 1 is off. The default is 3 on the PS Vita build
  of `jsrf-native` and 1 (off) on every desktop host. The default is resolved
  after the command line is parsed (`parse_vita_cli` does not prepend it to its
  defaults), so `jsrf.cfg` and the command line may still give `--catch-up`
  once, and `--deterministic` can drop it.
- Deterministic and lockstep runs never use it: `--catch-up` above 1 together
  with `--deterministic` is a bad command line (exit code 2), a deterministic
  run's Vita default resolves to 1, and `draw_tick_config` ignores it there, so
  hash logs, the integration tests and the devkit's deterministic probe runs are
  unchanged (AGENTS lockstep rules: deterministic mode stays a function of the
  input). Catch-up changes the game per shown frame on purpose (the RNG2 and
  particle effects above), and only normal mode may.
- The policy is `host_common/pacing/catch_up.{h,cpp}`, a pure class with an
  injected clock, called by the draw-tick hook at every pacing-mode-0 tick with
  `xplat_monotonic_ns()`. Constants:
  - period 1e9 / 59.94 ns (16,683,350 ns), one NTSC field: the tick is
    designed for 60 Hz and the vblank source runs 59.94 Hz, so this is the
    rate the game has at full speed on the hardware it was made for;
  - re-anchor (anchor = now, ticks = 0, unpresented run = 0) on the first call
    and when more than 250 ms passed since the previous call: loading screens
    run in pacing modes 1 and 2 without the hook, and a gap that long is a stall,
    not a slow tick (a tick takes 17 to 60 ms on the Vita), so no debt is carried
    over it;
  - tick k is due at anchor + (k - 1) * period, and lag = now - that. A Present
    is skipped when lag >= one period, the game has not set game+0x74 itself
    (its flag is never cleared), and the run of unpresented ticks (the game's own
    included) is shorter than n - 1, which is what bounds the ticks per shown
    frame to n;
  - clamp: when lag > n * period the anchor moves forward by the excess, so after
    a hitch (under 250 ms) the game drops the excess instead of fast-forwarding;
    a clamped debt of n periods is paid back by a few skipped ticks, never a
    burst longer than n - 1;
  - floor: credit is kept to one period (lag below -period moves the anchor
    back). Ticks the game leaves unpresented itself run ahead of the rate, and
    unbounded credit would hold catch-up off for many slow frames after an
    event transition; shown frames wait on the vblank grid, so in steady state
    the lag moves only with the update's jitter and the floor never causes a
    skip;
  - a skipped tick sets game+0x74 only. Unlike `--skip-draw-every` it does not
    wait for a field, because the next update should run at once.
  Steady state: at 60 shown fps it never skips; when each shown frame costs
  26 ms (and an unpresented tick 5 ms) it runs 1.8 ticks per shown frame, and
  the game's ticks stay at 59.94 a second while the shown rate is at least 60 / n.
- Measurement: the pacing line gains `, game <T> ticks/s` (the hook's mode-0
  ticks per real second over the window) when the hook is installed; the prefix
  is unchanged. Device speed must be judged by ticks/s; per-presented-frame
  medians no longer line up with scene time when catch-up is on.
- The hook is installed by catch-up in normal mode on both hosts
  (`symbols/game_patches.csv` row `draw_tick`); a run with catch-up off installs
  nothing and stays byte-identical. Log line `catch-up: up to <n> game ticks per
  shown frame (spec M16-D12)`.

The developer measurement stays: `--tick-hash-log`, `--tick-dump` and
`--skip-draw-every` (deterministic, hybrid host) install the draw-tick hook,
a byte-checked game patch (M4b-D6) of the game's only RDTSC, 0x0015FA20,
whose only caller is 0x00013B33, right after the update in pacing mode 0,
and which discards the result. Runs without these options and without
catch-up do not install it and stay byte-identical
(`host_common/pacing/draw_tick.h`).

### M16-D13: the Vita compiles the translation for size; stale translations are refused

The Vita builds `game_recomp` with `-Os` (`game/CMakeLists.txt`, under
`JSRF_VITA`). The flag comes after the build type's `-O3`, and GCC takes the
last `-O`. The Cortex-A9's instruction cache and the Vita's code memory favour
the smaller code: the translation's text is about 9.8 MB at `-Os` against
about 12.5 MB at `-O2`, and the measured game thread ran 44.836 ms a frame at
`-Os` against 47.269 ms at `-O2` (full-speed facts note). Desktop builds and
the portable check keep their flags. `tests/cmake/vita_recomp_flags/`
configures the repository with the Vita toolchain and the committed fixture
translation and checks, from `build.ninja`, that every translation object has
`-Os` after `-O3` and that the GLES2 state cache is on (M16-D15). This amends
M13-D10, and M13's R3 (which anticipated `-Os` only for cold code).

A translation written by an older recompiler still compiles, but can lack
what the runtime now relies on: without M16-D9's loop barriers a call-free
spin on a guest flag never ends. So `tools/recomp/recomp.py` stamps
`#define JSRF_RECOMP_FORMAT <n>` (its `TRANSLATION_FORMAT`, now 1) into
`recomp_generated.h`, and a build from `JSRF_RECOMP_DIR` (WSL, the Vita)
checks it through `tools/recomp/format.cmake`. A missing or older stamp stops
the configure with "the translation predates the current recompiler; re-run
tools/recomp"; a newer one names the newer recompiler. The `recomp_format_guard`
ctest feeds the guard headers without a stamp and with other formats. Any
change to what the translator writes raises `TRANSLATION_FORMAT` in the same
change (AGENTS, "Recompiling game code").

### M16-D14: direct compressed uploads and the vitaGL archive

The production vitaGL archive is built with `TEXTURE_UPLOADS_SPEEDHACK=1`.
With it, `glCompressedTexImage2D` of a power-of-two BC1/BC2 level queues a GPU
transfer that reads the caller's bytes after the call returns, and `glFinish`
does not wait for it (ed51b21 `source/utils/gpu_utils.c`,
`gpu_alloc_compressed_texture`). Frame and arena bytes are reused as soon as
the backend returns, so the renderer owns the source bytes until the transfer
is done (`libs/rhi/src/gles2/vita_compressed_uploader.{h,cpp}`, portable):

- a barrier (GL error check, `glFinish`, error check, the completion's
  `wait`, error check) before the call, so no draw or earlier transfer still
  uses the texture when the driver reallocates its storage;
- the level copied into a 16-byte aligned, zero-padded source of at most
  1 MiB in GPU-readable memory, then `glCompressedTexImage2D` from it;
- a barrier without `glFinish` (the upload submitted no draw), then the
  source is freed.

When a step after the copy fails, the source stays allocated (quarantined)
until a later barrier succeeds, because the GPU may still read it. Textures
the transfer cannot take are refused when they are created: not Sampled, a
zero side or one over 4096, 0 or more than 13 levels, more levels than the
sides allow, or a last level under 4 pixels on a side (a transfer of zero
blocks). The old RGBA fallback for small tails is dropped (fold ruling R1):
its budget was 0 in production, so it could never run. The texture store
keeps the first failure as a sticky `upload_error_` (`texture <id> mip <n>:
<reason>`), and the backend's `execute()` fails with it. The completion is
Vita-only (`vita_upload_completion.{h,cpp}`): a one-pixel `vglReadPixels`
that waits for the driver's transfers, saving and restoring
`READ_FRAMEBUFFER_BINDING` (ed51b21 `framebuffers.c`). It replaces
`vita_compressed_tail.h` and its test project.

`scripts/build_vitagl.sh <out-dir> production|razor-cpu|razor-gpu` builds
the archive from vitaGL ed51b21 with the two committed patches
(`tools/vitagl/ed51b21-gpu_utils-const.patch`, six locals made `const void*`
for `-Werror`; `ed51b21-makefile-strict.patch`, warnings as errors and the
revision written without git), in a clean environment with deterministic
`ar`, and writes the sidecar `libvitaGL.a.jsrf` (revision, patch SHA-256s,
profile, flags, archive SHA-256). `production` is `NO_DEBUG=1
USE_SCRATCH_MEMORY=1 TEXTURE_UPLOADS_SPEEDHACK=1` and imports no Razor;
`razor-cpu` adds `HAVE_DEVKIT=1 HAVE_RAZOR=1 HAVE_CPU_TRACER=1` and
`razor-gpu` adds `HAVE_DEVKIT=1 HAVE_RAZOR=1`. The two Razor profiles
reproduce the devkit's archives 2cfcb43d and 7f118305 member for member.
vitaGL is LGPL driver source, not game data; the archive stays outside the
repository all the same.

The identity rule (`libs/rhi/cmake/vitagl_identity.cmake`, called from
`libs/rhi/CMakeLists.txt`) decides from the archive's SHA-256, its sidecar
and its imports:

- direct uploads (`JSRF_VITAGL_DIRECT_SOURCE_VERIFIED`) for an archive listed
  by SHA-256 (7f118305, 2cfcb43d) or whose sidecar describes it and records
  `TEXTURE_UPLOADS_SPEEDHACK=1`; otherwise the stock upload path;
- a verified shader cache (`JSRF_VITAGL_CACHE_VERIFIED`) for a listed archive
  or one whose sidecar names the pinned revision and exactly the committed
  patches (fold ruling R3: the serializer at that revision is byte-identical
  across the build flags, and each record's driver string holds the archive's
  SHA-256);
- a FATAL_ERROR when the archive imports Razor symbols and
  `JSRF_VITA_RAZOR` is OFF (it would not link), and a warning for an unknown
  archive with no sidecar.

`tests/cmake/vitagl_identity/` checks the rule on host-built stand-in
archives, and `tests/cmake/vita_upload_completion/` builds the completion
with the real uploader and texture store against a `vitaGL.h` shim.

### M16-D15: the shader cache's namespace; the state cache on the Vita

The Vita's program cache lives in `JSRF_VITA_SHADER_CACHE_DIR` (default
`ux0:data/jsrf/shaders`; `ux0:data/jsrf/<name>` only), and its records are
keyed by a driver string that holds the archive's SHA-256 and the compiler
identity (`program_cache.h`, `vita_program_cache_driver`). A nonempty
`JSRF_VITA_SHADER_CACHE_TAG` (words of letters, digits and `_.:=-`, at most
512 characters) is appended to that string, so builds that must not share
records (another driver build, a capture configuration) keep apart. With no
tag the string is exactly what every earlier build wrote. Do not share one
directory between driver identities: warm-up plan files are keyed by slot,
not by driver. Both values pass through `scripts/vita_build.sh`.
A record under the plain driver string (no tag) holds what that build's own
runtime compiler would write: O1 at `vita_compiler.h`'s settings. Records
prepared offline with programs the runtime would not produce (an O3 fragment
program from `tools/shaderseed/` with `--fragment-optimization 3`) live only
under a tag that says so, such as `offlineFragment=qualifiedO3-runtimeO1`
(offline fragments at O3, anything the device compiles itself at O1), and in
their own directory. Such a program is used only when it binds exactly as the
O1 program of the same Cg does (`seedlib.interface_differences`); its
arithmetic is not proven equal to O1's by that check. The device proved it for
the seed of 2026-10-17: deterministic probe runs of the O1 and the O3 seed drew
byte-identical frames (280 of 280, the logos to 100 virtual seconds of garage
gameplay), and the O3 seed is the production choice (warmed gameplay 34.96 fps
against 27.71, the intro 59.95; note
`2026-10-16-m16-offline-shader-seed.md`). A new O3 program enters a seed only
after the same probe comparison covers its draws.

`JSRF_GLES2_STATE_CACHE` defaults ON on the Vita (`libs/rhi/CMakeLists.txt`;
`vita_build.sh` passes ON when the variable is unset) and OFF elsewhere. The
M16 build measured at about 29.5 fps ran with it, as did the Actual152 route.
OFF restores every original GL call. This supersedes the OFF default in
Risks, "VitaGL state caches and read-only shader seeds".

A cold shader cache is expensive on the device. The first run of the Stage B
production build (below, M16-D16) on an empty cache compiled the generic
combiner interpreter pair for about 300 s at renderer start, and a gameplay
pair later stalled the render thread for 35 s, long enough to trip the game's
own fatal-error path (`JSRF_FATAL.ERR`, its I/O timeouts). A production
install ships or seeds its cache (`JSRF_VITA_SHADER_SEED_DIR`, or
`scripts/vita_shader_seed.ps1` with a seed from `tools/shaderseed/`) or makes
one warm-up run before play. With the seed staged, the production build hit
35 of 35 records on fast-route213 and created its renderer in about 11 s.

### M16-D16: native hot paths adopted in the repository

The production Vita build is the repository: the private build417 chain (the
repository plus about 18 hash-pinned CMake overlays) is folded into readable
source, and its pins, probes, counters and private markers are dropped (fold
rulings R1-R4). The four native entries of the
[native-hierarchy spec](2026-10-15-m16-native-hierarchy.md#adoption-in-the-repository-fold-of-the-build417-chain)
are installed by `host_native/boot.cpp` after the decompiled game rows, in
this order: model walker 0x0005E9B0, collision gather 0x000163D0, material
record 0x0005C840, attachment simulation 0x00015520. Each resolves its
entry through `dispatch_entries()`. A helper that is a translation (the
collision gather's six, the walker's 0x5D3B0, the material record's 0x476C0)
is resolved there too and called through its slot, read at each call. A helper
that is a decompiled game row (the walker's other seven, the material record's
and the attachment's nineteen) is bound at compile time with
`run_typed_game_row` or `run_unobserved_typed_game_row`, after a startup
`game_row_matches` check that the selected row is that function (the
native-hierarchy spec's "selected typed helpers"). Each requires the
translation's RET n, installs through `override_with_function`, checks its original's entry bytes
and logs one line (`native collision gather: 0x000163D0 with six retained
helpers`, `native attachment: 0x00015520 with nineteen selected typed
helpers`). Each is skipped when the game rows it calls are not selected, so
`--replacements none` keeps every translation. The collision gather installs
whatever the write hook, because its body tracks every write (ruling R2);
the attachment simulation requires a null hook. Both units keep the `-Os`
they were measured with (GCC and Clang).

The radix pass 0x00012A20 (the task manager's descending byte partition of
its sort list) is decompiled game code, not a native override:
`task::radix_pass_descending` (`game/src/task/radix_pass.cpp`), a THISCALL
row in `game/overrides/task.inc` with the footprint `radix_pass_sorted`
(the manager's sort fields at ECX+0x7FAC..+0x87B4, and each node's link
through `each_or_clusters`). The real rows go from 317 to 318.

Stage B, the plain repository production build (`build_vitagl.sh
production`, `JSRF_VITA_RAZOR=OFF`, default cache directory and tag), on the
devkit: all four native installs log, the clocks read 444/222/222/166, and
the boot reaches the native installs in about 3.9 s (the private build's
25.5 s preboot collision probe is gone). Its first run on an empty cache is
the cold-compile case of M16-D15.

## Verification and exit

- Synthetic CPU/GPU combiner scenes cover mappings, repeated destinations,
  constants changing without recompilation, mux/final fallback, texture
  modes and alpha boundaries. Generic/specialized/reference output stays
  within the existing 2/255 image limit on actual Vita. Desktop scenes are
  optional quick development checks under the user's Vita-priority ruling.
- Synthetic vertex programs cover reset, input formats, dual writes/masks,
  relative bounds, zero/NaN/infinity/denormal cases, viewport/depth conversion
  and target textures. Delayed rendering after source mutation and queue
  drops proves owned payloads. Actual driver compile/rejection/cache paths
  are tested before guest programs use them.
- CPU batch output remains bit-identical to `run`. Mixer checks include
  PCM8/16, ADPCM, stereo/mono, resampling, loop/end/start/stream boundaries,
  gain and voice ordering; cursor/history/publication are exact.
- Matching production before/after windows report FPS, allocations, compile
  costs, fallback counters and regressions. No threshold, watchdog, clock,
  resolution or numeric-contract relaxation hides a failure. Native hash
  parity uses a separate deterministic run.
- Opening gameplay holds the original frame-rate criterion on the device;
  other-level/retail/audio-observation limits remain explicit. Available
  full Windows/Linux/portable/Vita checks pass warning-free, then one
  strongest-model whole-branch review and fix round, PR and merge.

## Fixed-function GXM vertex integration

Register each immutable offline vertex GXP once for the retained fixed/native
pair cache. Its layouts, blends and fragment links use the same registration;
the SDK shader patcher can find/reuse final vertex programs for matching fetch
descriptors (`shader_patcher.h`, CreateVertexProgram). The registration table
shares the existing 32-source upper bound implied by at most 32 retained pairs.
Admission, numeric guards and pair limits do not change. Release every pair's
vertex/fragment reference before unregistering each source once, after context
drain. Failed whole-frame budget admission must allocate no source registration.
Qualify actual registration counts, typed fetch/pixels, pressure/recovery and
normal/Razor teardown; report source count separately from retained pair count.

PreTransformed draws retain the M3b R8 coordinate-selection contract: UV1
selects the second input for stages zero/one; other valid sources select UV0,
and stages two/three retain their own input. Fixed lighting/matrices stay
inactive. GXM selects fetch offsets using four static full variants per ordinary
and point entry, plus two compact texture variants per ordinary and point
entry. Missing compact UV1 supplies default xy from the existing immutable
zero-stride stream. The eight added patched vertex programs reuse existing
GXPs/fragment linkage and must fit the unchanged shader budgets. No vertex
rewrites, extra CDRAM textures or per-draw uniforms are added. Qualify distinct
coordinates, points, state transitions and teardown on normal/Razor hardware;
see the [pre-transformed note](../notes/2026-10-11-m16-gxm-pretransformed-vertices.md).

Execute `VertexMode::FixedFunction` on the GPU from the original compact typed
layout. Match M3b section 4.4 and M5-D5: row-vector world/view/projection,
unnormalized transformed normals, one directional light, packed BGRA colors,
UV0/UV1/camera-normal texgen and optional stage matrices, UV2/3 pass-through.
Match the existing approximate normal matrix contract; do not silently alter
it. D3D depth converts once; GXM's negative Y viewport already handles image
orientation. Default missing position/UV W is one, normal/specular are zero,
diffuse is opaque white and default point size is one.

One strict offline Cg entry branches on per-draw vertex keys. Upload matrices
as float4 rows to avoid host/Cg transpose ambiguity. Bind missing attributes
from a small immutable stride-zero main-memory stream, separate from native
NV2A's all-zero defaults; never expand fixed vertices per draw. Link fragments
against the exact vertex GXP. Fixed and NV2A pairs share the existing 32-pair
bound and geometry/USSE reservations. Preflight fixed-pair overflow atomically
and recover with existing keys; no CPU transform fallback hides failed native
integration. Normal/Razor device checks in both pools must independently prove
matrix order, color/default packing, lighting, texgen/stage transforms, full
combiner linkage, point/line/triangle transitions and source ownership before
real-game GXM adoption. Production census/budgets remain a separate gate.

## Remaining NV097 primitive conversions

M16 extends the M3b primitive subset to NV097's complete 1..10 topology set
(M3b facts §9). A line loop becomes an indexed line strip with its first
index appended, and fewer than two inputs draw nothing. Quad strips advance
by two inputs, ordering each quad `(i,i+1,i+3,i+2)` and using the existing
quad diagonal: `(a,b,c),(a,c,d)`. Ignore a trailing incomplete pair. Convex
polygons become triangle fans; fewer than three inputs draw nothing.
These assembly rules follow [OpenGL 1.3 §2.6.1](https://registry.khronos.org/OpenGL/specs/gl/glspec13.pdf).
Nonconvex polygon rasterization and arbitrary nonplanar interpolation are
not qualified by this conversion. This does not establish complete NV2A
raster-state coverage.

The new topologies require smooth shading; quad strips/polygons additionally
require solid front/back fill. Unsupported flat/wireframe/point fill receives
`warn_once` and `SkipReason::State` until RHI represents those semantics.
State slots/values are M3b facts §5/§7: SHADEMODE66=0x1D01,
FILLMODE120/BACKFILLMODE121=0x1B02. Existing topology behavior is unchanged.
Generate converted indices directly from 32-bit input positions, then map
each position through the guest's U16 index (minus its base); the input list
can exceed 65536 entries even though its vertex addresses fit U16. Preserve
full U16 vertex65535, original range validation and owned frame storage.
Qualify indexed/non-indexed/UP/immediate assembly, incomplete primitives,
state rejection and actual GLES2 pixels; synthetic topology qualification
does not substitute for JSRF performance, capture and full coverage gates.

## Indexed vertex recording

Experimental owned NV2A recording may compact an indexed draw's referenced
vertices before queueing it. Keep exact vertex bytes and constant ownership;
remap indices in first-use order without changing the index sequence's primitive
order, repetitions, winding or provoking vertex. Apply this after fan/quad
conversion and only to the drawable index count. Each occurrence must reference
the same source vertex as before. The NV2A vertex program has no vertex-id input
or per-vertex side effects; no shader arithmetic is changed by the remap.

The original range validation remains before any read. Support the full U16
domain (65536 vertices), and retain the bulk-copy path when every vertex is
referenced. Reuse scratch on the draw-recording thread, then copy final vertices
and indices into the frame arena so no scratch pointer reaches the renderer.
No additional CDRAM allocation or copy is introduced. The option remains
`--gpu-vertices`; normal CPU recording retains its existing representation.

Every compacted binding still passes the existing input/intermediate numeric
guards. Removed vertices are never drawn; do not infer GPU eligibility for a
referenced vertex from their removal. Qualify referenced native output bytes
under both FZ settings, primitive pixels on actual GLES2, mapping-inclusive
admission/fallback cost with the unchanged 5% gate, and actual JSRF profiling.
Keep whole-game FPS, host memory, hashes, audio and full NV2A gates open until
their own acceptance evidence exists.

## Frame arena payload copies

FrameList::append may construct copied vertex/index bytes directly instead
of value-initializing the payload and overwriting it. Preserve exact owned
bytes, four-byte range alignment, zero padding, empty-range behavior, size
checks, 1.5x growth, MiB reservation classes and failure preservation.
FrameList::allocate must continue returning zero-initialized storage. Keep
guest/scratch ownership and the existing queue/memory budgets unchanged.
Use independent original/candidate byte, range, capacity and allocation
checks, an identical-code device control with the unchanged 5% local gate,
then actual JSRF CPU/GPU captures and executable-size checks. Local copy
timings do not establish protected-scene FPS or the stable60 criterion.

## Risks

### Cortex-A9 dword-store call overhead

The measured Vita size-profile executable emits a separate `note_write`
call inside every `store32`. Private inline trials must preserve the optional
M13-D11 hook, its before-write order, guest base, unaligned memcpy and all
dword bits. Inlining only the hook fails the isolated device gate; combining
it with the store passes the local loop gate but grows actual JSRF text21.38%
without establishing a frame-rate gain. Neither candidate is adopted.
Check whole-executable size and actual-game benefit as well as short-loop
speed. Local timings and eliminated sample names are not production
frame-time evidence. Keep the existing compiler policy and verification hook.

A separate outlined ARM fast path may bypass `note_write` when the hook is
null. With tracking enabled, invoke the original before-write check and
resolve the guest base after that callback; preserve unaligned memcpy and
all dword bits. Keep other store widths and compilers unchanged. The public
device probe gains 24.4% locally with 36 exact cases; actual JSRF text grows
318 bytes and store/hook PC share falls 10.47% to 9.10%. Garage FPS remains
about 15. This qualifies local cost only, retaining all production gates.
See [outlined-store evidence](../notes/2026-10-12-m16-outlined-stores.md).

Native call bridges may batch their contiguous private stack-residue words
when the M13-D11 write hook is null. Preserve every M14-D10 byte, guest-base
conversion, unaligned access, argument-copy bounds and nested callback stack
floor. With tracking enabled, retain the original dword write order and invoke
the hook before each mutation. Keep register restoration, return-address
relocation, callee pops and floating results unchanged. Use fixed local word
arrays rather than new heap scratch or per-row duplicated inline helpers.
Qualify tracking and unaligned cases, a paired Vita benchmark against the
frozen serial bridge, then actual JSRF with its own CPU/GPU artifacts. The
unchanged5% gate and whole-executable/FPS checks still apply.

REP stores may use the platform memory-fill routine only for forward,
untracked repeated-byte fills of at least sixteen elements whose final
address does not exceed UINT32_MAX. Preserve element width, low source bits,
final registers and exact callback-before-write ordering. Short, reverse,
tracked, non-repeated and potentially wrapping fills keep the original loop.
Callbacks may change the guest base or disable tracking between elements.
Use independent byte/register/callback controls and actual JSRF CPU/SGX,
including allocated executable size. Local fill gains do not establish FPS
or any production gate. See [qualification](../notes/2026-10-12-m16-rep-fills.md).

Admission optimization must preserve the existing bit domain, 128-vertex
group boundaries, declared FLOATn padding and exact fallback reasons. On ARM
NEON, classify integer bits before comparisons so FPSCR.FZ cannot hide
subnormals. Use strict compare/select to retain scalar signed-zero ties.
Normalized UBYTE4 bounds may collect byte extrema before dividing endpoints
by 255: normalization is monotone and the endpoint arithmetic stays identical.
Defer constant interval storage until a program needs range propagation.
Measure against a frozen scalar implementation with captured real bindings;
microbenchmark gains establish only local admission cost, never game FPS.
See [actual Razor and admission evidence](../notes/2026-10-11-m16-gxm-admission-performance.md).

Interval source validation may omit unused zero operands and validate fetched
float32 endpoints directly. Preserve all source metadata checks, used temp
checks, numeric headroom, operation rounding, simultaneous reads and exact
fallback reasons. Qualify against frozen current admission on the Vita,
including FPSCR.FZ modes and outward-rounded temp results. See
[source-admission measurements](../notes/2026-10-11-m16-vertex-source-admission.md).

Comparison enclosures may determine SLT/SGE when finite operand intervals
prove one outcome for every value. Preserve strict SLT and inclusive SGE
equality, signed-zero equality, masks and simultaneous reads. Classify
subnormal endpoint bits before comparing and retain both boolean outcomes
there: GPU/host FZ can change the relation. This is a precision extension,
not a change to headroom, special-function zero guards, grouping or shader
arithmetic. Qualify definite true/false chains through a later reciprocal on
the actual backend, including pixels and GPU/fallback counters. Individual
vertex proofs do not establish grouped admission or permit per-vertex scans
on large draws. See [comparison diagnosis and rejected experiments](../notes/2026-10-11-m16-native-admission-experiments.md).

Owned CPU fallback may write its final backend packet directly from batch
results. Preserve clip conversion, UV scales, point-size validation and original
index/first/count ranges. The ordinary portable fallback retains the complete
116-byte VertexOut, including fog; GXM packets retain their existing 32/48/112
byte layouts with four additional bytes for points. No intermediate full arena
or index copy is needed. Clear input scratch once per draw and establish
declaration padding before batches: kernels read inputs as const and every
declared component is overwritten each vertex. Reset all active slots on the
next draw so previously declared registers cannot become stale undeclared
values. Device differential benchmarks must bind matching real AOT kernels
and compare final bytes, not infer gains from eliminated stores alone.

An opaque-only stage candidate may change Greater to Always only when owned
uploaded texture levels, vertex alpha, finite UVs and positive clip w prove
the comparison passes. Preserve RGBA, blending and depth/stencil. Cold or
saturated admission retains the original comparison uniforms and generic
shader; the existing eight/32 caps remain binding. See
[opaque alpha certificate and qualification](../notes/2026-10-12-m16-opaque-alpha.md).

Specialized pixel variants times vertex variants/layouts can exhaust USSE;
measure and bound ownership. Runtime compilation can be slow; validate
cache imports and measure cold as well as warm starts. GPU precision or
uniform limits may exclude programs; fallback is required. The current gap
to real time is large; keep working from measurements without lowering the
exit criterion or claiming that one optimization will close it.

### Streamed admission and consecutive draw trials

A private renderer trial may submit each draw after that draw's unchanged
admission result is ready, while cores 0/2 continue later immutable draws.
Core 1 owns every GL call and preserves the original command/draw order.
Workers and renderer claim each draw exactly once; completed verdicts and
failure reasons require release/acquire publication. The renderer may claim
an unstarted required draw instead of waiting for global admission completion.
Waits block rather than spin. Every exceptional/setup/fallback/return path
joins outstanding work before frame storage, results or closure state can be
reused or destroyed. Preserve the original proof, numeric controls, fallbacks,
current two-worker count, stack margins and frame/queue budgets. Scheduling
changes require concurrency checks and actual JSRF CPU/GPU qualification.

Consecutive draw reuse requires exact selected program, constants, uniform
bits, textures/samplers, pipeline, viewport, layout and pass/command identity.
An aggregate census cannot establish adjacency. A bounded actual-JSRF
observer may measure opportunities without merging or suppressing calls;
its diagnostic allocation/file overhead excludes it as a timing baseline.
Any later batching must preserve selected index order, existing staging
capacity, immutable ownership through GPU retirement and all command barriers.

### GPU timing and effective draw state

The user's 2026-10-13 renderer ruling supersedes earlier GXM interposition
and manual transfer/pool compatibility work: the active RHI uses vitaGL's
public GL/vgl APIs, supported flags and driver-owned profiling hooks. Do not
wrap GXM functions or add manual GXM intervention while excessive draws and
OpenGL usage remain the priority. Native GXM development is deferred. (On
2026-10-17 the user lifted this deferral for a native renderer that must beat
vitaGL on the device: spec M17, `2026-10-17-m17-native-gxm-renderer-design.md`.
The wrapper ban stays for the GLES2 renderer.)

Build GPU profiling vitaGL with HAVE_DEVKIT/HAVE_RAZOR and CPU profiling
vitaGL separately with HAVE_CPU_TRACER. The driver owns HUD/capture loading,
heartbeat and swap synchronization. GPU timing builds omit CPU PERF
initialization and automatic CPU scopes. Archive import checks reject a
missing profiling driver or mixed CPU/GPU mode. This separates the workflows;
it does not by itself qualify trace correlation or SGX replay. Existing raw
captures and their errors remain evidence, not accepted profiling output.

SGX frame captures and PMON hardware performance traces are separate evidence.
For draw-cost decisions collect actual JSRF draw-correlated PMON traces, with
high-rate sampling and enough history for complete frames. Razor v3.600 groups
43/45 correlate vertex/fragment work respectively; overview group0 does not.
Verify event/frame/job/draw correlation rather than treating file creation or
successful model loading as proof of usable timings. Hardware-block durations
may overlap and must not be summed as exclusive whole-frame costs. Replay
measurements require their own qualification because memory placement and job
submission can differ from the live game. Keep raw timing files and matching
symbols/settings available alongside SGX captures.

Exact effective state may omit fields proven unused by the active shader.
Unknown dependencies remain conservatively distinct. Batching still preserves
primitive/index order, blending/depth effects, pass/clear/resource barriers,
geometry ownership and existing staging capacity. A reduced-state census is
not evidence that an actual merged draw preserves pixels or improves FPS.

### VitaGL state caches and read-only shader seeds

The public `JSRF_GLES2_STATE_CACHE` option defaults ON on the Vita and OFF
elsewhere (M16-D15, which superseded the earlier OFF default on every
platform). It enables exact program-binding and complete-pipeline reuse.
All program changes must pass through the owned binding cache. Clear,
pass/frame, probe, present/swap, cold compilation/import, program deletion,
observable errors and renderer/context reset invalidate relevant state.
Unknown GL mutations retain original emission. Do not suppress uniforms or
sampler changes by inference from the pipeline key. Call-count reduction alone
does not qualify a speedup or default adoption.

`JSRF_VITA_SHADER_SEED_DIR` defaults empty. A nonempty value requires Vita and
a bounded host0 root of at most 128 characters, composed only of nonempty
letters/digits/underscore/hyphen path components. Read UX0 first; only its
bounded read failure permits an exact computed seed filename. Readable corrupt
UX0 records cannot be replaced with seeds. Preserve complete source/driver,
bindings, profile, checksum and SDK binary validation. The seed path cannot
write/promote records, scan directories, override source or enlarge budgets.

CPU capture metadata may add ordered `runtime_modules` from the selected
process's installed module API after checking its PID and admitted loaded
path. Keep `runtime_module` as the exact executable identity; reject missing
or ambiguous executable records. Extra metadata must not change PC resolution,
sample counts or introduce guessed address rebasing/function ownership.

### VitaGL GPU trace acquisition

Collect GPU traces in actual JSRF using VitaGL's devkit profiling support,
separately from CPU profiling. The recorded176/177 recovery uses an idle-devkit
reboot before launch; it changes no renderer, clock, memory setting or queue
budget. Preserve the previous HUD file, disable CPU HUD/other output modes and
select TRACE last. Group45 provides fragment draw correlation; group43 provides
vertex draw correlation. Rate and trace-storage size must be explicit in the
run identity. Low sampling with the existing 32 MiB ring can cover slow frames,
with missed-short-draw and sampling-granularity limits retained.

Qualify required vertex/fragment metrics and the populated native frame model
before presenting a PMON as correlated. Native correlation success does not
verify GUI replay, precise draw durations or an FPS gain. Preserve each run's
raw files, matching SELF/ELF, settings and qualification under Desktop/jsrf-razor.
SGX and PMON taken at different work checkpoints remain distinct captures.
Do not derive milliseconds from unbound raw clock words or substitute an
unsupported SQLite/XML export exit code for native correlation qualification.
See the [recovery evidence](../notes/2026-10-13-m16-vitagl-only.md#gpu-timing-correlation-diagnostics).
