# Native GXM combiner coverage and cost

This is a diagnostic checkpoint under M16-D8, extending the M5 section 2.1
arithmetic contract. It does not qualify a game renderer or establish a game
FPS improvement. The host still exposes no `--renderer gxm` option.

## Implementation

The offline fixed bank has nine strict GXP/SDB pairs. The new Cg vertex program
accepts position, both colors and four float4 coordinate sets in a 112-byte
owned CPU-fallback layout. The full fragment program runs up to eight general
combiners, both halves and all mappings/products/dots/mux/sum/blue-to-alpha,
shared/unique constants, defined/default final combiners, and alpha comparisons.
It also implements the existing two fixed stages with CURRENT dependencies.
Four texture stages implement NONE, PROJECT2D/PROJECT3D on 2D images,
PASSTHRU and BUMPENVMAP, preserving the M5 FOGCOLOR register contract.

Native NV2A entries link this fragment against their exact vertex GXP, including
sparse output remapping. CPU fallback packs all seven varyings from owned
VertexOut results. Both paths reserve and write uniforms after geometry flushes.
Pure float/byte combiner-input packing is shared with GLES2, without GL calls.

Persistent image revisions now supply all four native descriptors. Uploads,
copy-on-write and fragment retirement retain their existing ownership rules.
Inactive samplers bind one immutable 4 KiB uncached-main white block: SDK
graphics guide section 2.6 permits hoisted nondependent texture queries.
The full path introduces no per-draw CDRAM image expansion or upload. Qualified
linear sampling retains four point queries and float interpolation.

Four fixed fragment families retain at most 32 blend/mask variants each, with
whole-frame budget preflight. Native pairs have a separate 32-entry bound.
The old 64 KiB fragment USSE pool failed the actual native/full link with
`0x805B0024`, verified as `SCE_GXM_ERROR_OUT_OF_FRAGMENT_USSE_MEMORY` in the
SDK companion and shader-patcher API. A fixed 3 MiB uncached-main reservation
accommodates 64 retained full pairs plus the smaller families and patcher
tails for this checkpoint. Production shader/resource budgets remain open.
`GXM patcher` uses the installed SDK accounting functions to report actual
host, buffer, vertex USSE and fragment USSE allocations separately.

## Device correctness and ownership

Normal v6 and Razor v5 each pass 156 CPU-reference cases in each geometry pool
within the unchanged 2/255 tolerance. These include all input/output mappings,
0..8 stages, shared/unique constants, RGB products/dots/mux, alpha mux MSB/LSB
at byte boundaries, blue-to-alpha and repeated destinations, all sixteen
register selectors, writable/read-only/reserved destinations, defined/default
final combiners, specular fallback, four texture bindings, bump dependencies,
point/explicit linear sampling, projected zero/nonunit W, two fixed stages,
all alpha comparisons and signed/out-of-range input colors.

Producer geometry is erased before submission. Recorded frames are reset
after execution, and completed geometry is poisoned before fragment readback.
Each final smoke context submits 506 frames; legacy blend/stream/display/texture
checks remain enabled. All three memory counts return exactly to baseline:
252,706,816 user, 117,440,512 CDRAM and 27,262,976 contiguous bytes.

Private native bank v9 embeds the same three synthetic programs through public
packaging. Its 27 native/CPU pixel cases match exactly (0/255) in both pools,
including full fragments for straight, relative and constant vertex programs,
texture/alpha state and owned fallback. Each main native context reports
39 GPU/26 CPU draws, one bank miss, one numeric rejection, 24 program-budget
rejections and 32 retained pairs. A further context retains 32 native full pairs
and 32 fixed full blend pairs, reporting 1,197,368 fragment USSE bytes. Exact
memory restoration follows teardown. This is synthetic pressure coverage,
not a census of rendered game programs.

## Cost and capture

The generic program is unsuitable for gameplay. Two full-screen constant-varying
checks measure submission through retirement/readback, including display work:

| Build/pool | One stage (us) | Eight stages (us) |
|---|---:|---:|
| Normal / uncached main | 1,431,220 | 5,323,843 |
| Normal / CDRAM | 1,415,642 | 5,344,504 |
| Razor / uncached main | 1,988,767 | 5,077,699 |
| Razor / CDRAM | 1,983,005 | 5,143,596 |

Clocks remain CPU 333/bus 222/GPU 111 MHz. These timings are neither pure GPU
cycles nor game FPS, and capture overhead prevents treating the build rows as
a speed comparison. The old full-screen arithmetic sweep timed out at 120 s;
the final suite uses small triangles for arithmetic plus these two separate
full-screen checks. No production pacing threshold or pixel tolerance changed.

The fresh Razor hook triggers at display frame 350; console ordering places
capture around the one-stage full-screen scene and its presentation. The SGX
is preserved privately alongside the matching SELF/ELF and fixed shader SDBs.
The Occam SQLite export was stopped after more than 120 seconds with only
its loading message; raw SGX and logs remain available, and no GPU cycle
analysis is claimed. The generic GXP is 38,696 bytes. Strict private compiler experiments with a
non-unrolled loop, a dynamic loop bound and non-flattened branch hints produce
38,696, 39,304 and 39,152 bytes respectively; none demonstrates an improvement.
The offline shader analyzer did not finish its generic statistics pass, so
no estimated cycles are claimed. Direct material-specific code is the next
optimization; generic decoding must remain a coverage/fallback baseline.

## Identities and validation

Private frozen normal v6:
SELF `967e6354bb37fc01009f72331a377558205f43acbebabd039e34c40c3a3757aa`;
ELF `3f4ce3f39f74b7de43cbbda69a47053fe1c9d5d72afa7085daaeaf5d755c3aff`.

Private frozen Razor v5:
SELF `a60e62c395e452c7d0ae5aee57b84a2d29263ae327f3c91cf1695ad692d4b6cb`;
ELF `15a4fafa9ee925f7ae5fa16dccb95635b24e1122e7b877c09b37d6a4d91a0444`;
SGX `d8f81fc9c6a24540200628d973f703245dff2efbf73724e1cf40f7f79d7bd5f9`.

Targeted Windows x86/x64 checks each pass 63 cases/2,705 assertions. Linux
GCC/Clang pass the selected RHI checks with explicit headless skips. Seven
offline bank tests pass, and all nine strict current GXP/SDB pairs verify.
Normal/Razor smoke and native-host builds retain warnings as errors. Generated
banks, binaries, symbols, captures and producer snapshots remain uncommitted.

Depth/stencil/culling, target/clear transitions, compressed/mipped textures,
general texture modes/raster domains, production memory budgets and matched
game Razor/image/hash/audio/FPS windows still require implementation and
qualification. Milestone review, full integration checks and PR/merge remain
pending. Original devkit memory mode 1 is restored and authoritative readback
confirms only shell PID `0x00031f17` remains.
