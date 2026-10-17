# Bounded admission pipeline and structural priorities

## Current A9 qualification

Actual JSRF196 embeds a private pre-boot comparison against the current public
serial admission implementation. The worker collects integer geometry extrema;
the owner performs floating-point normalization and shader interval propagation
in the original order. Two320-byte slots overlap the next128-vertex scan with
the current group's proof. There is one wake per eligible draw, not per group.
Constant rejection occurs before waking the worker. No worker retains source
bytes after the draw joins, and no worker effects are merged into the owner.

The SDK affinity masks read back as owner USER_1/0x20000 and worker USER_0/0x10000.
Worker priority160 and stack262,144 bytes match the qualification baseline.
Core3 is excluded. The test restores owner affinity, FPSCR and errno and releases
its data and thread before guest allocation. Existing heap/pools/clock policy and
the40,000,000us test limit are unchanged. The probe completes in10,240,488us.

All9,056 verdict/reason/numeric/errno comparisons pass on Cortex-A9, with zero
full-word FPSCR differences in this corpus. Exception, cancellation, full slots,
subsequent reuse, source lifetime and constant-before-wake checks also pass.
The established renderer contract still excludes only NZCV from required state;
neither production proof masks, clears nor synthesizes floating-point effects.

| Six alternating pairs, retained274 draws | Original total us | Candidate total us | Difference |
|---|---:|---:|---:|
| Identical serial control | 668,652 | 669,361 | -0.1060% |
| Serial versus ring | 670,737 | 615,345 | 8.2584% reduction |

These are complete-helper timings on historical retained JSRF inputs, not game
FPS or whole-frame CPU savings. Desktop timing regressed sharply; the actual A9
measurement justified an actual renderer trial. Repeating the per-group synchronous
worker is not justified. Whole-proof188 remains rejected for56/128 required
numeric mismatches, including16 errno differences.

Actual196 subsequently reaches its route time limit with the renderer still
serial. Its matching symbols and four maximum-buffer CPU traces are retained
under `Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v196-20261014`.
PFT has dropped graphs and a frequency warning. The late PC export has82.50%
unresolved samples, including low PCs outside every recorded runtime module;
no guessed rebasing or renormalized ranking is used. The native decode audit is
separate from the thread qualification.

## Actual renderer comparison

Private197/198 use the exact same census-composed VitaGL renderer, shader payloads,
driver archive, native game rows, owner core1 and worker core0. Both allocate the
same worker;197 leaves it blocked idle, while198 uses the pipeline. The only
selection change is ADMISSION197_RING=0/1. Both omit the identical, already-passed
startup bucket benchmark to shorten iteration. No pre-boot test gain is adopted
as a renderer gain. Both actual JSRF runs are now closed. The application is absent,
the route time limit was reached, and prior configuration was restored with exact
readback. The Razor launch monitor's software-breakpoint exit is retained; it is
not treated as a guest exit code.

The five matching late reports at frames3301,3331,3361,3391 and3421 precede198's
subsequent PC capture. Mean logged FPS falls from9.58 in serial197 to7.646 in
ring198, about20.19%; the medians are8.74 and7.58. This is one route pair, not a
precise causal estimate or a bit-identical workload comparison. It nevertheless
fails to establish a game benefit, and198 is rejected. Both builds and the exact
frozen wrapper's9,056 host comparisons per mode pass; correctness alone does not
justify adopting the regression.

The shared199 build is restored to the unpinned serial renderer and builds
warning-free. Its Ninja graph uses the public native_vertices.cpp, with no ring
or fused-scan experiment linked. This restoration is a build check, not a new
device performance run. All experiment sources and matching captures remain
outside the repository.

197/198 retain maximum-buffer PC captures with their own SELF/ELF. Their capture
windows differ, so process sample shares are not a paired per-frame CPU saving.
197 also retains a partial PFT with dropped graphs and a frequency warning.
198's PFT request arrived after the application ended and failed; no198 PFT is
claimed. Native kernel-object snapshots confirm owner core1 and worker core0.
The native process-exit path bypasses the renderer destructor, so explicit worker
deletion and owner affinity restoration are not demonstrated on-device by these
runs. Host destructor checks pass; observed process absence establishes process
closure, not destructor execution.

The desktop index links both raw PC files,197's partial PFT,198's failed request,
the paired-result.json and matching symbols. The isolated8.2584% helper saving
does not translate into a qualified actual-game gain. No further spin-loop or
core-placement tuning is selected from this result.

## What to evaluate after the thread change

The largest structural target is native geometry/material preparation that
produces reusable, versioned inputs. The bounded200 source audit does not yet
certify a native producer or cross-frame content version. The first experiment
therefore targets capture/preparation coalescing on frame-owned geometry, while
recording the producer provenance needed to choose a native model family. It
should remove repeated bulk work before adding more worker synchronization.
A retained late196 PFT
renderer call records20.645ms inclusive admission inside30.778ms execution,
including7.951ms exclusive input admission and10.953ms exclusive interval proof.
Those nested durations are not added together, and incomplete captured game
threads prevent a whole-frame or critical-path conclusion. Current194 PC evidence
independently places input admission and interval proof at8.73% and8.91% of
process samples; neither statistic establishes the amount removable.

