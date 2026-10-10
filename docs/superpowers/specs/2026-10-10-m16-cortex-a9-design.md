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

### M16-D1: measurement before selection

The user's 2026-10-10 steering prioritizes TMServer host0 deployment and
opt-in optimized Razor CPU/GPU captures, with automated CPU analysis first.
The [Razor integration note](../notes/2026-10-10-m16-razor.md) defines symbol
preservation, runtime fingerprint/segment verification, finite PC sampling,
display heartbeat coverage and real-capture qualification. Capture shares
and scheduler bars remain separate statistics. Keep profiling artifacts
outside committed source and production marker calls disabled.

Use separate immutable profiling and production packages. Record revision,
ELF/VPK digests, toolchain/driver identity, clocks, memory mode, resolution,
cache and fresh warm userdata. Keep the M15 queue, heap and pacing policies.
Use host-monotonic time for vertex preparation (including worker waits),
mixer rendering, GL submission, presentation and GXM waits. Virtual QPC is
not an execution-cost clock. Durations may overlap; do not sum nested or
cross-thread durations as exclusive cost. Record call counts to prove
wrapper coverage and disclose observation overhead. Store instrumentation
outside the guest block and game data outside the repository.

Collect a bounded census of actual combiner structural configurations,
vertex programs, draw/vertex counts, texture updates and input layouts in a
separate observer run. The census is not a timing baseline. Hash/probe and
TM screenshot windows are excluded from measured production FPS. Restore
the original device memory mode and preserve the TMServer serving root.

### M16-D2: specialized GLES2 combiners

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
exception to M5's single GPU interpreter rule on GLES2; SDL GPU retains its
HLSL interpreter. The generic GLES2 interpreter and CPU combiner reference
remain available for comparison and unsupported variants. Unknown behavior
falls back with a reason/counter; it does not silently skip a draw.

Only compile on the render thread. Reuse exact-source/attribute/compiler/
archive identity and validated persistent cache framing. Bound live variants
and compile attempts under measured SGX program budgets. Release GPU program
resources only after references in submitted commands are finished. Retain
draw-relative attribute offsets; program variants must not recreate M15's
USSE exhaustion. Choose the initial live-program limit from the census and
measured allocation results before production integration.

### M16-D3: GPU NV2A vertices

Add a pure vertex emitter consuming decoded `xshader::Program` instructions.
Treat interpreter reset as authoritative: temporaries and a0 zero, r12/oPos
and output registers (0,0,0,1). Inputs follow `fetch_inputs`: FLOATn pads
(0,0,0,1), packed bytes normalize by 255, and undeclared registers are zero.
Preserve dual-source reads before writes, r12 aliasing, masks, ARL floor,
relative constant bounds and documented zero/clamp/reciprocal rules. Static
constant bindings use only required constants; relative addressing falls
back if the driver cannot support its bounds and uniform budget.

The draw payload owns its decoded program identity, constants and copied
raw input bytes before guest recording continues. No guest/UP caller pointer
reaches the render thread. Backend capability chooses lowering; unsupported
programs retain the CPU batch path with explicit reason/counter. Queued and
dropped frame resource ownership remains as in M15.

The XDK tail already makes oPos.xyz window coordinates and keeps clip w.
Apply the CPU path's sign-aware w clamp, 1/16-pixel truncation, target size,
depth scale and GL orientation once. Render-target texel coordinates and
surface lifetime remain binding. GPU rendering tolerances are separate from
guest-exact CPU arithmetic. New compiler options and precision policy enter
cache identity; do not assume M15's fragment fast-math profile preserves
NV2A exceptional results. Reject/fallback where actual SDK tests cannot meet
the specified rendering checks.

Implement every decoded MAC/ILU operation, including DPH, DST, RCP, EXP, LOG
and LIT, across the reference, batch, native generator and GPU lowering.
Their contracts and portable numeric policy are recorded in the
[vertex-op note](../notes/2026-10-10-m16-vertex-ops.md). Preserve ordered dot
terms and the zero-product rule inside LIT; EXP/LOG have distinct result
components despite reading one scalar. Retained CPU subnormals and library
transcendentals are explicit compatibility choices, not hardware-bit parity.
Qualify actual GPU arithmetic and intermediate domains before adoption.

### M16-D4: CPU fallback and mixer

Measure `run_batch` input gathering and workspace tiling before changing
them. Preserve `run()` bit parity, including tails, swizzles, relative
bounds and unaligned input. No global ARMv7 NEON, fast-math or FMA switch.
NEON arithmetic needs per-operation exceptional-lane handling: FPSCR.FZ
alone does not prevent NEON flushing. Integer/layout work can improve
without altering arithmetic.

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
GLES2/Vita first using the existing emitter and owned payload, then SDL GPU
shader lowering and equivalent tests. Each backend must qualify compiler
precision, intermediate domains, input/uniform budgets and program ownership.
Unsupported opcode/state coverage is explicit; it is never hidden behind a
successful compile or silently approximated. CPU bit parity and GPU image
tolerance remain distinct contracts.

## Verification and exit

- Synthetic CPU/GPU combiner scenes cover mappings, repeated destinations,
  constants changing without recompilation, mux/final fallback, texture
  modes and alpha boundaries. Generic/specialized/reference output stays
  within the existing 2/255 image limit on desktop and actual Vita.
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

## Risks

Specialized pixel variants times vertex variants/layouts can exhaust USSE;
measure and bound ownership. Runtime compilation can be slow; validate
cache imports and measure cold as well as warm starts. GPU precision or
uniform limits may exclude programs; fallback is required. The current gap
to real time is large; keep working from measurements without lowering the
exit criterion or claiming that one optimization will close it.
