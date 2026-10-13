# Parallel vertex admission in actual JSRF

The current-source private replay compares a separate original implementation
with a frame prepass. Each verdict owns its string and reads immutable shader,
constant and vertex snapshots. A blocking semaphore worker joins before GL
consumes any verdict. The caller's FPSCR is installed for the worker job and
restored afterward. Keep the public small-draw retry, domain limits, shader
programs and command order. Frames above4096 draws use ordinary admission;
fewer than16 programmable draws take the serial path. No guest thread is
pinned or run on the worker; user cores0–2 remain the available cores.

The independent v2 replay passes126 decision/reason/source checks across
both FZ and reciprocal-clamp policies, including small-frame and point draws.
Nine alternating timing rounds in the actual VitaGL clamp-disabled domain
give15,336,740 versus7,813,752 us:49.052% local improvement. Its serial RED
control gives15,288,692 versus15,282,557 us:0.040%, failing the unchanged5%
gate. This local result does not qualify whole-game performance, boundaries,
images or memory. ARM333MHz is recorded at the start; the end clock is absent.

CPU70 runs actual normal-scheduled, muted JSRF with renderer1 and worker0.
It exits at the requested360 host seconds without reaching frame2801. Preserve
the failed trigger and own binary/source/logs; it has no CPU trace. CPU71
reuses that immutable executable and captures at frame2401. CPU72 captures
the same trigger using the original serial CPU67 executable. CPU73 changes
the worker to core2 and enables its previously compiled-out scope marker.

| Observation | Serial CPU72 | Worker0 CPU71 | Worker2 CPU73 |
|---|---:|---:|---:|
| Actual capture length, ms | 722.644 | 658.790 | 669.741 |
| Complete renderer scopes | 2 | 2 | 2 |
| Renderer mean inclusive wall, ms | 205.628 | 191.108 | 174.149 |
| Admission prepass mean inclusive wall, ms | — | 74.496 | 57.859 |
| Worker scope mean inclusive wall, ms | — | unavailable | 56.749 |
| Uncaptured frame2401 FPS | 3.17 | 3.54 | 3.57 |
| Recorded core0 occupancy | 58.63% | 57.50% | 22.44% |
| Recorded core1 occupancy | 36.04% | 58.73% | 74.69% |
| Recorded core2 occupancy | 39.92% | 28.32% | 46.20% |

These are exploratory captures: scene identity is unverified, child call
counts and capture lengths differ, and scopes include waits/preemption. The
serial renderer is unpinned. CPU73 also changes marker instrumentation, so
the comparison does not isolate affinity alone. No exclusive function costs,
per-thread PC ownership, protected-scene FPS or stable60 result is inferred.

CPU71's root-directory source COMPILE_DEFINITIONS did not reach the library
directory, leaving worker markers compiled out. Preserve that limitation.
CPU73 defines the private marker switch explicitly; its object references
profile_push/pop and its trace contains worker scopes. Native exports are
clean. Every run exits after its requested duration, leaves the application
absent, and restores configuration exactly. CPU71's terminal wrapper still
checked frame2801; its actual frame2401 trace is independently verified.

Own RZR/SELF/ELF/source/cache provenance/reports/hashes are retained in
Desktop/jsrf-razor, with admission-placement-comparison.json and the index.
The separate audio-active GPU69 has its own clean SGX and matching binaries.
The worker remains private. Full boundary, memory, images, hashes, audio,
timed PFT function timeline and production frame-rate qualification stay open.

CPU74 retries a50ms minimum-buffer PFT on the original serial CPU67 executable
after idle-counter dormancy. It records354.042ms and3194 timed function
records,3191 named, with333 distinct names. Preserve the frequency-change
warning and15 native model errors describing illegal packets and dropped
callgraph fragments. Named calls are available for inspection; the timeline
is partial and cannot establish complete function costs. Its own raw trace,
matching SELF/ELF/source/cache provenance and diagnostics remain in the index.

A separate private serial interval-multiply shortcut selects two endpoint
products in strict sign quadrants. The independent reference passes41598
decision/reason/input checks across both FZ and clamp policies, but does not
directly export internal bound bits. The actual VitaGL clamp-disabled mode
takes15,094,062us originally versus15,520,419us with the shortcut:2.825%
slower, failing the unchanged5% gate. Its RED control is0.008% slower.
Both local packages preserve source and timings. The shortcut is rejected.
