# Scalar matrix batch promotion

`matrix::transform_points` (0x001BABA0) applies the current matrix to a strided
batch of points. On the Vita's scalar VFP backend, the strict Float4 arithmetic
previously selected SSE-compatible NaN payloads after every multiply and add.
Most game inputs are finite, so this repeated work is unnecessary.

The promoted path computes the original lane expression with separately rounded
float operations, `(x*row0 + row3) + (y*row1 + z*row2)`. Integer classification
checks the final four lanes. If any result is NaN, the unchanged strict helper
recomputes the vector before the store, retaining SSE payload priority and
invalid-result bits (M9-D6, M15-D13). Matrix rows and later inputs remain live
between points; descriptor fields are captured once. The SSE and NEON branches,
other matrix functions, global compiler flags and resource budgets are unchanged.

Qualification345 compared a test-first binary32 model against the original;
raw-only arithmetic failed its invalid-result case before the repaired model
passed. Actual ARM346 then passed 51,172 arithmetic/full-FPSCR comparisons and
420 alias/stride comparisons. These cover subnormals, NaN payloads, signed zeros,
overflow, rounding and writable aliases. They do not establish trapping/fault
order or asynchronous observation. All rounding modes were tested with DN/FZ
clear; their combinations with DN/FZ are not exhaustive.

The first and repeated JSRF347 runs completed 180 seconds with zero CPU vertex
fallbacks and restored device options/HUD. Whole update CPU averages were
9.894 and 9.980 ms, versus 10.598 and 10.719 ms in the preceding collision-store
controls. Independent gameplay windows have different input/geometry populations;
these observed means do not establish production FPS or statistical significance.

Promotion348 adds four permanent regression cases (49 assertions) in
`tests/game/test_matrix_batch.cpp`. They first passed the unchanged original.
With the existing transform tests, the forced-scalar runner passes 11 cases and
148 assertions. Deliberately cached rows, canonical NaNs and a fused first add
fail the corresponding behavioral checks. The portable check passes GCC, Clang,
FMA-capable GCC and ARMv7 compilation; AArch64 is skipped for its missing compiler.

The production Vita build uses the public matrix source. Its complete SELF and
ELF are byte-identical to both JSRF347 hardware runs, so another identical device
run was omitted. The matrix object's .text also matches actual ARM346. The
measured images include the separately qualified collision-store change; the
matrix promotion alone does not incorporate that private source into the tree.
Raw maximum-buffer CPU captures and matching symbols remain under
`Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v347-20261015/` and its
`v347-repeat` counterpart. `Desktop/jsrf-razor/Public-matrix348-integration/`
retains the public source, tests, negative controls and build/image equivalence.

SELF: `a6e0f7b0b4f68c673c5ba803ddfa09edf890832727760dc3a0235e775485b361`.
ELF: `8edb066c718b7f2164ad7056fdaac3040e6fad69b5900fdb7add6a8ad2e1f551`.
Matrix .text: `c82fa1d2c24a1b05a9182d09a43a6711a1a3e0f34ea8a00c97519ffa32378bff`.
Promotion seal: `1e60c46909a0e510b4b9f540e5ff6b0ff05f83841b0318003dc5663b7bb9926d`.
