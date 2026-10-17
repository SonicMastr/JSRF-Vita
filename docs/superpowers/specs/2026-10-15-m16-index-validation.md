# M16: index validation on Cortex-A9

CPU283 source/ELF identity proof attributes 86.875% of validation samples to
the index scan; see the frame-validation-cost note. Existing compiler-generated
NEON requires a 16-byte-aligned pointer. FrameList ranges and first-index
offsets do not guarantee this alignment.

Use a byte-addressed, bounded uint16 index helper. Preserve the checked draw
subrange, all structural checks, their error precedence and arbitrary byte
alignment. Never read before or beyond the requested index bytes. Compute a
maximum over eight lanes with unaligned NEON byte loads on little-endian ARM;
reduce once, then check a scalar tail. Other targets retain a portable scan.
When vertex_count exceeds UINT16_MAX, all possible indices fit, so no scan is
needed after structural bounds have passed. Empty ranges pass.

This is structural validation, distinct from removed numeric vertex admission.
No CPU vertex callbacks, GXM intervention, thread or resource-budget changes.
Unit comparison and allocation-boundary tests precede implementation. Verify
the actual ARM instruction sequence and an actual JSRF CPU capture with matching
SELF/ELF. A private performance trial is not adoption or whole-game coverage.
