# M16 GPU-only vertex implementation

Execute inline under the user's current GPU-only instruction and standing
autonomous milestone workflow. Scope: the accompanying GPU-only design.

1. Preserve stopped268 evidence; retire cache integration from the critical path.
2. Change backend behavior tests first: exceptional bindings, exceptional
   intermediates and points execute GPU programs, with explicit CPU oracles.
3. Remove admission and CPU-lowering branches, scratch storage and fallback
   buffers from GLES2. A missing GPU pair fails with its exact reason.
4. Prevent the enabled GPU recorder from falling through to CPU workers. Remove
   creation-time interval work from the production snapshot path; keep reference
   diagnostics explicit. Preserve raw bytes, validated ranges and ownership.
5. Audit GPU helper support and run focused tests. Implement concrete shader
   defects revealed by those tests; do not guess or sanitize source data.
6. Build/freeze a warning-free Vita image, run actual JSRF through TMServer/host0,
   resolve cold shader availability, and inspect output and skip/error counters.
7. Capture max-buffer CPU and high-rate/high-size correlated GPU traces with
   matching symbols in Desktop/jsrf-razor. Measure renderer/frame costs and
   document results and limits. No stable60 claim from removing a function.
8. Complete protected route/render/audio checks and the milestone branch review
   before PR/merge. Preserve the existing unrelated working changes.

Follow-up276/278 completed: removed constant-classification bookkeeping from
writes and snapshots; kept explicit diagnostics. Both exact native-uniform
cache variants were tested in actual JSRF and rejected: inclusive native-uniform
scope rose from23.365ms/1701calls to52.737ms/1710calls (276) and52.445ms/1701calls
(278). Restore original uploads and remove the new cache fields/tests. Preserve
zero automatic CPU vertex execution and all existing shader identities.

Clean280 contains only the constant bookkeeping cleanup on top of GPU-only270.
Focused106tests/39298assertions pass; warning-free Vita build frozen and actual
CPU run/capture complete (71979GPUdraws/0CPUfallbacks,135s elapsed). Native-uniform
scope23.312ms/1701calls returns to baseline; no FPS gain established.

GPU-live279 separately uses frozenGPU271 and official VitaGL Razor HUD CSV live
job reports. Report sums are per-stage job durations, not additive GPU frame
latency or correlated per-draw traces. High/high271 correlation remains invalid.

Next: reuse existing private collision193 prototype as281, with restored preboot
whole-state comparisons, bounded counters and actual JSRF measurement. This
native game function is separate from the removed CPU vertex fallback. Retain
original collision handling for inputs outside its proven domain. Do not adopt
or claim a gain from the older synthetic benchmark alone.
