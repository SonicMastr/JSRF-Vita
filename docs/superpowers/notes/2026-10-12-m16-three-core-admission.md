# Three-core vertex admission in actual JSRF

This private M16-D4 trial keeps the existing admission proof and assigns
complete owned draws dynamically among the renderer on core 1 and persistent
workers on cores 0 and 2. Each worker uses priority 160 and a 256 KiB stack,
blocks on a semaphore when idle, copies the caller's FPSCR for a job and
restores its own afterward. Affinity getters verify the SDK masks. No core 3,
guest execution or GL calls occur in worker proofs. SDK thread/semaphore
contracts come from vita-sdk-reference's System guide and VitaSDK headers.

The frame, draw vector, shaders, constants and vertex bytes remain immutable.
Atomic index claims assign separate verdict/string slots. Release/acquire
publication and completion protect job lifetimes; the renderer joins before
consuming verdicts in original draw order. Frames with fewer than 16 NV2A draws
keep serial admission. Group boundaries, metadata validation, fallback reasons,
numeric guards, shader arithmetic and existing queue/memory budgets are unchanged.

The independently frozen current reference and v3 candidate pass 132 local
checks: all 29 captured draws, both FZ and RCC policies, point draws, source
ownership and mixed fixed/NV2A frames around counts 0/1/15/16/17/33. Nine
alternating 100-repeat rounds in actual vitaGL's clamp-disabled mode take
15,194,234 us serially versus 5,968,321 us with three cores: 60.720% shorter.
The identical-code RED takes 15,163,650 versus 15,150,028 us, 0.090%, correctly
failing the unchanged 5% gate. Clamp-enabled mode improves 61.544%. ARM is
333 MHz before/after; pool shutdown and caller affinity restoration are checked.
These local wall timings do not establish game FPS or equal total CPU work.

Actual JSRF CPU82 uses the corrected public arena append and the same
source-built installed-equivalent vitaGL archive as serial CPU80. Scratch
memory is disabled. Its clean PC capture records 366,714 samples over 722.989
ms, resolves 1,284 functions and retains 96,709 module-only samples. Both
worker names and timed scopes appear in the native export.

| Observation | Serial CPU80 | Private three-core CPU82 |
|---|---:|---:|
| Complete renderer scopes | 2 | 2 |
| Renderer mean inclusive wall, ms | 202.977 | 151.110 |
| Uncaptured frame2401 FPS | 3.22 | 3.73 |

The renderer mean is 25.553% shorter and the single FPS reading is 15.839%
higher. Two complete prepasses average 33.670 ms. Recorded application-core
occupancy is 44.68%, 70.78%, 38.48% on cores 0/1/2. These are different-duration
normal poll-script captures with unqualified scene identity. Inclusive wall
intervals include preemption and waits; scheduler residence is not exclusive
CPU cost. The allocated ELF grows .text by 6,154 bytes and .bss by 16 bytes;
.data is unchanged. Worker stacks are additional ownership, not production
memory qualification. No protected-scene gain or stable 60 FPS is established.

Audio-active GPU83 saves a 26,976,152-byte SGX at display frame2460. Razor's
native loader logs zero data errors and warnings. GUI replay and pixels remain
unverified. Both runs complete their requested 210 host seconds, leave the
application absent and restore configuration exactly. GPU83 also restores its
private HUD settings. CPU82's breakpoint monitor exit -1 is separately recovered
and documented; it does not replace the completion checks.

The first private build had a header-shadowing compile failure; the corrected
capture also needed a 4,728-byte SCE metadata gap. Preserve both failures and
the derived capture-only .init_array address 0x81a52000. Production link policy
is unchanged. Own raw CPU/SGX, SELF/ELF, source, archive, shader-cache provenance,
native reports and hashes are indexed in Desktop/jsrf-razor with
three-core-admission-cpu80-v82-comparison.json.

Before promotion, v4 separately adds joining on an owner exception and worker
error/completion publication with FPSCR restoration. Its GREEN passes 134
checks, including forced owner and worker exceptions, successful pool reuse
and unchanged source bytes. The RED passes 132 ordinary checks and again
fails the speed gate. In actual vitaGL's policy, v4 takes 15,161,589 us serially
versus 5,968,355 us: 60.635% shorter. ARM remains 333 MHz before/after and
shutdown/affinity checks pass. The injected faults are compiled only into the
local probe. Own sources, binaries and hashes are separately indexed.
CPU82/GPU83 belong to v3's normal path and cannot qualify this later body.

The corrected body subsequently runs in actual JSRF CPU84/GPU85, with fault
injection compiled out. CPU84's clean export resolves 1,336 functions from
418,294 samples over 798.144 ms. Three complete renderer scopes average
146.727 ms; frame2401 reports 3.75 FPS versus serial CPU80's 3.22. The sparse
normal-route comparison is exploratory. Matched .text grows 6,366 bytes and
.bss 16 bytes, with .data unchanged. Audio-active GPU85 saves a 26,976,492-byte
SGX whose native model loads without data errors or warnings. Both runs finish
their 210-second request, leave the app absent and restore configuration exactly;
GPU85 also restores its HUD wrapper. Own binaries/source/archives/cache/hashes
and the CPU80/84 comparison are indexed. Current-JSRF-Captures.md links the
latest raw captures and each one's matching SELF/ELF directly. The separate
[scheduler-overlap analysis](2026-10-12-m16-marker-scheduled-overlap.md)
preserves original trace/report files.

Full boundary, ownership/memory, image/hash/audio, clean timed PFT and
production frame-rate gates remain open. The worker implementation stays private.
