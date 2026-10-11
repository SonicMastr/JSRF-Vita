# Actual GXM CPU profile and vertex admission

The private native GXM opening run now completes 2,998 rendered frames. It
records 141,153 fixed GPU vertex draws, 55,658 programmable GPU vertex draws,
40,144 numeric CPU fallbacks and no bank misses or program-budget rejections.
The 24 live pairs contain 12 registered vertex sources, including the fixed
source. Geometry streams through ordinary uncached main memory; the reported
3,250,283,738 geometry bytes are not CDRAM copies. There are 2,510 vertex waits
and 14,069 mid-scene flushes. These counters motivate further optimization;
they do not establish real-time performance or complete NV2A coverage.

Two actual five-second Razor CPU captures use the matching loaded SELF digest
`93a1c2382192eb748b2b0bb805e96bdd2ea75fc42467cab5d50be012107610ec`,
runtime fingerprint/segments and 333 MHz clock. The late-title capture triggers
at guest frame 2,281; early garage at 2,881. Selected resolved PC sample shares:

| Function | Late title | Early garage |
|---|---:|---:|
| `native_vertex_bindings_supported` | 8.91% | 3.72% |
| `lower_native_vertex_draw` | 6.15% | 5.90% |
| `vertex_intermediates_supported` | 3.36% | 1.66% |
| `rhi::validate` | 3.35% | 2.60% |

These are sampled PCs, not inclusive costs or per-thread timings. The unresolved
kernel-module share cannot be assigned to copying or waiting. Whole-game run
time includes captures and private image observers, so it is not an FPS
comparison. The initial eight-MiB reserve passes. Later diagnostic numbers
written with `std::printf` did not reach TTY; runtime memory qualification
remains open. Private snapshots show game rendering, but cross-backend image
differences remain; no whole-game pixel parity claim follows from them.

## Measured admission optimization

A private host0 benchmark loads 29 real captured bindings and compares the
unchanged scalar implementation from `ad4e36f` with the candidate in the same
process. Each case uses ten warmups, 200 calls per round and three alternating
rounds at 333 MHz. FPSCR.FZ/DN remain enabled for timings. Admission, fallback
reason strings and original owned bytes must agree. A ten-percent reduction
in summed admission time is the performance gate, not a game-frame threshold.

The first scalar loop rearrangement is 1.95% slower and fails that gate. NEON
float bounds alone improve 5.96%; vector constant/binding classification and
deferred interval-table initialization reach 7.63%. Normalized packed-byte
extrema complete the candidate: collect byte minima/maxima, then normalize only
eight endpoints per group instead of every input component.

Two final runs reduce summed admission time from 7,580,234 to 6,737,292 us
(11.12%), and from 7,540,532 to 6,708,734 us (11.03%). All 29 decisions retain
17 GPU admissions and 12 required CPU fallbacks, identical reasons and bytes.
This is a local CPU benchmark gain, not an end-to-end game speedup.

Integer classification rejects exceptional/subnormal inputs before floating
comparisons. Exact-sized loads support unaligned FLOAT1–4 declarations without
overreading. Strict compare/select preserves the scalar first-value tie rule,
including signed zero; floating VMIN/VMAX cannot substitute for that rule.
The 128-vertex groups and numeric admission domain remain unchanged.

On-device differential checks pass 3,200 mixed unaligned FLOAT1–4 cases with
both FPSCR.FZ modes, signed zeros, normal-bound endpoints, subnormals,
infinities/NaNs and group tails. Another 5,120 checks cover every normalized
byte value/lane with unaligned loads and tails. Windows x86/x64 and Linux
GCC/Clang targeted tests each pass 80 cases / 8,447 assertions. Private raw
draws, sources, packages, profiles and logs stay outside the repository.

Normal and Razor captured-draw GPU/CPU comparisons each pass 41,674 sampled
pixels per geometry pool at max 0/255, retaining 17 GPU/12 CPU submissions and
exact backend memory restoration. These short probes use the original devkit
memory setting; they verify unchanged pixels, not retail runtime capacity.
Matching evidence is frozen in `gxm-admission-qualified-inputs-v2`.

## Direct owned CPU fallback

