# M16 auxiliary vertex outputs and intermediate-domain admission

## Output interface

The pure GLSL emitter optionally appends oPts/oB0/oB1 output parameters.
The ordinary signature/source remains unchanged. Back colors share the
front-color NaN-to-one and [0,1] clamp (M3b facts section 4); points stay raw.
Both forms preserve output resets, all 15 masks and dual-issue source/result
ordering. CPU VertexOut stays 116 bytes; no widened geometry stream is used.
Exporting these values does not implement point-size rasterization or
two-sided lighting selection. The current raster contract is unchanged.

Four ordinary MOV/DPH/DST/ARL source fixtures have byte-identical output
before/after the opt-in interface: concatenated SHA-256
`bf71014119343dfdbf2fa4509daf267c7eb764428be5d85e445eb2dcf4e5415e`.
GPU tests observe auxiliary
values through the explicit signature. For a CPU reference, the test maps
back colors to D0 and points to T0: outputs cannot be source operands (facts
section 3), these registers do not alias r12, and their masks/reset/clamp
classes match. This is test-local, not a production ABI change.

## Retained counterexample

RCP of finite constant zero writes infinity into r0; ADD(r0,-r0) writes NaN
to a back color or point output. The preliminary binding-bit check admits
zero. The raw PC GPU probe failed 12 pixel assertions: each back-color lane
encoded 128 instead of 159, and each point NaN-classification lane encoded
0 instead of 255. The existing 2/255 tolerance was unchanged.

Vita Console Size mode 0, host0 probe v4 passed the same counterexample and
finite auxiliary cases: 40 cases / 1,780,738 assertions, 28 filtered cases.
Observed vertex compiler profile was O1/math0/precision0/integer1; fragment
profile remained math1. This platform difference disproves portable
exceptional-intermediate admission based on finite bindings alone.
Frozen synthetic SELF SHA-256:
`8598c6901c8a228ee21bb318b03faf55162f7bfbdf60484340ab149582924c6b`;
matching ELF:
`060c8df300b05d254a5b94f283f3e533cd52d058ddf1a55342e27cc79432c61e`.
Private evidence is `vertex-exports-frozen-v4`, its identity JSON and
`vertex-exports-device-console-v4.log` under the M16 profiling folder.
The failing PC log is retained as `vertex-exports-x64-tests.log`.

The regression now checks explicit admission rejection and CPU semantics
instead of asserting portable direct-GPU behavior outside the admitted
domain. An actual owned renderer test also requires white NaN-to-one pixels,
one counted CPU fallback and no GPU admission, against an independently
lowered owned CPU frame. The raw failure was not waived or concealed.

## Grouped admission guard

The pure xshader range walker models source swizzles/negation, shared input
and constant slots, masks, r12, paired MAC-to-r1 suppression, pre-write ILU
sources and ARL/relative-address bounds. It tracks all implemented MAC/ILU
operations and every evaluated arithmetic step, not just final outputs.
Identical DP3 operands retain their nonnegative square correlation. Ranges
are rounded outwards after float32 arithmetic; exponent overflow/underflow
branches and uncertain power domains conservatively retain CPU fallback.
Potential subnormal divisors/root/log operands reject because GPU FZ may
turn them into zero even when the CPU intermediate remains finite.

The owned GLES2 gate builds ranges during its binding scan, once per group
of at most 128 vertices. Constants are copied only into an on-stack range
table, no extra CDRAM transfer or widened vertex payload. Shader creation
tests the full +/-2^62 preliminary binding envelope once; qualifying programs
keep the existing bit scan and avoid per-draw range construction/propagation.
Group tails, unaligned FLOATn padding, normalized bytes, chained overflow,
relative out-of-range zero, paired ARL and the exceptional counterexample
have targeted regressions. Source bytes remain immutable.

This is a conservative engineering guard under the mathematical helper
policy, not a hardware error-bound proof. Special-function range estimates
include four outward float steps; these do not claim a documented universal
GPU approximation bound. Denormal arithmetic elsewhere, contraction/rounding,
raster-tail overflow and complete image/hash/audio qualification remain open.
GPU vertices are still experimental and disabled by default. No game FPS
gain or fresh Razor capture is established by this checkpoint.

## Owned fallback/device qualification

Final Console Size mode 0 host0 probe v5 passes 22 selected cases / 289
assertions, with 65 cases outside its focused filter. It runs pure GLSL
interface/range tests, owned payload tests and the actual GLES2 exceptional-
intermediate fallback pixel/counter test. Finite auxiliary GPU arithmetic
remains qualified by the separate v4 probe above. The fallback test does not
claim those rejected instructions executed on the GPU.
Frozen v5 SELF SHA-256:
`b35df7c6cf0a1a6d5ed44955296bb863f5485f5bcd49e2f57c3f708f4fdfcc69`;
matching ELF:
`37a988ed1d4c22d05dc9b4a8b5bb6db2c91d0ec3dbd693ee346f90c4af7aa8b3`.
The exact sources, source digests, frozen binaries, console and compiler
arguments are retained privately alongside `vertex-exports-frozen-v5`.

Windows x86/x64 each pass 38 selected cases / 3,674 assertions on the final
code, including actual finite GPU exports and owned renderer fallback pixels.
The portable check passes GCC, Clang and GCC/FMA tests and compiles ARMv7;
AArch64 remains unavailable. Normal and Razor native host builds pass with
their default native-GXM shader bank setting empty. These builds enable no
new production renderer and are not game parity/performance qualification.
