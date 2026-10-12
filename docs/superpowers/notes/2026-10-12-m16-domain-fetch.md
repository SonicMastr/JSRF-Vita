# Rejected singleton vertex-domain constant fetch

Actual CPU v45 still places vertex_intermediates_supported at6.55% of sampled
PCs. A private prototype replaces the constant-enclosure loop with a direct
four-range copy when relative addressing resolves to one valid constant slot.
The remaining interval, swizzle, metadata and numerical checks are unchanged.

Paired Vita benchmarks use the29 captured JSRF bindings in both FZ modes,
verified core0 affinity and333MHz readback. Five alternating40-call rounds
preserve all58 decisions/reasons and captured input bytes (52 GPU/6 CPU).
The identical-code control gives1402731/1403952 us (-0.0870%), failing the
unchanged5% gate as expected. The candidate gives1399255/1415432 us:1.1561%
slower, also failing the gate. Both process exits are1.

Reject the prototype; no public validator code changes. The bounded captured
workload is not a generalized numerical proof or whole-game performance test.
No actual-game capture is needed for adoption of a rejected candidate. Both
private local controls, source, binaries and hashes are indexed under
Desktop/jsrf-razor; actual CPU/GPU traces remain available in v45/v46.
