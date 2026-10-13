# M16 draw-local constant query cache

Status: private trial, not a default or production qualification. The active
renderer remains vitaGL/GLES2. Stable 60 FPS is unproved.

## Why this change

CPU121 still spends substantial time in vertex admission/setup. The interval
proof repeatedly encloses relative constant reads for groups of one draw,
although the draw's owned constants do not change. Earlier lazy block summaries
were rebuilt within each proof and gained only 1.80%, below the local gate.
This trial tests reuse across proofs of the same immutable draw table.

The source contracts are [native binding admission](../../../libs/rhi/src/native_vertices.cpp)
and [interval propagation](../../../libs/xshader/src/vertex_domain.cpp), under
[M16-D3](../specs/2026-10-10-m16-cortex-a9-design.md). Earlier
[producer/scratch experiments](2026-10-12-m16-producer-and-scratch-pipeline.md)
record the per-proof block rejection.

A read-only observer on the 29 captured draws records 1,771 queries over
32,023 rows. A 16-bucket, two-entry cache predicts 570 hits and 13,658 avoided
row visits (42.65%). That census includes one-row queries; the implementation
leaves those uncached because a direct read is cheaper. The census is a reuse
estimate, not timing evidence or an actual-game capture.

## What is cached

Each native binding invocation owns a stack context referring to its immutable
constant ranges. Exact signed `(lo, hi)` keys retain the original scalar fold's
four raw ranges, before swizzle and negate. Two entries per bucket use recent
and older positions. A miss runs the original row order, including out-of-range
zero unions and the earliest endpoint on signed-zero ties.

This does not cache admission verdicts, inputs, transformed vertices or GPU
uploads. Every instruction still executes the original interval arithmetic and
guards. The small-draw recursive proof receives its own table and context;
nothing persists into another draw, frame or thread. No TLS, global registry,
heap allocation or main/CDRAM copy is added by the query cache.

The RHI has already classified all bound constants as normal or signed zero
before creating the table; unbound rows start at zero. A general proof context
instead builds an integer unsafe-row prefix. A query containing a nonfinite or
subnormal endpoint executes the original comparisons every time. This preserves
NaN/denormal FPSCR side effects even when an earlier fold returns normal bounds.
Binding bounds, numerical admission, queue, clock and pacing limits stay unchanged.

## Local device evidence

The replay runs on core 1 at the existing 333 MHz, with alternating original
and candidate timing order, FZ off/on and both RCC qualification modes. Source
bytes, decisions and first rejection reasons remain identical. Qualified
coverage stays 26 GPU / 3 CPU draws; unqualified coverage stays 18 / 11.

| Qualified replay | Original us | Candidate us | Raw reduction |
|---|---:|---:|---:|
| Identical uncached control, FZ modes combined | 33,101,787 | 34,442,328 | -4.05% |
| Cache candidate, FZ modes combined | 33,330,097 | 29,897,154 | 10.30% |

Both runs pass 92,926 checks. The control fails the unchanged 5% gate; the
candidate passes. Placement still affects cost, so this is a local replay
result rather than an isolated causal percentage or game FPS improvement.

Another 102,802 checks pass with unchanged candidate bodies: warm relative
queries, changing input ranges, signed zeros, collisions, out-of-range reads,
reversed/empty ranges, quiet/signaling NaNs, subnormals and all actual draw
bindings. Raw fold checks compare endpoint bits, sticky FPSCR and errno;
complete proof checks compare full FPSCR, errno, decisions, reasons and source.
Both FZ and RCC modes are exercised. The additional run deliberately records
zero timing totals and makes no performance claim.

The three local packages each verify 21 files under
`Desktop/jsrf-razor/JSRF-Razor-constant-query-cache-*`, including own SELF/ELF,
source, build and console evidence. Captured draw data stays outside the repo.

## Actual JSRF qualification

CPU123 completes run-for with application absence and exact configuration
restoration. Its own-symbol capture contains 339,179 samples and 1,311 resolved
functions over 534.68 ms at 333 MHz. Two complete render scopes, each with 565
uploads and 21 CPU fallback calls, take 183.165 / 195.364 ms. Mean render is
189.265 ms, admission/setup 103.473 ms and passes 75.156 ms.

Logged frame 2401 is 5.27 FPS versus CPU121's 5.63. CPU121's captured means
were 165.480 ms render and 87.853 ms admission/setup with different draw counts.
These are unpaired windows: the newer result is worse, but cannot isolate the
cache's causal effect. It does not establish a game gain or qualify adoption.
The cached proof and its two fold helpers total about 7.79% of PC samples;
binding admission is 7.91%. Sample shares are not exclusive timings.

CPU123 and separate GPU124 keep the same query/domain bodies, inherited
private CPU-keyed dispatch cache and worker-completion policy. Both builds
are warning-free and frozen with their own symbols/source before reuse of the
shared build directory. GPU124 completes run-for with audio active, application
absence, exact configuration readback and HUD restoration. Its display-frame
2460 SGX contains 27,260,620 bytes; native loading reports zero errors and
warnings. SQLite GPU export is unsupported and GUI replay/pixels remain unverified.
The actual packages verify 414 CPU / 643 GPU files. Query, native binding,
dispatch, renderer and vitaGL archive bodies match between them.

The CPU Razor breakpoint monitor exit is recovered; the guest exit code is
not independently observed.
Neither actual run reports a named fallback guard failure. The private pointer
`Desktop/jsrf-razor/Constant-Query-JSRF-Captures.md` links both raw captures,
their own symbol SELF/ELF, source, archive, shader cache and qualifications.
The preferred CPU92/GPU93 and scanner CPU98/GPU99 captures remain unchanged.

Image/hash/audio, Console Size memory, wider game coverage and sustained
59.94 Hz remain required. Earlier CPU112 exit 3 and the GPU118 kernel cause
remain unresolved; this cache does not claim to fix them.
