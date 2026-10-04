# M3b: First Pixels — Design

- **Date:** 2026-10-03
- **Status:** Design approved; plan to follow.
- **Parent spec:** `docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md` (the umbrella design), milestone M3 "First pixels" (§11). M3 is split in two (M3a-D1):
  - **M3a** (`2026-10-02-m3a-frames-on-screen-design.md`, implemented): the game runs to its title screen, and its draws are accepted as no-ops;
  - **M3b** (this spec): the draws are real, so the boot logos, the warning screen and the title screen are visible. Shading may be wrong.
- **Starting point:** M3a is merged (PR #3, merge commit `f0e8e4b`). A fresh `--hidden-window` run reaches the title at about 42 s with no traps, at 59.94 Hz. Its frames show only the clear colour.
- **Evidence:**
  - The render survey `docs/superpowers/notes/2026-10-03-m3b-render-survey.md` comes from a runtime census of every xd3d8 call over 70 s, plus read-only Ghidra checks. "Survey §n" below refers to it.
  - Open items carried from M3a: `docs/superpowers/notes/2026-10-03-m3a-carry-overs.md`.
  - Facts marked *(verify)* are re-checked in Ghidra by the plan's first task.

---

## 1. Goal and exit criteria

**Goal:** what the game draws from `Direct3D_CreateDevice` to the title screen appears in the window:
- the four logo screens (frames 9–1459);
- the anti-graffiti warning (frames 1460–2422);
- the title screen (frame 2462 on), which is the 3D attract demo (city and characters) under the 3D title logo and the copyright line (survey §1).

The draws run through `rhi` on SDL GPU:
- fixed-function vertex processing runs on the GPU;
- the game's NV2A vertex programs run in a CPU interpreter;
- pixel shaders are approximated.

Exactness of shading is M5's goal, not M3b's.

**Exit criteria** (all must hold):
1. **Logos and warning visible.** With `--probe-frames` at one frame inside each of the five phases (logos 1–4, warning; survey §1), every probe reports at least 2% of pixels that differ from the frame's clear colour. This holds on 5 runs, each with a fresh `--userdata`.
2. **Title visible.** Probes at three frames after frame 2600 each report at least 30% of pixels different from the clear colour. In the same runs, the `d3d: draws` lines report no skipped draws at the title except for the reasons this spec allows (§4.3, "Allowed skips").
3. **M3a's criteria still hold** on those runs, measured over a run that reaches the title:
   - no `TRAP` and no `CRASH`;
   - every 10 s pacing window after the title-file open reads 59.94 Hz ± 5%;
   - game QPC drift stays within 1%.
4. **Hand check.** Without `--hidden-window`, the logos, the warning and the title are recognisable. This is recorded in words in the notes. No image of game art is committed (AGENTS rule 3).
5. **Unit tests** cover every new conversion and interpreter rule: unswizzle, the BC block layout, state mapping, the pixel key, primitive conversion, the XYZRHW conversion, the microcode decoder, each interpreter opcode and NV2A rule, and one whole program (vs144) end to end. `rhi` is tested through its `null` backend.
6. **Builds and docs.** Both presets build warning-free and every test passes. `README.md` and `AGENTS.md` describe the probe options, the new log lines and the Direct3D 12 requirement.

**Out of scope** (M5 and later):
- translating NV2A vertex programs and register combiners to GPU shaders;
- exact pixel shading (PS 1/4 are approximated);
- fog, which the game never enables before the title;
- point sprites;
- vertex blending (VERTEXBLEND stays 0);
- render-to-texture (none before the title; survey §7);
- P8 palettes and linear-format textures (never bound; survey §6);
- writes to texture memory without a Lock;
- Vulkan, SPIR-V and non-Windows backends;
- resolution scaling.

## 2. Decisions

| # | Decision | Rationale |
|---|---|---|
| M3b-D1 | **M3b delivers the whole title screen, with approximate shading:** logos, warning, the city, the characters and the 3D title logo. | Umbrella M3 exit: "boot logos and title screen render (shading may be wrong)". Fixed function alone would leave out the title logo and the characters, which are 41% of title draws (survey §2.2). User decision. |
| M3b-D2 | **Hybrid vertex processing.** Fixed-function draws are transformed on the GPU by one precompiled, uniform-driven vertex shader. NV2A vertex programs run in a CPU interpreter (`libs/xshader`) that outputs clip-space vertices. | Fixed function covers 59% of title draws, including the 187k-index city; the GPU does that cheaply. Only about 25k vertices a frame need interpreting. The interpreter is the reference interpreter umbrella §10 asks for, so M5's GPU translator can be checked against it. No runtime shader compiler is needed yet. User decision. |
| M3b-D3 | **Fixed, precompiled GPU programs.** A small HLSL program family in `libs/rhi`, compiled at build time by the Windows SDK's `fxc` to DXBC SM 5.1 and embedded in the binary. The SDL GPU device is created for DXBC only, which selects Direct3D 12. | SDL3's D3D12 backend accepts DXBC SM 5.1 (`SDL_GPU_SHADERFORMAT_DXBC`). `fxc` ships with every installed Windows SDK. No new dependency; no binaries committed. Vulkan waits for a SPIR-V path (M5). |
| M3b-D4 | **`rhi` becomes the umbrella §9.1 command set, still recorded.** FrameList commands are values; per-frame bulk data (vertices, indices, uniforms, texture uploads) lives in an arena owned by the FrameList. | M3a-D2's recorded design stays: the main thread never touches guest memory, and the recorded stream is the trace format umbrella §10 wants. |
| M3b-D5 | **Vertex and index data are copied per draw into the frame arena**, not mirrored as GPU buffers. | The game re-locks dynamic buffers every frame and never calls Unlock (survey §7), so a per-draw copy is always correct with no dirty tracking. It also rebases base-vertex draws, which `rhi` does not support. At about 0.5 MB of indices plus vertices per frame, the cost is acceptable. |
| M3b-D6 | **Textures upload on first bind and again after a Lock.** A `LockRect` marks the texture dirty, and the next draw that binds it re-uploads. | Every texture write before the title goes through `D3DTexture_LockRect` (survey §6: 1,162 locks, no content change after first bind). The umbrella's write-watch fallback stays deferred (risk M3b-R2). |
| M3b-D7 | **Load the D3D default state at CreateDevice and Reset** from the XDK's own tables in the mapped XBE. | xd3d8 skips the original default-state setup, so every state the game never sets reads 0, including COLORWRITEENABLE (survey §4). The tables are read at run time, so no game data is copied into source. |
| M3b-D8 | **Pixel shaders are approximated.** A pixel-shader handle maps to "stage 0 = TEXTURE × DIFFUSE"; fixed-function stages map to a small pixel key with at most two active stages. | Only PS 1 and PS 4 are used (21 character draws a frame), and texture × diffuse draws them recognisably (survey §5). Register combiners are M5. |
| M3b-D9 | **Skips are counted and logged, never silent.** A draw the design cannot render is skipped with a reason counter, plus `warn_once` for its cause, and reported every 600 frames. A texture in an unsupported format is bound as opaque magenta. | A gap must be visible in the log and on screen. M2-D7 and M3a-D8's warning rule applies. |
| M3b-D10 | **A frame probe for automated checks.** `--probe-frames` reads back the presented image at chosen frames and logs simple statistics; `--probe-dir` also saves them as BMP files to a folder the user names. | Criteria 1 and 2 need an automated check that frames are not just the clear colour. Saved images stay in the user's folder: they show game art and must never be committed. |

## 3. What the game draws (survey facts)

Summary of the survey; the note has the evidence.

- **Timeline** (survey §1):
  - frames 9–1459: four logos, from one 512×512 DXT1 atlas;
  - frames 1460–2422: the warning, another DXT1 texture;
  - frames 2423–2461: the title logo animating in (vs144, untextured);
  - frame 2462 on: the title scene, about 563 draws a frame.
- **Logos and warning** (survey §2.1):
  - FVF `0x1C4` (XYZRHW, DIFFUSE, SPECULAR, TEX1), stride 32;
  - two indexed triangle lists per frame, plus a fade strip;
  - one render-state set: blend SRCALPHA/INVSRCALPHA, alpha test GREATER 0, Z LEQUAL, cull CCW;
  - stage 0 MODULATE(TEXTURE, DIFFUSE).
- **Title, fixed function** (survey §2.2):
  - FVFs `0x202` (city, two UV sets), `0x112`, `0x142`, `0x1C2`, `0x042` (stencil shadow volumes) and `0x1118` (the only lit draws);
  - WORLD holds view × world, and VIEW stays identity;
  - camera-space-normal texgen with texture matrices on about 42 draws a frame;
  - fog is never enabled.
- **Title, programmable** (survey §3):
  - 18 of the 154 created vertex shaders are used, with five declaration layouts (FLOAT1–3 and PBYTE4);
  - 13 opcodes, dual issue and `a0`-relative bone palettes;
  - constants c0–c94;
  - every shader ends with the XDK viewport fix-up through `c[-38]` and `c[-37]`.
- **Pixel side** (survey §5):
  - fixed function for about 96% of draws, using ops MODULATE, SELECTARG1, SELECTARG2 and BLENDTEXTUREALPHA on TEXTURE, CURRENT and DIFFUSE;
  - the XDK rule that a stage naming TEXTURE with no texture bound passes CURRENT through (0x00197EF0, 0x00197F90);
  - PS 1 and PS 4 for the characters.
- **Textures** (survey §6): all created with `CreateTexture` and written through `LockRect`. Formats bound:
  - DXT1 (`0x0C`) and DXT2/3 (`0x0E`), stored block-linear;
  - swizzled A8R8G8B8 (`0x06`) and X1R5G5B5 (`0x03`), in Morton order;
  - 1–8 mip levels, sizes 32–1024.
- **Targets and buffers** (survey §7):
  - always the back buffer;
  - no CopyRects;
  - buffers re-locked without Unlock;
  - vertex data may contain garbage in a frame where the game reuses memory.
- **State defaults** (survey §4): CreateDevice calls 0x001919C0, which loads:
  - identity transforms (0x0019A170);
  - render states 57–145 from the dword table at 0x0019A5C0;
  - stage states from the byte table at 0x0019A5A0;
  - ZENABLE from the auto depth buffer;
  - `SetScreenSpaceOffset(0, 0)`.

## 4. Architecture

### 4.1 Libraries and dependencies

```
host → xd3d8, xdsound, xapi → rhi, xshader, xgraphics, xkrnl → xplat
```

- **`libs/xshader` (new, C++17).** The NV2A vertex-program decoder and CPU interpreter. Pure C++, no dependencies. This is the umbrella §9.3 library; its translator front ends arrive in M5.
- **`libs/xgraphics` (new, C++17).** Morton swizzle and unswizzle for 2D textures, and pixel expansion (A8R8G8B8 and X1R5G5B5 to RGBA8). Pure C++, shared with xd3d8 (umbrella §7.4).
- **`libs/rhi`.** Grows the M3b command set and the fixed programs. It still does not depend on `xkrnl`.
- **`libs/xd3d8`.** Gains:
  - the default state;
  - the draw snapshot (state to `rhi`);
  - the texture side table;
  - the vertex path (copy, XYZRHW, primitive conversion, interpreter calls);
  - immediate mode.

### 4.2 `rhi` (M3b command set)

The API stays a recorder (M3a-D2). The game's thread records; the main thread executes. Besides M3a's `BeginFrame`/`BeginPass`/`EndPass`/`Present`:

- **Textures:**
  - `create_texture(id, TextureDesc)`, with a 2D format of RGBA8, BC1 or BC2 and its size and mip count;
  - `update_texture(id, mip, data in the arena)`;
  - `destroy_texture(id)`.

  Ids are allocated by the recorder and are stable across frames.
- **Draw state:**
  - `set_viewport(Viewport)`, giving x, y, w, h, min_z and max_z in pixels;
  - `set_pipeline(PipelineState)`;
  - `set_program(ProgramKey)`;
  - `set_uniforms(stage, data in the arena)`;
  - `set_texture(unit, id, Sampler)`.
- **Geometry and draws:**
  - `set_vertices(arena range, VertexLayout)`, where a layout has up to 8 attributes of type f32×1–4 or u8n×4;
  - `set_indices(arena range)`, 16-bit;
  - `draw(Prim, first, count)` and `draw_indexed(Prim, first, count)`, where Prim is a triangle list, triangle strip, line list, line strip or point list.
- **Clears:** `clear(ClearOp)` inside a pass. It clears the whole target, for colour, depth and stencil.
- **Fixed state in `PipelineState`:**
  - blend: enable, src, dst and op, the same for colour and alpha;
  - colour write mask;
  - depth: enable, func and write;
  - stencil: enable, func, ref, read and write masks, and the fail, zfail and pass ops;
  - cull mode and front face.
- **`ProgramKey`** selects the fixed program family (§4.4):
  - vertex mode: fixed function or pre-transformed;
  - fixed-function features: UV set per stage, texgen per stage, texture-matrix use, lighting;
  - pixel stages: up to two, each with an op and two arguments;
  - alpha test function.

`validate()` grows to check the new commands:
- ids are created before use;
- draws happen only inside a pass;
- arena ranges are in bounds;
- index counts match the primitive.

The `null` backend records every command and its statistics, which the unit tests read back.

The `sdlgpu` backend:
- creates SDL textures, vertex and index transfer buffers, and samplers;
- uploads arena data once per frame, with one copy pass;
- caches one `SDL_GPUGraphicsPipeline` per (PipelineState, ProgramKey, VertexLayout) and one sampler per Sampler;
- runs alpha test in the pixel shader, because SDL GPU has no fixed alpha test;
- uses a D24S8 depth-stencil target sized to the swapchain.

### 4.3 `xd3d8`

**Default state (M3b-D7).** `Direct3D_CreateDevice` and `D3DDevice_Reset` perform what 0x001919C0 does, through `detail::shadows()`:
- identity transforms (0x0019A170);
- render states 57–145 from the dword table at 0x0019A5C0, skipping MULTISAMPLEMODE and SWAPFILTER as the original does;
- each stage's texture states from the byte table at 0x0019A5A0;
- ZENABLE from the auto depth buffer;
- `SetScreenSpaceOffset(0, 0)`;
- a whole-target viewport (carry-over "initial viewport").

The tables are read from the mapped XBE at run time. *(verify the loop bounds and skips.)*

**Snapshot at each draw.** At each `Draw*`, `End`, and before a `Clear`, xd3d8 builds the `rhi` state from what the game reads back: `D3D_g_RenderState`, the texture-stage shadows, the device transforms, the viewport and the bound textures.
- **Pipeline state:**
  - blend: ALPHABLENDENABLE, SRCBLEND, DESTBLEND, BLENDOP;
  - COLORWRITEENABLE;
  - depth: ZENABLE, ZFUNC, ZWRITEENABLE;
  - stencil: STENCILENABLE, FUNC, REF, MASK, WRITEMASK, FAIL, ZFAIL, PASS;
  - CULLMODE with FRONTFACE.

  Xbox values are GL enums (survey §4) and map one to one onto `rhi` enums. An unmapped value → `warn_once`, and the draw is skipped with reason "state".
- **Alpha test:** ALPHATESTENABLE, ALPHAFUNC and ALPHAREF go into the pixel key and a uniform.
- **Pixel key, fixed function:**
  - stages run until COLOROP is DISABLE;
  - a stage whose arguments name TEXTURE with no texture bound passes CURRENT through (0x00197EF0, 0x00197F90);
  - stages that only pass through are dropped;
  - more than two active stages → `warn_once`, and stages 3–4 are dropped.

  Ops: MODULATE, SELECTARG1, SELECTARG2 and BLENDTEXTUREALPHA. Arguments: TEXTURE, CURRENT and DIFFUSE. Colour and alpha ops are keyed separately. An unsupported op or argument → `warn_once`, and that stage is treated as MODULATE.
- **Pixel key, pixel shader:** "stage 0 = TEXTURE × DIFFUSE" for colour and alpha (M3b-D8).
- **Samplers:** MINFILTER, MAGFILTER, MIPFILTER, ADDRESSU, ADDRESSV and MIPMAPLODBIAS.
- **Viewport:** D3DVIEWPORT8 maps directly; MinZ and MaxZ are the depth range.

**Textures (M3b-D6).** A side table keyed by header address holds the `rhi` id, the format, the size and a dirty flag.
- A texture is created on its first bind.
- `LockRect`/`LockBox` mark it dirty.
- A bind of a dirty texture uploads every level.
- Destroying the resource records `destroy_texture` (lifetime: §4.6).

Formats:
- DXT1 and DXT2/3 go up as BC1 and BC2 data, unchanged.
- Swizzled A8R8G8B8 and X1R5G5B5 are unswizzled and expanded to RGBA8 by `xgraphics`.
- Any other bound format → `warn_once`, and an opaque magenta 1×1 texture is bound instead.

**Vertex path.**
- **Inputs.** Each draw copies only the range it reads (from the minimum to the maximum index for indexed draws) out of guest memory into the arena. Base vertex is applied during the copy.
- **Fixed-function draws:**
  - The FVF decodes to an `rhi::VertexLayout`: position, normal, diffuse, specular, up to 2 UV sets. FLOAT1–4 map to f32; D3DCOLOR maps to u8n×4 in BGRA order, which the shader swizzles.
  - A missing DIFFUSE reads opaque white.
  - An FVF bit outside these → `warn_once`, and the draw is skipped with reason "fvf". `0x1000` (on FVF `0x1118`) is looked up during planning *(verify)*.
- **XYZRHW draws.** Converted on the CPU during the copy:
  - x and y in pixels → clip space through the current viewport (the screen-space offset is 0);
  - w = 1/rhw, with clip x, y, z multiplied by w so the GPU's divide restores them;
  - z is scaled into [0, 1].

  The z convention for pre-transformed vertices (in [0,1], or in depth-buffer units) is *(verify)*. The output uses the pre-transformed vertex mode.
- **Vertex-program draws (§4.5).** The interpreter runs once per vertex in the copied range and writes clip-space position, diffuse, specular and two UV sets into the arena. These draw with the pre-transformed mode.
- **Primitives:**
  - triangle lists and strips and line lists and strips pass through;
  - quad lists and triangle fans become indexed triangle lists built in the arena;
  - point lists draw as points of size 1;
  - quad strips, polygons and line loops → `warn_once`, and the draw is skipped with reason "prim".
- **Immediate mode.** `Begin`/`SetVertexData*`/`End` collect vertices in a device-side array in FVF-like slots (position, diffuse, specular, UV0, UV1), then draw at `End` like a vertex-buffer draw.

**Clears.** `D3DDevice_Clear` records `clear` inside the current pass with the requested colour, depth and stencil flags. Clear rectangles → `warn_once`, and the whole target is cleared. This includes the Z+stencil clear in the middle of a frame (survey §2.2).

**Counters (M3b-D9).** The device counts executed draws and skipped draws by reason. Every 600 frames the render loop's pacing line is joined by `d3d: draws <executed> executed, <skipped> skipped (<reason>: <n>, ...)`.

**Allowed skips** (criterion 2): only reason "range". That is a draw whose indices fall outside the vertex buffer, which happens when the game reuses memory in a transition frame (survey §7). Dropping pixel stages beyond the second is a warning, not a skip. Every other skip reason at the title fails criterion 2.

### 4.4 Fixed GPU programs

HLSL sources in `libs/rhi/src/sdlgpu/shaders/`, compiled by CMake custom commands that run `fxc /T vs_5_1` and `/T ps_5_1`. The `fxc` used is the one from the Windows SDK selected by the build environment. The output is a generated header with the byte arrays. One vertex shader and one pixel shader take their behaviour from uniforms and from a small set of compile-time variants that the ProgramKey picks.

- **Vertex shader, fixed-function mode:**
  - position × (WORLD·VIEW·PROJECTION);
  - UV per stage, from UV set 0 or 1, or from camera-space-normal texgen (normal × WORLD·VIEW);
  - optional multiplication by the stage's texture matrix (COUNT2);
  - diffuse and specular, white and black when absent;
  - one directional light, when LIGHTING is set, using light 0 and the material's ambient and diffuse.
- **Vertex shader, pre-transformed mode:** passes clip-space position, colours and UVs through.
- **Pixel shader:**
  - up to two stages of op(arg1, arg2) on colour and alpha;
  - alpha test against ALPHAREF with the keyed function (`discard`);
  - output to the back buffer.

Uniform buffers carry the matrices, the light, ALPHAREF and a texture factor. Their layout is documented next to the HLSL.

### 4.5 `xshader` (NV2A vertex programs)

- **Decoder.** `xshader::decode(microcode)` reads the 128-bit NV2A instruction words of a program (header type `0x2078`; survey §3). Each word yields:
  - the MAC op and the ILU op;
  - their destinations: temporary with mask, output with mask, or `a0.x`;
  - three sources, each with register type (temp, input, constant), index, swizzle and negation, and for constants the `a0`-relative flag;
  - the end flag.

  The field layout is documented in the source with its reference, and checked against our 154 shaders during planning. A program is decoded once, at `CreateVertexShader`, and kept in the shader record.
- **Interpreter.** `xshader::run(program, constants, inputs, outputs)` runs one vertex in float32 under NV2A semantics:
  - **Dual issue:** both ops read the registers as they were before the instruction, then both write.
  - **MAC ops:** `mov`, `mul`, `add`, `mad`, `dp3`, `dp4`, `min`, `max`, `sge`, `slt`, `arl`. `arl` floors into `a0.x`.
  - **ILU ops:** `rcc`, `rsq`. `rsq` uses |x|; `rcc` clamps its result to the NV2A range.
  - **Relative constants:** `c[a0.x + n]` outside −96…95 reads 0.
  - **Output registers:** oPos, oD0, oD1, oT0–oT3 and oFog. oD0 and oD1 are clamped to [0, 1] on output; oFog is ignored.
  - **Other opcodes:** an opcode outside the 13 used (`lit`, `exp`, `log`, `dst`, `dph`, `rcp`, `expp`, `logp`) → `warn_once`. The draw is skipped with reason "vsh".

  The exact rules for `rcc` clamping, `rsq` of 0, and the order of writes within one instruction are *(verify)*. Each one cited in the source is backed by a unit test.
- **Inputs.** The shader's declaration maps stream bytes to v0–v15: FLOAT1–3 as floats, and PBYTE4 as four bytes 0–255. Other declaration types → `warn_once`, and the draw is skipped with reason "decl".
- **Constants.** The device's constant file `c[-96..95]`, plus two values xd3d8 writes from the viewport the way D3D does:
  - `c[-38]`, the viewport scale;
  - `c[-37]`, the viewport offset.

  The formulas come from D3D_UpdateProjectionViewportTransform 0x0018E9C0 and its callers *(verify)*.
- **Back to clip space.** Through the fix-up, oPos holds screen-space x, y and z with 1/w folded in, plus w. xd3d8 inverts this using the same viewport mapping as XYZRHW, so both feed the pre-transformed GPU mode.
- **Cost.** `xshader` is compiled with optimisation in every configuration. If pacing fails in the debug build because of the interpreter, criterion 3 is measured on `win-x86-release`, and the plan records that ruling.

### 4.6 Threads, memory and lifetime

- **Recording.** Everything in a FrameList (commands plus arena) is recorded on the game's thread under the device's existing serialisation. The FrameQueue hands frames to the main thread as in M3a.
- **Texture ids.**
  - Ids are created in the frame where their first bind is recorded.
  - `destroy_texture` is recorded in the frame where the guest releases the resource, and the backend frees the SDL texture only after executing that frame.
  - A frame dropped from the full FrameQueue (M3a's drop-oldest rule) still has its creates, updates and destroys applied: the backend replays a dropped frame's resource commands without drawing.
- **Arena size.** Bounded by what a frame records, about 4 MB at the title. It is reused across frames through a free list.
- **Vertex data.** Vertex data the guest corrupts (survey §7) can produce garbage triangles but never a crash. Copies are bounded by the buffer's size, and index values past the copied range skip the draw with reason "range".

### 4.7 Frame probe and host options (M3b-D10)

- **`--probe-frames <n>[,<n>...]`.** At each listed frame number, the `sdlgpu` backend downloads the presented swapchain image after the draw (`SDL_DownloadFromGPUTexture` into a transfer buffer). It logs:

  `probe frame <n>: <p>% differs from clear <rrggbb>, <k> colours`

  The clear colour is the frame's last colour clear.
- **`--probe-dir <folder>`.** Also writes `frame_<n>.bmp` to that folder.
- **GPU requirement.** The SDL GPU device is created with `SDL_GPU_SHADERFORMAT_DXBC` only (M3b-D3). If no Direct3D 12 device exists, startup refuses with exit 1 and SDL's reason (M3a §4.5).

## 5. Verification

### 5.1 Unit tests

- **`xgraphics`:** Morton unswizzle of known patterns at sizes 1×1–1024×1024, including non-square sizes; A8R8G8B8 and X1R5G5B5 expansion.
- **`rhi`:** `validate()` rules for the new commands; the `null` backend's recorded draws, state and textures; arena bounds.
- **`xd3d8`:**
  - the default state after CreateDevice, checked against the tables;
  - state → PipelineState mapping for every value observed in the survey;
  - the pixel key, including the pass-through rule and PS → stage 0;
  - sampler mapping;
  - FVF → layout;
  - XYZRHW → clip space;
  - quad lists and fans → triangle lists;
  - base-vertex rebasing;
  - texture dirty-on-Lock;
  - unsupported cases → skip counters;
  - immediate mode;
  - the `c[-38]`/`c[-37]` values for the 640×480 viewport.
- **`xshader`:**
  - decoder field tests on hand-encoded words;
  - one test per opcode;
  - dual-issue read-before-write;
  - `arl` floor;
  - `a0`-relative out-of-range reads giving 0;
  - output clamps;
  - vs144 end to end against hand-computed output.

### 5.2 Integration test

The M3a integration test (`tests/integration/test_boot.cpp`) gets longer runs that reach the title and add `--probe-frames`.
- **Probe frames:** one per logo and warning phase (frame numbers from survey §1 phase midpoints), and three after frame 2600.
- **What it checks:**
  - criteria 1 and 2 from the probe lines and the `d3d: draws` lines;
  - M3a's criteria 1–3 over the same run.
- **Size:** `--run-for` is sized to reach frame 2900 with a margin.

### 5.3 Log lines (user-visible; README)

- `rhi: SDL GPU device direct3d12` (as in M3a, now always D3D12).
- `d3d: draws <executed> executed, <skipped> skipped (<reason>: <n>, ...)`, every 600 frames.
- `probe frame <n>: <p>% differs from clear <rrggbb>, <k> colours`.
- `warn_once` lines for every unsupported case named in §4.

## 6. Risks

| # | Risk | Mitigation |
|---|---|---|
| M3b-R1 | The CPU interpreter is too slow in the debug build to hold 59.94 Hz at the title (about 25k vertices a frame, 10–73 instructions each). | `xshader` is compiled optimised in every configuration. Only the copied vertex range is interpreted. If it still fails, criterion 3 is measured on `win-x86-release`, recorded as a ruling. |
| M3b-R2 | The game writes texture memory without a Lock after frame 2827, which the survey did not see. | The first task re-runs the census to frame 2900+ with counters only. A content hash of each bound texture, sampled every few hundred frames in a debug-only check, logs `warn_once` if content changes without a Lock. The umbrella's write-watch is the later fix. |
| M3b-R3 | Unobserved features appear later in the title demo: render-to-texture (a LIN_R5G6B5 texture and a LIN_D24S8 surface are prepared at frame 0), other shaders, other formats. | The same longer census. Anything new is either added to this spec before the plan, or logged and skipped under M3b-D9. |
| M3b-R4 | The facts marked *(verify)* differ from the design's assumptions: XYZRHW z units, the `c[-38]`/`c[-37]` formula, NV2A `rcc`/`rsq` rules, the default-state loop, FVF bit `0x1000`. | The plan's first task settles each in Ghidra and amends this spec in the same commit (AGENTS rule 4). |
| M3b-R5 | Direct3D 12 only. | A clear startup refusal (exit 1). SPIR-V for Vulkan arrives with M5's shader pipeline. |
| M3b-R6 | `fxc` is not found in the build environment. | CMake looks for it in the Windows SDK the developer shell selects (`WindowsSdkVerBinPath`). If it is missing, configuration fails with a message naming the SDK component to install. |
| M3b-R7 | Per-frame copying of vertices and indices costs more than expected. | The arena is reused; copies are bounded by the draw's range. If needed, static GPU buffers keyed on Lock come later, as an `rhi` optimisation behind the same commands. |

## 7. Execution order (for the plan)

1. **Ghidra facts and census:**
   - the *(verify)* items (M3b-R4);
   - the census re-run past frame 2900 with counters only (M3b-R2, R3);
   - the decoder field layout checked against all 154 shaders.
2. **`rhi` command set and `null` backend**, plus the HLSL programs built by `fxc` and embedded.
3. **`sdlgpu` execution** (textures, arena upload, pipeline and sampler caches, depth-stencil), with D3D12 pinned and the frame probe.
4. **`xgraphics`:** unswizzle and pixel expansion.
5. **xd3d8 default state, state snapshot and pixel key.**
6. **xd3d8 textures:** side table, dirty on Lock, upload.
7. **xd3d8 vertex path for fixed function and XYZRHW**, primitive conversion and immediate mode. *The logos and the warning are visible after this step.*
8. **`xshader` decoder.**
9. **`xshader` interpreter.**
10. **xd3d8 vertex-program path** (constants, `c[-38]`/`c[-37]`, interpretation, back to clip space) and the fixed-function GPU transforms (WVP, texgen, light). *The title is visible after this step.*
11. **Stencil and mid-frame clears**; draw counters and log lines.
12. **Integration test** with probes (criteria 1–3).
13. **Documentation and the hand check** (criteria 4 and 6).
