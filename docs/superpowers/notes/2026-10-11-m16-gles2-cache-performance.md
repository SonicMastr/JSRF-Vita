# GLES2 vertex-pair lookup

Actual JSRF's GPU-vertex CPU v5 trace includes 4,307 `memcmp` calls taking
7.846 ms exclusive in a partial 205.638 ms interval. These calls are not all
attributed to the program cache. Inspection establishes a separate concrete
cost: every cache lookup compared generated shader source before its layout
and pixel keys, although xd3d8 retains an immutable snapshot per guest shader.

Lookup now searches owned snapshot identities with the complete layout,
point and pixel keys first. Distinct snapshots still use exact source equality
with those keys. No hashes, new shader entries, source changes or evictions are
introduced. The 32-entry limit includes rejected admissions as before. A cache
entry owns its snapshot to prevent allocator-address reuse from matching a
different shader. It releases that ownership after finishing submitted program
references at destruction. There are at most 32 retained snapshot references;
no per-draw allocation or CDRAM traffic is added.

## Device comparison

Private baseline code is frozen from `e330ecf`. Both implementations execute
in one Vita process over 29 captured game bindings, at the reported 333 MHz
ARM clock. GL program loading/compilation is mocked to isolate CPU lookup.
Each side warms the same entries and executes 10,000 passes over those bindings
in three alternating rounds. Handles, load counts, checksum and reasons agree.
The baseline-against-baseline run fails the ten-percent improvement gate, as
expected; it totals 68,298,875 versus 68,296,669 us.

| Round | Baseline us | Candidate us |
|---|---:|---:|
| 0 | 22,837,167 | 8,177,598 |
| 1 | 22,825,528 | 8,177,349 |
| 2 | 22,819,056 | 8,177,514 |
| Sum | 68,481,751 | 24,532,461 |

This reduces summed CPU lookup time by 64.18%. It does not establish game FPS,
shader compilation speed or GPU time. Packages and frozen source remain in
`Desktop/jsrf-razor/JSRF-Razor-GLES2-cache-benchmark-{red,green}-20261011`.

The snapshot-lifetime regression fails on the original implementation and
passes on the candidate. Distinct identical snapshots deduplicate; a changed
layout produces a distinct handle; restoring the old layout reuses its handle.
Quick desktop checks pass 17 cases/583 assertions including remembered
rejection, bounded cache pressure, point/triangle separation and backend pixels.
Vita builds are warning-free.

## Actual JSRF qualification

GPU-vertex CPU profile v6 runs the candidate in actual JSRF with a fresh warm
snapshot, unchanged memory mode/clocks, public capture wrapper and no HUD GPU
tracing. Matching symbols and source patch are retained separately from v5.
Startup saves 259 named timed records/152 names; late title saves 7,903 records/
609 names in 379.230 ms. Both contain a frequency warning; native logs contain
10 and 12 error records respectively, including dropped callgraph fragments.
The late v6 capture observes game recording and drops rendering fragments;
it cannot be compared to the rendering interval in v5 as a performance delta.
JSRF completes through guest frame 2398 with the same 34,029 GPU draws and
22,389 CPU fallbacks as v5, and the same guest-arena reservation/commit peaks.
The owned application is absent and original configuration restored. Razor's
deliberate breakpoint ends psp2run monitoring with -1; the game exit code is
unobserved. Raw timeline files stay available with their matching executable,
source patch and quality reports. A focused device pixel check additionally
returns to the cached GPU point pair after CPU fallback and verifies identical
pixels and the two-GPU/one-CPU submission counts. It passes two cases/40
assertions; matching files and reports remain in
`Desktop/jsrf-razor/JSRF-Razor-GLES2-cache-pixels-v1-20261011`.
