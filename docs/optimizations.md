# JSRF optimization guide

This is the central record of what the port changes, why it changes it, and
what the measurements actually establish. It follows the organization of the
[Monster Hunter port's optimization guide](https://github.com/Grarak/mh3-wii/tree/main/docs/optimizations),
using JSRF's own code, contracts and Vita measurements.

Updated: 2026-10-13. Implementation snapshot: `codex/m16`, through `7c72b21`.
The target is stable 60 FPS on the Vita. **That target has not been achieved.**
Recent normal-scheduled late-title profiling runs report roughly 5–6 FPS;
earlier garage measurements use different routes and cannot be substituted
for the difficult title scene. Short probes, compiler cycle estimates and
instrumented captures are not production frame-rate qualifications.

## Reading the statuses

| Status | Meaning |
|---|---|
| Implemented | Present in the committed source. Its stated tests/measurements apply; this does not imply whole-game 60 FPS qualification. |
| Conditional | Implemented behind an experimental option or backend-specific eligibility guard. |
| Private trial | Frozen outside the repository, with its own binaries and evidence; not the default implementation. |
| Rejected | Failed the performance, correctness or lifecycle requirement. Kept here to avoid repeating it. |
| Tooling | Improves measurement or iteration; not a game FPS optimization. |

The active Vita renderer is **vitaGL/GLES2**. Native GXM remains a diagnostic
and qualification backend. Both retain profiling support. GPU vertices are
experimental; `--gpu-vertices` does not promise that every draw is eligible.
Application cores 0–2 are the available CPU budget. No optimization here
requires core 3 or a clock increase.

Jump to [native CPU work](#recompilation-and-native-cpu-code),
[shader work](#rendering-and-moving-cpu-work-to-shaders),
[memory and copies](#geometry-memory-and-bandwidth),
[threading trials](#threading-and-overlap-current-private-experiments),
[rejected experiments](#rejected-and-deferred-work), or
[iteration and profiling](#iteration-and-profiling-improvements).

## Current priorities

1. Reduce the actual cost of vertex binding scans, interval proofs and CPU
   fallback. CPU123 spends about 103.47 ms in admission/setup per complete
   captured frame; render execution averages 189.26 ms in that window. Its
   local cache gain did not establish a game gain; comparisons with CPU121
   use unpaired windows and different draw counts.
   Admission is the safety check that decides whether a vertex program can
   run on the GPU; rejected draws execute native CPU fallback. These are
   inclusive wall scopes, with worker waits and overlapping setup.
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

Finite bindings alone do not prove finite intermediates. Admission still
checks complete instruction metadata, arithmetic headroom, relative addressing,
point outputs and backend-specific behavior. The ordinary group size remains
128. No result tolerance or numeric threshold was widened for speed.

## Geometry, memory and bandwidth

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

### What the copy census actually found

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
| Two workers plus owner, dynamic whole-draw assignment | Draws have different proof costs; static equal partitions leave a straggler. | About 60.72% lower local wall cost, exact verdicts and failure recovery. CPU82/84 and later actual traces retained. [Evidence](superpowers/notes/2026-10-12-m16-three-core-admission.md) |
| Overlap admission with texture/setup/upload | Independent renderer setup otherwise waits until proofs finish. | CPU106 mean complete render 154.50 ms; scheduled worker/upload overlap is explicitly measured. Separate FPS observations remain unpaired. [Evidence](superpowers/notes/2026-10-13-m16-admission-setup-overlap.md) |
| Reuse workers for large native CPU fallback | Idle proof workers can share remaining nonpoint native batches. | Exact packet/FP/errno tests pass, but CPU108 initially regresses because workers enter late. [Evidence](superpowers/notes/2026-10-13-m16-fallback-workers.md) |
| Scoped worker 159 priority | Reduce late starts without boosting idle/admission work. | Worker starts improve, but caller 160 can wait roughly 39.2 ms after workers finish; rejected as default. [Evidence](superpowers/notes/2026-10-13-m16-scoped-fallback-priority.md) |
| Scoped caller+worker 159 priority | Keep the caller runnable through joined fallback completion. | Diagnostic CPU116 captures short tails, but CPU112's exit3 branch was unknown. Not production-qualified. [Evidence](superpowers/notes/2026-10-13-m16-caller-fallback-diagnostics.md) |
| Extend 159 through admission/setup | Admission workers spend considerable time unscheduled at 160. | CPU117 render falls to 108.09 ms/prepass 31.42 ms, but logged game FPS falls to 4.96. GPU118 later fails worker 160/read 159 restoration. Not adopted. [Evidence](superpowers/notes/2026-10-13-m16-admission-priority.md) |
| Restore priority on workers before completion | GPU118 identified a failed remote 160/read 159 guard after join. | Local 928 packet cases, 126 extended checks and 1,212 exact self-restores pass. CPU119/GPU120 complete without named guard failure; broader qualification remains open. Admission stays 160. [Evidence](superpowers/notes/2026-10-13-m16-worker-completion.md) |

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
| Exact-constant, declaration-aware broad proof | Read-only 2^8 envelope certifies 24 of 26 originally admitted captured draws. Existing bit guards and FP/errno behavior still need preservation; no timed fast path or game gain is established. | [Envelope census](superpowers/notes/2026-10-13-m16-prevalidated-metadata.md#read-only-declaration-envelope-census) |
| Generic memcpy replacements | Kernel implementation is already optimized; candidates lose on actual uncached-main upload storage. A CDRAM-only microbenchmark win does not apply. | [Copy experiments](superpowers/notes/2026-10-13-m16-kernel-copy-hotspots.md) |
| Emulated-TLS indirect lookup cache | Exact behavior passes, but hot/mixed cost is 25.63% worse and streaming cost more than doubles. The CPU-keyed variant remains a separate private trial. | [Dispatch experiments](superpowers/notes/2026-10-13-m16-indirect-dispatch-cache.md) |
| Pin the recording producer to core 0/core 2 | Logged rates regress; core 2 placement also has unresolved immediate affinity-restoration behavior. Producer remains unpinned. | [Placement trials](superpowers/notes/2026-10-12-m16-producer-and-scratch-pipeline.md) |
| Global worker boost; coarse replacement markers | Scheduling/instrumentation regress actual runs. Use bounded detailed scopes and measured phase-specific trials. | [Draw/proof census](superpowers/notes/2026-10-12-m16-draw-census-and-four-vertex-scan.md) |
| Broad draw batching | Actual compatible list edges represent only 7.17% of observed submissions; strips and state changes cannot be blindly merged. Census is implemented, batching is not. | [Draw census](superpowers/notes/2026-10-12-m16-draw-census-and-four-vertex-scan.md) |
| Additional vitaGL speedhacks | NO_DEBUG already matches the installed baseline. No new pool budget, single-buffer lifetime shortcut, or unsupported NO_DMAC benefit is assumed. | [Stream storage](superpowers/notes/2026-10-12-m16-vitagl-stream-buffers.md), [vitaGL reference](superpowers/notes/2026-10-11-m16-vitagl-optimization-reference.md) |

## Iteration and profiling improvements

| Tooling | Why it exists |
|---|---|
| SELF-only build and host0 launch | Build/deploy the actual game without repeated VPK packaging or slow installation. Freeze executable, ELF and metadata before running. [Workflow](superpowers/notes/2026-10-10-m16-iterations.md) |
| Persistent exact shader cache and separate warmups | Avoid recompiling known pairs inside performance windows; preserve the candidate's own profile and cache provenance. [Stage workflow](superpowers/notes/2026-10-12-m16-stage-specialization.md) |
| Separate actual JSRF CPU/GPU runs | GPU HUD uses PerfMon; concurrent CPU profiling can corrupt or block capture. Retain usable raw traces even when a later game run fails. [Razor](superpowers/notes/2026-10-10-m16-razor.md) |
| Retain CPU function/mapping symbols in optimized SELF | Thread-only timelines were insufficient. Matching SELF/ELF, runtime fingerprints and native exports establish what can be resolved. [Razor](superpowers/notes/2026-10-10-m16-razor.md) |
| Bound capture duration/buffer transfers | Large transfers fail or perturb runs. Report actual duration, dropped/unresolved data, clock warnings and partial PFT explicitly. [Razor](superpowers/notes/2026-10-10-m16-razor.md) |
| CPU analysis with core 0–2 scheduler intersections | Separate wall scopes from recorded execution and waiting; avoid adding overlap twice. [Scheduled overlap](superpowers/notes/2026-10-12-m16-marker-scheduled-overlap.md) |
| Production-free renderer markers and initial phase observers | Split actual validation, uploads, admission, fallback, uniforms, draws and presentation. Production compiles the scopes out; inclusive totals need scheduler/overlap analysis. [Renderer phases](superpowers/notes/2026-10-12-m16-renderer-phases.md), [initial observers](superpowers/notes/2026-10-10-m16-profile.md) |
| Complete same-owner frame analysis | Count only contained child scopes; exclude partial edge frames when comparing uploads/prepasses. [Overlap analysis](superpowers/notes/2026-10-13-m16-admission-setup-overlap.md) |
| Copy, material, proof and adjacency censuses | Choose structural optimizations using actual callers/bytes/keys/reuse, rather than assuming a hot helper's traffic. [RHI census](superpowers/notes/2026-10-11-m16-rhi-census.md), [copy census](superpowers/notes/2026-10-13-m16-copy-caller-census.md) |
| Reuse identical probe kernel objects | Latest RED/GREEN test shares the generated native-kernel object after checking source/macro identity, while candidate/tests recompile. This saves repeat compilation; it changes no game code. |

All private profiling output is under `Desktop/jsrf-razor`, with its
`JSRF-Razor-Index-20261011.md`. Each capture retains its own SELF, ELF, source,
vitaGL archive, shader cache and hashes. Preferred detailed CPU92/GPU93 remain
available; later experiment pointers keep their own status. GPU native loading
with zero errors is not GUI replay or pixel validation. PC samples are not a
timed function timeline; inclusive user scopes are not exclusive function cost.

## Acceptance and maintenance

A candidate needs an independent original/control, behavioral checks, a
warning-free build and the applicable local gate before actual-game promotion.
The current local performance gate is 5%; some earlier lookup experiments use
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