The previous GXM fallback first wrote complete 116-byte CPU VertexOut records
and indices into scratch's frame arena, then read those records and repacked
them into a second destination arena. The new path packs directly from batch
results into the final 32/48/112-byte GXM packet (plus four bytes for points).
Indices are copied once from their owned source. The ordinary portable fallback
still retains its complete record and fog field. Clip depth, UV scales,
first/count/index ranges and point validation remain unchanged.

Input registers now clear once per draw, covering every active batch slot.
Kernels read inputs as const, and actual declaration components overwrite
their slot each vertex. FLOATn padding remains fixed through that draw; the
next draw resets slots again. A regression poisons a previously declared input
before making it undeclared and cycles unaligned FLOAT4/1/3/2/4 declarations
through two full batches and a tail. Both batch and native kernels match the
independent scalar reference exactly.

The private device benchmark binds all 29 matching AOT kernels and forces each
captured binding through three packet layouts: 87 cases, ten warmups, 100 calls
per round and three alternating rounds at 333 MHz. Frozen old/new paths must
produce identical final packet/index bytes. Direct packing alone reduces
summed time from 45,995,802 to 40,487,888 us (11.97%). Including per-draw scratch
initialization gives 46,012,274 to 38,907,603 us (15.44%); a repeat gives
46,026,298 to 38,881,113 us (15.52%). These forced CPU timings do not model the
actual GPU/CPU draw mix or establish game FPS.

Windows x86/x64 and Linux GCC/Clang checks each pass 82 cases / 9,858 assertions.
Normal/Razor native device tests retain 145 ordinary and 24 point parity cases
per pool at max 0/255, including mixed-cache overflow and recovery. Captured
GPU/CPU checks retain 41,674 sampled pixels per pool at max 0/255 and the same
17 GPU/12 CPU decisions. Backend memory restores exactly. These short probes
use the original devkit memory setting; runtime retail capacity remains open.
Matching private evidence is frozen in `gxm-direct-fallback-qualified-inputs-v1`.

## Strict full-fragment compilation

The actual native route submits 231,309 generic full-fragment fixed-stage
draws. Its zero combiner-bank misses distinguish those draws from unbanked
NV2A materials. A private alternating device benchmark compares the unchanged
full fragment at O1 and O2, retaining no-fast-math, best precision, no-fast-int
and warnings as errors. Each side matches all 480 stage/alpha/filter fixtures
at 4,320 sampled pixels, max 0/255.

Three alternating rounds, four frames of eight fullscreen draws per round,
reduce summed completion time from 15,834,798 to 14,821,594 us (6.40%). The
readback waits for fragment completion; this wall time includes CPU submission
and presentation. CPU clock reports 333 MHz. The pre-initialization GPU clock
query returns zero, so GPU frequency is unverified. This is a local workload
measurement, not a game FPS improvement. GXP storage falls from 80,768 to
72,524 bytes, retaining the same 1,232-byte default uniforms and 25 parameters.

Only the full fixed-bank fragment adopts O2. The verifier requires that exact
profile and rejects stale O1 binaries, O3, missing precision guards, and O2 on
other fixed programs. Shader source, sampling arithmetic, program-family
budgets, direct material and vertex compiler profiles remain unchanged.

Normal and Razor full RHI suites each pass 1,590 frames / 1,658 scenes per
geometry pool. All 639 sampler references per pool retain their bounds,
including mixed min/mag, NPOT/mips, mirror/bias and queued revisions. General,
final and fixed combiner references, targets, points, lines, fixed vertices,
cache pressure and recovery pass. All three memory pools restore exactly after
each context. The 25 Python bank tests pass with two emitter integrations
skipped; compiler and cross builds are warning-free. Matching evidence is
frozen in `gxm-o2-qualified-inputs-v1`. Retail runtime capacity and actual-game
parity/performance remain separate gates.

Other private probes remain experiments: a fixed-stage-only shader completes
two alternating pairs around 5.8% faster but its oversized overdraw run times
out before the last result. A fixed-only/single-level combination finishes
10.8% faster with exact fixture pixels; its gain combines both changes. A
shared single-level shortcut alone finishes 4.61% faster but enlarges the full
GXP. None changes public shader source. The strict O3 full fragment fails with
compiler out-of-memory, and an offline shader-cost tool produces no result.
Qualification uses actual device timings and pixels instead.
