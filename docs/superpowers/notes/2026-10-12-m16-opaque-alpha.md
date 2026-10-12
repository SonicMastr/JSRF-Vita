# Opaque alpha candidate

The actual JSRF v41 observer (base 29ed9ca) counted 101346 dominant fixed
material draws, including 17623 with opaque uploaded texture chains and
opaque vertex alpha. It changed no shader. Its PC trace has 217378 samples,
594.511 ms and 1255 resolved functions; these are sampled PCs, not timed PFT
records. Observer timing is excluded from production comparisons.

Candidate: omit the alpha comparison only for the two Modulate stages
Texture*Diffuse, then Texture*Current; unlit fixed vertices; UV0/UV1; no
texture matrices; Greater with finite reference in [0,0.5]. Both texture
chains must have all declared levels initialized and opaque. RGBA8 alpha
bytes must equal 255, BC2 explicit alpha nibbles equal 15, and BC1 must not
use the transparent selector in its three-color mode. Edge-block padding is
checked conservatively. Every upload first clears the old level certificate;
targets and missing IDs are unknown. White ID0 is opaque. This stronger
all-level rule covers mip filtering, incomplete-chain base filtering and
two stages binding one texture with different samplers without changing GL.

Scan owned vertices, including unused vertices, rejecting malformed layouts,
duplicates, unsupported color/position/UV formats, nonfinite coordinates and
nonpositive/cancellation-prone clip w. Require UBYTE4 color alpha 255 (or the
existing white default), bounded finite Float3/4 xyz, bounded Float2/3/4 UVs,
bounded finite matrix and LOD bias. The fixed shader ignores position w.
The positive-w guard uses (sum of absolute products + 1)/256, considerably
larger than seven highp relative roundings at 2^-16; it is an admission guard,
not a shader arithmetic change. A reference at most 0.5 leaves ample distance
from opaque constant-alpha interpolation/filter rounding and byte comparison.
See [GLSL ES 1.00 section 4.5.2](https://registry.khronos.org/OpenGL/specs/es/2.0/GLSL_ES_Specification_1.00.pdf).

Only the fragment comparison key becomes Always; all RGBA equations, numeric
uniforms, blending, depth/stencil, ordering and vertex shader stay unchanged.
The eight shared stage/combiner and 32 native-pair limits remain. Cold,
failed or saturated admission uses the original generic Greater program and
original draw uniforms. No render-target readback, CDRAM copy or new GL call.

The GPU benefit is a hypothesis: the local SDK Graphics Internals guide
describes fragment-discard visibility restrictions and visibility flushes
when switching discard/depth-replacement and opaque/translucent classes.
Compiler cycle estimates cannot establish actual fragment duration. Require
pixel checks, actual JSRF qualification, isolated cost gate and unchanged
production gates before adopting. Full-route images/hashes/audio, production
memory and stable 60fps remain open.

Qualification: red unit tests failed nine positive assertions against rejecting
stubs. Final quick x64 checks pass 16 cases/2251 assertions; x86 checks pass
11 cases/126 assertions. Actual VitaGL pixel probe v2 passes all six selected
cases/2283 assertions (nine unrelated cases unselected), including opaque
Greater versus Always RGBA, final clamp ordering and NV2A GPU/CPU vertices.
Vita build is warning-free. Actual CPU SELF .text grows 4998 bytes versus
v39, with unchanged .data/.bss.

Cold actual JSRF v42 completes 50 virtual seconds, with one pending plan and
zero specialized opaque draws; garage 5.55/5.57/5.56 FPS reflects the generic
cold fallback and is excluded from warm comparisons. Warm separate GPU v43
and CPU v44 each specialize 11000 draws, keep 86227 GPU /9575 CPU vertex
draws and unchanged guest peaks (100737024 reserved/93237248 committed).
All runs restore configuration exactly and leave the application absent.

Uncaptured GPU windows 2881/2941 improve from v40's 13.40/13.30 to
15.22/15.12 FPS (13.58%/13.68%). CPU windows 2821/2881/2941 improve from
v39's 13.22/13.38/13.30 to 15.03/15.59/15.13 FPS (13.69%/16.52%/13.76%).
These matching garage measurements pass the unchanged 5% gate. They do not
establish full-route production performance or 60fps.

v43 SGX is 16244208 bytes, native loader zero data errors/warnings; GUI/replay
remains unverified. v44 CPU has 227235 samples/556.731 ms/1250 resolved
functions, clean native export with matching SELF/runtime segments. The
certificate scan itself accounts for 8.17% of sampled PCs: this is the next
optimization target, not an exclusive timed-function duration. Known timed
PFT and PMON correlation problems remain open. Both raw traces, binaries,
source, shader cache and hashes are indexed in Desktop/jsrf-razor.

The actual v43 cache hit 9861a2e8e6746a67 matches the previous vertex source
and every RGBA statement exactly; only alpha comparison statements differ.
Its GXP compiler estimate falls 24 to 10 cycles with two unconditional texture
reads. The bounded helper completed with a complete warning-free report, but
its process exit code was unavailable. This is compiler cost, not GPU timing.
## Retaining the original alpha-test shader: rejected

Public CPU v59 attributes 16,997 / 243,338 PC samples (6.98%) to the opaque
vertex certificate. A private v61 tests whether avoiding that scan outweighs
its GPU saving: select the original fixed alpha-test shader for every draw.
Shader source, RGBA/depth behavior, vertex admission and all budgets stay
unchanged. The ordinary public certificate remains enabled.

Actual JSRF v61 completes fifty virtual seconds with unchanged GPU/CPU draw
counts and guest peaks, exact restored configuration and application absence.
Its own-SELF native CPU export is clean: 205,309 samples over 577.419 ms,
6,469 unresolved and 1,245 resolved functions. The certificate disappears
from the sample table, but that does not establish a wall-time saving.
Uncaptured garage windows 2881/2941 fall from v59's 15.28/15.16 to
13.37/13.28 FPS: the matched mean is 12.45% lower. Reject the experiment.
The capture-affected 2851 window is excluded.

The CPU package retains its own raw trace, ELF/SELF, source, reports, cache
provenance and hashes under Desktop/jsrf-razor. A separate GPU v62 build is
frozen but never launched; its negative CPU result makes another long route
unnecessary. No candidate SGX qualification or GUI replay is claimed.
The current public CPU v59 and SGX v60 remain available for inspection.
