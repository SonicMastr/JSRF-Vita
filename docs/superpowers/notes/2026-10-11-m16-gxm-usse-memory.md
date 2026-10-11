# GXM fragment USSE storage and native-host headroom

The constrained startup probe previously failed mapped-memory allocation in
both geometry pools with `0x80024302` (`NO_FREE_PHYSICAL_PAGE`). It models the
native host's 64 MiB heap, 512 KiB main stack, 161 MiB guest reservation and
19,070,976-byte loaded-code shadow; the PT_LOAD rounding assumption is recorded
in the [texture-budget note](2026-10-11-m16-gxm-texture-budget.md).

Move only the fragment patcher's existing 3 MiB reservation from ordinary
uncached main memory to `SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW`.
The installed SDK's `kernel/sysmem/memblock.h` defines this CPU-uncached LPDDR2
physical-contiguous area; `gxm/memory.h` accepts 4-KiB-aligned fragment USSE
addresses and sizes. Program capacities, offsets, patching, GPU completion and
unmap/free ordering stay the same. This adds no staging buffer or CDRAM copy.
The private mapped-memory API now names its pool explicitly. Allocation errors
include the requested rounded bytes and pool.

## Actual device validation

All runs use Console Size, both geometry pools and matching retained ELF/SELF
identities. The new pressure fixture fails before the change, then passes on
normal and Razor builds: 230 images, 21,186,560 resident bytes, exactly 1,024
uploaded bytes, correct pixels beyond the old 4 MiB backing, atomic image/byte
overflow rejection and reuse without extra uploads. Context creation charges
exactly 3,145,728 bytes to the contiguous pool. Every pool restores its original
user/CDRAM/contiguous totals after drained teardown.

The normal and Razor full suites each pass 1,588 frames / 1,654 RHI scenes per
pool, including the existing vertex, combiner, sampler, raster, target, resource,
point and line references. The smoke app now checks the exact contiguous charge
as a persistent regression check. Its free-memory log preserves the SDK's signed
counters. Texture traffic remains 6,412 uploaded / 11,040 initialized bytes,
6 copy-on-write revisions and 848 preserved mip bytes. Full-suite patcher
allocations remain 41,472 vertex / 365,192 fragment USSE bytes.

Separate normal/Razor native probes each pass 145 GPU/CPU parity cases per pool
at max 0/255 error, plus 24 native point cases and mixed fixed/native pressure,
fallback and recovery. These use the six synthetic native programs, not the
unqualified live 18-program bank. SDK and private probe builds are warning-free.

## The remaining headroom gate

Successful initialization does not prove a complete memory budget. The pressure
model reports signed free-user balances of -2,097,152 (main geometry) and
-1,048,576 bytes (CDRAM geometry), with 24,117,248 contiguous bytes remaining.
An independent follow-up tries to hold the existing 8 MiB reserve in an ordinary
uncached-main block after context creation. Both pools reject it with
`0x80024302`, and partial teardown restores memory exactly. This is direct
evidence that the reserve remains unavailable, rather than an inference solely
from the negative counter. Do not interpret pool relocation as a reduction in
total memory consumption. The host heap and eight-MiB reserve remain unchanged.

An isolated existing `RelWithDebInfo` / `-O2` build reduces the conservatively
rounded native load footprint from 19,922,944 to 18,481,152 bytes. On the actual
Vita, ordinary-main free memory before rendering rises from the earlier
6,291,456-byte baseline to 7,340,032 bytes. Its five-second null-renderer run
matches all 301 guest frame records against the existing longer Windows-native
reference. This qualifies that prefix only: it does not establish later-route
hashes, game GXM pixels or performance. Production stays at its current flags.

A second private size experiment applies `-Os` only to `game_recomp`, leaving
hand-written game/vertex kernels and other libraries at Release `-O3`. The
actual Ninja rules confirm this split. Its rounded native load footprint is
14,680,064 bytes, five MiB below the original baseline. Actual-Vita free user
memory before rendering is 11,534,336 bytes, and all 301 short-run guest records
match the Windows reference. The corresponding loaded-footprint pressure model
still rejects an eight-MiB ordinary-main reserve after context creation in both
geometry pools, with exact failure restoration. A longer guest-hash run and
matched performance qualification remain necessary before adopting compiler
flags. GPU depth backing in ordinary main memory is the next allocation to
investigate. Live-bank pixels/USSE, complete-host memory, real-game GXM and the
broader NV2A/platform gates remain open.

Subsequent [depth and vertex-ring relocation](2026-10-11-m16-gxm-depth-memory.md)
lets that smaller-code startup model hold the full eight-MiB reserve in both
geometry pools. Its longer actual-Vita run matches all 2,998 guest records.
These results do not retroactively qualify the original footprint or complete
native-game GXM adoption; matched performance and live-bank checks remain open.

The fresh Razor frame-1475 capture is 4,649,424 bytes, SHA256
`80a9b7918083f2fd59e4e5c4f29401613fce399ab0db6220c8a9ecd47155f321`.
Occam loads it but refuses GPU-model export. No GPU cycles, bandwidth or FPS
gain is inferred. Generated banks, probes, game hashes, captures and binaries
remain private; no game-derived artifact is committed.
