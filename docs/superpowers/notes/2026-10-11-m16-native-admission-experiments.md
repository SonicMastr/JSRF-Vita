# Native admission experiments

Actual JSRF v22 garage samples select interval admission as a performance
target: `vertex_intermediates_supported` accounts for 8.65% of PC samples and
`native_vertex_bindings_supported` for 6.80%. These are partial sample shares,
not function durations or full-frame costs. Its matching captures and errors
are recorded in the [small-draw note](2026-10-11-m16-small-draw-coverage.md).

## Exact endpoint multiplication

The first private candidate reduces four double endpoint products to two
when one operand's endpoint bits are identical. It preserves first-product
ordering, signed-zero ties, outward rounding and every numeric limit. Checking
bits rather than floating equality prevents FZ from hiding differing endpoints.

The same-code device control fails the unchanged 5% combined admission/native
fallback gate: 3,562,800 / 3,530,981 us. The candidate also fails at
3,594,538 / 3,555,923 us, about 1.1% lower. Three alternating rounds run twenty
passes of 29 captured bindings, separately under FZ0/FZ1 and both RCC policies,
at ARM 333 MHz with only the caller pinned to core 1. Exact native kernels are
bound before timing. All 116 captured decisions/reasons/source checks match;
41,472 additional MUL/MAD/DP4/DST boundary checks match the independent original
domain implementation, including exceptional endpoints and point requirements.
The candidate stays private; no public arithmetic implementation changes.

## Straight-line interval proofs

A private generator decodes the complete microcode of the same 29 bindings
(18 distinct programs) and compiles each instruction sequence into native C++.
The first layout inlines fetch and arithmetic helpers. It retains the original
range checks, instruction ordering, dual reads/writes, masks, relative addressing,
point rules, diagnostics and rounding. Exact complete microcode selects a bank
entry before timing; the probe holds every immutable snapshot for its lifetime.
This probe's pointer registrations are not a production ownership API.

All 116 captured checks and 75,168 generated-program boundary checks match the
independently frozen original. The boundaries vary all input/constant ranges,
point requirements, RCC policy and FZ mode. Fully inlining the proofs produces
1,545,631 text bytes plus 260 BSS bytes in the proof object. Qualified combined
admission/fallback is 3,567,989 / 4,044,163 us: 13.3% slower, and the unchanged
5% gate fails. This layout is rejected. Large native code alone is not a gain
on Cortex-A9; code locality and whole-host memory remain explicit gates.

Further layouts also preserve all 116 captured and 75,168 boundary checks but
fail the 5% gate:

| Layout | Proof object text bytes | Qualified original / candidate us |
|---|---:|---:|
| Shared opcode arithmetic and range validation | 893,725 | 3,564,885 / 3,675,328 |
| Shared fetch and duplicate-body removal (18 programs) | 206,469 | 3,554,610 / 3,595,124 |
| Compact immutable instruction metadata and shared evaluator | 57,352 | 3,568,872 / 3,492,212 |

Object text includes read-only bank data. The compact metadata variant improves
its local combined cost by about 2.15%, but remains below the gate. Metadata
validation stays at each instruction's original position, retaining failure
precedence. These measurements do not support adopting a straight-line bank or
a new ownership API. No AOT code, bank, compiler setting or additional memory
reservation is enabled publicly here.

## Outward steps and source-vector validation

A private outward-rounding candidate uses an integer float32 bit step only
for normal-to-normal transitions. Zero, subnormal, nonfinite and exponent-edge
transitions retain libc. All 116 captured and 41,472 domain boundary checks
match; 4,080 step checks also match result bits, errno and FPSCR exception flags
under both FZ modes. Qualified combined cost is 3,536,165 / 3,458,243 us,
about 2.20% lower, below the unchanged 5% gate. It is rejected.

A private NEON source-validation candidate deinterleaves four lower/upper
range pairs, classifies integer bits and compares only normal/zero endpoints.
Any exceptional endpoint retains the original entire scalar validation.
All 116 captured and 76,192 boundary/mixed-lane checks match, including errno
and FPSCR exception flags. Qualified combined cost is 3,532,205 / 3,591,583 us,
about 1.68% slower. It is rejected. Neither candidate changes public code.

