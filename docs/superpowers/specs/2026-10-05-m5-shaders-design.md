# M5: Shaders (NV2A register combiners) — Design

- **Date:** 2026-10-05
- **Status:** Implemented. The decisions were taken by the controller under the user's standing instruction to finish the project autonomously; the work ran inline (AGENTS "How work is organised"). The hand check is `docs/superpowers/notes/2026-10-05-m5-hand-check.md`.
- **Parent spec:** umbrella `2026-10-01-jsrf-decomp-architecture-design.md`, milestone M5 "Shaders" (§11): *a Tokyo-to stage renders correctly (cel shading, outlines); golden-image tests exist.* §10, row "Shader translator": a reference CPU interpreter, checked against the translated shaders on sample inputs.
- **Starting point:** M4b is merged. Every draw renders through rhi's fixed program family (M3b): up to two texture stages, a few D3DTOP operations, and an approximation of every game pixel shader as `texture × diffuse` (M3b-D8).

---

## 1. Goal and exit criteria

**Goal.** Draws that use one of the game's pixel shaders look as the NV2A draws them. Those draws are the characters' cel shading and outlines, the city's lighting and the effects. The shaders are emulated register combiners, not approximated.

**Census (2026-10-05).** This was a deterministic run through boot, title, attract demo, New Game and the GG's Garage, with temporary logging (not committed).
- **Pixel shaders.** The game creates 11 pixel shaders, all register-combiner programs:
  - 1 to 8 general combiner stages;
  - per-stage constants (`PS_COMBINERCOUNT_UNIQUE_C0/C1`) and mux on R0.a's MSB;
  - dot products with blue-to-alpha;
  - input mappings `SIGNED_IDENTITY` and `UNSIGNED_INVERT`.
  The texture modes are `PROJECT2D` on up to four stages, and `BUMPENVMAP` on stage 1 in two of them. Every definition leaves the final combiner at zero.
