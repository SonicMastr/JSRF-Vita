# M16 GXM pre-transformed coordinate mapping

## Contract

The live RHI census records PreTransformed draws with the 112-byte full layout
and UV0/UV1 selectors. M3b ruling R8 and `fixed.vs.hlsl::pre_transformed_uv`
define stage zero/one selection: UV1 selects the second input; every other valid
source selects UV0. Stages two/three keep their own coordinates. Positions and
colors are final; lighting and texture matrices do not run on this path.

GXM applies selection through vertex-fetch offsets, using the same compiled
shader definitions and fragment links. Full triangle/line and point entries
each retain four static fetch variants. Compact textured triangle/line and
point entries each retain two variants: UV0 comes from the recorded stream;
absent UV1 supplies xy=(0,0) from the existing immutable zero-stride stream.
Solid entries do not consume coordinates. This adds eight static patched
vertex programs, no new fragment variants, no vertex rewrites, no per-draw
uniform reservations and no texture copies. Shader-memory/pair limits and
geometry-slot bounds remain unchanged. Context-drained teardown releases every
variant. Fixed and programmable draws keep their separate execution contracts.

Invalid source enums, pixel stages and pipeline state remain rejected. Clearing
vertex-only state from the local pixel comparison happens after validation and
does not change the recorded draw. CPU NV2A fallbacks use the canonical UV0/UV1
key, selecting their already computed coordinates without another transform.

## Host and device validation

Thirty-six new host admission assertions failed before implementation. The
Windows x86/x64 and Linux GCC/Clang each pass 67 selected cases / 5235 assertions.
Device fixtures check
distinct UV0/UV1 values, four independently sampled full-coordinate stages,
compact missing UV1, points, poisoned inactive fixed uniforms, frame reset and
completed-geometry poisoning. They alternate compact/full fetch variants and
check a single 16-byte upload with restored texture residency. The initial
resource fixture omitted Present; the device rejected it before the new draws.
Both resource submissions now end in Present, without changing admission.

Normal and Razor full smoke checks pass in both memory pools: 62 new submissions
with 60 coordinate reference pixels, 1,588 total frames / 1,654 RHI scenes,
12,316,932 geometry bytes and 44 mid-scene flushes per pool. Every prior reference
passes with the unchanged 2/255 bound. Vertex USSE rises by 2,080 bytes to 45,312
of the existing 65,536-byte reservation; fragment USSE remains 365,192 bytes of
3 MiB. The geometry pool stays 768 KiB. Texture traffic is 6,412 uploaded /
11,040 initialized / 848 preserved mip bytes, with six COW revisions and zero
resident images after release. User/CDRAM/contiguous free memory restores to
252,706,816 / 117,440,512 / 27,262,976 bytes after every full context.

Normal and Razor mixed/native probes retain all 145 native parity cases at 0/255,
24 point cases at 0/255, 32-pair pressure/recovery, and native GPU retention /
owned CPU overflow after these new coordinate checks and fixed draws. Its peak
vertex/fragment USSE is 45,016 / 2,528,408 bytes, within the unchanged bounds.
Both memory pools restore their original user/CDRAM/contiguous free memory.

Post-fix observer-v7 has no structural diagnostic admission errors across 2,998
consecutive RHI frames / 245,241 draws; all 2,999 guest hashes match reference-v3.
Only the diagnostic-error histogram changes from observer-v6. This is structural
admission evidence, not program-cache/texture-capacity or live GPU pixel parity.

A fresh frame-1475 Razor capture is 4,649,424 bytes, SHA256
`fdf87d5fe1e8526f32bd620aa767a8371126974f7464b54366e0a0af17151f58`.
Occam loads it and still refuses export with “This model type cannot be
exported.” No GPU-cycle, bandwidth or FPS claim follows from that capture.

Private packages/logs and their identities are `gxm-pretransformed-v2`,
`gxm-pretransformed-razor-v1`, `gxm-pretransformed-native-v2` and
`gxm-pretransformed-native-razor-v1` in the existing m16 profile directory.
Observer-v7/ref-v3 report/hash files are retained there too. The devkit's original
memory setting 1 is restored after qualification; these checks ran at setting 0.

This closes a coordinate-mapping gap. Live 18/2 shader parity, production
texture budgets, real-game GXM adoption and complete NV2A coverage remain open.
