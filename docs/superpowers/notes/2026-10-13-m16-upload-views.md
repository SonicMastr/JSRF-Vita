# Actual JSRF frame-upload view trial

CPU103's copy census found that draw-buffer uploads account for 39.87% of
observed copy bytes. CPU104 and GPU105 test a private alternative in actual
JSRF on the devkit, using vitaGL/GLES2. The public renderer remains unchanged.
This trial does not establish a frame-time gain or qualify stable 60 FPS.

## Ownership and implementation

The pinned vitaGL revision is ed51b21c2882724e81ec77dc053a7927266922c6.
Its `source/buffers.c` implements `vglBufferData` by assigning the bound
buffer's pointer. It neither copies the payload nor establishes ownership.
The trial first uploads the original owned frame arena with `glBufferData`
and the existing scratch archive. It maps that driver-owned allocation and
unmaps it before submitting draws. Separate scratch-marked vertex and index
VBOs then point at validated subranges of that allocation.

Attribute and index offsets remain draw-relative, preserving the Vita shader
patcher's layout keys. Already emitted GXM commands receive actual stream
pointers. Subsequent view assignments do not mutate their payload. The same
vendor scratch-pool lifetime retains previous GPU bytes; recycled CPU frame
memory is never borrowed. The buffer deletion path skips scratch payloads.
Renderer-generated CPU fallback storage resets per draw and keeps its previous
independent vertex and index uploads. This trial does not change numeric
guards, copy kernels, clocks, pool capacity, reclamation or pacing limits.
Actual production memory high-water and GPU pixel correctness remain open.

Host tests first failed against a missing upload operation. The implementation
passes exact bytes, independent vertex/index views, repeated views without
extra uploads, bounds and overflow checks, empty frames, map/unmap failures,
source mutation and retained previous-frame payload tests. These simulated
leases do not prove GPU correctness; actual JSRF traces are separate evidence.
An initial Vita build failed on vitaGL header macros colliding with backend GL
types. The corrected build isolates SDK calls in a separate source file and
builds warning-free. The failed build is retained with CPU104's sources.

## CPU104

The own-symbol PC capture contains 448,923 samples and 1,368 resolved
functions. The sample interval is 687.5 ms at 333 MHz. Its raw trace,
matching SELF/ELF, detailed markers and scheduler overlap are retained.

| Captured scope | Scanner CPU98 | Upload-view CPU104 |
|---|---:|---:|
| Frame execute, mean wall ms | 162.201 | 188.417 |
| Vertex admission prepass, mean wall ms | 51.418 | 81.768 |
| Passes, mean wall ms | 99.217 | 76.344 |
| Full-frame upload, mean wall ms | 0.002 | 18.766 |
| Draw-buffer upload, mean wall microseconds | 32.550 | 5.579 |
| Complete draw-upload calls | 1,831 | 2,220 |
| Complete CPU fallback calls | 63 | 84 |
| Frame 2401 logged FPS | 6.00 | 5.46 |

The view assignment is cheaper than a fresh draw upload, but moving the copy
to frame setup does not remove its cost. Total upload-scope wall divided by
three complete frame scopes is 19.868 versus 22.894 ms. That normalization
can include partial frames and differing draw counts; it is not a matched
per-frame measurement. Admission also spends more wall time waiting, so the
passes reduction alone cannot establish an overall improvement. These are
separate short captures without protected scene identity or repeated paired
benchmarks. No runtime default is promoted from this result.

## GPU105 and retained artifacts

The separate audio-active run captured display frame 2460. Its SGX is
27,244,236 bytes. Razor's native loader logs zero data errors and warnings.
SQLite export of this GPU model is unsupported, which is recorded separately
from loading. GUI replay, pixels and reference audio remain unverified.
CPU and GPU source bodies match for the scanner and upload-view renderer;
each run retains its own exact SELF/ELF, archive, shader cache and sources.

Both runs reached `run-for elapsed`; the owned application was absent before
device configuration was restored and read back exactly. GPU HUD settings
were also restored. CPU104's monitor breakpoint exit was recovered through
those completion checks; its guest exit code was not observed.

Desktop/jsrf-razor/Upload-View-JSRF-Captures.md links both raw traces and their
symbols, comparison and qualification. Preferred CPU92/GPU93 and scanner
CPU98/GPU99 remain available. Manifest hashes cover the new trial packages.

The next scheduling experiment should retain immutable frame ownership and
join workers on every return and exception path while overlapping CPU-only
admission with independent renderer setup. It must preserve verdicts, error
handling and floating-point state and be measured in actual JSRF. Production
image/hash/audio/memory/full-coverage and stable 60 FPS gates remain open.
