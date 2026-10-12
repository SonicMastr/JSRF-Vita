# Bounded small-draw GPU coverage

This extends the experimental VitaGL/GLES2 path in M16-D3. It does not enable
GPU vertices by default or establish complete NV2A coverage or production FPS.

## Rejection diagnosis and proof

The 29 captured bindings previously admit 25 draws with the qualified RCC
policy. Case 17 rejects an exceptional constant. Cases 20 and 23 reject RSQ
intermediates, even when evaluated one vertex at a time. Case 27 instead has
16 individually safe vertices; its combined range rejects at instruction 26.
All four-vertex subranges pass the original proof. No numeric limit changes.

Keep the ordinary scan, then retry failed draws of 5-32 vertices as at most
eight four-vertex subranges. Leaves are too small to retry again. Every leaf
rechecks bindings, intermediates and point-size requirements, with the same
FPSCR policy and immutable source. A failed leaf restores the original group
diagnostic. No draw submission, allocation, shader source or cache key changes.

The new behavioral test fails three admissions before implementation. It then
passes for 16/17/32 vertices, rejects larger draws under the unchanged budget,
and rejects late zero divisors and negative point outputs without changing
source bytes. Targeted Windows x64 checks pass 19 cases / 4,770 assertions;
GCC and Clang each pass 76 / 34,809. The native GLES2 host builds warning-free.

Hardware comparisons cover all 29 captured bindings under both RCC policies
and both FPSCR.FZ settings: 116 decision/reason/source checks pass. Only case 27
changes. Conservative coverage is 18 rather than 17; qualified coverage is
26 rather than 25. Other decisions and failure diagnostics remain exact.
Focused VitaGL rendering of the newly admitted case passes 24 assertions
with max 0/255 RGB difference against the owned CPU fallback. This is a focused
pixel check, not a new complete 29-case image replay or whole-game image proof.

## Measured cost and current limits

Both variants increase local CPU cost. A factored range-check variant measures
3,456,461 / 3,548,003 us for original/candidate qualified admission plus native
fallback (2.65% slower). The retained ordinary scan with bounded retry measures
3,469,940 / 3,559,680 us (2.59% slower). Each uses three alternating rounds of
twenty passes over the corpus, pinned caller core 1 at ARM 333 MHz, separately
under FZ0/FZ1. Native kernels are bound by exact microcode before timing.
The retained variant preserves the common scan and simpler failure boundary;
it is a coverage extension, not an optimization or performance-gate pass.
No pacing, watchdog, precision or performance threshold is relaxed.

Actual JSRF v22 reaches frame 2998 / `run-for elapsed` with 86,227 GPU draws and
9,575 CPU fallbacks. Guest peaks remain 100,737,024 reserved / 93,237,248 committed
bytes. Application absence and exact restored configuration are verified; the
next GPU run's prior-configuration readback matches the CPU run's original.
This longer route differs from earlier 40-second runs, so its aggregate draw
totals cannot establish the new path's contribution or a speed improvement.

The startup PFT fails conversion with missing scheduler events; its logs and
original watcher failure remain. Supplementary captures use the same running
game and matching executable. The PFT request initially says late-title, but
it arrives after frame 2851: label the actual capture garage. It has 6,270 named
records / 661 names, three unresolved and ten native errors, at 179.724 ms for
a 50-ms request. A separate garage PC capture after frame 2881 has 57,411 samples,
2,569 unresolved, 16 ambiguous and 11,176 module-only over 763.480 ms for a
500-ms request. These partial traces do not qualify full-frame costs or FPS.

Artifacts, source identities, matching SELF/ELF, failed logs and reports are
retained under Desktop `jsrf-razor`, including
`JSRF-Razor-refine-small-benchmark-v{1,2}-20261011`,
`JSRF-Razor-GLES2-refine-small-v{1,2}-20261011` and
`JSRF-Razor-GLES2-GPU-vertices-v22-20261011`. The separate v23 GPU route uses
its own binary and trigger at display frame 3060 to reach the garage.
It completes normally through frame 2998 with the same GPU/fallback counts
and guest peaks as v22, and its configuration readback matches exactly.
The 15,431,564-byte SGX loads with zero native errors/warnings; GUI replay is
unverified. PMON still fails the missing Vertex/Fragment Processing Job Active
correlation. Raw files, matching symbols, source identity and failed diagnostics
remain separate from CPU trace qualification and are linked in the trace index.

The first v2 pixel configure mistakenly targeted the v1 build folder and was
rejected by CMake's source-directory check before linking. The corrected build
and device run pass; the failed configure is retained separately. Original
v1/v2 executables, source and rendered reports remain distinct.

Next reduce measured interval/admission work, qualify matched observer-free
route timing and broader pixels/hash/audio, and continue remaining NV2A domains.
The exceptional constant and two RSQ rejection domains remain explicit native
CPU fallbacks. Production memory/FPS gates and milestone review/PR stay open.
