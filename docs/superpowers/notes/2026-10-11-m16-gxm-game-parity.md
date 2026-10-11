# Actual-game GXM vertex and renderer parity

This follows the native Razor evidence in the [profiling note](2026-10-10-m16-razor.md).
Its native title CPU samples identify vertex admission and owned fallback as
hot paths. The following runs are correctness diagnostics, with audio muted,
hashing and two image readbacks. They do not qualify production FPS or audio.

## Frozen same-renderer comparison

The private `gxm-live-parity-v2-input` package uses one executable for both
GPU-bank and empty-bank CPU-reference runs. Fixed GPU vertices and the live
combiner bank remain enabled in both; only the programmable vertex bank
changes. Inputs, fresh warm userdata, default clocks, Console Size mode 0,
640x480 output and selected guest frames 2251/2851 stay the same. A private CLI
permits this diagnostic under the null renderer name; public renderer options
and compiler defaults do not change. Private generated translation uses `-Os`,
with ordinary libraries retaining their existing optimized profiles. Razor
application hooks are disabled for these correctness runs. Two external
hardware PFT captures observe the CPU-reference route; this additional
observation overhead further excludes its timing from performance claims.

Frozen SELF SHA-256:
`3dd6383c3157ce3972071e13f9302e81d857c6f3f86dd1ba2a7872ec358b7a75`.
ELF SHA-256:
`e1c0212c59223231884b17962799c7968c3f6b17f6bc13f2e67002c79c3ed7ce`.
The first v1 attempt exited 2 at the CLI guard before guest execution. Its
separate failed package is preserved and supplies no gameplay evidence.

The GPU route exits zero after 2,998 rendered frames. Its 2,999 frame/tick and
region-hash records exactly match the corresponding prefix of the longer
3,297-record Windows reference. Staging takes 26,948 ms; execution takes
1,063,814 ms. Hash overhead and diagnostics prevent a production timing claim.
The two raw images are each 921,615 bytes. The CPU route exits zero using the
same frozen executable: staging 25,536 ms and execution 1,062,197 ms. It renders
2,998 frames; its 2,999 guest hash records also match the reference prefix.
It records 95,802 programmable CPU draws, 141,153 fixed GPU draws and
no programmable GPU draws. Same-GXM image comparison retains 307,195 exact
pixels at each selected frame, out of 307,200. One pixel at frame 2251 and two
at 2851 exceed 2/255; maximum channel deltas are 11 and 35 respectively. This
is a much smaller discrepancy than the cross-backend reference, but both
selected frames still fail the unchanged parity threshold. Device settings
are restored after completion: readback confirms memory mode 1 and only
SceShell remains.

GPU counters retain 55,658 native GPU draws and 40,144 numeric CPU fallbacks,
with no bank or program-budget misses, 24 retained pairs and 12 registered
vertex sources. There are 141,153 fixed GPU draws, 13,932 specialized and
231,309 generic fragment draws, 2,414 vertex waits and 14,069 mid-scene flushes.
Geometry traffic is 3,250,283,738 bytes through ordinary main memory, not a
count of CDRAM copies. Texture uploads total 21,671,792 bytes, initialization
34,641,856; no copy-on-write images or pool fragment waits occur. Final texture
residency is 163 images / 15,677,088 bytes; it is not a peak-residency bound.

## Runtime memory remains a gate

The startup eight-MiB allocate/free check succeeds. It does not hold that block
through the route. Free-memory queries report six MiB ordinary user memory
after renderer creation and five MiB at both selected frames. Heap queries
report approximately 8.84 MiB free at 2251 and 23.74 MiB at 2851, inside
already allocated heap storage. CDRAM free is 66 MiB and contiguous main free
19 MiB at both selected frames. These distinct pools cannot be summed into an
unqualified reserve claim. The full native runtime memory/headroom gate stays
open for the public build; the earlier held-reserve footprint probes do not
establish it here. The later private candidate below exercises the actual host.

### Actual cached reserve, private heap candidate

An ordinary cached `USER_RW` eight-MiB block was allocated, touched at every
4,096-byte page and held until process exit. With the unchanged 64-MiB newlib
heap, the actual game fails: guest threads cannot start and hashes diverge at
frame one. This is a runtime failure, not just an unfavorable free-memory query.
The older uncached allocate/free check did not test the same lifetime or pool.

A private 48-MiB heap candidate completes the same 50-second virtual route in
Console Size mode with that cached block still held. It exits zero, renders
2,998 frames and matches all 2,999 guest records against the reference prefix.
Both selected GPU images are byte-identical to the prior 64-MiB GPU route.
Free user RAM is 14 MiB at startup and 13 MiB at both selected frames, in
addition to the held block. At 2251 the heap arena is 46,125,056 bytes with
36,853,728 used and 9,271,328 free; at 2851 it is 38,100,992 with 20,063,432
used and 18,037,560 free. These heap statistics describe a separate allocation.

The frozen candidate SELF SHA-256 is
`8b67c549f2bfec9acef549f410a8a71a976c77c82cd1b7a6b03bbe1ec1a4e681`;
raw ELF is `dd756253c4072acd9b41e608b5f7b4a7a0c5885e2c5fc1c32eba30ed2fe75d6d`.
Artifacts are private `gxm-held-reserve-v{1,2}-gpu` under the M16 profiling
artifact root. Public heap constants remain unchanged: GLES2, profiling,
additional game routes and concurrent audio require their own qualification.
The original config and Console Size setting 1 were restored, with fresh
readback and a shell-only process snapshot after reboot.

