# Specialized native game entries: private experiment285

The requested outcome is lower JSRF CPU cost on Vita while retaining VitaGL,
GPU-only vertices and existing capture workflows. CPU283 names run_game_row
at4.745% of process PC samples, alongside store32 at6.032%. Neither percentage
is a full caller-subtree or frame duration.

Each game override already knows its portable function, guest convention and
CallShape at compilation. The generic bridge reloads this metadata and calls
an adapter indirectly. Experiment285 specializes the existing keeper/switch
operation for each selected function, allowing ordinary constant propagation
and a direct host call. It retains the normal registration first, then replaces
that selected slot, preserving clear_overrides ownership and selection policy.
The effective list includes317 public rows and the existing private sorter186,
318 total. Preprocess both actual and specialized lists to check every address,
function and convention before deployment; do not silently omit private rows.

Retry286 corrects285's omitted sorter. All318 metadata rows match, and5120
whole-state cases pass including a nested native entry. Its executable text
grows152,326bytes; .bss size stays unchanged. The initializer section moves from
0x81A70000 to0x81A90000 to avoid overlap with unwind metadata. This changes code
layout without increasing configured memory budgets. Footprint and placement
are part of the comparison; they cannot be hidden as a free optimization.

M14-D10's guest stack bytes, downward observer order, copied arguments, result
registers, returns_float handling, nested-call stack floor and current-base
resolution remain binding. Source code itself is not evidence that specialization
is faster. No blanket fast-math/inlining, new CPU vertex route, manual GXM work,
clock increase, pool/stack/queue increase or omitted malformed-input check is
authorized by this experiment.

The implementation and binaries remain private until qualified. Compare the
complete Cpu, both backing memories, observer events and callback state against
the current compiled bridge across conventions and signatures. Build warning-free
with existing Vita scripts, retain exact SELF/ELF and source identities, run actual
JSRF through TMServer/host0, collect max-buffer CPU sampling, and compare with283.
Inspect text growth and real draw populations. Do not infer net FPS gain from
an isolated helper percentage or from moving samples into a new symbol.
