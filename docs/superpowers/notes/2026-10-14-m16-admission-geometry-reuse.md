# Geometry reuse and core occupancy

## Retained packet census

The private FPR1 serializer is `game-frame-snapshot-v1.h` under the profiling
scratch directory. Its retained frame2251 and frame2851 files are historical
JSRF packets, not current186/189 capture data. They remain unchanged and outside
the repository because they contain game data.

A read-only census compares complete geometry bytes and declaration bytes,
using tuple keys rather than concatenating records with ambiguous boundaries.
Full-proof input counts additionally require complete microcode, declared-input
mask, all serialized constants and primitive type to match. These counts do
not include numeric entry state or prove a reusable admission result.

| Retained frame | NV2A draws | Geometry duplicates | Duplicate vertex bytes | Full-proof input duplicates |
|---|---:|---:|---:|---:|
| 2251 | 256 | 116 | 505,340 / 1,521,148 | 2 |
| 2851 | 18 | 1 | 30,240 / 276,528 | 1 |

This supports investigating reusable geometry bounds independently of per-draw
constants and shader propagation. It does not support caching a complete proof
by shader identity. It also does not establish removable scan cost: some
draws can reject a constant before inspecting geometry, and comparing or
hashing bytes has a cost of its own. A current-build census and paired JSRF
timings remain necessary.

## Actual186 scheduler window

The existing `CPU-late-pc/cpu.db` is read-only, with schema8 and game PID
10366243. Its capture length213,233,127 ticks divided by its own timestamp
clock333,000,000Hz is about640.34ms. These metadata values establish the
export's time domain; they do not establish an independently measured physical
CPU clock or unprofiled utilization.

The updated public analyzer unions and clips scheduler bars. It now reports
recorded idle, unrecorded time and idle/active conflicts independently of game
and all-process non-idle occupancy. Duplicate bars cannot inflate coverage.

| User core | Game process | Recorded idle | Unrecorded | Idle/active overlap |
|---|---:|---:|---:|---:|
| 0 | 52.44% | 45.00% | 0.99% | 0.00% |
| 1 | 56.85% | 42.04% | 0.97% | 0.00% |
| 2 | 61.39% | 37.13% | 0.73% | 0.00% |

The main `JSRF00002` thread, which owns the host render loop, has recorded
residence on all three cores: about256.955ms on0,53.133ms on1 and240.286ms on2.
Core residence does not prove an affinity mask. Multiple guest threads share
the label `xbox thread`; use thread IDs before identifying game logic or
assigning core policy. Timers/DPCs, audio and guest work also consume user cores.

This captured window contains measured spare time and motivates testing one
geometry scan worker alongside the owner. It does not prove that two additional
workers, or a particular pinned layout, improve production pacing. Core3 remains
outside the JSRF application policy. The CPU run predates the new maximum-buffer
policy and is retained as historical evidence, not a new high-buffer capture.

## Verification and artifacts

`tools/razor/analyze_cpu.py` and its shared PFT scheduler formatter report these
fields. The focused RED tests failed for missing coverage fields and missing
thread IDs; all36 Razor tool tests pass after implementation. The tests cover
clipping, unioning duplicates, idle-only coverage, unknown gaps and conflicting
idle/active intervals, independently of nested function costs.

The actual report is under
`Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v186-20261014/CPU-late-pc/occupancy-analysis-v2`.
The read-only geometry census and input SHA identities are under the profiling
scratch directory's `admission-reuse190-v1/census-v2.json`.