### Single-frame replay isolates the vertex differences

A private Windows observer records owned RHI snapshots at 2251 and 2851 in
approximately 15.6 seconds. Decode/validate/re-encode is byte-identical for both
files. They contain 588/70 draws, 230/163 live textures and the full owned
microcode, constants, vertex/index data and texture levels. No snapshot,
microcode, shader bank or image enters source control.

Standalone Vita replay restores those textures and executes each selected
frame with identical fresh black/color/depth/stencil history. It reproduces
the same five different pixels per frame and the original 1/2 pixels outside
2/255. The GPU replay images are byte-identical to the actual-game GPU images.
The replay does not reconstruct arbitrary prior backbuffer or target history,
so this agreement is evidence for these inputs, not a general replay contract.

Strict `-invpos` variants for all 18 live vertex programs produce exactly the
same images and counters as the baseline. That compiler option is rejected
as a fix for these differences; no public compiler profile changes.

Keeping the live GPU bank but lowering only draw 296 at 2251 through the
existing GXM packed CPU fallback removes its sole out-of-tolerance pixel.
The remaining four differences have maximum delta 2. Lowering only draw 54
at 2851 removes both out-of-tolerance pixels; the remaining three differences
have maximum delta 1. The GPU counts fall only from 158 to 157 and from 7
to 6. These are diagnostic substitutions, not game-specific production
exceptions. They locate the responsible draws; raw arithmetic, clip conversion
and rasterization still need separation to identify the actual cause.

Private evidence: `game-frame-replay-v1-console.log`,
`game-frame-isolation-v3-console.log`, and
`held-reserve-and-replay-v1-comparison.json`. The first isolation attempt used
the generic full CPU layout, which the GXM diagnostic correctly rejected.
The successful retry uses its existing packed fallback and validates the
modified frame before submission. All replay jobs terminate, and the final
device snapshot contains only SceShell with memory setting 1.

## Partial mip chains affect the desktop reference

The existing GLES2 reference visibly differs from GXM. A separate private
Windows observer records actual partial chains at 512x512/8, 256x256/7,
128x128/6, 64x64/5 and 32x32/4 levels. These bindings use linear min/mag/mip
filters and bias approximately -0.8. `gles2::gl_min_filter` disables mipmapped
sampling unless `whole_mip_chain` reaches 1x1; GXM admits the available partial
chain. Thus GLES2 base-only sampling is not a like-for-like mip reference.
The observer changes no sampler behavior, exits zero and matches all 2,998
guest records against the same reference prefix. Public sources and CMake
configuration are restored after freezing its executable.

A fresh SDL GPU CPU-vertex reference supports the available mip count and LOD
bias. It exits zero and matches 2,998 guest records. This greatly reduces the
image disagreement but does not remove it:

| Guest frame | Exact pixels | Pixels within 2/255 | Pixels outside 2/255 | Maximum channel delta |
|---|---:|---:|---:|---:|
| 2251 | 211,851 | 286,357 | 20,843 | 188 |
| 2851 | 253,388 | 301,178 | 6,022 | 158 |

Each image has 307,200 pixels. Both comparisons still fail the unchanged
2/255 threshold. The sampler difference is a concrete contributor; remaining
vertex, sampling and raster differences require isolation rather than a
tolerance increase. Raw images, reports, executables and shader banks stay
outside source.

A separate actual Windows GLES2 run enables programmable GPU vertices and
records 32,841 GPU draws and 24,800 CPU fallbacks. Both selected images are
byte-identical in RGB to the GLES2 CPU-vertex reference: all 307,200 pixels at
each frame have zero channel difference. Its 2,998 guest records match the
reference prefix. This closes those two desktop GLES2 image checks without
closing the remaining GXM raster/numeric differences or other routes.

## Admission investigation and current checks

A read-only Windows diagnostic replays the 29 captured bindings. Existing
128-vertex admission accepts 17 and rejects 12. Nine rejected cases accept
every single-vertex range: 14, 18, 19, 21, 22, 24, 26, 27 and 28. Group size two
still rejects some chunks in seven of those cases; a blanket smaller-group
change is not established as efficient. Case 17 rejects exceptional constants;
20 and 23 still reject every individual vertex at instructions 51 and 58.
This identifies lost range correlation, not permission to bypass the numeric
guard or proof that the nine new cases can run safely and efficiently on GXM.
Production admission, group boundaries and fallback reasons remain unchanged.

The private fixed-stage uniform experiment retains 480 reference fixtures /
4,320 sampled pixels at max 0/255. Three alternating rounds total 826,658 us
for the baseline versus 818,613 us for the candidate uniform region, about
0.97% locally; no public uniform change is adopted.

Current Windows x64 actual-driver GLSL vertex checks pass 11 cases / 3,045
assertions. Native backend, GXM metadata/resource and combiner-source checks
pass another 86 cases / 11,994 assertions. They do not replace actual-game
pixel, audio, memory and performance qualification or the full milestone suite.
