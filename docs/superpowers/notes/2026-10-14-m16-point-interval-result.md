# Point-interval products: actual Vita result265

Not adopted. Removing duplicate endpoint products passed the host checks but
showed no admission CPU saving in actual JSRF on the devkit. The experiment
preserved the original GPU/CPU routing rules, constant gate, input scanner,
VitaGL driver and memory limits. Neither the261 query cache nor the262 gate
was composed into it. See the [design](../specs/2026-10-14-m16-point-interval-products.md).

## Why this was tested

The1963-draw host census found227868 interval multiplications;181740 had an
operand with bit-identical endpoints. Evaluating two ordered products instead
of four removes363480 duplicated source expressions. Host checks cover414223
observable comparisons plus320832 uninstrumented comparisons with zero failures.
The1472 initial internal double-NaN payload differences remain disclosed: each
rejected to the same final float range and validity, with matching numeric state
and errno. Host proof and whole-helper timing improved, but those observations
were not treated as A9 performance evidence.

## Actual JSRF measurement

One frozen executable selected original/candidate modes in separate launches
from the same warm snapshot and input script. Each max-buffer Razor PC capture
contains five complete renderer windows. The table gives means, in ms/frame.
Scheduled values are recorded scheduler overlap, not exclusive instruction time.

| Scope | Original wall | Candidate wall | Original scheduled | Candidate scheduled |
|---|---:|---:|---:|---:|
| Admission | 76.811 | 77.363 | 76.707 | 77.278 |
| CPU vertex fallback | 27.889 | 27.671 | 27.724 | 27.654 |
| Buffer uploads | 22.321 | 24.556 | 22.255 | 22.503 |
| Complete renderer | 185.418 | 185.617 | 182.960 | 183.360 |

Admission scheduled overlap rises0.571948ms,0.746%. This limited independent
comparison establishes no saving; it does not establish a precise regression
size. Original windows each contain243 admissions. Candidate counts are
243,243,243,243,242; each arm has19 CPU fallbacks per window. All outliers remain.
Nested scopes are not additive. Whole-renderer variation cannot all be assigned
to the multiplier, and the windows are not paired game frames or sustained FPS.

The frame1329 images differ. Both show the title scene, but animation and input
identity are not established sufficiently to attribute the difference to shader
arithmetic or dismiss it as harmless. No output-parity claim is made. Numeric
mode2 was not run after the performance result; its prepared32-seed fixture and
22 passing parser tests are not actual A9 numeric qualification.

## Reproducible evidence and disposition

Desktop/jsrf-razor contains `JSRF-Razor-GLES2-multiply-control-v265-20261014`
and `JSRF-Razor-GLES2-multiply-candidate-v265-20261014`, with raw PC/PFT captures,
matching symbol ELF/SELF, sources, analysis, run closure and SHA256 inventories.
Capture/export exit codes are zero; native loader warnings/errors remain visible.
PC scope extraction does not qualify PFT callgraph timing or assert GUI replay.
No new GPU trace belongs to this arithmetic-only trial.

SELF SHA256: `4961020bb63e23eb4a415b2eeb6f90a75868958f646c7365b4b78bb4165d02ec`.
ELF SHA256: `94ca065d09c84bc12609b670f048459b33edf85ca0eddfa1210c7a214c83de02`.
Both runs reached run-for elapsed, left the application absent and restored
options/HUD/mode. The Razor monitor's breakpoint exit was recovered; a guest
exit code was not observed. Public C++ remains unchanged. Stable60 is unmet.

Next work is maintainable integration and A9 requalification of the261 cache,
which measured a2.440ms CPU saving. Further arithmetic specializations need
new evidence; fewer source operations alone did not make this trial faster.
