# GXM threading and the Monster Hunter 3 reference

## What the SDK supports

Checked the installed SDK's `Graphics_MD/libgxm-Overview_e.md`, chapter 8
(`Threading`, lines 1732 onward), and the graphics reference companion,
section 3.3. A context must not be used concurrently by multiple threads.
Independent deferred contexts can record command lists on different CPU
threads. The immediate context executes those lists within a scene.
Deferred contexts do not submit independently to the GPU.

Each list resets the full GPU state, and the immediate context restores its
state afterward. Lists also require separately managed command/data memory
that remains alive until the corresponding GPU processing completes. Thus
small lists are not automatically a win: recording, state restoration and
lifetime management have costs.

This mechanism parallelizes graphics command construction. Our vertex
admission scans and interval proofs are application CPU work before command
construction; a GXM context does not perform them.

## What the Monster Hunter port currently does

Primary sources inspected on 2026-10-14:

- [Current core policy](https://github.com/Grarak/mh3-wii/blob/main/aurora-main/include/aurora/thread_role.hpp): game on core 2, render on core 0, draw on core 1. Ancillary workers use unlocked core 3, falling back to core 0.
- [Frame packet implementation](https://github.com/Grarak/mh3-wii/blob/main/runtime/src/native_frame_packet.cpp): `RenderPackets` owns rendering on the render core and consumes ordered packets with resource lifetime tracking.
- [Deferred model preparation](https://github.com/Grarak/mh3-wii/blob/main/docs/optimizations/rendering/deferred-model-preparation.md): immutable captured model/material inputs, load-time draw tables and preparation replay on the render owner.
- [GXM renderer](https://github.com/Grarak/mh3-wii/blob/main/aurora-main/lib/gxm/renderer.cpp): resident meshes use per-GPU-frame-slot precomputed draw/state records, patched only where inputs change. No deferred-context API use was found in this inspected file; this is not a claim about every file in that repository.
- [Precomputed draws](https://github.com/Grarak/mh3-wii/blob/main/docs/optimizations/rendering/precomputed-draws.md): reduced render CPU time without improving displayed rate in the cited game-thread-limited scene.

The broader `libgxm-for-wii-ports.md` guide contains older core assignments
that disagree with the current policy header and packet implementation.
Use the code and the dedicated core-layout page for current assignments.

## Implications for JSRF

Keep the VitaGL renderer and its single GL owner. A native GXM deferred-context
backend is a separate possible future command-building optimization, not a
fix for admission cost and not part of the current implementation.

The immediate transferable ideas are immutable preparation inputs, explicit
resource lifetimes, structural draw tables and versioned results that avoid
repeating work. Any result reuse must account for every proof input and preserve
the existing numeric contract; a shader address alone is not a valid key.

Private current-parallel188 is a qualification candidate, not an enabled
renderer. Its two workers on cores 0 and 2 with owner on core 1 have not been
proved to improve whole-game occupancy. Compare one worker plus the owner
against two workers using actual JSRF per-core traces and whole-game timing;
do not assume all three cores are spare or take time from game logic blindly.
JSRF uses only user cores 0-2, without the reference port's core-3 extension.

Expanded host qualification matches 4,224 admission decisions and reasons but
fails required numeric-state equality. The first run reports 96 differing
cases. The final run, after correcting sticky seeds to cover both host FP
units, reports 56/128 failing cases: MXCSR exception differences and 16 errno
differences; x87 state matches. Earlier failures remain preserved. Only
renderer NZCV differences are exempt under the existing contract. No additional
status bits may be masked to admit this candidate. ARM/device qualification
and any CPU or FPS gain remain unproved.

The next private experiment separates integer geometry collection from the
ordered owner-side interval proof. Byte-normalized attributes must still be
normalized on the owner at their original invocation points. Geometry scans
must retain first-on-tie signed-zero behavior, exceptional-input rejection
order and the existing small-draw retries. No numeric effects are synthesized
or merged from workers.
