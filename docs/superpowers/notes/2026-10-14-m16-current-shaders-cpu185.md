# CPU185: profiling the offline fragment trial in JSRF

CPU185 runs the exact 33 shader payloads from GPU184 in a separate VitaGL
CPU-frame-sync build. The private cache records have new CPU-driver keys;
the serialized vertex and fragment payloads are byte-identical to GPU184.
Runtime compilation remains O1, with the same numeric flags and fixed budgets.
The public C++ cache validator accepts all 33 pairs and rejects the wrong
driver. The full Vita build completes without warnings.

Frozen SELF SHA256:
`c34009b6af6b414fa0ed8136375b5b6366ed6acf6ea65fd7a77c6d6cd72ad26b`.
Frozen ELF SHA256:
`95e81efe59992bd65a2b5e0579ae0b8646d0f9d1f62816a5bdab9b4a47a41f0f`.
All 33 device cache readbacks match. GPU profiling is off; automatic CPU
scopes are compiled out. Both captures bind the loaded executable and its
own symbol-preserving SELF. Application cores remain 0–2.

The actual 320-second JSRF route completes. The application is absent and
the restored configuration matches its saved bytes. Late uncaptured windows
log 8.49–8.65 FPS with zero reported QPC drift. This is an unpaired observation,
not an attributed shader gain, production adoption or stable 60 FPS.

## Capture coverage

The intended frame2401/frame2521 watcher captures did not occur. The first
watcher failed opening the live console writer. A reproducing test fails
before the read-only FileStream sharing fix and passes afterward, including
raw-byte preservation. The replacement watcher reaches frame2401 but fails
nested PowerShell Get-FileHash command resolution before capturing.

Two standalone invocations of the existing public capture script then collect
later live phases from the same process. Both commands return zero. Original
watcher logs/scripts and the original runner's failure remain unchanged.
Separate completion proof binds the successful direct captures and actual
game closure. The monitor's software-breakpoint exit is not a guest exit code.

| Capture | Recorded coverage | Important limit |
|---|---|---|
| PC samples | 636.2 ms; 382,471 samples; 1,333 resolved functions | Statistical aggregate shares, not inclusive function times or callers |
| Program flow | 206.638 ms; 7,911 named timed records; 771 names | CPU-frequency warning and 18 native dropped-callgraph diagnostic lines; retained partial records only |

The PFT supplies named function calls for Razor's timeline, but is not a clean
complete callgraph. Its inclusive/exclusive summaries describe retained native
records; missing fragments prevent whole-frame cost or caller-coverage claims.
GUI inspection remains unverified. CPU185 and GPU184 are separate captures,
with no proven shared temporal interval. Native warnings and errors stay in
the PFT report.

## Current CPU evidence

The PC sample reports interval proof at 9.68%, native binding admission at
7.63%, opacity scanning at 5.73%, native fallback kernel119 at 4.62%, kernel25
at 2.91%, and fallback lowering at 2.90%. These shares identify follow-up
targets; they do not forecast removable wall time or FPS. SceLibKernel has
11.89% module-only attribution, without assigning current kernel symbols.

The persistent game log reports exceptional constant/input fallbacks and
intermediate-range failures at instructions 51 and 58. Those once-per-reason
lines do not identify individual shader/draw frequencies. The raw GPU path
already avoids CPU shader execution for admitted draws; moving that same work
to the GPU again is not a new optimization.

A read-only analysis of the native PFT hierarchy associates retained binding
and interval work with renderer execute. Its hottest individual store32 context
has the ancestor chain f_00013A80 → f_000123E0 → f_0001D920 → f_000163D0;
the f_000163D0 parent context retains 15,610 store calls. This establishes an
actual caller association for a source investigation, not that the produced
bytes are draw inputs, immutable packets or removable stores. Native graph
losses still prevent complete coverage. The caller tool binds the exact DB,
mode, process and hashes, opens SQLite read-only, preserves unresolved ancestors
and computes parent totals before bounding individual path output. Actual
retained schema tests check parent links, native tick conversion, missing
targets, input stability and wrong-hash rejection.

The complete package is
`Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v185-20261014`, including
`CPU-live-pc`, `CPU-live-pft`, matching SELF/ELF, seed/build evidence,
failure/recovery proof, raw diagnostics and checksums. The current capture
index links this CPU package and the correlated GPU184 timing package.
Its `CPU-live-pft/caller-analysis-v1` folder retains the caller report, bound
JSON, scripts and test evidence.
