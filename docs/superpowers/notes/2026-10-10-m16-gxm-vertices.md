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
does not keep deleted shader source allocations alive. The initial qualified
device harness supplies a private compiled bank directly; the subsequent
build-tool integration generates and verifies the same static-bank contract.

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
  second clamp would change small-W geometry. (Corrected 2026-10-18: the
  tail keeps w's sign, and the GPU culls on positions divided by w, so with
  the clamp off a vertex behind the camera lands mirrored and near-camera
  ground and walls are culled. Both GXM paths now leave the clamp on; see
  the M17 spikes note, "The W clamp and the vanishing ground".)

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

## Offline build packaging checkpoint

`gxm_vertex_generator` scans aligned XVS records in the user's XBE and
deduplicates complete words, or emits the exact native entry from one word
file. `vertex_bank.py` records source/tool identity, verifies strict compiler
and word/Cg/GXP/SDB digests and regenerates each source through a current host
emitter before embedding. A changed source with a freshly signed digest still
fails the actual CMake build. Source generation and compilation invalidate
prior compiled identities before operations that can fail. Generated source
and compiled bank files remain private.

The SDK compiler script retains SDBs and reuses pairs only when compiler,
strict profile, source and both GXP/SDB digests agree. The three-entry bank
reused all three unchanged pairs; deliberate GXP corruption recompiled one
pair and reused the other two. The host tool caches current source/compiler
identity. A repeat Vita build verifies the bank without recompiling C++.
`JSRF_GXM_VERTEX_DIR` embeds the verified static provider. The factory defaults
to this provider, while explicit `{}` selects owned CPU reference. No supplied
directory builds an empty provider. Direct CMake cross builds require a host
emitter in `JSRF_GXM_VERTEX_TOOL`; the build script prepares it automatically.

All 124 accepted private census entries compile, verify against the current
emitter and embed in a warning-free Vita build. Ten rejected scan candidates
do not enter the bank. This remains compile coverage, not game rendering.
The repeatable packaged device probe embeds only three synthetic programs,
without its original hand-written header. It uses the factory's static default
and explicit CPU reference. Both pools again pass all 19 reference cases at
0/255 error, the same 32-pair/fallback/stream pressure checks and exact memory
restoration recorded above. Final packaged v6 SELF SHA-256 is
`799e28161a56c375f558ab3b77f0148a2b8763a9a09722efdd89dfac05c8ebe3`;
matching ELF is
`830a4623706c59f25c7aaaf53794eec066c13cb23bf22ab5d741cf0f710cc2c3`.
Sources, verified synthetic bank identity and matching binaries are frozen
privately in `gxm-packaged-frozen-v6`; the v6 console log contains the PASS.

Eight packaging tests pass with the actual Windows x86/x64 and Linux host
emitters, including re-signed stale-source rejection. Targeted Windows RHI
tests pass 34 cases/547 assertions on each architecture. Normal and Razor
native-host builds also pass with their default empty bank. Final builds
remain warning-free; original device memory mode 1 and shell-only process
state are restored. No new game performance or Razor interval is inferred.

## Remaining qualification

The diagnostic API now submits owned NV2A vertices natively. Bank generation/
verification/embedding is implemented; complete combiner/texture/state/target coverage,
general raster/domain qualification, game budgets and matched native-game
Razor/image/hash/audio/FPS windows remain required. The host exposes no
`--renderer gxm` option and GPU vertices remain experimental. No new game
FPS improvement or production Razor result is inferred from these tests.