The next preparation experiment should separate reusable integer geometry facts
from draw-dependent constants and numeric effects. Reuse requires certified
ownership and an input version, or verified complete bytes; a guest address,
shader identity or a hash alone is insufficient. Keep required owner-side
normalization and first-failure order. Compare lookup/version-validation cost
with the scans avoided in current JSRF, without increasing cache/heap budgets.
Historical packets contain116 duplicate geometries among256 NV2A draws but only
two complete-proof input duplicates. That motivates geometry reuse, not wholesale
accepted-proof caching. Earlier snapshot/base-cache timing and failed typed-proof
prototypes remain rejected; do not repeat them unchanged.

### Ownership audit and first experiment

Update: that first experiment is now implemented privately and rejected by the
actual A9 complete-path measurement. The [preparation result](2026-10-14-m16-owned-preparation-result.md)
records201's28.25%/62.92% regressions, concrete producer investigations and the
new qualified early-phase GPU trace. The design below remains the ownership
rationale for that failed version, not a pending trial or an adopted cache.

The current12-byte D3DResource header has Common, Data and Lock fields, without a
content generation. D3DVertexBuffer_Lock returns Data+OffsetToLock without tracking
writes or closing the writable alias ([resource implementation](../../../libs/xd3d8/src/resources.cpp)).
Original0x00156030 also returns an index buffer's Data address;0x0014D640 wraps
caller-owned vertex/index memory, and0x00155E30 calls the vertex Lock wrapper.
Those verified allocation/binding/alias boundaries do not identify all later
writers or a complete mesh producer. A version bumped only on Lock or binding
would miss later writes through escaped aliases. Resource references preserve
some lifetimes, not immutable content; address reuse needs its own identity.

The existing [recording seam](../../../libs/xd3d8/src/draw_recorder.cpp) and
[NV raw capture](../../../libs/xd3d8/src/vertex_program.cpp) copy used geometry into
the [FrameList arena](../../../libs/rhi/src/frame_list.cpp). Within one live frame,
owned raw Nv2a/FixedFunction ranges can potentially share captured bytes and
integer facts. Use frame epoch plus offset/size, because append can relocate the
arena. Reset/recycling invalidates facts. PreTransformed ranges can be modified
by post-capture UV scaling and are excluded from the initial sharing domain.
Dropped-pass transfer/rebasing also needs explicit treatment.

The first private experiment will measure complete capture plus lookup/equality
plus integer preparation against original capture plus scan. First capture may
collect facts during its required copy; later exact matches may share the owned
range and avoid another copy and fact scan. Complete current-byte comparison,
index compaction, misses and metadata costs belong inside that comparison. A
hash or matching guest address cannot replace equality. Existing storage limits
remain unchanged, and incomplete coverage cannot authorize reuse.

Keep per-draw constants, normalization, interval propagation, retries and opacity
execution at their original seams. Facts must preserve declaration/order,
128-vertex partitions, partial groups, signed-zero first-on-tie bits, padding,
UBYTE extrema and earliest exceptional input. Do not move a later rejection ahead
of an earlier proof or synthesize FP/errno effects. The opacity predicate also
performs draw-transform-dependent clip-W arithmetic; raw alpha/position facts
alone cannot eliminate it. NV CPU fallback is PreTransformed, while that opacity
route requires FixedFunction, so combining those two paths is not eligible.

This experiment differs from the rejected snapshot183 and base187 caches: it
targets owned bulk geometry work, without skipping validated constructors or
complete proofs. Historical duplication motivates a bounded trial but does not
establish current reuse or a saving. Record source class, resource/backing identity,
effective view and compacted sequence in actual JSRF; use those observations to
select the specific producer whose writes/readers can be closed. Native model,
pose and material preparation remains the larger-ceiling target after that
boundary is established, rather than an API-version cache assumed safe today.

Second, investigate model-level draw consolidation and shader work. The current
strict adjacency census finds43 compatible edges among575 draws, about7.5%, with
almost no directly reusable contiguous geometry. A large reduction therefore
requires understanding the game's model/pose/material preparation rather than
merging arbitrary OpenGL calls. GPU vertices are already enabled; the opportunity
is whole-mesh palette handling and removing redundant CPU producers, where actual
game readers and shader limits permit it. Fragment specialization needs valid
GPU timing and visual qualification. New high/high GPU189/192 both fail native
whole-frame correlation; their signal intervals cannot justify a GPU cost claim.

Native collision193 is a parallel correctness prototype, not the first large
performance choice: its direct function share is small in retained CPU186 and
generic store32 traffic cannot all be attributed to it. It has no actual-game
performance qualification.

MH3's [draw tables and deferred preparation](https://github.com/Grarak/mh3-wii/blob/main/docs/optimizations/rendering/deferred-model-preparation.md)
illustrate capturing immutable inputs and versioning model records. Its
[whole-mesh GPU skinning](https://github.com/Grarak/mh3-wii/blob/main/docs/optimizations/rendering/gpu-skinning.md)
reduces palette-batch draws and unused CPU matrix work. Its
[frame pipeline](https://github.com/Grarak/mh3-wii/blob/main/docs/optimizations/threading/pipelined-draw.md)
depends on explicit snapshots and resource lifetimes. Those mechanisms inspire
JSRF's priorities; their measured gains belong to their own scenes and cannot be
added together or promised for JSRF. All renderer experiments remain VitaGL/GLES2
through public APIs, with no application GXM wrappers.