The separate `JSRF-Razor-domain-{outward,neon}-candidate-v1-20261011` packages
retain sources, build logs, matching SELF/ELF, console output and hashes.

## Remaining RSQ fallback diagnosis

Read-only original-interpreter prefix probes observe the RSQ source before
the instruction, rather than infer it from the conservative enclosure.
Case 20 has 788 normal, positive operands ranging from 0.00583400438 to
1.00039721. Case 23 has 286, from 0.0173415933 to 1.0000509. Neither has
zero, subnormal or nonfinite root operands. Zero-multiplication substitution
does not explain these actual draws.

For the first vertex of each case, ARL produces exact singleton integer
addresses. The admission enclosure first loses major precision at SLT/SGE:
it always reports [0,1], even when its input ranges determine the comparison.
That false choice spreads through the normal calculation and makes the squared
length enclosure include zero. This is distinct from the additional loss of
correlation when 128 different vertices share one range.

The comparison refinement determines true/false only for ordered, separated
finite ranges. Equality remains false for SLT and true for SGE. Subnormal
endpoints are identified from integer bits and retain [0,1], so host/GPU FZ
cannot turn a definite comparison into an unsafe admission. Every existing
headroom, outward rounding, divisor/root guard, group limit and fallback stays.
An offline replay admits all 1,074 individual vertices after this refinement,
but still admits no 128-vertex group in either draw. Groups of four admit only
19/197 and 4/72. These observations do not justify a per-vertex production
proof or claiming the large draws now execute on the GPU.

## Comparison qualification

The synthetic tests first fail eight assertions against the old enclosure.
The refinement passes Windows x64's 17 focused cases / 282 assertions, including
actual backend pixels and counters. GCC, Clang and GCC/FMA portable checks pass;
ARMv7 compiles warning-free. AArch64 remains unavailable.

The actual Vita probe passes the 20 endpoint assertions independently under
FZ0 and FZ1. Its two GPU cases pass 1,229,326 assertions. All 29 captured binding
images match their independently lowered CPU references at maximum RGB error
0/255, retaining 26 GPU draws and three CPU fallbacks. Four additional synthetic
SLT/SGE true/false-complement chains through RCP produce the expected white
pixels, matching CPU reference pixels with four GPU draws and zero fallbacks.
The vertex compiler remains O1/math0/precision0/integer1. Sources, build logs,
profiles, reports and binaries are frozen in
`JSRF-Razor-GLES2-comparison-v1-20261012` under Desktop `jsrf-razor`.
SELF SHA-256: `55feec8773ad57f2e94c5ba3c6ac4c9b3a5d3890a03291b69504dd9d61105b17`;
matching ELF: `6cb06a75e106f6d801cc54ed6e1e3df188662ab1163b66d9daab2f0fa4717f04`.
The flushed device report and terminal launch exit zero prove completion;
the final TTY result line was not retained during teardown.

This extends conservative comparison precision. It is not a whole-game
performance qualification. A separately frozen actual JSRF CPU profiling
run v24 fails during a maximum-buffer transfer. Its same-binary minimum-buffer
retry v26 reaches frame 2998 and retains named PFT and PC exports with their
limitations. See [CPU transfer qualification](2026-10-10-m16-razor.md#bounded-cpu-transfers-2026-10-12).
The previous v22 CPU and v23 GPU packages retain their independent matching
binaries. No new GPU-frame capture is established by this CPU-only retry.

Sources, SELF/ELF, build logs, raw device output, hashes and failed gates stay
under Desktop `jsrf-razor`, with `JSRF-Razor-domain-products-{control,candidate}-v1-20261011`
and `JSRF-Razor-domain-aot-candidate-v1-20261011` as separate experiments.
The full GPU/NV2A goal, actual JSRF qualification, production memory/FPS,
pixels/hash/audio, other-platform integration and milestone review/PR remain open.
