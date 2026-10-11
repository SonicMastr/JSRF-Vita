# Native GXM RHI vertex submission

This records the M16-D3/D8 diagnostic integration after the [native Cg
emitter qualification](2026-10-10-m16-cg-vertices.md). It does not qualify
the native game renderer or the remaining NV2A pipeline.

## Owned identity and offline entry

`VertexProgramSnapshot::create_microcode` copies exactly the XVS header's
word count, decodes that copy and retains all words after an early END.
The game shader record now uses this constructor. A queued draw owns its
program, used constants, dimensions and raw vertex bytes after the producer
overwrites its inputs or deletes the game shader. IR-only snapshots remain
usable by the CPU path but cannot match an offline GXP bank.

`GxmVertexBank` is a view of immutable compiled build data with static
lifetime. Matching compares every word, never just a hash or decoded IR.
A bounded weak ownership cache avoids repeating this comparison on each
draw and guards against reused host addresses after shader deletion. It
does not keep deleted shader source allocations alive. Packaging and
verification of a user-generated bank remain a separate build-tool task;
the qualified device harness supplies a private compiled bank directly.

The native Cg entry uses canonical referenced inputs independent of the
declaration mask. It runs the shared NV2A lowering, converts window position
to clip coordinates once, snaps XY to the 1/16-pixel grid, clamps signed W
as the CPU reference does and scales the four texture coordinate outputs.
GXM viewport Z offset/scale 0.5 converts `2*depth-W` back to D3D depth.
The entry exports front colors, four texture coordinates, fog, point size
and back colors; exporting these does not implement their raster state.

All 124 distinct private census programs and three synthetic RHI programs
compile under the qualified SDK flags `-O1 -nofastmath -bestprecision
-nofastint -Werror`, vertex profile `sce_vp_psp2`, retaining SDBs. The game
programs are compile coverage, not 124 rendered device cases. These files
and their words are private artifacts outside the repository.

## Compact fetch and bounded handles

GXM reflection supplies each compiled attribute's resource index. Declared
inputs use the original compact Float1/2/3/4 or normalized byte layout,
including unaligned offsets and odd strides. Undeclared inputs bind an
immutable float4-zero stream with stride zero. The SDK graphics guide 4.4
defines constant streams and typed padding: Float1-3 pad W to one, whereas
an undeclared NV2A input must be all zero. A single read-only 4 KiB main
memory block supplies those zeros; no draw-sized CDRAM expansion is needed.

The cache retains at most 32 patched vertex/fragment pairs. Identity includes
the exact bank entry, NV2A input mapping, typed offsets/stride/zero streams,
fragment sampling family and normalized blend state. The CPU registry uses
fixed arrays and preflights before patching. Fragment linking uses the exact
native vertex GXP, as required for sparse TEXCOORD remapping (SDK guide 5.9).
No handle is evicted while outstanding vertex or fragment work can use it.
Partial driver failures retain handles for context-drained teardown.

Admitted draws read the original immutable DrawCall by reference, upload
owned uniforms through SDK reflection and copy raw geometry once into the
bounded GPU stream pool. No CPU `VertexOut` expansion occurs. Default
uniform reservations happen after any mid-scene geometry flush; reservations
are not sticky. The existing separate vertex/fragment retirement remains.

Missing microcode, rejected preliminary numeric domains and cache pressure
select counted CPU fallbacks from the owned snapshot. Their packed geometry
must fit a stream slot before patching or submission. Unsupported pipeline
state still rejects the complete frame; it does not become a skipped draw.
`GXM native vertex admission` reports GPU/CPU admissions and separate bank,
numeric and budget rejection counters. These count admission attempts.

Two SDK details were checked on the installed headers and actual device:

- `sceGxmProgramGetSize` excludes psp2cgc's four-byte file padding. All 127
  compiled files have exactly the reflected size rounded to four bytes.
  Checking raw file length for equality rejected valid compiled programs.
- `gxm/context.h` documents the initial enabled W clamp at 1e-5. The native
  diagnostic path disables it because its NV2A tail already clamps W; a
  second clamp would change small-W geometry.

## Actual RHI device evidence

The synthetic harness links the actual `rhi_gxm`, `rhi_commands` and
`xshader` archives, without vitaGL or a runtime compiler. Its three GXPs
use the real entry, full microcode matching, layout patcher, reflected owned
uniforms, fragment linker and `FrameList` submission.

Each stream pool runs a CPU-only reference context followed by a native-bank
context. Nineteen cases cover Float1-4 and normalized byte input, unaligned
compact attributes, color-only and point/linear texture paths, texel scales,
relative constants, undeclared zero inputs, a full-word mismatch and a NaN
constant fallback. Every producer allocation is overwritten/deleted before
execution; recorded frames are reset after submission. Completed geometry
is poisoned before reading the reference pixels. Both pools match exactly:
maximum RGBA error 0/255, with the existing 2/255 limit unchanged.

The same native contexts submit two large raw draws across a stream-slot
boundary and 36 further layout variants. Each records 56 submitted frames,
34 native draw admissions, 23 CPU admissions, one bank miss, one numeric
rejection, 21 budget rejections, 32 retained pairs and one mid-scene flush.
The 500,876 streamed geometry bytes include these stress and fallback draws.
Textures upload 240 bytes per context; unchanged geometry admission does
not introduce a texture copy. All three free-memory counts return exactly:
user 252,706,816, CDRAM 117,440,512, contiguous 27,262,976 bytes. This harness
has no guest block, so these totals do not establish a native-game budget.

Private evidence is `gxm-vertex-bank-probe`, its source snapshots, frozen
SELF/ELF pairs, strict bank identity and versioned device-console logs under
the M16 profile directory. Failed v1/v2 attempts are preserved alongside
passing v3/v4/v5. The final v5 SELF SHA-256 is
`7511c5a2f1e95e512cac16e2e43c2a8008851dbc001ef9bb5f9c3538a4a1af26`;
its matching ELF is
`c72802e1b91a387832be3d7f5049876b4eb7eb6431c07488d836391ac80452e0`.
The probe sources and source digests are archived beside that pair.
No game data, GXPs, symbols,
executables, captures or reference images are committed.

Final full Windows unit suites pass: x86 1,537 cases/2,219,479 assertions
and x64 1,403 cases/2,114,189 assertions. Run them sequentially: existing
symbol-database fixtures share OS temporary directory names. A stale test
index selected an EXP kernel after the fixture list grew; the test now
selects the appended logo fixture from the list. Renderer code was unchanged
for that fix. Linux GCC and Clang each pass the selected 66 cases/737
assertions, with explicit headless-video skips. Portable GCC/Clang/FMA checks
pass, ARMv7 compiles, and AArch64 is unavailable. Normal and Razor native-host
builds are warning-free. The Razor-enabled GXM smoke app passes 700 frames
and restores all memory counts exactly; its default bank is empty. These
checks do not replace the pending real-game integration suite or fresh
production Razor intervals. Original devkit memory mode 1 is restored and
the process listing contains only the shell.

## Remaining qualification

The diagnostic API now submits owned NV2A vertices natively. Production bank
generation/embedding, complete combiner/texture/state/target coverage,
general raster/domain qualification, game budgets and matched native-game
Razor/image/hash/audio/FPS windows remain required. The host exposes no
`--renderer gxm` option and GPU vertices remain experimental. No new game
FPS improvement or production Razor result is inferred from these tests.
