# M3b: First Pixels — Design

- **Date:** 2026-10-03
- **Status:** Implemented (plan `docs/superpowers/plans/2026-10-04-m3b-first-pixels.md`; facts `docs/superpowers/notes/2026-10-04-m3b-facts.md`; hand check `docs/superpowers/notes/2026-10-04-m3b-hand-check.md`).
- **Parent spec:** `docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md` (the umbrella design), milestone M3 "First pixels" (§11). M3 is split in two (M3a-D1):
  - **M3a** (`2026-10-02-m3a-frames-on-screen-design.md`, implemented): the game runs to its title screen, and its draws are accepted as no-ops;
  - **M3b** (this spec): the draws are real, so the boot logos, the warning screen and the title screen are visible. Shading may be wrong.
- **Starting point:** M3a is merged (PR #3, merge commit `f0e8e4b`). A fresh `--hidden-window` run reaches the title at about 42 s with no traps, at 59.94 Hz. Its frames show only the clear colour.
- **Evidence:**
  - The render survey `docs/superpowers/notes/2026-10-03-m3b-render-survey.md` comes from a runtime census of every xd3d8 call over 70 s, plus read-only Ghidra checks. "Survey §n" below refers to it.
  - Open items carried from M3a: `docs/superpowers/notes/2026-10-03-m3a-carry-overs.md`.
  - The facts this design first left open were settled by the plan's first task, in Ghidra and at run time: `docs/superpowers/notes/2026-10-04-m3b-facts.md` ("facts §n" below). This text includes the amendments that note lists, and the M3b plan's rulings R1–R8 where they refine the design.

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
| M3b-D2 | **Hybrid vertex processing.** Fixed-function draws are transformed on the GPU by one precompiled, uniform-driven vertex shader. NV2A vertex programs run in a CPU interpreter (`libs/xshader`) that outputs NV2A window coordinates (oPos, plus a clip-space w), which `xd3d8` maps to clip space (§4.5). | Fixed function covers 59% of title draws, including the 187k-index city; the GPU does that cheaply. Only about 25k vertices a frame need interpreting. The interpreter is the reference interpreter umbrella §10 asks for, so M5's GPU translator can be checked against it. No runtime shader compiler is needed yet. User decision. |
| M3b-D3 | **Fixed, precompiled GPU programs.** A small HLSL program family in `libs/rhi`, compiled at build time by the Windows SDK's `fxc` to DXBC SM 5.1 and embedded in the binary. The SDL GPU device is created for DXBC only, which selects Direct3D 12. | SDL3's D3D12 backend accepts DXBC SM 5.1 (`SDL_GPU_SHADERFORMAT_DXBC`). `fxc` ships with every installed Windows SDK. No new dependency; no binaries committed. Vulkan waits for a SPIR-V path (M5). |
| M3b-D4 | **`rhi` becomes the umbrella §9.1 command set, still recorded.** FrameList commands are values; each draw is one self-describing record that carries its state and its uniform blocks (plan rulings R1, R6). Per-frame vertices and indices live in an arena owned by the FrameList. Texture uploads also support separate immutable mip snapshots (M15 amendment below). | M3a-D2's recorded design stays: the main thread never touches guest memory, and the recorded stream is the trace format umbrella §10 wants. |
| M3b-D5 | **Vertex and index data are copied per draw into the frame arena**, not mirrored as GPU buffers. | The game re-locks dynamic buffers every frame and never calls Unlock (survey §7), so a per-draw copy is always correct with no dirty tracking. It also rebases base-vertex draws, which `rhi` does not support. At about 0.5 MB of indices plus vertices per frame, the cost is acceptable. |
| M3b-D6 | **Textures are created at `CreateTexture`, upload on first bind and again after a Lock.** A `LockRect` marks the texture dirty, and the next draw that binds it re-uploads. (Amended by the final review: creation moved from the first bind to `D3DDevice_CreateTexture`, because the game creates its textures while loading but binds 100 of them first at the title's first frame, where creating them stalled the render thread about 50 ms; facts §10.1.) | Every texture write before the title goes through `D3DTexture_LockRect` (survey §6: 1,162 locks, no content change after first bind). The umbrella's write-watch fallback stays deferred (risk M3b-R2). |
| M3b-D7 | **Load the D3D default state at CreateDevice** from the XDK's own tables in the mapped XBE. | xd3d8 skips the original default-state setup, so every state the game never sets reads 0, including COLORWRITEENABLE (survey §4). The tables are read at run time, so no game data is copied into source. |
| M3b-D8 | **Pixel shaders are approximated.** A pixel-shader handle maps to "stage 0 = TEXTURE × DIFFUSE"; fixed-function stages map to a small pixel key with at most two active stages. | Only PS 1 and PS 4 are used (21 character draws a frame), and texture × diffuse draws them recognisably (survey §5). Register combiners are M5. |
| M3b-D9 | **Skips are counted and logged, never silent.** A draw the design cannot render is skipped with a reason counter, plus `warn_once` for its cause, and reported every 600 frames. A texture in an unsupported format is bound as opaque magenta. | A gap must be visible in the log and on screen. M2-D7 and M3a-D8's warning rule applies. |
| M3b-D10 | **A frame probe for automated checks.** `--probe-frames` reads back the frame's offscreen back buffer (plan ruling R2) at chosen frames and logs simple statistics; `--probe-dir` also saves them as BMP files to a folder the user names. | Criteria 1 and 2 need an automated check that frames are not just the clear colour. Saved images stay in the user's folder: they show game art and must never be committed. |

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
- **Title, fixed function** (survey §2.2; facts §8):
  - FVFs `0x202` (city, two UV sets), `0x112` (also as a triangle strip from frame 3619), `0x142`, `0x1C2`, `0x042` (stencil shadow volumes) and `0x1118`;
  - the shadow volumes use STENCILPASS INCRSAT and DECRSAT (`0x1E02`/`0x1E03`, the saturating ops; the survey's "INCR/DECR" are these), ZERO and REPLACE (facts §7, §8);
  - stencil shadow volumes (FVF `0x042`): (flag 1, the title's case) two passes with ZERO/ONE blending, Z GEQUAL and no Z writes, INCRSAT through one cull winding and DECRSAT through the other, then a full-screen 50%-black XYZRHW quad with stencil LEQUAL ref 1, and a Z+stencil `Clear 0x03` before the title-logo overlay (facts §11);
  - LIGHTING defaults to 1 (facts §5), so every FVF `0x1118` draw, some `0x112` draws and some XYZRHW draws have it set. On the lit fixed-function draws the material's diffuse and ambient are about (1, 1, 1), AMBIENT is `0xFFFFFF` and there is no emissive, so their lit colour saturates to white (facts §8). XYZRHW draws are never lit;
  - WORLD holds view × world, and VIEW stays identity;
  - camera-space-normal texgen with texture matrices on about 42 draws a frame;
  - fog is never enabled.
- **Title, programmable** (survey §3; facts §3, §8):
  - 19 of the 154 created vertex shaders are used to frame 12300: the 17 the survey lists (its text says "18 distinct" but names 17) plus vs45 and vs91 (ids are 1-based creation order). They use five declaration layouts (FLOAT1–3 and PBYTE4);
  - 11 MAC ops (`mov`, `mul`, `add`, `mad`, `dp3`, `dp4`, `min`, `max`, `slt`, `sge`, `arl`) and 3 ILU ops (`mov`, `rcc`, `rsq`), dual issue and `a0`-relative bone palettes;
  - constants c0–c94; c0 is always (1024, 1, 0, 0.5), which scales the PBYTE4 bone index before `arl`;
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
- **State defaults** (survey §4; facts §5): CreateDevice calls 0x001919C0, which loads:
  - identity transforms (0x0019A170);
  - render states 57–145 from the dword table at 0x0019A5C0, except 116 SWAPFILTER and 135 MULTISAMPLEMODE;
  - stage states from the byte table at 0x0019A5A0 for every stage, then TEXCOORDINDEX = the stage number, then stage 0 COLOROP = MODULATE and ALPHAOP = SELECTARG1;
  - ZENABLE from the auto depth buffer;
  - `SetScreenSpaceOffset(0, 0)`, which stores 0.53125 (the NV2A pixel-centre bias; facts §2).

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

M15 adds bounded storage reuse: the queue retains one cleared spare frame from a completed or dropped frame,
after resource transfer. The first command of the next recording acquires it; reset clears every record, resource snapshot
and arena size while retaining capacity. Pending queue capacity and protected-frame behavior are unchanged.

- **Arena:** `append(bytes)` copies vertex, index and texture data into the frame's arena, 4-byte aligned, and returns an `ArenaRange` (offset and size).
- **Textures:**
  - `create_texture(id, TextureDesc)`, with a 2D format of RGBA8, BC1 or BC2 and its size and mip count;
  - `update_texture(id, mip, arena range)`, one whole level, tightly packed;
  - M15 adds `update_texture(id, mip, bytes, size)`: a separately owned immutable mip snapshot. The game's
    texture cache uses this form to avoid arena growth peaks on the Vita. A queue drop transfers ownership
    without copying pixels; the arena-range form retains its original copy/rebase behavior;
  - `destroy_texture(id)`.

  Ids are allocated by the recorder, are never reused and stay valid across frames.
- **Draws (plan ruling R1):** `draw(DrawCall)` records one self-describing draw. There are no stateful `set_*` commands, so there are no ordering rules between them to validate, and every draw in a recorded frame carries what it needs, as the umbrella's trace format wants (§9.1, §10). A `DrawCall` holds, by value (about 600 bytes):
  - its `PipelineState` and `ProgramKey` (below);
  - its `VertexLayout`: a stride and up to 6 attributes (position, normal, diffuse, specular, UV0, UV1) of type f32×1–4 or u8n×4;
  - its `Viewport`: x, y, w, h, min_z and max_z in pixels;
  - two texture bindings, each an id (0 for none) and a `Sampler`;
  - the vertex and pixel uniform blocks (plan ruling R6);
  - its vertex range and, when indexed, its 16-bit index range in the arena;
  - the primitive (triangle list, triangle strip, line list, line strip or point list), the first vertex or index, and the count.
- **Clears:** `clear(ClearOp)` inside a pass. It clears the whole target, for colour, depth and stencil.
- **Fixed state in `PipelineState`:**
  - blend: enable, src, dst and op, the same for colour and alpha;
  - colour write mask;
  - depth: enable, func and write;
  - stencil: enable, func, ref, read and write masks, and the fail, zfail and pass ops;
  - cull mode and front face.
- **`ProgramKey`** selects what the fixed programs do (§4.4):
  - vertex mode: fixed function or pre-transformed;
  - fixed-function features: per stage, UV set 0 or 1 or camera-space-normal texgen, and texture-matrix use; lighting;
  - pixel stages: up to two, each with a colour op and an alpha op, two arguments each;
  - alpha test function.

`validate()` grows to check, within the frame:
- clears and draws happen only inside a pass;
- texture ids are nonzero, a created texture has a size, and update data lies in its owned snapshot or the arena;
- a draw's layout fits its stride, its arena ranges are in bounds, its first and count fit its vertices or indices, every index names one of its vertices, and its count fits the primitive;
- a draw binds a texture in every stage its ProgramKey reads.

What needs earlier frames is checked by each backend as it executes: a texture exists before it is updated, bound or destroyed; an id is never created twice; an update carries its level's exact size.

The `null` backend records every command and its statistics, which the unit tests read back.

The `sdlgpu` backend:
- renders each frame into its own 640×480 RGBA8 colour texture and a depth-stencil texture of the same size (D24S8, or D32F-S8 where the device lacks D24S8), then blits the colour texture to the swapchain (plan ruling R2). The frame probe downloads that texture (a swapchain image cannot be downloaded), and the game's 640×480 coordinates do not depend on the window's size;
- runs every texture create and update of a frame, and the upload of its arena into one GPU buffer that is the frame's vertex and index buffer, in one copy pass before the frame's render passes; it releases destroyed textures after submitting the frame (plan ruling R3). Owned mip snapshots are packed after the arena in the transfer buffer, including in texture-only frames. GLES2 uploads them directly, so its vertex buffer contains only the draw arena;
- caches one `SDL_GPUGraphicsPipeline` per (PipelineState, VertexLayout, primitive) and one sampler per Sampler. The ProgramKey reaches the fixed programs as uniforms (§4.4), so it does not select a pipeline;
- runs alpha test in the pixel shader, because SDL GPU has no fixed alpha test;
- executes a clear inside a pass by ending the render pass and beginning another that clears what the clear names and keeps the rest, because SDL GPU clears only as a render pass begins.

### 4.3 `xd3d8`

**Default state (M3b-D7).** `Direct3D_CreateDevice` performs what 0x001919C0 does (facts §5), through `detail::shadows()`. 0x001919C0's only caller is the CreateDevice init (FUN_00192090), so `D3DDevice_Reset` does not run it:
- identity for all 10 transforms (0 VIEW, 1 PROJECTION, 2–5 TEXTURE0–3, 6–9 WORLD0–3), from 0x0019A170;
- render states 57–145 from the 89 dwords at 0x0019A5C0, skipping 116 SWAPFILTER and 135 MULTISAMPLEMODE as the original does (both entries are 0xDEADBEEF). The original applies states 117–145 through their complex setters (the pointer table at 0x0019A1B0, which SetRenderStateNotInline indexes as 0x00199FDC + 4·state), so xd3d8 applies them through its own setters, or writes their slots with the values those setters store. Among the defaults: LIGHTING (92) = 1 and COLORWRITEENABLE (67) = 0x01010101;
- ZENABLE (124) = 1 when the device has an auto depth-stencil surface, else 0, in place of the table's 2;
- every stage's 32 texture states from the byte table at 0x0019A5A0, then TEXCOORDINDEX = the stage number; then stage 0 gets COLOROP = MODULATE and ALPHAOP = SELECTARG1, and stages 1–3 keep DISABLE;
- `SetScreenSpaceOffset(0, 0)`, which stores 0.53125 in both components (facts §2);
- a whole-target viewport (carry-over "initial viewport").

`D3DDevice_Reset` (0x0018D040) leaves render and stage state alone. Besides re-creating the frame buffers it calls `SetRenderTarget(device+0x207C, device+0x2088)` (the back buffer and the auto depth surface; this resets the viewport to the whole target) and `Clear(0, NULL, 3, 0, 1.0, 0)`, a Z + stencil clear, and xd3d8 does the same two calls. (An earlier text of this section had Reset reload the defaults; the binary does not.)

The tables are read from the mapped XBE at run time. Render-state numbers are this binary's (facts §5 table); Cxbx's `X_D3DRS_*` numbering differs and is not used.

**Snapshot at each draw.** At each `Draw*` and `End`, xd3d8 builds the `rhi` state from what the game reads back: `D3D_g_RenderState`, the texture-stage shadows, the device transforms, the viewport and the bound textures.
- **Pipeline state:**
  - blend: ALPHABLENDENABLE, SRCBLEND, DESTBLEND, BLENDOP;
  - COLORWRITEENABLE;
  - depth: ZENABLE, ZFUNC, ZWRITEENABLE;
  - stencil: STENCILENABLE, FUNC, REF, MASK, WRITEMASK, FAIL, ZFAIL, PASS;
  - CULLMODE: 0 culls nothing; otherwise the winding CULLMODE names is culled, 0x900 clockwise and 0x901 counter-clockwise, in screen space with y down (CullMode 0x0018EBD0, FrontFace 0x0018EC40; facts §5). FRONTFACE has no effect while both hold one of those values; the game never changes it from 0x900, and COLORWRITEENABLE also keeps its default (facts §8).

  Xbox values are GL enums (survey §4; values in facts §7) and map one to one onto `rhi` enums. The stencil ops are KEEP 0x1E00, ZERO 0, REPLACE 0x1E01, INCRSAT 0x1E02 and DECRSAT 0x1E03 (saturating; these are the ones the game uses), and INVERT 0x150A, INCR 0x8507 and DECR 0x8508 (wrapping). An unmapped value → `warn_once`, and the draw is skipped with reason "state".
- **Alpha test:** ALPHATESTENABLE, ALPHAFUNC and ALPHAREF go into the pixel key and a uniform.
- **Pixel key, fixed function:**
  - stages run until COLOROP is DISABLE (1). No stage is ever DISABLE in this game (facts §8): it sets stages 1–3 to MODULATE(TEXTURE, CURRENT), so the next rule is what ends its chains;
  - an operation whose used arguments name TEXTURE with no texture bound passes CURRENT through (0x00197EF0, 0x00197F90). This is per operation, not per stage: 0x00197F90 runs a stage's colour op and its alpha op separately and tests each op's own result for the missing-texture marker (0x0019835E-0x00198388), so the other op of the stage still computes;
  - stages whose two operations both pass through are dropped. After this, every fixed-function draw to frame 12300 has at most stages 0 and 1 active;
  - more than two active stages → `warn_once`, and D3D stages 2–3 are dropped (stage numbers are the game's, 0-based);
  - **Stage numbers are kept (plan ruling R8).** `ProgramKey::stages[n]`, `TextureBinding` n, `tex_source[n]` and `tex_matrix[n]` all describe D3D stage n, and nothing is compacted, so there is no remapping table between stages, texture slots and coordinate sets. A pass-through stage 0 becomes SELECTARG1(DIFFUSE) and a pass-through stage 1 becomes Disable. For pre-transformed draws the CPU writes stage n's coordinates into `uv0`/`uv1` and keys `tex_source = {UV0, UV1}`. After the pass-through rule only stages 0 and 1 are ever active in this game (facts §8), so this is exactly "at most two active stages";
  - CURRENT on stage 0 means DIFFUSE (0x00197EF0).

  Ops, in the Xbox D3DTOP numbering (facts §7): SELECTARG1 2, SELECTARG2 3, MODULATE 4 and BLENDTEXTUREALPHA 14. Arguments (D3DTA): DIFFUSE 0, CURRENT 1 and TEXTURE 2. Colour and alpha ops are keyed separately. An unsupported op or argument → `warn_once`, and that stage is treated as MODULATE.
- **Pixel key, pixel shader:** "stage 0 = TEXTURE × DIFFUSE" for colour and alpha (M3b-D8).
- **Samplers:** MINFILTER, MAGFILTER, MIPFILTER, ADDRESSU, ADDRESSV and MIPMAPLODBIAS. MIPFILTER NONE (0) samples level 0 only (facts §7, §8).
- **Viewport (plan ruling R7):** for fixed-function draws, D3DVIEWPORT8 maps to the `rhi` viewport shifted by the screen-space offset, (X + 0.53125, Y + 0.53125, Width, Height), with MinZ and MaxZ as the depth range. The NV2A adds that offset to fixed-function positions too (VIEWPORT_OFFSET; facts §2); without it they would sit about half a pixel away from the pre-transformed draws. The NV2A's 1/16-pixel snap of each vertex is not modelled for them. Pre-transformed draws use the full-surface viewport below.

**Textures (M3b-D6).** A side table keyed by header address holds the `rhi` id, the format, the size and a dirty flag.
- A texture is created when `D3DDevice_CreateTexture` makes it, if a device exists and its format and layout convert (below); its `create_texture` goes into the frame being recorded. Any other texture (made before the device, or by other means) is created on its first bind. A texture that does not convert records nothing at `CreateTexture`: its warning and magenta stand-in come at its first bind.
- `LockRect`/`LockBox` mark it dirty.
- A bind of a dirty texture uploads every level.
- Destroying the resource records `destroy_texture` (lifetime: §4.6).

Formats:
- DXT1 and DXT2/3 go up as BC1 and BC2 data, unchanged.
- Swizzled A8R8G8B8 and X1R5G5B5 are unswizzled and expanded to RGBA8 by `xgraphics`. So are the swizzled formats found
  bound later: X8R8G8B8, A1R5G5B5, R5G6B5 and A4R4G4B4 (`0x04`, Dogenzaka Hill's cutscenes, 2026-10-19; a 4-bit channel
  widens as `v × 17`).
- Any other bound format → `warn_once`, and an opaque magenta 1×1 texture is bound instead.

**Vertex path.**
- **Inputs.** Each draw copies only the range it reads (from the minimum to the maximum index for indexed draws) out of guest memory into the arena. Base vertex is applied during the copy.
- **Fixed-function draws:**
  - The FVF decodes as the XDK's parser does (0x0018FA90; bit layout in facts §6) to an `rhi::VertexLayout`: position, normal, diffuse, specular, up to 2 UV sets. The position is XYZ, or XYZB1–B5 (position bits 0x002 and 0x006–0x00E; 0x00E is XYZB5), whose 1–5 float blend weights follow it and stay out of the layout while VERTEXBLEND is 0. FLOAT1–4 map to f32; D3DCOLOR maps to u8n×4 in BGRA order, which the shader swizzles.
  - A missing DIFFUSE reads opaque white.
  - Bits `0x001`, `0x020` and `0x1000` are ignored, as the XDK's parser ignores them: `0x1000` is not an Xbox FVF bit, and FVF `0x1118` is XYZB2 | NORMAL | TEX1, 40 bytes (facts §6). An FVF the parser cannot read (no position, more than 4 UV sets, or any of the rejected bits 0xE000, which are not Xbox FVF bits) → `warn_once`, and the draw is skipped with reason "fvf". UV sets past the second count in the stride only; a stage that names one reads set 0, with a `warn_once`.
- **Pre-transformed draws: XYZRHW and vertex programs (plan ruling R7).** The XDK draws XYZRHW vertices with a built-in pass-through vertex program (0x0019A3C8; facts §1), so both kinds of draw reach the NV2A as hardware window coordinates. The CPU maps those to clip space as xemu does, and the draw uses a full-surface viewport `{0, 0, W, H, 0, 1}`, where W × H is the back buffer, 640 × 480:
  - `ndc.x = 2·x_hw/W − 1`, `ndc.y = 1 − 2·y_hw/H`, `depth = z_hw / zscale`, and `clip = (ndc.x·w, ndc.y·w, depth·w, w)`. zscale is the depth buffer's: 16777215 for D24S8, 65535 for D16 (FUN_00192D90; facts §1).
  - x_hw and y_hw are first truncated to 1/16 pixel, as the NV2A's subpixel grid does (xemu `roundScreenCoords`; facts §2). A vertex at an integer D3D coordinate then lands exactly on a pixel centre: D3D12's pixel centres are at +0.5, like the NV2A's.
  - **XYZRHW,** converted during the copy: `x_hw = x + 0.53125` and `y_hw = y + 0.53125`, the screen-space offset (facts §2); `z_hw = z·zscale`, because z is already in [0, 1] and the viewport's MinZ and MaxZ do not apply to it (the clip range is 0..zscale; facts §1); `w = 1/rhw`, clamped to ±[2^-64, 2^64] as xemu clamps oPos.w. XYZRHW draws are never lit.
  - **Vertex programs:** `(x_hw, y_hw, z_hw) = oPos.xyz` and `w = oPos.w` (§4.5).

  The output uses the pre-transformed vertex mode.
- **Vertex-program draws (§4.5).** The interpreter runs once per vertex in the copied range. Its oPos goes through the pre-transformed mapping above, and the clip-space position, diffuse, specular and two UV sets go into the arena. These draw with the pre-transformed mode.
- **Primitives:**
  - triangle lists and strips and line lists and strips pass through;
  - quad lists and triangle fans become indexed triangle lists built in the arena;
  - point lists draw as points of size 1;
  - M3b initially skips quad strips, polygons and line loops with reason "prim".
    M16 extends these through owned indices in its "Remaining NV097 primitive
    conversions" amendment, with explicit raster-state limits.
- **Immediate mode.** `Begin`/`SetVertexData*`/`End` collect vertices in a device-side array in FVF-like slots (position, diffuse, specular, UV0, UV1), then draw at `End` like a vertex-buffer draw.

**Clears.** `D3DDevice_Clear` records `clear` inside the current pass with the requested colour, depth and stencil flags. Clear rectangles → `warn_once`, and the whole target is cleared. This includes the Z+stencil clear in the middle of a frame (survey §2.2).

**Counters (M3b-D9).** The device counts executed draws and skipped draws by reason. At every 600th presented frame (600, 1200, ...), `xd3d8`'s `Swap` logs `d3d: draws <executed> executed, <skipped> skipped (<reason>: <n>, ...)`, listing only the nonzero reasons, or `(none)`, and then starts counting afresh: each line covers the 600 frames before it.

**Allowed skips** (criterion 2): only reason "range". That is a draw whose indices fall outside the vertex buffer, which happens when the game reuses memory in a transition frame (survey §7). Dropping pixel stages beyond the second is a warning, not a skip. Every other skip reason at the title fails criterion 2.

### 4.4 Fixed GPU programs

HLSL sources in `libs/rhi/src/sdlgpu/shaders/`: `fixed.vs.hlsl`, `fixed.ps.hlsl`, and `fixed_common.hlsli` with what both share. CMake custom commands compile them with `fxc /T vs_5_1` and `/T ps_5_1`, warnings as errors. The `fxc` used is the one from the Windows SDK selected by the build environment. The output is a generated header with the byte arrays. There is one vertex shader and one pixel shader, without compile-time variants: the ProgramKey reaches them as a small block of integers (vertex mode, lighting, texture sources and matrices, stage ops and arguments, alpha function), and they branch on it. The branches depend only on uniforms, so all vertices and pixels of a draw take the same path.

- **Vertex shader, fixed-function mode:**
  - position × WORLD·VIEW·PROJECTION;
  - UV per stage, from UV set 0 or 1, or from camera-space-normal texgen;
  - normals reach camera space through the upper 3×3 of WORLD·VIEW, for texgen and for lighting. D3D uses the inverse transpose of WORLD·VIEW; the two agree for rotations and uniform scales, and the difference a non-uniform scale in WORLD would make is accepted as approximate shading (§1);
  - optional multiplication by the stage's texture matrix (COUNT2). As in D3D, 2D coordinates enter it as (u, v, 1, 0), so its third row translates them, and a generated camera-space normal as (nx, ny, nz, 1); the stage reads x and y of the result;
  - diffuse and specular from the vertex, white and black when absent;
  - when LIGHTING is set, D3D's lit diffuse for one directional light (facts §8): `saturate(Emissive + AMBIENT·Ma + La·Ma + max(0, N·−L)·Ld·Md)`, alpha = Md.a, where M is the material and L the lowest enabled directional light (Ld its diffuse, La its ambient, L its camera-space direction, normalised). The lit specular is black: SPECULARENABLE is 0 on every lit draw. Other enabled lights → `warn_once`, and they are ignored.
- **Vertex shader, pre-transformed mode:** passes clip-space position, colours and UVs through; stage n reads the UV set its key's texture source names (the recorder puts stage n's coordinates in set n). Pre-transformed vertices are never lit.
- **Pixel shader:**
  - up to two stages of op(arg1, arg2) on colour and alpha. Both stages' textures are sampled before any branch, and a stage without a texture samples a 1×1 white texture;
  - alpha test against ALPHAREF with the keyed function (`discard`), comparing 0–255 values;
  - output to the back buffer.

Uniform blocks carry the matrices, the light, the material, the ambient colours and ALPHAREF, plus the key block. Their layout is documented next to the HLSL and mirrored by C++ structs whose sizes are `static_assert`ed.

### 4.5 `xshader` (NV2A vertex programs)

- **Decoder.** `xshader::decode(microcode)` reads the 128-bit NV2A instruction words of a program. Its header holds the type in the low 16 bits and the instruction count in the high 16 (facts §3): all 154 of the game's programs are `0x2078` ("xvs"); `0x7378` ("xvss", a vertex state shader) and `0x7778` ("xvsw", a read/write shader) never occur. Each word yields:
  - the MAC op and the ILU op;
  - their destinations: temporary with mask, output with mask, or `a0.x`;
  - three sources, each with register type (temp, input, constant), index, swizzle and negation, and for constants the `a0`-relative flag;
  - the end flag.

  The field layout is xemu's (`vsh-prog.c` `field_mapping[]`), recorded in facts §3 and documented in the source. It was checked against all 154 of the game's programs: every field decodes to a legal value, and the END bit is set exactly on each last instruction. A program is decoded once, at `CreateVertexShader`, and kept in the shader record.
- **Interpreter.** `xshader::run(program, constants, inputs, outputs)` runs one vertex in float32 under NV2A semantics (facts §4):
  - **Start state:** r0–r11 are (0, 0, 0, 0), `a0` is 0, and every output is (0, 0, 0, 1). **r12 is oPos**: reading r12 reads the current oPos.
  - **Dual issue:** both ops read the registers as they were before the instruction, then both write. A paired ILU op writes r1 only, with its own mask; a paired MAC write to r1 is dropped; the output register gets the result of the op the output mux names.
  - **MAC ops:** `mov`, `mul`, `add` (A + C), `mad`, `dp3`, `dp4`, `min`, `max`, `slt`, `sge`, `arl`. `arl` floors the x of its swizzled source into `a0.x`. 0 × anything (including inf and NaN) is +0 in `mul`, `mad`, `dp3` and `dp4`.
  - **ILU ops:** `mov`, `rcc`, `rsq`, all reading source C; `rcc` and `rsq` use C's x-swizzled component and replicate the result. `rcc` is 1/x clamped to [2^-64, 2^64] with the sign kept, so rcc(+0) = +2^64 and rcc(−0) = −2^64. `rsq` is 1/sqrt(|x|), with rsq(0) = +inf and rsq(±inf) = 0.
  - **Relative constants:** `c[a0.x + n]` outside −96…95 reads (0, 0, 0, 0), as NV_vertex_program defines for relative reads (xemu leaves it undefined).
  - **Output registers:** oPos, oD0, oD1, oT0–oT3 and oFog. oD0 and oD1 are clamped to [0, 1] on output, NaN becoming 1; oFog is ignored.
  - **Other opcodes:** an op outside those used (MAC `dph`, `dst`; ILU `rcp`, `exp`, `log`, `lit`) → `warn_once`. The draw is skipped with reason "vsh".

  Each rule is cited in the source and backed by a unit test.
- **Inputs.** The shader's declaration maps stream bytes to v0–v15: FLOAT1–3 as floats, padded to (x, 0, 0, 1), (x, y, 0, 1) and (x, y, z, 1); PBYTE4 as four bytes / 255 (0.0–1.0), in memory order. The skinned shaders scale the bone byte by c0.x = 1024 before `arl`, which reaches c11 + 4·b; read as 0–255 it would land far out of range (facts §4). Other declaration types → `warn_once`, and the draw is skipped with reason "decl".
- **Constants.** The device's constant file `c[-96..95]`, plus the two NV2A viewport registers, which the XDK writes for programs in `FUN_0018F3B0` (VIEWPORT_SCALE is constant slot 58 = `c[-38]`, VIEWPORT_OFFSET slot 59 = `c[-37]`; facts §2). xd3d8 writes them from the device viewport {X, Y, W, H, MinZ, MaxZ} before interpreting:
  - `c[-38] = (W/2, −H/2, (MaxZ − MinZ)·zscale, 0)`;
  - `c[-37] = (X + W/2 + 0.53125, Y + H/2 + 0.53125, MinZ·zscale, 0)`.

  For the 640×480 viewport with D24S8 they are (320, −240, 16777215, 0) and (320.53125, 240.53125, 0, 0). The multisample scale is 1 and its −0.5 never applies, because MULTISAMPLEMODE is never set (facts §2). D3D_UpdateProjectionViewportTransform 0x0018E9C0 builds the fixed-function composite matrix, not these constants.
- **Back to clip space.** Every shader ends with the XDK fix-up `mul oPos.xyz, r12, c[-38]` + `rcc r1.x, r12.w`, then `mad oPos.xyz, r12, r1.x, c[-37]` (facts §2). So oPos.xyz = clip.xyz · scale · rcc(w) + offset, which are NV2A hardware window coordinates, and oPos.w is the clip-space w, which the tail leaves alone. xd3d8 maps them to clip space with the pre-transformed rule of §4.3, which XYZRHW draws share.
- **Cost.** The title interprets about 29k vertices a frame (facts §10). Criterion 3 is measured on `win-x86-debug`, so the vertex-program path is built to hold 59.94 Hz there, with results identical to the one-vertex interpreter:
  - `xshader` is compiled with optimisation in every configuration.
  - **Batches.** `xshader::prepare` resolves each instruction once per program, at `CreateVertexShader`: its sources become register indices with their swizzle and negation, the destination rules are applied (paired ILU → r1, paired MAC write to r1 dropped, ARL → a0), and it records which register components must start at their NV2A start value and the first op `run` would refuse. `xshader::run_batch` then runs each instruction over a block of 32 vertices stored as one row per component, so every op is a plain loop the compiler vectorises; constants are broadcast once per call. `xshader::run` stays as the reference, and tests compare the two bit for bit.
  - **No copies around it.** xd3d8 reserves each draw's `ClipVertex` range in the frame arena (`FrameList::allocate`) and fills it in place, 128 vertices at a time (fetch, `run_batch`, clip-space conversion), with per-thread scratch on the heap. Each frame reserves its arena and draw list from the previous frame's sizes (`FrameList::reserve`).
  - **Worker pool.** A draw's vertex range is split, in whole 32-vertex blocks, about one part per thread, across a persistent pool of `min(4, logical cores − 1)` worker threads (xplat threads, mutex and condition variables) and the game thread. The game thread runs parts too and returns from the draw only when every part is finished, before it records anything else. While the parts run, the program, the declaration, the constants and the guest's vertex bytes are only read, and each part writes only its own vertices' bytes, so the result does not depend on how the range was split. A worker that finishes polls for the next draw for 0.5 ms before it sleeps, because waking a sleeping thread costs about as much as a draw's share of the work.

### 4.6 Threads, memory and lifetime

- **Recording.** Everything in a FrameList (commands plus arena) is recorded on the game's thread under the device's existing serialisation. The one exception is a vertex-program draw's `ClipVertex` range: the game thread reserves it, the worker pool fills it (§4.5 "Cost"), and the game thread waits until it is full before it records anything else, so the arena does not move while it is written. The FrameQueue hands frames to the main thread as in M3a.
- **Texture ids.**
  - Ids are created in the frame where `CreateTexture` (or, failing that, the first bind) is recorded.
  - `destroy_texture` is recorded in the frame where the guest releases the resource, and the backend frees the SDL texture only after executing that frame.
  - A frame dropped from the full FrameQueue (M3a's drop-oldest rule) still has its creates, updates and destroys applied: they move, with the arena bytes the updates use, to the front of the next queued frame (`FrameList::absorb_resources`; plan ruling R4), and the backend applies them with that frame.
- **Arena size.** Bounded by what a frame records, about 4 MB at the title. Each FrameList owns its arena, which moves through the FrameQueue with it; the backend uploads it into one GPU buffer that it keeps and grows (plan Task 3). Each frame reserves its arena from the previous frame's size, so recording does not regrow and copy it (§4.5 "Cost"). Reusing arena memory across frames through a free list is left for when a profile shows the allocation matters (risk M3b-R7).
- **Vertex data.** Vertex data the guest corrupts (survey §7) can produce garbage triangles but never a crash. Copies are bounded by the buffer's size, and index values past the copied range skip the draw with reason "range".

### 4.7 Frame probe and host options (M3b-D10)

- **`--probe-frames <n>[,<n>...]`.** At each listed frame number (the game's Swap count, as in the survey), the `sdlgpu` backend downloads the frame's 640×480 back buffer after its draws (plan ruling R2; `SDL_DownloadFromGPUTexture` into a transfer buffer). A listed frame that the FrameQueue dropped is probed at the next frame executed after it, so no listed frame goes unprobed. It logs:

  `probe frame <n>: <p>% differs from clear <rrggbb>, <k> colours`

  The clear colour is the frame's last colour clear (opaque black when it has none). `<p>` compares RGB only, and `<k>` counts distinct RGB colours.
- **`--probe-dir <folder>`.** Also writes `frame_<n>.bmp` to that folder.
- **GPU requirement.** The SDL GPU device is created with `SDL_GPU_SHADERFORMAT_DXBC` only (M3b-D3). If no Direct3D 12 device exists, startup refuses with exit 1 and SDL's reason (M3a §4.5).

## 5. Verification

### 5.1 Unit tests

- **`xgraphics`:** Morton unswizzle of known patterns at sizes 1×1–1024×1024, including non-square sizes; A8R8G8B8 and X1R5G5B5 expansion.
- **`rhi`:** `validate()` rules for the new commands; the `null` backend's recorded draws, state and textures; arena bounds; on a real device (skipped without Direct3D 12): stencil masking with ZERO/ONE blending, and a mid-frame depth-stencil clear that keeps the colour already drawn and resets the stencil (the depth reset is not read back), read back through the frame probe.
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
  - the stencil shadow-volume sequence and the mid-frame Z+stencil clear, through the null backend;
  - immediate mode;
  - the `c[-38]`/`c[-37]` values for the 640×480 viewport.
- **`xshader`:**
  - decoder field tests on hand-encoded words;
  - one test per opcode, including the `rcc` and `rsq` edge values;
  - dual-issue read-before-write, the paired ILU writing r1, and r12 reading oPos;
  - `arl` floor;
  - `a0`-relative out-of-range reads giving 0;
  - output clamps;
  - vs144 end to end against hand-computed output (hand-encoded: no game microcode in the repository).

### 5.2 Integration test

The M3a integration test (`tests/integration/test_boot.cpp`) gets longer runs that reach the title and add `--probe-frames`.
- **Probe frames:** one per logo and warning phase (frame numbers from survey §1 phase midpoints), and three after frame 2600.
- **What it checks:**
  - criteria 1 and 2 from the probe lines and the `d3d: draws` lines;
  - M3a's criteria 1–3 over the same run.
- **Size:** `--run-for` is sized to reach presented frame 3000 with a margin: frame 3000's `d3d: draws` line (the 5th) is the first that covers title frames (the title starts at frame 2462). The plan uses `--run-for 60`.

### 5.3 Log lines (user-visible; README)

- `rhi: SDL GPU device direct3d12` (as in M3a, now always D3D12).
- `d3d: draws <executed> executed, <skipped> skipped (<reason>: <n>, ...)`, every 600 frames.
- `probe frame <n>: <p>% differs from clear <rrggbb>, <k> colours`.
- `warn_once` lines for every unsupported case named in §4.

## 6. Risks

| # | Risk | Mitigation |
|---|---|---|
| M3b-R1 | The CPU interpreter is too slow in the debug build to hold 59.94 Hz at the title (about 29k vertices a frame, 10–73 instructions each). | **Mitigated** (§4.5 "Cost", facts §10). The first interpreter held 22–24 fps on both presets. Now: `xshader` is compiled optimised in every configuration; only the copied vertex range is interpreted; a batch interpreter (`prepare` + `run_batch`, 32-vertex blocks) replaces per-vertex decoding; results go straight into the frame arena; a worker pool shares each draw's vertices. Criterion 3 stays measured on `win-x86-debug`. |
| M3b-R2 | The game writes texture memory without a Lock after frame 2827, which the survey did not see. | **Retired to frame 12300** (facts §8): a census hashing every bound texture every 300 frames found no change without a Lock (0 of 155 textures). The debug-only check is dropped. The umbrella's write-watch remains the fix if a later scene needs one. |
| M3b-R3 | Unobserved features appear later in the title demo: render-to-texture (a LIN_R5G6B5 texture and a LIN_D24S8 surface are prepared at frame 0), other shaders, other formats. | **Retired to frame 12300** (facts §8): no render-to-texture, CopyRects, new formats or new primitive types. New since the survey: vs45, vs91 and FVF `0x112` triangle strips, all covered by this design. Anything later is logged and skipped under M3b-D9. |
| M3b-R4 | The facts the design left open differ from its assumptions: XYZRHW z units, the `c[-38]`/`c[-37]` formula, NV2A `rcc`/`rsq` rules, the default-state loop, FVF bit `0x1000`. | **Settled** by the plan's first task (facts §1–§6), and this text amended in the same commit (AGENTS rule 4). The assumptions that were wrong: PBYTE4 is normalised; the screen-space offset is 0.53125, not 0; the `c[-38]`/`c[-37]` values come from `0x0018F3B0`, not from the function the design named; ILU `mov` is a real, used operation (46 times in the used shaders); and FVF `0x1118` is not "only lit draws" with an unreadable bit but XYZB2 \| NORMAL \| TEX1 with bit 0x1000 ignored (facts §3, §4, §6). |
| M3b-R5 | Direct3D 12 only. | A clear startup refusal (exit 1). SPIR-V for Vulkan arrives with M5's shader pipeline. |
| M3b-R6 | `fxc` is not found in the build environment. | CMake looks for it in the Windows SDK the developer shell selects (`WindowsSdkVerBinPath`). If it is missing, configuration fails with a message naming the SDK component to install. |
| M3b-R7 | Per-frame copying of vertices and indices costs more than expected. | Copies are bounded by the draw's range, and the backend's upload buffer is kept across frames. If needed, arena memory is pooled across frames, and static GPU buffers keyed on Lock come later, as `rhi` optimisations behind the same commands. |

## 7. Execution order (for the plan)

1. **Ghidra facts and census** (done while planning: the facts note):
   - the open facts (M3b-R4);
   - the census re-run to frame 12300 with counters only (M3b-R2, R3);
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
