# M16 native GXM mip and sampler integration

## Behavior

Fixed, generic-combiner and direct-material fragments share one authored Cg
sampling implementation. CMake embeds it into the host material emitter;
offline bank identities include its digest. Changing it invalidates both
fixed and material banks. The standalone WSL emitter generates the same header.

Sampling preserves independent point/linear minification and magnification,
point/linear mip selection, floating LOD bias, wrap/clamp/mirror and disabled
mip sampling. Point samplers without mirror, bias or mip interpolation retain
the nondependent native texture-query path. Other configurations use native
point queries and float bilinear/trilinear interpolation; the existing device
linear-filter mismatch still requires this path to meet the 2/255 reference
bound. Each point tap folds mirror coordinates independently, including taps
across a border. SDK texture.h restricts native MIRROR on linear/arbitrary
images, so it is not used for those images.

LOD derives from the unfurled projected coordinate derivatives. Logical mip
dimensions halve to one; physical backing and offsets follow the preceding
[mip ownership checkpoint](2026-10-10-m16-gxm-mip-ownership.md). Native mip
filtering is disabled for explicit queries, the native bias is neutral, and
the shader interpolates levels in float. Nearest mip and min/mag boundary
comparisons use squared footprints, avoiding a logarithm's rounding at an
exact discrete boundary. The reference equations are
[OpenGL 2.0 sections 3.8.8/3.8.9](https://registry.khronos.org/OpenGL/specs/gl/glspec20.pdf)
(including nearest-mip half ties selecting the lower level).

## Diagnostic findings and fixture corrections

Full sampler runs v1 through v4, followed by focused v1, stopped at newly added
analytic half-mip tests. A private actual-RHI shader trace reads floats back as
their four IEEE bytes. Traces v1/v2 establish the following at x560 in both
geometry pools:

| Quantity | Bits | Value |
|---|---|---|
| Unprojected X derivative | `40000000` | 2 |
| Interpolated coordinate w | `3f7fff00` | 0.999984741 |
| Reciprocal of w | `3f800080` | 1.00001526 |
| Projected X derivative | `40000080` | 2.00003052 |
| Squared footprint | `40800100` | 4.00012207 |
| `exp2(2)` | `40800000` | 4 |

The shader received a footprint above the tie; a fixture that assumes the
GPU interpolates constant unit w exactly was not an exact-tie test. Exact
ties now use binary-exact POT derivatives and M5's supported zero-w identity
projection. Unit-w cases still test both sides of the boundary. NPOT 2/9 and
2/5 derivatives are not exactly representable as floats, so those fixtures
test values on either side instead of asserting an exact analytic tie.

The first checkerboard probe also selected coordinates exactly on nearest
texel boundaries. Its independent expectation did not account for native
interpolation perturbing those coordinates. The corrected nonconstant fixtures
use coordinates away from those boundaries at every tested level. They retain
mixed min/mag, within-level point/bilinear and between-level interpolation
checks. No pixel tolerance, pacing threshold or device clock was changed.

## Focused evidence

Actual-RHI focused v3 passes 423 references / 166 frames per pool: RGBA8,
BC1/BC2, POT and tall/wide NPOT chains, disabled mips, LOD bias, mirror borders,
queued partial mip revisions and retirement. Checker v2 adds 216 nonconstant
references / 91 frames per pool. Every reference exercises fixed, generic and
actually selected material fragments. Static reuse uploads zero bytes.

The first group uploads 2,456 source bytes, initializes 4,656 native bytes,
creates three COW images and preserves 848 unchanged mip bytes. Checker
textures add 1,848 source / 3,296 initialized bytes with no COW. These are
software traffic counters, not measured bus bandwidth.

Normal and Razor native probes pass 109 owned-CPU/native vertex parity cases
per pool with maximum difference 0/255, including both solid and checkerboard
mip levels. Pressure retains 32 native pairs: 121 GPU / 26 CPU draws, one bank
miss, one numeric rejection and 24 budget rejections. Generic and direct
combiner pressure each retain 32 native plus 32 fixed blend pairs.

All three free-memory totals restore exactly in the focused and native probes:
user 252,706,816, CDRAM 117,440,512 and contiguous 27,262,976 bytes. Private
source, GXP/SDB, matching SELF/ELF identities and logs stay outside the checkout
under `jsrf-m16-profile-20261010`.

## Full qualification and capture

Normal v6 and Razor v1 pass 1,204 frames / 1,282 scenes per pool, including all
639 sampler references, the existing 162 combiner references, 362 raster
frames, 44 target frames and 69 compressed references. The main context
reports 250 specialized / 345 generic draws, 210 bank misses and 118 budget
fallbacks. Sampler tests run before the existing material tests and change
their cache occupancy; these totals must not be read as retaining the prior
155 specialized-draw count in addition to all new sampler draws. The same
bounded caches and generic fallback remain in force. All reference pixels
pass; no larger cache hides this test-order pressure.

Whole-run texture traffic is 6,360 source / 10,752 initialized bytes, six COW
images and 848 preserved mip bytes. Static sampler reuse uploads nothing;
target checks still add zero CPU image traffic. All memory totals restore.

The final sampler fixtures shade a pixel-aligned 30-row center strip instead
of 480 rows, preserving gradients, all paths and readbacks. Normal full-screen
fixture v5 also passed both pools. Console write spans fall from 422.53 seconds
(v5) to 101.45 seconds (v6); the Razor v1 process run takes 103.38 seconds.
These are iteration timings, not rendering benchmarks or game FPS evidence.

The fresh SGX capture's time and digest differ from the pre-run record. Occam
loads it, but SQLite export still fails with “This model type cannot be
exported.” Automated GPU cycle/bandwidth analysis remains unavailable.
Current strict fixed/material banks, renderer sources, private probes,
matching SELF/ELF identities, logs and capture are retained in
`gxm-sampler-qualified-inputs`. The original devkit memory setting 1 is
restored after reboot; only SceShell (PID `0x00031e63`) remains.

The frozen inventory contains 859 files; SHA-256
`3a87c1621d4e3c6be48058985a5973b19add57dadc89eb2d410215aba466e81c`.
Fixed and material banks pass the verifier again from that snapshot. A later
comment-only UTF-8 correction in the C++ emitter changes its source identity
but not emitted Cg; all 140 matching compiled programs were reused.

| Artifact | SHA-256 |
|---|---|
| Normal SELF | `621c41aa92afb5bdfb283d8e213ecae3cf357729d2b6ae6e0797b2a8d3152977` |
| Normal ELF | `474093ab08e7473d3691a49c8ca368ef23b01f2b973936f00be5db4c97f566c0` |
| Razor SELF | `37724cf6f313d01fa86da347161203af442a7eecc663fd549dc21bc68013bf80` |
| Razor ELF | `a552aebaff1db62ff3b48dfe0f29e5aca497f44a4b97ee036a1c22edd1a2bc7e` |
| Normal native SELF | `0a75b2d286418ffed341093c1985a50698ea0292b6513a053be8ba7f87cb21c6` |
| Normal native ELF | `4e133df2a2f89edc7b087e579c87b35dd3ec1a714a72d34e2715a26d80ada909` |
| Razor native SELF | `d3062e6c65ba912a19771646dbc2d1464fae3b63fb5f14914ef82b2245ed14f0` |
| Razor native ELF | `d02edebe983b69815ae7a018994081b315697f8410b63f7db9a43c639303d092` |
| Sampler SGX | `5bff71df35c6f88742a9f85d09796befe7dbb5208f492a4a0ce38951dd298870` |

Windows x86/x64 selected units pass 83 cases / 6,984 assertions each. Linux
GCC/Clang pass 107 / 34,746 each with headless GPU skips. Eight fixed-bank
Python checks and seven material-bank checks (with the actual emitter) pass.
Normal/Razor smoke and empty-bank native hosts build warning-free.

Production memory budgets, remaining primitives
and resource-only frames, game material census and renderer adoption,
other-platform GPU vertices, matched real-game Razor/image/hash/audio/FPS,
full milestone suites, strongest whole-branch review, PR and merge remain
open. This checkpoint establishes no game FPS gain.