- **Fixed-function draws.** These use MODULATE, SELECTARG1/2 and BLENDTEXTUREALPHA (op 0xE), with stages past 1 passing through (as M3b's facts §8 found).
- **Texture formats.** 0x3, 0x6, 0x7, 0xC and 0xE. Only 0x7 (X8R8G8B8, swizzled) is not converted; it renders magenta today.
- **Fog.** `FOGENABLE` stays 0 throughout.

**Exit criteria.**
1. **Combiners are emulated.** A draw with a pixel shader runs the NV2A register combiners:
   - the general stages, RGB and alpha;
   - the eight input mappings;
   - AB/CD products or dot products, mux or sum, the six output mappings, blue-to-alpha;
   - per-stage or shared constants;
   - the final combiner, or the fixed-function default when the definition's is zero (M5-D4);
   - texture modes NONE, PROJECT2D, PROJECT3D, PASSTHRU and BUMPENVMAP on four texture stages.
   An unsupported texture mode or register is drawn with a stated fallback, with a `warn_once`, never silently.
2. **A CPU reference interpreter** (`xshader::combiner`) implements the same semantics. It is unit-tested on hand-worked cases for every input mapping, output mapping, operation and register, and on the structures of the game's programs. A GPU test renders sample inputs through the backend's combiner program and must match the reference within 2/255 per channel.
3. **Format 0x7** (X8R8G8B8 swizzled) is converted (alpha forced to 255), so nothing renders magenta on the way to the garage.
4. **Visible result (hand check, written down in words).** In deterministic probe frames of the title's attract demo and the GG's Garage, the characters show their black outlines and banded cel shading, and the city keeps its look. The hand check compares them with the M4b-era frames of the same run.
5. **Golden frames.** `integration_render` (new ctest):
   - runs the deterministic New Game script with probe frames at fixed points (attract demo, garage);
   - compares each frame's 64-bit difference hash (dHash, 9×8 luminance) against `tests/golden/render_hashes.txt`, within a Hamming distance of 6;
   - fails on any skipped-draw reason except `range`.

   The golden file holds only hashes: no image, no pixel data (AGENTS rule 3; M5-D6).
6. **Builds and docs.** All presets build warning-free and all tests pass. README, AGENTS (rendering rules) and the umbrella status are updated.

**Out of scope:**
- a Tokyo-to stage after the tutorial (it needs a gameplay script, which M8 brings; the attract demo renders the city with the same shaders);
- fog (never enabled so far);
- point sprites;
- texture modes the game does not use (cube maps, dot-product modes, dependent reads, clip planes): they fall back to NONE with a warning;
- precompiled per-shader packs (D7) for GXM, which come with that backend.

## 2. Decisions

| # | Decision | Rationale |
|---|---|---|
| M5-D1 | **One uber pixel program for combiners, driven by uniforms.** rhi's pixel program gains a combiner path. It reads the shader's configuration from a uniform block: per stage the four RGB and alpha input bytes, the output words and the constants; the final combiner words; the texture modes. It interprets that configuration with loops and switches. SDL GPU retains this path. M16-D2 explicitly permits direct specialized GLSL ES variants on GLES2 with complete structural identity, numeric uniforms, bounded GPU ownership and generic fallback; all retain this CPU reference and image checks. | The SDL shader stays precompiled (umbrella D7, SDL GPU takes DXBC only), so there is no run-time HLSL compiler. M15's actual Vita profile is far below real time; M16 checks direct GLSL against the same CPU reference and actual driver behavior rather than assuming an interpreter is inexpensive there. |
| M5-D2 | **The register-combiner semantics are xemu's** (`hw/xbox/nv2a/pgraph/glsl/psh.c`), cross-checked against the XDK's `PS_*` encodings; the exact rules are in §2.1. | This is the emulator that runs the most Xbox software. No NV2A documentation is public, and the XDK headers give only the encodings. |
| M5-D3 | **The combiner configuration comes from `D3D_g_RenderState[0..56]`, not from the shader record.** `SetPixelShader` (0x00199BE0) copies the definition's first 0x39 dwords there, and `SetPixelShaderConstant` updates the constants in those slots (xd3d8 already mirrors both: `shaders.cpp`). The texture modes are `PSTEXTUREMODES` (render state 117), and the BUMPENVMAT values are texture-stage states 22–25. | The draw snapshot reads the render-state slots for everything else (facts §11), and this is where a constant change lands. |
| M5-D4 | **A definition whose final-combiner inputs are both zero uses the fixed-function final combiner.** That is `R0.rgb + V1.rgb` when `SPECULARENABLE` is set, and R0.rgb otherwise; alpha is R0.a. **Fog is not drawn** (out of scope, §1): xd3d8 warns once when `FOGENABLE` is set under a pixel shader, and the FOG register reads `FOGCOLOR` with alpha (the fog factor) 1, in the reference and on the GPU alike (final review M1). | `SetPixelShader` writes the final-combiner registers only when they are non-zero (0x00199BE0: method 0x288 is pushed only when device+0x374 ≠ 0). The hardware then keeps what the fixed-function setup last wrote. All 11 of the game's definitions rely on this. |
| M5-D5 | **Four texture stages and four 4-component coordinate sets end to end.** rhi's `TextureBinding textures[4]`, `AttribSlot::Tex2/Tex3`, the interpolants `uv0..uv3 : float4`; xd3d8's `ClipVertex` carries oT0–oT3 whole (projective w included). For fixed-function vertices under a pixel shader, stages 0 and 1 keep their TEXCOORDINDEX, texgen and texture matrix whenever their texture mode is not NONE (final review I2), and stages 2 and 3 read UV sets 2 and 3 untransformed: a TEXCOORDINDEX or texture matrix asking otherwise is warned about once (the game's pixel shaders draw with vertex programs, so it has not been seen). The fixed-function stage path keeps its two stages (M3b). | PROJECT2D divides by w, and the combiner programs read T2 and T3. |
| M5-D6 | **Golden frames are stored as hashes only.** A 64-bit dHash per probe frame (luminance downscaled to 9×8, a bit per horizontal neighbour comparison) is compared within a Hamming distance of 6, which tolerates driver rounding and catches a changed shading or a missing outline. No image, thumbnail or pixel statistic is committed. | Probe images show game art (AGENTS rule 3). A dHash cannot be turned back into the picture, yet it changes when the shading or the geometry does. |
| M5-D7 | **The reference interpreter lives in `libs/xshader`**, next to the vertex-program interpreter. It is pure C++17 with no dependencies, and it is tested on both presets. | The umbrella §10 row asks for a CPU reference for vertex programs *and* combiners; one place for NV2A shader semantics. |
| M5-D8 | **The frame queue never drops a probed frame.** The host gives the `--probe-frames` list to `FrameQueue::keep`. When the queue is full it drops the oldest frame that is not listed, so it may exceed its capacity by the number of listed frames pending. The game never waits. The probe line carries the dHash: `probe frame <n>: ..., <k> colours, dhash <16 hex digits>`. | An unpaced run produces frames faster than the render thread at times, and a dropped probe frame was probed at the next executed one (M3b), so its golden hash would change from run to run. Keeping the few listed frames costs nothing else, and the M3b title-path test can now require the exact frame. Logging the hash lets the test read only the log, with no image on disk. |

M16's diagnostic native GXM backend adds an offline Cg implementation of the
same M5-D2 semantics. It is checked on the devkit against the CPU reference;
its generic full-screen cost prevents production use. This extends the shader
implementation contract without changing the arithmetic or runtime-compilation
rule. GXM coverage/performance limits are governed by M16-D8 and its evidence note.

### 2.1 Combiner semantics (M5-D2)
- **Input byte:** register in bits 0–3, channel in bit 4 (RGB/blue = 0, alpha = 1), mapping in bits 5–7.
- **Input mappings:**
  - `max(x,0)`, `1−sat(x)`, `2·max(x,0)−1`, `−2·max(x,0)+1`, `max(x,0)−½`, `−max(x,0)+½`, `x`, `−x`.
- **Output word:**
  - CD destination in bits 0–3, AB destination in 4–7, mux/sum destination in 8–11;
  - flags in bits 12+: CD dot (bit 0), AB dot (bit 1), mux (bit 2), mapping (bits 3–5), CD blue-to-alpha (bit 6), AB blue-to-alpha (bit 7).
- **Output mappings:** identity, `−½`, `×2`, `(x−½)×2`, `×4`, `×½`.
- **Stage results:**
  - Results are clamped to [−1, 1] and written after both the RGB and the alpha half of a stage have been computed.
  - The sum is computed from the *unmapped* products.
  - Mux picks CD when R0.a ≥ ½ (MSB) or R0.a's bit 0 is set (LSB), and AB otherwise.
- **Registers:**
  - R0 and R1 start at 0, except R0.a, which starts at T0.a when stage 0's texture mode is not NONE and at 1 otherwise.
  - A NONE texture stage reads (0,0,0,1).
- **Final combiner:** rgb = D + lerp(C, B, A), a = G, with E·F and V1+R0 (complement and clamp flags) as extra inputs.
- **BUMPENVMAP:** offsets stage n's coordinates by the 2×2 BUMPENVMAT of stage n times the input texture's (b, g), read as signed bytes: du = M00·s + M10·t, dv = M01·s + M11·t. The input texture is stage 0 for stage 1, and PSInputTexture's field (word 56, bits 16–19 and 20–23) for stages 2 and 3. **Texture-stage state slots 24 and 25 are BUMPENVMAT11 and BUMPENVMAT10**, in that order (facts note §7 table; `SetTextureState_BumpEnv` 0x0018F180 pushes the slots in slot order): xd3d8 reads slots 22, 23, 25, 24 into (M00, M01, M10, M11) (final review I1).
- **Texture modes:** NONE reads (0,0,0,1); PROJECT2D samples at (u/w, v/w), w = 0 counting as 1; PASSTHRU reads the coordinates, saturated; BUMPENVMAP as above. `xshader::combiner::stage_values` implements these rules, and the GPU test checks them against it.
- **Invalid registers:** an input naming the reserved registers 6 or 7 reads 0, and a stage output writing C0, C1, FOG, V1R0_SUM or EF_PROD is dropped; `CreatePixelShader` warns once when a definition has either (`xshader::combiner::invalid_register`). None of the game's 11 programs does.

### 2.2 Where this emulation decides beyond xemu

- **The LSB mux rounds R0.a·255 to the nearest byte**; xemu truncates, which would turn an exact 2/255 into 1.
- **A sampling stage with no texture bound** reads the backend's opaque white texel.
- **PASSTHRU is saturated** to [0, 1], as a colour register holds it.
- **PROJECT3D is sampled as 2D:** the game binds no 3D texture.
- **BUMPENVMAP's coordinates are not divided by w,** and its derivatives are those of its base coordinates; BUMPENVMAP on stage 0, which has no input stage, samples as PROJECT2D.
  - The GLES2 backend (spec M13 §3, M15; `libs/rhi/src/gles2/shaders/combiners.frag.glsl`) deviates here: GLSL ES 1.00 has no sampling with explicit gradients, so its BUMPENVMAP stage takes the derivatives of its offset coordinates. Only the mip level a bump-mapped stage reads can differ (`docs/superpowers/notes/2026-10-07-gles2-vita-notes.md` §1).
- **Modes not emulated** (CUBEMAP, CLIPPLANE, BUMPENVMAP_LUM, the dot-product modes) read as NONE, with a `warn_once` in xd3d8.

## 3. Verification

- **Unit (`tests/xshader/test_combiner.cpp`):**
  - each input mapping, output mapping, AB/CD dot product, mux (MSB and LSB), sum, blue-to-alpha, clamp;
  - shared and unique constants;
  - the final combiner (lerp, E·F, V1+R0, its flags) and the fixed-function default;
  - R0.a initialisation;
  - the texture modes through `stage_values`: NONE, PASSTHRU, PROJECT2D's divide (w = 0 too), BUMPENVMAP with a non-symmetric matrix from stage 0, 1 and the PSInputTexture choice;
  - BUMPENVMAP offsets;
  - invalid registers;
  - two of the game's program structures worked by hand (a 4-texture cel-shading chain, and the dot-product program).
- **GPU (`tests/rhi/test_sdlgpu.cpp`):** draw a full-screen triangle with fixed vertex colours, read the frame back and compare it with `xshader::combiner` within 2/255.
  - "the combiner path draws what xshader::combiner computes": combiner configurations over 1×1 textures;
  - "the combiner path's texture modes, mux and alpha halves": NONE, PASSTHRU, PROJECT2D with w = 2, BUMPENVMAP on stage 1 and on stage 3 through PSInputTexture, the LSB and MSB mux, and an alpha half routed into RGB by the final combiner, over 1×1, 2×1 and 2×2 textures with point sampling, the expected value from `stage_values` and `run`.
- **xd3d8 (`tests/xd3d8/…`):**
  - the combiner configuration is built from render states 0–56, 117 and the stage states, BUMPENVMAT10 and 11 from slots 25 and 24;
  - fixed-function vertices under a pixel shader keep stages 0–1's coordinate source and matrix; stages 2–3 warn when told otherwise;
  - an invalid register is warned about at CreatePixelShader;
  - SetPixelShaderConstant reaches the configuration;
  - the four texture bindings, the four coordinate sets, and format 0x7.
- **Probe and queue (`tests/rhi/test_probe.cpp`, `tests/rhi/test_frame_queue.cpp`):** the dHash's grid, bit order and luminance weights; a listed frame is never dropped (M5-D8).
- **Integration:** `integration_render` (criterion 5; `tests/integration/test_render.cpp`, golden values in `tests/golden/render_hashes.txt`) and the hand check (criterion 4), written in `docs/superpowers/notes/2026-10-05-m5-hand-check.md`.

## 4. Execution order

1. `xshader::combiner` (reference) and its tests.
2. rhi: four stages, four coordinate sets, the combiner uniforms and pixel path, and the GPU test.
3. xd3d8:
   - the four coordinate sets through both vertex paths;
   - the combiner configuration from the render states;
   - the four texture bindings and their texture modes;
   - format 0x7.
4. Probe and hand check; tune any fallback.
5. `integration_render` with the golden hashes.
6. Docs.

## 5. Risks

| # | Risk | Mitigation |
|---|---|---|
| M5-R1 | Some combiner detail differs from the hardware (xemu is reverse-engineered). | The hand check (criterion 4) against how the game is known to look. Fix in the reference first, then in the shader; both follow one spec table. |
| M5-R2 | dHash flakiness across GPUs or drivers. | Hamming tolerance 6. The golden hashes are recorded with the deterministic mode on this machine, and a mismatch prints the distance so a new machine can be re-baselined deliberately. |
| M5-R3 | The uber pixel program is too slow for the paced title check. | Branches depend only on uniforms (coherent), and the stage loop ends at the program's count. If the title's pacing check fails, specialise the program on the stage count with a few precompiled variants. |
