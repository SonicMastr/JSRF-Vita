# Recorded scheduler overlap within Razor scopes

CPU PC exports retain aggregate HitCount(address, count), without a per-hit
thread or timestamp. Joining these counts to scheduler bars would invent
per-thread function attribution. Timed PFT remains a separate workflow with
its existing native-diagnostic qualification.

The analyzer now intersects complete, owned UserMarkerBar intervals with
the same thread's recorded ThreadBar intervals on application cores 0-2.
The native export's FieldDocumentation identifies both Start/Stop fields as
clock ticks, the ThreadBar core as the active CPU and both owner fields as
references to the scheduled thread. Convert with CpuCapture.ClockRate.
Duplicate and migrating scheduler spans are unioned first. Report distinct
complete-call sums/means and marker-union overlap separately; never sum
nested or parallel scopes into exclusive CPU cost. Missing owner intervals
are unknown coverage rather than zero activity. Malformed clocks, references,
cores and intervals are rejected through the existing capture validation and
the new overlap parser.

The new tests failed before implementation. All 35 Razor tool tests pass,
including overlapping calls, duplicated scheduler rows, migration, clipping,
reserved-core exclusion, foreign/parallel owners, missing coverage and malformed
intervals. This is offline analysis; runtime instrumentation and capture
configuration are unchanged.

Reanalysis preserves the original CPU80/82/84 databases and reports, recording
their identical raw digests in a separate Desktop/jsrf-razor sidecar:

| Renderer scope | Complete calls | Mean wall ms | Mean recorded scheduled overlap ms |
|---|---:|---:|---:|
| Serial CPU80 | 2 | 202.977 | 202.916 |
| Private three-core CPU82 | 2 | 151.110 | 150.550 |
| Exception-safe private three-core CPU84 | 3 | 146.727 | 145.366 |

CPU84's three complete admission prepasses average 27.463 ms wall and 27.333
ms recorded overlap. Its passes average 107.963 ms wall and 106.733 ms overlap.
These exported scheduler intervals cover almost the entire renderer scope in
these windows; they do not establish exclusive work, full event coverage or
the same scene. They support continuing to measure CPU admission/submission
and fallback costs rather than inferring a large GPU wait from wall duration.

The sidecar retains analyzer/test sources, native field descriptions, database
digests and evidence hashes under recorded-scope-overlap-v1-20261012. Actual
CPU84 resolves 1,336 functions over 798.144 ms with 418,294 samples and a clean
native export. The uncaptured frame2401 reports 3.75 FPS versus CPU80's 3.22;
the exploratory difference does not qualify protected scenes or stable 60 FPS.
Each raw capture and its matching SELF/ELF remain in their own indexed package.
