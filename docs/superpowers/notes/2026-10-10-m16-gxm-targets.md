# Native GXM target scenes and direct sampling

The diagnostic RHI now executes ordered offscreen and back-buffer passes with
RGBA8 color and optional logical D24S8 depth attachments. The owned native NV2A
and CPU fallback routes use each pass's actual dimensions. This extends the
existing renderer; it does not enable the production game GXM backend or close
complete NV2A coverage.

## Hardware contract and traffic

Graphics Internals Guide sections 2 and 3.2–3.5 describe tiled rendering,
writable surface mappings, target allocation and scene order. Critical values
and prototypes were checked against SDK `gxm/context.h`, `surface.h`,
`render_target.h`, `texture.h`, `defs.h` and the corresponding VitaSDK headers.

The existing 4 MiB CDRAM image pool is GPU read/write mapped. A color surface
renders to the exact offset its texture later samples. Target creation and
transitions perform no CPU image fill, readback, copy or re-upload. Existing
sampled-image uploads and copy-on-write revisions remain separate. Geometry
still copies from owned frame bytes into its bounded mapped stream pool, and
the existing GPU presentation pass samples the back buffer for scan-out.
Submission counters do not measure total GPU memory bandwidth.

Linear RGBA8 rows use eight-pixel pitch. Logical D24S8 target images have
DF32/S8 backing, 32-sample pitch and conservative border-tile rows; depth and
stencil bases remain 16-byte aligned. For 17×13, color occupies 1,248 bytes;
depth/stencil occupies 5,120 bytes with stencil at offset 4,096. Back-buffer
depth retains its separate 1,536,000-byte uncached-main backing. These are
bounded bring-up representations, pending production precision/budget checks.

Native render targets are bounded to 32 color objects and one queued scene
per object. Image storage remains bounded to 128 images / 4 MiB. Object-budget
preflight precedes shader patching and resource creation. Pressure may wait for
the last accepted frame's fragment notification and replan once. Objects retire
from accepted resource history, never from a rejected proposed frame.

Each RHI pass opens and closes a GXM scene, with clears inside that scene.
SDK scene order covers fragment-to-fragment rendering and sampling; the last
scene's notification fences all target image uses in that frame. Geometry
retirement still follows vertex notifications. Vertex-texture reads are not
admitted, so the fragment-to-vertex dependency flags are not needed here.

First-use color/depth/stencil clears follow M8 independently. Depth history is
keyed by depth image, allowing two colors to share it. Leading clears of both
planes avoid old-history loads; independent clears preserve the other plane.
Passes without a depth attachment ignore depth/stencil clears, tests and writes.
Contained viewports and native snapshot dimensions are checked against planned
persistent target descriptions before submission. NV2A tails and their owned
CPU fallback use the full actual target viewport.

## Device qualification

Normal and Razor builds pass the same checks through actual RHI submission,
in both uncached-main and CDRAM geometry pools:

- 44 target frames per pool: asymmetric 17×13 orientation, a 9×7 sampling
  chain, shared depth, empty/no-depth gaps, independent clears, first-use
  attachments, dropped-frame resource absorption and queued destruction;
- 32 queued create/render/sample/destroy frames without intermediate readback,
  geometry poisoning or global finish; final output remains exact;
- a 33-object frame rejects, then the same ids succeed in a 32-object frame,
  proving rejection did not commit resource creation;
- zero incremental CPU image uploads, initialization or copy-on-write images
  across the target checks, asserted from actual backend counters;
- the existing 362 raster, 162 general combiner and 155 actual specialized-bank
  reference draws per pool continue to pass their established bounds.

Each main context submits 918 frames / 996 scenes, with 371 depth/stencil scenes
and 10 forced history loads. These are ownership/reference runs, not game FPS
or measured GPU cycle results. User/CDRAM/contiguous free memory returns exactly
to 252,706,816 / 117,440,512 / 27,262,976 bytes after each teardown.

The private actual-RHI native probe expands from 35 to 49 pixel cases. It adds
all eight depth functions on 17×13 targets and each of three native bank entries
with full combiners and optional textures, followed by target sampling. Recorded
offset viewports differ deliberately from the native full-target transform.
Normal and Razor probes match owned CPU fallback exactly (0/255 maximum error)
in both pools. Cache pressure still reaches 32 retained native pairs and counts
bank, numeric and budget fallback; generic and specialized paths each exercise
32 native plus 32 fixed blend pairs. Every memory pool restores exactly.

Windows x86/x64 selected tests pass 76 cases / 2,916 assertions each. Linux
GCC/Clang pass 100 / 30,678 each, with headless GPU skips. Normal/Razor SDK smoke
and empty-bank native-host builds are warning-free. Target admission initially
failed on the previous back-buffer-only restriction before implementation.

The target-specific Razor build triggers after display frame 874, before the
first target chain. Its SGX capture is saved privately. Occam loads it, but
SQLite export rejects the GPU model with “This model type cannot be exported.”
No extracted GPU cycle/bandwidth claim follows from this capture.

## Frozen identities and limits

Private artifacts are under `jsrf-m16-profile-20261010` outside the repository.
Normal main run `gxm-target-scenes-v1`, target-specific Razor main run
`gxm-target-scenes-razor-v2`, and normal/Razor native probes
`gxm-target-native-v1` / `gxm-target-native-razor-v1` retain matching SELF/ELF.
Fixed/native/material banks, their symbols and identities, private probe sources
and the changed renderer sources are frozen in `gxm-target-qualified-inputs`.
Its inventory SHA-256 is
`6d38e3d7c66c625927a258b53b22bb8fab763503e7b97aaee0be8c3dbf1ab8c4`.

| Artifact | SHA-256 |
|---|---|
| Normal target SELF | `07fa0f0278b1768a09ce3714ed267e024a0486bc1540e7d143727a6dc709356f` |
| Normal target ELF | `bd1162bbcefcb2ce3feb7ea1c84f155d36fa493cc43a8c468316aadf7fb25213` |
| Target Razor SELF | `9ef4d8ea45031b192edc4ba740bbe0a4bdb1d73c7d4bffe13e011e54e3bf49bb` |
| Target Razor ELF | `14649711fbaf5c7e3d12e6268c0a97f156ff464d0977b47925961efe4d21a3a7` |
| Target SGX | `312d281b37ad44e9fdd758116c66206d729d831a92114857b9bab1103655d81f` |
| Normal native SELF | `8badb7bcc2f3f616250902ca305f71ee521faa1288eb719e69147e73dc2e5585` |
| Normal native ELF | `f048f6f3fad5eda6f994f8461e6ff59dfd19ab31a00f94c8efddbe25517687ae` |
| Razor native SELF | `23da0ee9b3570b9b38acff0a0221b096eb372a77de4849df7be70323cf411a37` |
| Razor native ELF | `cc411c9550ba73713505db4e8e3af3ac09f124ffc7e7a85d6cec8d452145191f` |

No private shaders, words, images, captures or executables are committed.
Remaining gates include other sampled formats and mips, sampler/raster/primitive
domains, resource-only frames, production shader/target memory budgets, game
material census and native-bank admission, other-platform GPU vertex integration,
and matched real-game Razor/image/hash/audio/FPS validation. Full milestone
tests, whole-branch review, PR and merge remain pending.
