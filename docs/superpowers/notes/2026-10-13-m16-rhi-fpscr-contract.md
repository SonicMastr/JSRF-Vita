# Renderer proof comparison flags

The 5% performance gate mentioned below records the historical experiment's
decision. The user subsequently removed that minimum: a measured CPU saving
may be accepted below 5%. Numeric qualification and regression checks still
apply. This does not change the rejection of the slower specialization below.

The grouped vertex-domain proof executes on the host renderer thread.
`host_common/render_loop.cpp` calls the GLES2 backend, which uses
`native_vertex_bindings_supported` to choose a GPU program or the original
fallback. These consumers read a boolean and a reason; they do not read the
proof's final floating-point comparison flags. Guest execution has its own
thread-local CPU and floating-point preparation. The shader snapshot's
preliminary proof can run during guest-side creation and stays unchanged.

[Arm AAPCS32 section 6.1.2.1](https://github.com/ARM-software/abi-aa/blob/main/aapcs32/aapcs32.rst#6121--vfp-register-usage-conventions)
allows FPSCR condition flags to change across function calls. They describe
the last comparison, rather than rounding controls or cumulative exceptions.
An explicit `fegetenv` can observe them, so the ruling depends on the audited
callers. Searches of the current production renderer/driver source found no
such downstream reader; closed SDK code was not exhaustively audited.

The renderer-only qualification contract therefore ignores bits 31:28 when
comparing the generic proof's final environment with a specialized proof.
Every other bit and errno must still match, including rounding, FZ/DN, QC,
exception status and controls. Preserve numeric operations, result/reason,
first rejection, constant and input domains, fallback/output bytes, worker
transport/restore and all memory/lifetime limits. The integer program selector
still has a whole-FPSCR no-effect check. Production performs no masking,
clearing or synthetic flag restoration.

The first earlier specialization failure differs only in NZCV, but it stopped
the corpus early. That observation cannot qualify later cases. Rerun the full
strict and production corpus, both FZ states, rounding modes, sticky seeds and
exceptional values, then require the unchanged 5% combined admission/fallback
gate and actual JSRF checks. The fused scanner's final full-environment pass
still saved only 2.04% and remains rejected. No candidate is adopted by this
contract clarification, and guest floating-point semantics are unchanged.

The complete requalification has now run on the devkit. Each strict original,
strict candidate, production original and production candidate completes all
59,104 semantic checks: 9,248 selectors, 40,832 admissions, 7,168 interval
checks and 1,856 combined checks. Both FZ states, rounding/sticky seeds and
exceptional inputs retain every required non-NZCV bit and errno. The original
production placement control fails the expected 5% speedup gate.

The production specialization also fails that gate: its combined original
cost is 2,903,767 us and candidate cost is 3,102,663 us, about 6.85% slower.
Its semantic pass followed by the performance failure is the recorded terminal
failure; the application is absent afterward. This candidate is rejected and
has not been integrated into JSRF. Full logs, controls and matching frozen
executables remain under Desktop/jsrf-razor/JSRF-Razor-hot-proof-nzcv-*-v1-20261013.
