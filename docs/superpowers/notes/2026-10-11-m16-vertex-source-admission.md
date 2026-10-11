# Vertex source admission on Cortex-A9

The actual JSRF GLES2 CPU v5 rendering trace attributes 16.688 ms exclusive
to `vertex_intermediates_supported` in its partial 205.638 ms window. Admission
checked an initializer-list copy of A/B/C on every instruction, including unused
zero operands. It also converted fetched float32 endpoints to double through
`Bounds::rounded`, whose returned range was discarded.

Admission now validates only fetched operands, before either unit writes
registers. Source endpoints already have float32 representation, so their
validation uses float32 finite/order/headroom comparisons directly. Operation
results retain the existing double arithmetic and outward rounding. Temporary
sources still validate: a successful approximate result can cross the headroom
during outward rounding and require fallback on its next use. Static validation
of all source metadata, including unused operands, also remains unchanged.

The bit domain, group size 128, point-size checks, reasons and CPU fallback
remain unchanged. This adds no allocation, stream expansion or CDRAM copy.

## Vita measurements

Private baseline code freezes both the current NEON RHI binding scanner and
the interval checker from `72218d8`. Both implementations execute in one
process over the same 29 captured JSRF bindings at the reported 333 MHz ARM
clock. Each case has ten warmups and 200 calls in three alternating rounds.
Reasons, decisions and source bytes must agree; the performance gate requires
at least five percent less aggregate admission time.

| Version | Frozen current us | Candidate us | Outcome |
|---|---:|---:|---|
| Unchanged-code control | 6,731,873 | 6,705,231 | Improvement gate fails as expected |
| Used sources only, first run | 6,738,580 | 6,392,994 | 5.13% improvement |
| Used sources only, repeat | 6,695,317 | 6,378,392 | 4.73%; below gate, superseded |
| Used sources plus direct endpoint validation | 6,757,650 | 6,205,301 | 8.17%; passes gate |

The final candidate preserves all 17 GPU admissions and 12 CPU fallbacks.
On-device differential checks also preserve exact reasons across 45,696
opcode/source/range/temp/point combinations in both FPSCR.FZ modes. These cover
signed zero, subnormal and normal endpoints, reversed intervals, NaN, infinity
and headroom. Another 3,200 mixed unaligned FLOAT1–4 cases and 5,120 UBYTE4 cases
cover attribute padding and group tails. These are finite test corpora rather
than proof of every possible program.

Quick desktop vertex checks and the incremental portable compiler checks pass;
AArch64 is explicitly skipped because its compiler is absent. A regression
checks unused operand metadata and the normal reciprocal whose outward result
requires fallback when subsequently read from a temp.

The captured-binding result measures CPU admission only. Whole-game FPS,
complete numeric coverage and production memory qualification remain open.
Frozen executables, matching ELFs, hashes and console logs are retained in
`Desktop/jsrf-razor/JSRF-Razor-domain-used-{red-v1,green-v1,green-v2,green-v3}-20261011`.
The below-gate green-v2 run exits with the performance failure after passing its
decision checks; it is preserved as a failed experiment.

## Actual JSRF candidate

The v7 actual-game GLES2 profiling run completes through guest frame 2398 with
34,029 GPU vertex draws and 22,389 CPU fallbacks, matching the previous run's
counts. Guest arena peaks remain 100,737,024 bytes reserved and 93,237,248 bytes
committed, highest end `0x08640000`. The owned application is absent after
`run-for elapsed`; the prior configuration is restored and read back exactly.
The monitor's deliberate Razor software-breakpoint exit `-1` is recovered
after these checks; the game's process exit code is unobserved.

`Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v7-20261011` holds the matching
SELF `490915DE4798CC5B1D2080C68273DC006705D1AA749B5E539B55D828160D740B`
and ELF `0BEF3C5A92749E895327D7BF522CF0FB6D161C58311D460029DB1EB8EEDF0A00`.
Startup PFT contains 108 named timed records / 43 names; late-title contains
216 records / 125 names in 444.433 ms, with two unresolved records. Each
capture has one frequency warning and ten native loader errors. Dropped
callgraph fragments make these partial observations; retain their raw RZR,
native logs and quality reports. Their timings cannot establish a game-speed
comparison with v5/v6. The separate clean-native-loader GPU v4 SGX/PMON remains
available with its own symbols; GUI/replay qualification stays open.
