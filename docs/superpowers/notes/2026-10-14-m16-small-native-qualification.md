# M16: actual-input native draw qualification259

Actual JSRF on the Vita now supplies the previously missing complete inputs for
the exact tiny-draw experiment 258. This is a dedicated test image, not a new
performance comparison or a production route change.

The on-device fixture compares the existing complete native CPU lowerer with
the same lowerer using the interpreter, on 80 actual draws from frames 1321..1328.
All 2,560 comparisons pass: four rounding modes, FZ on/off, DN on/off and clean/set
exception status. Full outgoing FPSCR, including NZCV, and errno match exactly;
output bytes, resulting draw metadata, reasons and represented input remain
equal. There are no seed, owner-restore, setup, I/O or population failures.
Incoming NZCV is clear in these 32 seeds; this is not an exhaustive state/input
qualification. Native execution is checked against the exact full-program
registry entry, not merely a non-null pointer or a shader prefix.

Unlike the earlier host packets, these actual inputs include the complete
48-byte index allocation and all eight texture-scale words. Every selected draw
uses 24 indices forming four quads within 16 vertices; the actual texture scales
are all 1.0. These are observations, not synthesized substitutes. Full private
source records and per-seed status/output results are retained outside Git.

## Whole-call effects and batching evidence

All 80 successful complete CPU-route `draw()` calls preserve observed FPSCR
`60000014` and errno 0. This boundary includes common program/state/uniform/
upload/submission work after lowering. The earlier 258 observation of
`60000014 -> 80000014` brackets only lowering; it does not describe this complete
call boundary. These 259 observations are not a paired original-GPU-route
comparison, do not cover clean incoming exception status at the complete-call
boundary, and grant no additional numerical exception or state restoration.

Frozen ARM disassembly identifies an existing downstream flag writer:
`Sampler` equality compares LOD bias with `vcmp.f32` at ELF address
`0x8167ee14`, reached by the shared texture-binding tail. Equal finite biases
produce the observed NZCV bits. This explains how a lowering-stage difference
can disappear later, but the comparison is cache/data dependent and later SDK
calls are not transitively established. It cannot justify general route parity,
cold-cache/error paths or ignoring sticky status bits. The full source/binary
audit and its limits are retained in `experiment259/agent-structural/status-boundary259.md`.

The actual command census finds two compatible five-draw runs in every observed
frame: 64 compatible adjacent edges across 80 selected draws. Every edge compares
named normalized pipeline, program, texture, sampler, combiner, pixel,
vertex-uniform and viewport state within one pass. An intervening unselected draw separates the two runs. Non-draw commands
and other draws break a run; their ordering is preserved. This supports a concrete batching experiment with a conditional
ten-to-two submission ceiling. It does not establish an implemented or visually
equivalent batch. Lowered output ownership, index rebasing, order, resource
lifetimes and actual GPU results still need validation; no command gap may be
crossed just because shader identities match.

## Evidence, capture quality and closure

The259 warning-free Vita build preserves the public 255 source hashes and uses
the existing VitaGL renderer. Numerical seeding/restoration exists only in the
isolated test fixture in private mode 2. The production renderer has no numerical
state setters and its routing is unchanged.

Matching artifacts are under
`Desktop/jsrf-razor/JSRF-Razor-GLES2-native-qualification-v259-20261014`:
`numeric259.jsonl`, `console.log`, `experiment259`, `CPU-pc-sample`, `CPU-pft`,
`jsrf-native.elf`, `eboot.bin`, and `images/frame_1329.bmp`. The probe visibly shows
the title menu over the city scene; a single image does not prove parity.

Both CPU acquisitions complete with max buffers. Their coverage is poor:
PC has 431,980 process samples, 314,088 unresolved and 13,670 ambiguous; PFT has
only 86 named timed records, one warning and 18 native loader errors. Neither is
used to claim a new speedup or renderer timing. Raw traces and own symbols remain
available for inspection. No GPU trace was acquired in this numerical trial;
the existing GPU workflows and earlier trace packages remain available.

The first capture waiter expires before its qualifying frame and makes no
capture attempt; the subsequent owned attempt acquires both traces. A later
debugger-recovery guard observes `STOP_REASON_NOTHING` and makes no Resume call.
Both failures are preserved. The application reaches configured `run-for elapsed`,
becomes absent, and the options readback matches the saved configuration. The
Razor breakpoint ends the monitor with -1; the guest exit status is not observed.
The wrapper completes its HUD/mode restoration routine; only the options have
an independently compared pre/post readback.

Frozen SELF SHA256:
`b12c45843238542a3e66eb2a666722bd73dfc989a5db1e32f034bd0addb030d2`.

Frozen ELF SHA256:
`a63e156c055c08681a3aaab78cb9b4b24ae4022422e87c0328c0e1f5bbfac63e`.

This closes the actual-input A9 native-versus-interpreter gap for this bounded
population. Original-GPU-route status/output parity, image comparison, batching
and larger-group net CPU costs remain separate work. The prior 258 saving is
documented in [the measured result](2026-10-14-m16-small-native-draw-result.md).
The [whole admission investigation](2026-10-14-m16-admission-investigation.md)
continues to determine the larger targets.
