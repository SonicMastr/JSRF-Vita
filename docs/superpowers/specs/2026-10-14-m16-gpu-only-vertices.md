# M16: GPU vertex execution without runtime proofs or CPU fallback

The user's current direction is explicit: remove the proof check AND CPU
fallbacks. This supersedes the guarded routing policy for the GLES2 NV2A path,
including preserving the outgoing host status effects of the removed proof.
Guest arithmetic, memory safety, ownership, audio, budgets and pacing retain
their existing contracts. Previous failed experiments retain their results.

## Execution contract

`--gpu-vertices` requests GPU execution, rather than speculative admission.
The recorder owns raw vertices and exact constant bytes. Shader creation
decodes and lowers immutable instructions once. The renderer validates frame
ranges/layouts/indices, selects a GPU program, uploads the owned inputs and
draws. It does not scan numeric input ranges, propagate intervals, recursively
retry proofs, or execute CPU vertex shaders on a rejected/cold GPU program.

An unavailable/invalid GPU program is an explicit rendering error with its
compiler/layout/resource reason, never an automatic CPU route or silent draw
omission. Creation/recording failures retain the existing reported skip reason;
no newly skipped title geometry is acceptable as a completed optimization.
Explicit CPU reference execution remains available to tests and other backends.
It is not called as a GLES2 NV2A fallback. Fixed-function and pretransformed
packets keep their existing GPU shaders.

Numeric behavior is implemented and checked in GPU helpers and raster outputs,
including multiply-by-zero, NaNs/infinities, RCC/RSQ, relative addressing and
points. Eliminating a host proof is not evidence of correct GPU edge behavior.
Preserve the original inputs; do not sanitize constants or accept missing art.
Compare GPU results against explicit CPU references where meaningful and test
actual JSRF output. No host FPSCR repair/replay accompanies the new route.

## Shader availability

Keep exact source/layout/pixel/point cache identities and existing limits.
Normal scheduled gameplay compiles a cold pair on the render owner and saves
its binary. Previously queued plans are compiled before guest startup. A
deterministic run holding the guest scheduling token must use a startup-warmed
pair; a missing pair queues its plan and fails explicitly. Neither case may
invoke a CPU vertex fallback. Cold compilation can stall gameplay long enough
to trigger game errors, so a successful compilation alone does not qualify
cold-start behavior or performance. Do not increase watchdog, memory or
shader-cache budgets.

Use VitaGL public APIs and profiling support only. Retain separate max-buffer
CPU and high-rate/high-size correlated GPU timing workflows in actual JSRF;
all outputs and matching ELF/SELF live under Desktop/jsrf-razor.

## Remaining upload overhead

Constant-bank writes and draw snapshots own bytes without maintaining numeric
validity metadata. Explicit reference diagnostics derive validity on demand.
The per-linked-program native-uniform comparison trial276 and NEON retry278
were rejected after actual JSRF sampled captures increased the native-uniform
scope from23.365ms to52.737/52.445ms. Native uniforms retain their original
upload path. Their frozen sources and diagnostic captures remain outside git.

## GPU-visible memory policy

Use uncached MAIN for GPU-visible bytes rewritten each frame; keep CPU-only
preparation cached. Persistent GPU resources prefer CDRAM. Use VitaGL public
allocation and upload paths, preserving ownership and completion rules. GL usage
hints and allocator preference are not proof of residency: pool fallbacks must
remain explicit in measurements. Do not change budgets or introduce application
GXM wrappers/manual mapping to enforce this policy. The pinned-driver exceptions
and public-control limitations are recorded in the2026-10-15memory-placement note.

## Validation

First change behavioral backend tests to require GPU execution for exceptional
bindings/intermediates and points. Observe failure on the existing backend.
Then remove automatic routing and check rendering against explicit references.
Audit the actual Vita call path for absence of admission and CPU lowering,
check producer recording, build warning-free, and run JSRF. Cold missing pairs,
shader edge failures or budget exhaustion remain work to fix, not acceptable
substitutes for rendering. Measure complete renderer/frame behavior after the
route works; historical admission costs are only a ceiling, not promised gains.
