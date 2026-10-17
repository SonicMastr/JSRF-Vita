# Mapped nonpoint fallback output

This private VitaGL/GLES2 candidate emits complete 116-byte native fallback
vertices into a fresh mapped VBO. The old route writes frame-arena packets and
then copies them to driver storage. Native results still convert through cached
batch scratch, followed by one copy per finished batch to the mapped uncached
destination. Points, interpreter fallback, arithmetic and index uploading retain
their existing paths. External storage has an explicit bounded representation,
without pretending it is a FrameList arena range.

Fresh `glBufferData(size, nullptr, GL_STREAM_DRAW)` precedes mapping. Workers join
before unmapping, submitting or unwinding. Driver scratch capacity, rotation and
retirement remain unchanged; no new pool budget or lifetime speedhack is used.
Host tests pass 12 cases / 2,458 assertions, including allocation/unmap failures
and previous-submission ownership. Negative controls for stale allocation,
missing unmap and duplicate vertex upload fail as intended.

## Device probe and limitation

The device verifies mapped storage type `0x0C208060`, uncached main RAM. The
probe uses physical 960x544 display initialization and captured 640x480 draw
payloads. It compares complete packets, FP/errno, canaries and immutable source
bytes in 88 checks across both FZ modes, including worker thresholds and special
values. Paired warm fallback-plus-upload costs total 215,204 us original and
190,884 us candidate: **11.301% lower isolated combined cost**, above the existing
5% gate. The 16-vertex case regresses from 4,482 to 4,981 us.

After the correctness and timing pass markers, the console records a SceGxm
background-thread coredump. The monitor reports exit zero and the application is
absent, but these do **not** establish a clean target shutdown. The original
completion record is retained; teardown diagnosis is open. The bounded packet
comparisons/timings precede the fault and do not qualify submission lifetime or
production operation. Earlier display initialization and short-fixture failures
remain private evidence.

## Actual JSRF CPU127/GPU128

These separate actual-game runs use 315 original game override rows, with no
new decoder, dispatch or constant-query change. CPU127's three complete frames
have mean combined fallback/draw-upload scope 21.657 ms versus 23.069 ms for
CPU125, **6.123% lower**. Allocation has moved into fallback, so comparing only
the upload scope would overstate the saving. Mean render wall instead rises
from 179.555 to 184.311 ms, and logged frame-2401 rate falls from 5.72 to 5.44 FPS.
The windows are small and unpaired. No whole-game gain is established and this
candidate is not adopted.

GPU128 retains 27,239,884 SGX bytes and loads with zero native data errors or
warnings. Both actual-game runs reach run-for completion, restore configuration
and leave the application absent; GPU HUD restoration is verified. CPU127's
breakpoint-monitor exit is recovered; guest exit codes are not observed. This
does not close the standalone probe teardown fault or earlier CPU112/GPU118
diagnostics. GUI replay/pixels, protected hash/audio behavior, production memory
and sustained performance qualification remain open.

Evidence is under `Desktop/jsrf-razor`: mapped-fallback-device-v3 and
CPU127/GPU128, with own symbols, source/cache/archive identities and hashes.
The desktop index is authoritative after raw trace retirement. No game-derived
geometry, probes, generated kernels or trace payloads are committed.
