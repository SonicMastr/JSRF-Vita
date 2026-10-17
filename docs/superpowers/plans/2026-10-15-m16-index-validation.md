# M16: bounded index scan experiment

1. Test every byte alignment, vector/tail boundary, each invalid lane, zero
   vertices, and the 65535/65536 vertex boundary against a scalar oracle. Include
   exact allocation-end reads under a sanitizer. Observe the missing-helper red.
2. Implement the helper and integrate it only after the existing structural
   checks. Run the focused helper and frame-validation tests warning-free.
3. Build the Vita image through the existing build script, inspect the ARM code
   for unaligned vector loads and bounded tails, freeze source/SELF/ELF identity.
4. Run actual JSRF via host0, capture CPU at maximum size/high rate, compare
   validation scopes and frame population with the control. Preserve all traces
   under Desktop/jsrf-razor and record limitations before any adoption decision.
