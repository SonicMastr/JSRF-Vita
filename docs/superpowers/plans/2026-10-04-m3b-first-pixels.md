# M3b: First Pixels — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** the draws JSRF issues from `Direct3D_CreateDevice` to its title screen become visible. That covers:
- the four logo screens;
- the anti-graffiti warning;
- the 3D title scene: city, characters, title logo and copyright line.

Shading may be approximate.

**Architecture:**
- **Draw recording.** `xd3d8` snapshots the game's D3D state at every draw into a self-contained `rhi::DrawCall`, recorded in the frame's `rhi::FrameList` together with its vertex, index and texture bytes. The main thread executes frames on SDL GPU (Direct3D 12) with one fixed, precompiled program family.
- **Fixed-function draws** are transformed on the GPU.
- **NV2A vertex programs** run in a CPU interpreter (`libs/xshader`), which outputs clip-space vertices.
- **Textures** come from DXT data passed through as is, or from swizzled data unswizzled by `libs/xgraphics`.

**Tech Stack:**
- C++17 (libs) and C++20 (host, tests); MSVC with CMake presets through `scripts/build.ps1`;
- SDL3 release-3.4.16 GPU, with HLSL compiled by the Windows SDK's `fxc` to DXBC SM 5.1;
- doctest 2.4.11;
- Ghidra MCP for binary facts.

**Spec:** `docs/superpowers/specs/2026-10-03-m3b-first-pixels-design.md`, the binding design. Evidence comes from:
- the render survey `docs/superpowers/notes/2026-10-03-m3b-render-survey.md`;
- the facts note `docs/superpowers/notes/2026-10-04-m3b-facts.md`, settled during planning and committed in Task 1.

The parent specs are the umbrella design (`2026-10-01-jsrf-decomp-architecture-design.md`) and M3a (`2026-10-02-m3a-frames-on-screen-design.md`).

## Global Constraints

- Libraries in `libs/` are C++17; `host/` and `tests/` may use C++20 (umbrella D8).
- Dependency direction: `host → xd3d8, xdsound, xapi → rhi, xshader, xgraphics, xkrnl → xplat`. Nothing in `libs/` depends on `host/`. `rhi`, `xshader` and `xgraphics` do not depend on `xkrnl`; `xshader` and `xgraphics` depend on nothing.
- No library includes `<windows.h>` outside its OS-specific source directory (`libs/xkrnl/src/x86/`, `libs/xplat/src/win32/`). The kernel's constant headers (`status.h`, `mm_constants.h`, `io_constants.h`) never share a translation unit with `<windows.h>`.
- Build output is warning-free (`/W4 /permissive-`) on `win-x86-debug` and `win-x64-debug`, and every test passes on both. Always build through `scripts/build.ps1`, each preset in its own PowerShell process:
  ```powershell
  & "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
  ```
  ```powershell
  & "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug
  ```
  `-NoTest` builds without running ctest. The unit-test binary is `build\<preset>\tests\jsrf_tests.exe` (doctest: `--test-case="<pattern>"`).
- Test first: write the failing test, run it and see it fail (an undeclared function counts), implement, see it pass. Tests check real behaviour, with expected values computed by hand. Every Xbox structure lives with `static_assert`s on its size and field offsets.
- Readability (AGENTS.md rules 1–2): descriptive names, small functions, one responsibility per file. Comment anything non-obvious and cite its source: the spec section, the facts or survey note section, or the Ghidra address.
- Binary facts come from the spec, the survey, the facts note or Ghidra (`default.xbe` through the Ghidra MCP, read-only). If a spec value turns out wrong, fix the spec in the same commit and say so in the message.
- Unsupported arguments and cases follow M2-D7 and M3b-D9:
  - `warn_once`;
  - the Xbox error, or a counted skip with its reason;
  - never a silent skip.
- Every task that changes what the game draws or how far it gets ends by running `jsrf.exe` 5 times. Each run gets a fresh, unique `--userdata` temp folder (deleted afterwards), and the result is recorded.
- Never commit game data: the XBE, ISO, extracted media, saves, textures, microcode dumps, or screenshots or probe images showing game art. Probe images stay in a folder outside the repo. `README.md` stays current (AGENTS.md rule 6).
- Line endings are LF. Commit with `git -c user.email="jaylon@kobo.io" commit`, ending the message with `Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>`. Never `git add -A`. Never add anything under `.claude/` or `.codex/` except their `agents/` folders, and never add `.superpowers/`.

## Plan rulings (decisions this plan makes inside the spec)

| # | Ruling | Why |
|---|---|---|
| R1 | **Self-contained draw records.** Each draw is one `rhi::DrawCall` value carrying all of its state: pipeline, program key, vertex layout, viewport, textures, uniforms and arena ranges. There are no stateful `set_*` commands. | Nothing to validate about the order of set-commands, simpler backends and tests, and every draw describes itself for umbrella §10's trace replay. About 600 B per draw. Spec §4.2 is amended in Task 1. |
| R2 | **Offscreen back buffer.** The SDL GPU backend renders each frame into its own 640×480 RGBA8 colour texture and a depth-stencil texture, then blits the colour texture to the swapchain. | The frame probe downloads from a normal texture, and the game's 640×480 coordinates stay independent of the window's size. |
| R3 | **Texture uploads come first in a frame.** All of a frame's texture creates and updates run in one copy pass before its render passes. Destroys run after submission. | SDL GPU copies outside render passes. The survey and the long census show textures written once, at load. |
| R4 | **Dropped frames keep their resource commands.** When the FrameQueue drops its oldest frame, that frame's texture commands, with their arena bytes, move to the front of the next queued frame. | Otherwise a dropped frame would lose texture creates and uploads. |
| R5 | **One pre-transformed vertex format.** XYZRHW vertices and the interpreter's outputs are both `ClipVertex` (64 B), drawn with `VertexMode::PreTransformed`. | One GPU path for both CPU-produced vertex kinds. |
| R6 | **Uniforms by value.** `DrawCall` carries `VertexUniforms` and `PixelUniforms` by value; the arena holds only vertices, indices and texture data. | Fixed-size uniforms; no arena ranges to validate for them. |
| R7 | **Pre-transformed draws map NV2A hardware window coordinates.** They are snapped to 1/16 pixel as xemu does, mapped to clip space over a full-surface viewport, and keep the XDK's 0.53125 pixel-centre bias. Fixed-function draws apply the same bias by shifting the D3D viewport. | Facts §1–§2: `SetScreenSpaceOffset(0, 0)` stores 0.53125; c[-38]/c[-37] include it; XYZRHW z is in [0, 1]. |
| R8 | **Pixel stages keep their D3D numbers.** `ProgramKey::stages[n]`, `TextureBinding` n, `tex_source[n]` and `tex_matrix[n]` all describe D3D stage n; nothing is compacted. A pass-through stage 0 becomes SELECTARG1(DIFFUSE), a pass-through stage 1 Disable, and an active stage from 2 on warns once and is dropped. For pre-transformed draws the CPU writes stage n's coordinates into `uv0`/`uv1` and keys `tex_source = {UV0, UV1}`. | No remapping table between stages, texture slots and coordinate sets. Facts §8: after the pass-through rule only stages 0 and 1 are ever active, so this is exactly the spec's "at most two active stages" for this game. |

## Task overview

| # | Task | Deliverable |
|---|---|---|
| 1 | Ghidra facts recorded, spec amended | facts note committed; spec matches the facts and rulings |
| 2 | `rhi` command set, validation, null backend, fixed programs | DrawCall/FrameList/validate/null backend; HLSL built by `fxc` |
| 3 | SDL GPU execution, frame probe, `--probe-frames`/`--probe-dir` | frames with draws render on D3D12; probe lines |
| 4 | `xgraphics` | unswizzle and pixel expansion |
| 5 | `xd3d8` default state, draw state, frame builder | state snapshot → `rhi`; clears recorded in the frame |
| 6 | `xd3d8` texture cache | textures created and uploaded on bind, re-uploaded after a Lock |
| 7 | `xd3d8` vertex path for FVF and XYZRHW draws | **logos and warning visible** |
| 8 | `xshader` decoder | microcode → instructions |
| 9 | `xshader` interpreter | one vertex under NV2A rules |
| 10 | `xd3d8` vertex programs and fixed-function vertex state | **title visible** |
| 11 | Stencil shadows and mid-frame clears, end to end | shadow passes verified |
| 12 | Integration test with probes | exit criteria 1–3 automated |
| 13 | Documentation and the hand check | criteria 4–6 |

---

### Task 1: Ghidra facts recorded, spec amended

This task records the planning research and makes the spec agree with it before any code depends on it. It commits
the facts note `docs/superpowers/notes/2026-10-04-m3b-facts.md` and applies its 13 "Spec amendments" to the spec
(`docs/superpowers/specs/2026-10-03-m3b-first-pixels-design.md`). It also writes the plan rulings that refine the spec's
text into it: R1 (self-describing draws, §4.2), R2 (the offscreen back buffer, §4.2 and §4.7), R3 (the copy pass first,
§4.2), R4 (a dropped frame's texture commands, §4.6), R6 (uniforms by value, §2 M3b-D4) and R7 (the pre-transformed
mapping, §4.3 and §4.5), and states three things as the plan builds them: the per-interval `d3d: draws` line (§4.3),
the arena without a free list (§4.6, risk M3b-R7) and the integration run's length (§5.2). Amendment 7's code comment
in `libs/xd3d8/src/shaders.cpp` is fixed too. No other code
changes. AGENTS rule 4: the spec is binding, so it must say what the plan builds.

**Files:**
- Create (commit; it is already in the working tree, untracked): `docs/superpowers/notes/2026-10-04-m3b-facts.md`
- Modify: `docs/superpowers/specs/2026-10-03-m3b-first-pixels-design.md`
- Modify: `libs/xd3d8/src/shaders.cpp` (a comment only)

**Interfaces:**
- Consumes: nothing.
- Produces: the amended spec that Tasks 2–13 cite: §4.2 (the command set of ruling R1, the sdlgpu backend of rulings R2
  and R3), §4.3 (the default state, the pipeline-state values, the pixel key, the FVF rule, the pre-transformed mapping
  of ruling R7 and the fixed-function viewport), §4.4 (one program pair driven by a key block), §4.5 (decoder, NV2A
  interpreter rules, inputs, `c[-38]`/`c[-37]`), §4.6 (ruling R4, the arena), §4.7 (the probe reads the back
  buffer), §5.2 (the integration run reaches frame 3000).

- [ ] **Step 1: Check the facts note**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git status --short
git hash-object docs/superpowers/notes/2026-10-04-m3b-facts.md
awk '/^## Spec amendments/{f=1} f' docs/superpowers/notes/2026-10-04-m3b-facts.md | grep -cE "^[0-9]+\. \*\*"
```

Expected: `?? docs/superpowers/notes/2026-10-04-m3b-facts.md` is the only line of `git status`; the hash is
`f056b4e51231bb94aacb89c40dd2d0eae36174f9` (the note this plan was written against; if it differs, re-read the note and
re-check each edit below against it); the count is `13`.

- [ ] **Step 2: Apply the spec edits**

Each edit below replaces one passage of `docs/superpowers/specs/2026-10-03-m3b-first-pixels-design.md`. Every "Replace"
passage occurs exactly once in the spec as it is at `46df7db`. The label names the facts-note amendment or the plan
ruling the edit applies.

**E1 — header: the open facts are settled (facts note as a whole).** Replace:

```markdown
- Facts marked *(verify)* are re-checked in Ghidra by the plan's first task.
```

with:

```markdown
- The facts this design first left open were settled by the plan's first task, in Ghidra and at run time: `docs/superpowers/notes/2026-10-04-m3b-facts.md` ("facts §n" below). This text includes the amendments that note lists, and the M3b plan's rulings R1–R7 where they refine the design.
```

**E2 — §2 M3b-D4: draws carry their state and uniforms (rulings R1, R6).** Replace:

```markdown
| M3b-D4 | **`rhi` becomes the umbrella §9.1 command set, still recorded.** FrameList commands are values; per-frame bulk data (vertices, indices, uniforms, texture uploads) lives in an arena owned by the FrameList. |
```

with:

```markdown
| M3b-D4 | **`rhi` becomes the umbrella §9.1 command set, still recorded.** FrameList commands are values; each draw is one self-describing record that carries its state and its uniform blocks (plan rulings R1, R6). Per-frame bulk data (vertices, indices, texture uploads) lives in an arena owned by the FrameList. |
```

**E3 — §3 title, fixed function: stencil ops, FVF 0x112 strips, LIGHTING (amendments 9, 12, 13).** Replace:

```markdown
- **Title, fixed function** (survey §2.2):
  - FVFs `0x202` (city, two UV sets), `0x112`, `0x142`, `0x1C2`, `0x042` (stencil shadow volumes) and `0x1118` (the only lit draws);
  - WORLD holds view × world, and VIEW stays identity;
  - camera-space-normal texgen with texture matrices on about 42 draws a frame;
  - fog is never enabled.
```

with:

```markdown
- **Title, fixed function** (survey §2.2; facts §8):
  - FVFs `0x202` (city, two UV sets), `0x112` (also as a triangle strip from frame 3619), `0x142`, `0x1C2`, `0x042` (stencil shadow volumes) and `0x1118`;
  - the shadow volumes use STENCILPASS INCRSAT and DECRSAT (`0x1E02`/`0x1E03`, the saturating ops; the survey's "INCR/DECR" are these), ZERO and REPLACE (facts §7, §8);
  - LIGHTING defaults to 1 (facts §5), so every FVF `0x1118` draw, some `0x112` draws and some XYZRHW draws have it set. On the lit fixed-function draws the material's diffuse and ambient are about (1, 1, 1), AMBIENT is `0xFFFFFF` and there is no emissive, so their lit colour saturates to white (facts §8). XYZRHW draws are never lit;
  - WORLD holds view × world, and VIEW stays identity;
  - camera-space-normal texgen with texture matrices on about 42 draws a frame;
  - fog is never enabled.
```

**E4 — §3 title, programmable: 19 shaders, the op set, c0 (amendments 5, 6, 8).** Replace:

```markdown
- **Title, programmable** (survey §3):
  - 18 of the 154 created vertex shaders are used, with five declaration layouts (FLOAT1–3 and PBYTE4);
  - 13 opcodes, dual issue and `a0`-relative bone palettes;
  - constants c0–c94;
  - every shader ends with the XDK viewport fix-up through `c[-38]` and `c[-37]`.
```

with:

```markdown
- **Title, programmable** (survey §3; facts §3, §8):
  - 19 of the 154 created vertex shaders are used to frame 12300: the 17 the survey lists plus vs45 and vs91 (ids are 1-based creation order). They use five declaration layouts (FLOAT1–3 and PBYTE4);
  - 11 MAC ops (`mov`, `mul`, `add`, `mad`, `dp3`, `dp4`, `min`, `max`, `slt`, `sge`, `arl`) and 3 ILU ops (`mov`, `rcc`, `rsq`), dual issue and `a0`-relative bone palettes;
  - constants c0–c94; c0 is always (1024, 1, 0, 0.5), which scales the PBYTE4 bone index before `arl`;
  - every shader ends with the XDK viewport fix-up through `c[-38]` and `c[-37]`.
```

**E5 — §3 state defaults: skips, stage 0 ops, TEXCOORDINDEX, 0.53125 (amendment 1).** Replace:

```markdown
- **State defaults** (survey §4): CreateDevice calls 0x001919C0, which loads:
  - identity transforms (0x0019A170);
  - render states 57–145 from the dword table at 0x0019A5C0;
  - stage states from the byte table at 0x0019A5A0;
  - ZENABLE from the auto depth buffer;
  - `SetScreenSpaceOffset(0, 0)`.
```

with:

```markdown
- **State defaults** (survey §4; facts §5): CreateDevice calls 0x001919C0, which loads:
  - identity transforms (0x0019A170);
  - render states 57–145 from the dword table at 0x0019A5C0, except 116 SWAPFILTER and 135 MULTISAMPLEMODE;
  - stage states from the byte table at 0x0019A5A0 for every stage, then TEXCOORDINDEX = the stage number, then stage 0 COLOROP = MODULATE and ALPHAOP = SELECTARG1;
  - ZENABLE from the auto depth buffer;
  - `SetScreenSpaceOffset(0, 0)`, which stores 0.53125 (the NV2A pixel-centre bias; facts §2).
```

**E6 — §4.2 the rhi command set: self-describing draws, the offscreen back buffer, the copy pass (rulings R1, R2, R3).** Replace:

```markdown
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
```

with:

```markdown
The API stays a recorder (M3a-D2). The game's thread records; the main thread executes. Besides M3a's `BeginFrame`/`BeginPass`/`EndPass`/`Present`:

- **Arena:** `append(bytes)` copies vertex, index and texture data into the frame's arena, 4-byte aligned, and returns an `ArenaRange` (offset and size).
- **Textures:**
  - `create_texture(id, TextureDesc)`, with a 2D format of RGBA8, BC1 or BC2 and its size and mip count;
  - `update_texture(id, mip, arena range)`, one whole level, tightly packed;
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
- texture ids are nonzero, a created texture has a size, and update data lies in the arena;
- a draw's layout fits its stride, its arena ranges are in bounds, its first and count fit its vertices or indices, every index names one of its vertices, and its count fits the primitive;
- a draw binds a texture in every stage its ProgramKey reads.

What needs earlier frames is checked by each backend as it executes: a texture exists before it is updated, bound or destroyed; an id is never created twice; an update carries its level's exact size.

The `null` backend records every command and its statistics, which the unit tests read back.

The `sdlgpu` backend:
- renders each frame into its own 640×480 RGBA8 colour texture and a depth-stencil texture of the same size (D24S8, or D32F-S8 where the device lacks D24S8), then blits the colour texture to the swapchain (plan ruling R2). The frame probe downloads that texture (a swapchain image cannot be downloaded), and the game's 640×480 coordinates do not depend on the window's size;
- runs every texture create and update of a frame, and the upload of its arena into one GPU buffer that is the frame's vertex and index buffer, in one copy pass before the frame's render passes; it releases destroyed textures after submitting the frame (plan ruling R3);
- caches one `SDL_GPUGraphicsPipeline` per (PipelineState, VertexLayout, primitive) and one sampler per Sampler. The ProgramKey reaches the fixed programs as uniforms (§4.4), so it does not select a pipeline;
- runs alpha test in the pixel shader, because SDL GPU has no fixed alpha test;
- executes a clear inside a pass by ending the render pass and beginning another that clears what the clear names and keeps the rest, because SDL GPU clears only as a render pass begins.
```

**E7 — §4.3 default state: the confirmed loop (amendment 1).** Replace:

```markdown
**Default state (M3b-D7).** `Direct3D_CreateDevice` and `D3DDevice_Reset` perform what 0x001919C0 does, through `detail::shadows()`:
- identity transforms (0x0019A170);
- render states 57–145 from the dword table at 0x0019A5C0, skipping MULTISAMPLEMODE and SWAPFILTER as the original does;
- each stage's texture states from the byte table at 0x0019A5A0;
- ZENABLE from the auto depth buffer;
- `SetScreenSpaceOffset(0, 0)`;
- a whole-target viewport (carry-over "initial viewport").

The tables are read from the mapped XBE at run time. *(verify the loop bounds and skips.)*
```

with:

```markdown
**Default state (M3b-D7).** `Direct3D_CreateDevice` and `D3DDevice_Reset` perform what 0x001919C0 does (facts §5), through `detail::shadows()`:
- identity for all 10 transforms (0 VIEW, 1 PROJECTION, 2–5 TEXTURE0–3, 6–9 WORLD0–3), from 0x0019A170;
- render states 57–145 from the 89 dwords at 0x0019A5C0, skipping 116 SWAPFILTER and 135 MULTISAMPLEMODE as the original does (both entries are 0xDEADBEEF). The original applies states 117–145 through their complex setters (the pointer table at 0x0019A1B0, which SetRenderStateNotInline indexes as 0x00199FDC + 4·state), so xd3d8 applies them through its own setters, or writes their slots with the values those setters store. Among the defaults: LIGHTING (92) = 1 and COLORWRITEENABLE (67) = 0x01010101;
- ZENABLE (124) = 1 when the device has an auto depth-stencil surface, else 0, in place of the table's 2;
- every stage's 32 texture states from the byte table at 0x0019A5A0, then TEXCOORDINDEX = the stage number; then stage 0 gets COLOROP = MODULATE and ALPHAOP = SELECTARG1, and stages 1–3 keep DISABLE;
- `SetScreenSpaceOffset(0, 0)`, which stores 0.53125 in both components (facts §2);
- a whole-target viewport (carry-over "initial viewport").

The tables are read from the mapped XBE at run time. Render-state numbers are this binary's (facts §5 table); Cxbx's `X_D3DRS_*` numbering differs and is not used.
```

**E8 — §4.3 pipeline state: culling and the stencil ops (amendments 9, 11).** Replace:

```markdown
  - stencil: STENCILENABLE, FUNC, REF, MASK, WRITEMASK, FAIL, ZFAIL, PASS;
  - CULLMODE with FRONTFACE.

  Xbox values are GL enums (survey §4) and map one to one onto `rhi` enums. An unmapped value → `warn_once`, and the draw is skipped with reason "state".
```

with:

```markdown
  - stencil: STENCILENABLE, FUNC, REF, MASK, WRITEMASK, FAIL, ZFAIL, PASS;
  - CULLMODE: 0 culls nothing; otherwise the winding CULLMODE names is culled, 0x900 clockwise and 0x901 counter-clockwise, in screen space with y down (CullMode 0x0018EBD0, FrontFace 0x0018EC40; facts §5). FRONTFACE has no effect while both hold one of those values; the game never changes it from 0x900, and COLORWRITEENABLE also keeps its default (facts §8).

  Xbox values are GL enums (survey §4; values in facts §7) and map one to one onto `rhi` enums. The stencil ops are KEEP 0x1E00, ZERO 0, REPLACE 0x1E01, INCRSAT 0x1E02 and DECRSAT 0x1E03 (saturating; these are the ones the game uses), and INVERT 0x150A, INCR 0x8507 and DECR 0x8508 (wrapping). An unmapped value → `warn_once`, and the draw is skipped with reason "state".
```

**E9 — §4.3 pixel key: the chain in this game, BLENDTEXTUREALPHA = 14, CURRENT on stage 0 (amendment 10).** Replace:

```markdown
- **Pixel key, fixed function:**
  - stages run until COLOROP is DISABLE;
  - a stage whose arguments name TEXTURE with no texture bound passes CURRENT through (0x00197EF0, 0x00197F90);
  - stages that only pass through are dropped;
  - more than two active stages → `warn_once`, and stages 3–4 are dropped.

  Ops: MODULATE, SELECTARG1, SELECTARG2 and BLENDTEXTUREALPHA. Arguments: TEXTURE, CURRENT and DIFFUSE. Colour and alpha ops are keyed separately. An unsupported op or argument → `warn_once`, and that stage is treated as MODULATE.
```

with:

```markdown
- **Pixel key, fixed function:**
  - stages run until COLOROP is DISABLE (1). No stage is ever DISABLE in this game (facts §8): it sets stages 1–3 to MODULATE(TEXTURE, CURRENT), so the next rule is what ends its chains;
  - a stage whose arguments name TEXTURE with no texture bound passes CURRENT through (0x00197EF0, 0x00197F90);
  - stages that only pass through are dropped. After this, every fixed-function draw to frame 12300 has at most stages 0 and 1 active;
  - more than two active stages → `warn_once`, and stages 3–4 are dropped;
  - CURRENT on stage 0 means DIFFUSE (0x00197EF0).

  Ops, in the Xbox D3DTOP numbering (facts §7): SELECTARG1 2, SELECTARG2 3, MODULATE 4 and BLENDTEXTUREALPHA 14. Arguments (D3DTA): DIFFUSE 0, CURRENT 1 and TEXTURE 2. Colour and alpha ops are keyed separately. An unsupported op or argument → `warn_once`, and that stage is treated as MODULATE.
```

**E10 — §4.3 samplers and the fixed-function viewport (facts §7, §8; ruling R7).** Replace:

```markdown
- **Samplers:** MINFILTER, MAGFILTER, MIPFILTER, ADDRESSU, ADDRESSV and MIPMAPLODBIAS.
- **Viewport:** D3DVIEWPORT8 maps directly; MinZ and MaxZ are the depth range.
```

with:

```markdown
- **Samplers:** MINFILTER, MAGFILTER, MIPFILTER, ADDRESSU, ADDRESSV and MIPMAPLODBIAS. MIPFILTER NONE (0) samples level 0 only (facts §7, §8).
- **Viewport (plan ruling R7):** for fixed-function draws, D3DVIEWPORT8 maps to the `rhi` viewport shifted by the screen-space offset, (X + 0.53125, Y + 0.53125, Width, Height), with MinZ and MaxZ as the depth range. The NV2A adds that offset to fixed-function positions too (VIEWPORT_OFFSET; facts §2); without it they would sit about half a pixel away from the pre-transformed draws. The NV2A's 1/16-pixel snap of each vertex is not modelled for them. Pre-transformed draws use the full-surface viewport below.
```

**E11 — §4.3 fixed-function FVFs: the XDK's parser, XYZB1–B4, bit 0x1000 (amendment 2).** Replace:

```markdown
- **Fixed-function draws:**
  - The FVF decodes to an `rhi::VertexLayout`: position, normal, diffuse, specular, up to 2 UV sets. FLOAT1–4 map to f32; D3DCOLOR maps to u8n×4 in BGRA order, which the shader swizzles.
  - A missing DIFFUSE reads opaque white.
  - An FVF bit outside these → `warn_once`, and the draw is skipped with reason "fvf". `0x1000` (on FVF `0x1118`) is looked up during planning *(verify)*.
```

with:

```markdown
- **Fixed-function draws:**
  - The FVF decodes as the XDK's parser does (0x0018FA90; bit layout in facts §6) to an `rhi::VertexLayout`: position, normal, diffuse, specular, up to 2 UV sets. The position is XYZ, or XYZB1–B4, whose 1–4 float blend weights follow it and stay out of the layout while VERTEXBLEND is 0. FLOAT1–4 map to f32; D3DCOLOR maps to u8n×4 in BGRA order, which the shader swizzles.
  - A missing DIFFUSE reads opaque white.
  - Bits `0x001`, `0x020` and `0x1000` are ignored, as the XDK's parser ignores them: `0x1000` is not an Xbox FVF bit, and FVF `0x1118` is XYZB2 | NORMAL | TEX1, 40 bytes (facts §6). An FVF the parser cannot read (no position, more than 4 UV sets, or bits that are not FVF bits) → `warn_once`, and the draw is skipped with reason "fvf". UV sets past the second count in the stride only; a stage that names one reads set 0, with a `warn_once`.
```

**E12 — §4.3 pre-transformed draws: XYZRHW and vertex programs share one mapping (amendment 3; ruling R7).** Replace:

```markdown
- **XYZRHW draws.** Converted on the CPU during the copy:
  - x and y in pixels → clip space through the current viewport (the screen-space offset is 0);
  - w = 1/rhw, with clip x, y, z multiplied by w so the GPU's divide restores them;
  - z is scaled into [0, 1].

  The z convention for pre-transformed vertices (in [0,1], or in depth-buffer units) is *(verify)*. The output uses the pre-transformed vertex mode.
```

with:

```markdown
- **Pre-transformed draws: XYZRHW and vertex programs (plan ruling R7).** The XDK draws XYZRHW vertices with a built-in pass-through vertex program (0x0019A3C8; facts §1), so both kinds of draw reach the NV2A as hardware window coordinates. The CPU maps those to clip space as xemu does, and the draw uses a full-surface viewport `{0, 0, W, H, 0, 1}`, where W × H is the back buffer, 640 × 480:
  - `ndc.x = 2·x_hw/W − 1`, `ndc.y = 1 − 2·y_hw/H`, `depth = z_hw / zscale`, and `clip = (ndc.x·w, ndc.y·w, depth·w, w)`. zscale is the depth buffer's: 16777215 for D24S8, 65535 for D16 (FUN_00192D90; facts §1).
  - x_hw and y_hw are first truncated to 1/16 pixel, as the NV2A's subpixel grid does (xemu `roundScreenCoords`; facts §2). A vertex at an integer D3D coordinate then lands exactly on a pixel centre: D3D12's pixel centres are at +0.5, like the NV2A's.
  - **XYZRHW,** converted during the copy: `x_hw = x + 0.53125` and `y_hw = y + 0.53125`, the screen-space offset (facts §2); `z_hw = z·zscale`, because z is already in [0, 1] and the viewport's MinZ and MaxZ do not apply to it (the clip range is 0..zscale; facts §1); `w = 1/rhw`, clamped to ±[2^-64, 2^64] as xemu clamps oPos.w. XYZRHW draws are never lit.
  - **Vertex programs:** `(x_hw, y_hw, z_hw) = oPos.xyz` and `w = oPos.w` (§4.5).

  The output uses the pre-transformed vertex mode.
```

**E13 — §4.3 vertex-program draws go through the same mapping (ruling R7).** Replace:

```markdown
- **Vertex-program draws (§4.5).** The interpreter runs once per vertex in the copied range and writes clip-space position, diffuse, specular and two UV sets into the arena. These draw with the pre-transformed mode.
```

with:

```markdown
- **Vertex-program draws (§4.5).** The interpreter runs once per vertex in the copied range. Its oPos goes through the pre-transformed mapping above, and the clip-space position, diffuse, specular and two UV sets go into the arena. These draw with the pre-transformed mode.
```

**E14 — §4.4 the fixed programs: no variants, the key as uniforms, D3D lighting (amendment 13).** Replace:

```markdown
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
```

with:

```markdown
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
```

**E15 — §4.5 decoder: header types (amendment 7).** Replace:

```markdown
- **Decoder.** `xshader::decode(microcode)` reads the 128-bit NV2A instruction words of a program (header type `0x2078`; survey §3). Each word yields:
```

with:

```markdown
- **Decoder.** `xshader::decode(microcode)` reads the 128-bit NV2A instruction words of a program. Its header holds the type in the low 16 bits and the instruction count in the high 16 (facts §3): all 154 of the game's programs are `0x2078` ("xvs"); `0x7378` ("xvss", a vertex state shader) and `0x7778` ("xvsw", a read/write shader) never occur. Each word yields:
```

**E16 — §4.5 decoder: the layout is xemu's, checked on all 154 programs (amendment 7).** Replace:

```markdown
  The field layout is documented in the source with its reference, and checked against our 154 shaders during planning. A program is decoded once, at `CreateVertexShader`, and kept in the shader record.
```

with:

```markdown
  The field layout is xemu's (`vsh-prog.c` `field_mapping[]`), recorded in facts §3 and documented in the source. It was checked against all 154 of the game's programs: every field decodes to a legal value, and the END bit is set exactly on each last instruction. A program is decoded once, at `CreateVertexShader`, and kept in the shader record.
```

**E17 — §4.5 interpreter: the NV2A rules (amendment 5).** Replace:

```markdown
- **Interpreter.** `xshader::run(program, constants, inputs, outputs)` runs one vertex in float32 under NV2A semantics:
  - **Dual issue:** both ops read the registers as they were before the instruction, then both write.
  - **MAC ops:** `mov`, `mul`, `add`, `mad`, `dp3`, `dp4`, `min`, `max`, `sge`, `slt`, `arl`. `arl` floors into `a0.x`.
  - **ILU ops:** `rcc`, `rsq`. `rsq` uses |x|; `rcc` clamps its result to the NV2A range.
  - **Relative constants:** `c[a0.x + n]` outside −96…95 reads 0.
  - **Output registers:** oPos, oD0, oD1, oT0–oT3 and oFog. oD0 and oD1 are clamped to [0, 1] on output; oFog is ignored.
  - **Other opcodes:** an opcode outside the 13 used (`lit`, `exp`, `log`, `dst`, `dph`, `rcp`, `expp`, `logp`) → `warn_once`. The draw is skipped with reason "vsh".

  The exact rules for `rcc` clamping, `rsq` of 0, and the order of writes within one instruction are *(verify)*. Each one cited in the source is backed by a unit test.
```

with:

```markdown
- **Interpreter.** `xshader::run(program, constants, inputs, outputs)` runs one vertex in float32 under NV2A semantics (facts §4):
  - **Start state:** r0–r11 are (0, 0, 0, 0), `a0` is 0, and every output is (0, 0, 0, 1). **r12 is oPos**: reading r12 reads the current oPos.
  - **Dual issue:** both ops read the registers as they were before the instruction, then both write. A paired ILU op writes r1 only, with its own mask; a paired MAC write to r1 is dropped; the output register gets the result of the op the output mux names.
  - **MAC ops:** `mov`, `mul`, `add` (A + C), `mad`, `dp3`, `dp4`, `min`, `max`, `slt`, `sge`, `arl`. `arl` floors the x of its swizzled source into `a0.x`. 0 × anything (including inf and NaN) is +0 in `mul`, `mad`, `dp3` and `dp4`.
  - **ILU ops:** `mov`, `rcc`, `rsq`, all reading source C; `rcc` and `rsq` use C's x-swizzled component and replicate the result. `rcc` is 1/x clamped to [2^-64, 2^64] with the sign kept, so rcc(+0) = +2^64 and rcc(−0) = −2^64. `rsq` is 1/sqrt(|x|), with rsq(0) = +inf and rsq(±inf) = 0.
  - **Relative constants:** `c[a0.x + n]` outside −96…95 reads (0, 0, 0, 0), as NV_vertex_program defines for relative reads (xemu leaves it undefined).
  - **Output registers:** oPos, oD0, oD1, oT0–oT3 and oFog. oD0 and oD1 are clamped to [0, 1] on output, NaN becoming 1; oFog is ignored.
  - **Other opcodes:** an op outside those used (MAC `dph`, `dst`; ILU `rcp`, `exp`, `log`, `lit`) → `warn_once`. The draw is skipped with reason "vsh".

  Each rule is cited in the source and backed by a unit test.
```

**E18 — §4.5 inputs: PBYTE4 is normalised, FLOAT1–3 padding (amendment 6).** Replace:

```markdown
- **Inputs.** The shader's declaration maps stream bytes to v0–v15: FLOAT1–3 as floats, and PBYTE4 as four bytes 0–255. Other declaration types → `warn_once`, and the draw is skipped with reason "decl".
```

with:

```markdown
- **Inputs.** The shader's declaration maps stream bytes to v0–v15: FLOAT1–3 as floats, padded to (x, 0, 0, 1), (x, y, 0, 1) and (x, y, z, 1); PBYTE4 as four bytes / 255 (0.0–1.0), in memory order. The skinned shaders scale the bone byte by c0.x = 1024 before `arl`, which reaches c11 + 4·b; read as 0–255 it would land far out of range (facts §4). Other declaration types → `warn_once`, and the draw is skipped with reason "decl".
```

**E19 — §4.5 constants and the way back to clip space (amendment 4; ruling R7).** Replace:

```markdown
- **Constants.** The device's constant file `c[-96..95]`, plus two values xd3d8 writes from the viewport the way D3D does:
  - `c[-38]`, the viewport scale;
  - `c[-37]`, the viewport offset.

  The formulas come from D3D_UpdateProjectionViewportTransform 0x0018E9C0 and its callers *(verify)*.
- **Back to clip space.** Through the fix-up, oPos holds screen-space x, y and z with 1/w folded in, plus w. xd3d8 inverts this using the same viewport mapping as XYZRHW, so both feed the pre-transformed GPU mode.
```

with:

```markdown
- **Constants.** The device's constant file `c[-96..95]`, plus the two NV2A viewport registers, which the XDK writes for programs in `FUN_0018F3B0` (VIEWPORT_SCALE is constant slot 58 = `c[-38]`, VIEWPORT_OFFSET slot 59 = `c[-37]`; facts §2). xd3d8 writes them from the device viewport {X, Y, W, H, MinZ, MaxZ} before interpreting:
  - `c[-38] = (W/2, −H/2, (MaxZ − MinZ)·zscale, 0)`;
  - `c[-37] = (X + W/2 + 0.53125, Y + H/2 + 0.53125, MinZ·zscale, 0)`.

  For the 640×480 viewport with D24S8 they are (320, −240, 16777215, 0) and (320.53125, 240.53125, 0, 0). The multisample scale is 1 and its −0.5 never applies, because MULTISAMPLEMODE is never set (facts §2). D3D_UpdateProjectionViewportTransform 0x0018E9C0 builds the fixed-function composite matrix, not these constants.
- **Back to clip space.** Every shader ends with the XDK fix-up `mul oPos.xyz, r12, c[-38]` + `rcc r1.x, r12.w`, then `mad oPos.xyz, r12, r1.x, c[-37]` (facts §2). So oPos.xyz = clip.xyz · scale · rcc(w) + offset, which are NV2A hardware window coordinates, and oPos.w is the clip-space w, which the tail leaves alone. xd3d8 maps them to clip space with the pre-transformed rule of §4.3, which XYZRHW draws share.
```

**E20 — §4.6 a dropped frame's texture commands move into the next frame (ruling R4).** Replace:

```markdown
  - A frame dropped from the full FrameQueue (M3a's drop-oldest rule) still has its creates, updates and destroys applied: the backend replays a dropped frame's resource commands without drawing.
```

with:

```markdown
  - A frame dropped from the full FrameQueue (M3a's drop-oldest rule) still has its creates, updates and destroys applied: they move, with the arena bytes the updates use, to the front of the next queued frame (`FrameList::absorb_resources`; plan ruling R4), and the backend applies them with that frame.
```

**E21 — §4.7 the probe reads the offscreen back buffer (ruling R2).** Replace:

```markdown
- **`--probe-frames <n>[,<n>...]`.** At each listed frame number, the `sdlgpu` backend downloads the presented swapchain image after the draw (`SDL_DownloadFromGPUTexture` into a transfer buffer). It logs:

  `probe frame <n>: <p>% differs from clear <rrggbb>, <k> colours`

  The clear colour is the frame's last colour clear.
```

with:

```markdown
- **`--probe-frames <n>[,<n>...]`.** At each listed frame number (the game's Swap count, as in the survey), the `sdlgpu` backend downloads the frame's 640×480 back buffer after its draws (plan ruling R2; `SDL_DownloadFromGPUTexture` into a transfer buffer). A listed frame that the FrameQueue dropped is probed at the next frame executed after it, so no listed frame goes unprobed. It logs:

  `probe frame <n>: <p>% differs from clear <rrggbb>, <k> colours`

  The clear colour is the frame's last colour clear (opaque black when it has none). `<p>` compares RGB only, and `<k>` counts distinct RGB colours.
```

**E22 — §5.1 xshader tests name the settled rules (amendment 5).** Replace:

```markdown
- **`xshader`:**
  - decoder field tests on hand-encoded words;
  - one test per opcode;
  - dual-issue read-before-write;
  - `arl` floor;
  - `a0`-relative out-of-range reads giving 0;
  - output clamps;
  - vs144 end to end against hand-computed output.
```

with:

```markdown
- **`xshader`:**
  - decoder field tests on hand-encoded words;
  - one test per opcode, including the `rcc` and `rsq` edge values;
  - dual-issue read-before-write, the paired ILU writing r1, and r12 reading oPos;
  - `arl` floor;
  - `a0`-relative out-of-range reads giving 0;
  - output clamps;
  - vs144 end to end against hand-computed output (hand-encoded: no game microcode in the repository).
```

**E23 — §6 risk M3b-R2 retired (amendment 12).** Replace:

```markdown
| M3b-R2 | The game writes texture memory without a Lock after frame 2827, which the survey did not see. | The first task re-runs the census to frame 2900+ with counters only. A content hash of each bound texture, sampled every few hundred frames in a debug-only check, logs `warn_once` if content changes without a Lock. The umbrella's write-watch is the later fix. |
```

with:

```markdown
| M3b-R2 | The game writes texture memory without a Lock after frame 2827, which the survey did not see. | **Retired to frame 12300** (facts §8): a census hashing every bound texture every 300 frames found no change without a Lock (0 of 155 textures). The debug-only check is dropped. The umbrella's write-watch remains the fix if a later scene needs one. |
```

**E24 — §6 risk M3b-R3 retired (amendment 12).** Replace:

```markdown
| M3b-R3 | Unobserved features appear later in the title demo: render-to-texture (a LIN_R5G6B5 texture and a LIN_D24S8 surface are prepared at frame 0), other shaders, other formats. | The same longer census. Anything new is either added to this spec before the plan, or logged and skipped under M3b-D9. |
```

with:

```markdown
| M3b-R3 | Unobserved features appear later in the title demo: render-to-texture (a LIN_R5G6B5 texture and a LIN_D24S8 surface are prepared at frame 0), other shaders, other formats. | **Retired to frame 12300** (facts §8): no render-to-texture, CopyRects, new formats or new primitive types. New since the survey: vs45, vs91 and FVF `0x112` triangle strips, all covered by this design. Anything later is logged and skipped under M3b-D9. |
```

**E25 — §6 risk M3b-R4 settled.** Replace:

```markdown
| M3b-R4 | The facts marked *(verify)* differ from the design's assumptions: XYZRHW z units, the `c[-38]`/`c[-37]` formula, NV2A `rcc`/`rsq` rules, the default-state loop, FVF bit `0x1000`. | The plan's first task settles each in Ghidra and amends this spec in the same commit (AGENTS rule 4). |
```

with:

```markdown
| M3b-R4 | The facts the design left open differ from its assumptions: XYZRHW z units, the `c[-38]`/`c[-37]` formula, NV2A `rcc`/`rsq` rules, the default-state loop, FVF bit `0x1000`. | **Settled** by the plan's first task (facts §1–§6), and this text amended in the same commit (AGENTS rule 4). Two assumptions were wrong: PBYTE4 is normalised, and the screen-space offset is 0.53125, not 0. |
```

**E26 — §7 execution order: step 1 is done.** Replace:

```markdown
1. **Ghidra facts and census:**
   - the *(verify)* items (M3b-R4);
   - the census re-run past frame 2900 with counters only (M3b-R2, R3);
   - the decoder field layout checked against all 154 shaders.
```

with:

```markdown
1. **Ghidra facts and census** (done while planning: the facts note):
   - the open facts (M3b-R4);
   - the census re-run to frame 12300 with counters only (M3b-R2, R3);
   - the decoder field layout checked against all 154 shaders.
```

**E27 — §4.3 counters: logged by `Swap`, per interval (plan Task 7).** Replace:

```markdown
**Counters (M3b-D9).** The device counts executed draws and skipped draws by reason. Every 600 frames the render loop's pacing line is joined by `d3d: draws <executed> executed, <skipped> skipped (<reason>: <n>, ...)`.
```

with:

```markdown
**Counters (M3b-D9).** The device counts executed draws and skipped draws by reason. At every 600th presented frame (600, 1200, ...), `xd3d8`'s `Swap` logs `d3d: draws <executed> executed, <skipped> skipped (<reason>: <n>, ...)`, listing only the nonzero reasons, or `(none)`, and then starts counting afresh: each line covers the 600 frames before it.
```

**E28 — §4.6 and risk M3b-R7: the arena is not pooled yet.** Replace:

```markdown
- **Arena size.** Bounded by what a frame records, about 4 MB at the title. It is reused across frames through a free list.
```

with:

```markdown
- **Arena size.** Bounded by what a frame records, about 4 MB at the title. Each FrameList owns its arena, which moves through the FrameQueue with it; the backend uploads it into one GPU buffer that it keeps and grows (plan Task 3). Reusing arena memory across frames through a free list is left for when a profile shows the allocation matters (risk M3b-R7).
```

and replace:

```markdown
| M3b-R7 | Per-frame copying of vertices and indices costs more than expected. | The arena is reused; copies are bounded by the draw's range. If needed, static GPU buffers keyed on Lock come later, as an `rhi` optimisation behind the same commands. |
```

with:

```markdown
| M3b-R7 | Per-frame copying of vertices and indices costs more than expected. | Copies are bounded by the draw's range, and the backend's upload buffer is kept across frames. If needed, arena memory is pooled across frames, and static GPU buffers keyed on Lock come later, as `rhi` optimisations behind the same commands. |
```

**E29 — §5.2 the run reaches the first `d3d: draws` line at the title.** Replace:

```markdown
- **Size:** `--run-for` is sized to reach frame 2900 with a margin.
```

with:

```markdown
- **Size:** `--run-for` is sized to reach presented frame 3000 with a margin: frame 3000's `d3d: draws` line (the 5th) is the first that covers title frames (the title starts at frame 2462). The plan uses `--run-for 60`.
```


- [ ] **Step 3: Fix the header-type comment in `libs/xd3d8/src/shaders.cpp` (amendment 7)**

Replace:

```cpp
//  * The program: its first dword is a header, type in the low 16 bits (0x2078 = a normal XVS program, 0x7378 = a
//    "screen-space" one) and instruction count in the high 16 bits. The original copies count * 4 dwords starting
```

with:

```cpp
//  * The program: its first dword is a header, type in the low 16 bits (0x2078 = "xvs", a normal program; 0x7378 =
//    "xvss", a vertex state shader; 0x7778 = "xvsw", a read/write shader: xemu vsh_regs.h, M3b facts §3) and
//    instruction count in the high 16 bits. The original copies count * 4 dwords starting
```

- [ ] **Step 4: Re-read every amended passage against the facts note**

Open the spec and the facts note side by side and tick each line. Each value in the left column must appear in the spec
exactly as the facts note gives it.

| Amendment / ruling | Spec passage (edit) | Check against |
|---|---|---|
| 1 default state | §3 State defaults (E5), §4.3 Default state (E7) | facts §5: loop 57..145, skips 116 and 135, ZENABLE rule, byte table then TCI = stage then stage 0 MODULATE/SELECTARG1, LIGHTING 1, COLORWRITEENABLE 0x01010101, 0.53125, complex states through setters (0x0019A1B0 = 0x00199FDC + 4·117) |
| 2 FVF 0x1000 | §4.3 Fixed-function draws (E11) | facts §6: 0x001/0x020/0x1000 ignored, XYZB1–B4, 0x1118 = 40 bytes |
| 3 XYZRHW z | §4.3 Pre-transformed draws (E12) | facts §1: z in [0, 1], MinZ/MaxZ do not apply, w = 1/rhw clamped; facts §2: +0.53125, 1/16 snap |
| 4 c[-38]/c[-37] | §4.5 Constants, Back to clip space (E19) | facts §2: both formulas, the 640×480 values (320, −240, 16777215, 0) and (320.53125, 240.53125, 0, 0), r12 = oPos, oPos.w = clip w |
| 5 interpreter | §3 Title programmable (E4), §4.5 Interpreter (E17), §5.1 (E22) | facts §4 table: start state, dual issue, paired ILU → r1, 0×anything, rcc and rsq edges, relative out of range, output clamps; ILU set `mov, rcc, rsq` |
| 6 PBYTE4 | §4.5 Inputs (E18), §3 (E4: c0) | facts §4: bytes / 255, c0 = (1024, 1, 0, 0.5), FLOAT1–3 padding |
| 7 decoder | §4.5 Decoder (E15, E16), shaders.cpp (Step 3) | facts §3: header types 0x2078/0x7378/0x7778, xemu layout, 154 programs |
| 8 shader ids | §3 Title programmable (E4) | facts §8 item 5: 19 shaders, vs45, vs91, 1-based ids |
| 9 stencil ops | §3 Title fixed function (E3), §4.3 Pipeline state (E8) | facts §7 STENCILOP row: KEEP 0x1E00, ZERO 0, REPLACE 0x1E01, INCRSAT 0x1E02, DECRSAT 0x1E03, INVERT 0x150A, INCR 0x8507, DECR 0x8508 |
| 10 pixel key | §4.3 Pixel key (E9) | facts §7 D3DTOP/D3DTA tables (SELECTARG1 2, SELECTARG2 3, MODULATE 4, BLENDTEXTUREALPHA 14; DIFFUSE 0, CURRENT 1, TEXTURE 2); facts §8 stage chains |
| 11 pipeline state | §4.3 Pipeline state (E8) | facts §5 cull and front face |
| 12 R2/R3 retired | §6 (E23, E24, E25), §7 (E26) | facts §8 items 1–8 |
| 13 lighting | §3 (E3), §4.3 (E12: XYZRHW never lit), §4.4 (E14) | facts §8 "Default LIGHTING = 1 matters" |
| R1, R6 | §2 M3b-D4 (E2), §4.2 (E6) | plan rulings R1, R6 (table at the top of this plan) |
| R2, R3 | §4.2 (E6), §4.7 (E21) | plan rulings R2, R3 |
| R4 | §4.6 (E20) | plan ruling R4 |
| R7 | §4.3 (E10, E12, E13), §4.5 (E19) | plan ruling R7, facts §1–§2 |
| plan: counters, arena, run length | §4.3 (E27), §4.6 and §6 R7 (E28), §5.2 (E29) | Task 7 (per-interval `d3d: draws` from `Swap`), Task 2/3 (arena per FrameList), Task 12 (`--run-for 60`) |

Then confirm nothing marked for verification is left, and spot-check values:

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
S=docs/superpowers/specs/2026-10-03-m3b-first-pixels-design.md
grep -c "(verify)" $S                  # expected: 0
grep -c "0.53125" $S                   # expected: 7 (§3, §4.3 three times, §4.5 twice, §6 R4)
grep -c "16777215" $S                  # expected: 2 (the zscale bullet in §4.3, the 640x480 values in §4.5)
grep -c "BLENDTEXTUREALPHA 14" $S      # expected: 1
grep -c "INCRSAT 0x1E02" $S            # expected: 1
grep -c "rcc(+0) = +2^64" $S           # expected: 1
```

If a count differs, find the passage that was not replaced.

- [ ] **Step 5: Build**

The only code change is a comment; build once to keep the rule that every commit builds warning-free:

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```

Expected: the build finishes with no warnings.

- [ ] **Step 6: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add docs/superpowers/notes/2026-10-04-m3b-facts.md docs/superpowers/specs/2026-10-03-m3b-first-pixels-design.md libs/xd3d8/src/shaders.cpp
git -c user.email="jaylon@kobo.io" commit -m "M3b facts recorded; spec amended to match them and the plan's rulings" -m "The facts note settles the spec's open items in Ghidra and at run time: the default-state loop, FVF bit 0x1000, the XYZRHW z convention and the 0.53125 screen-space offset, c[-38]/c[-37], the NV2A interpreter rules, PBYTE4 normalisation, the decoder layout, the Xbox enum values, and a census to frame 12300 that retires risks R2 and R3. The spec takes its 13 amendments and the plan's rulings R1-R4, R6 and R7 (self-describing draws, the offscreen back buffer, uploads first, dropped frames' texture commands, uniforms by value, the pre-transformed mapping), and states what the plan builds for the draw counters, the arena and the integration run's length. The shaders.cpp comment now names header 0x7378 correctly." -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

---

### Task 2: `rhi` command set, validation, null backend and the fixed programs

Spec §4.2 (as amended by Task 1: plan ruling R1's self-describing draws), §4.4 (the program family) and §4.7 (the probe
statistics), M3b-D3 (DXBC built by `fxc`) and M3b-D4; plan rulings R1, R4 and R6. The task adds the M3b commands to
`FrameList` (arena, texture commands, clears, draws, `absorb_resources`), the new `validate()` rules, the texture checks
both backends run, the null backend's statistics, `operator==` for the cache keys, `probe_image`,
`format_probe_line` and `last_color_clear`, and the fixed GPU programs: HLSL compiled by `fxc` at build time and
embedded through a generated header. The programs are compiled and their blobs checked, but nothing executes them
until Task 3. The value types go into a new header `rhi/draw_types.h`, which `rhi.h` includes, to keep `rhi.h`
readable.

Design decisions this task makes:
- **No compile-time variants.** One vertex program and one pixel program. The `ProgramKey` reaches them as two small
  integer uniform blocks (`VertexKey`, `PixelKey`; uniform slot 1 of each program), built by
  `rhi::detail::vertex_key_uniforms` / `pixel_key_uniforms`; the programs branch on them. Slot 0 holds
  `VertexUniforms` / `PixelUniforms`. So the pipeline cache key does not need the `ProgramKey` (Task 3).
- **Missing vertex attributes** come from a one-element "defaults" vertex buffer at slot 1 with per-instance rate
  (Task 3), so the vertex program always declares all six inputs (`TEXCOORD0..5`, SDL's D3D12 convention).
- **D3DCOLOR:** an attribute of type `UByte4Norm` is a D3DCOLOR (bytes B, G, R, A); the vertex key carries
  `diffuse_bgra`/`specular_bgra`, derived from the layout, and the vertex program reorders.
- **`VertexUniforms`** gains `material_emissive[4]` and `ambient[4]` (spec §4.4 lighting; facts §8), appended after
  `material_diffuse`; `light_ambient` is light 0's Ambient × the material's Ambient (D3D's per-light term), and
  `world_view` is the matrix normals are multiplied by. Size 352 bytes = 22 float4 registers, `static_assert`ed.

**Files:**
- Create: `libs/rhi/include/rhi/draw_types.h`, `libs/rhi/src/draw_types.cpp`, `libs/rhi/src/texture_table.h`,
  `libs/rhi/src/texture_table.cpp`, `libs/rhi/src/probe.cpp`, `libs/rhi/src/sdlgpu/program_uniforms.h`,
  `libs/rhi/src/sdlgpu/program_uniforms.cpp`, `libs/rhi/src/sdlgpu/fixed_programs.h`,
  `libs/rhi/src/sdlgpu/fixed_programs.cpp`, `libs/rhi/src/sdlgpu/shaders/fixed_common.hlsli`,
  `libs/rhi/src/sdlgpu/shaders/fixed.vs.hlsl`, `libs/rhi/src/sdlgpu/shaders/fixed.ps.hlsl`,
  `libs/rhi/cmake/embed_shaders.cmake`
- Create (tests): `tests/rhi/rhi_test_helpers.h`, `tests/rhi/test_frame_commands.cpp`,
  `tests/rhi/test_validate_draws.cpp`, `tests/rhi/test_null_backend_textures.cpp`, `tests/rhi/test_probe.cpp`,
  `tests/rhi/test_draw_types.cpp`, `tests/rhi/test_fixed_programs.cpp`
- Modify: `libs/rhi/include/rhi/rhi.h`, `libs/rhi/src/frame_list.cpp`, `libs/rhi/src/validate.cpp`,
  `libs/rhi/src/null_backend.cpp`, `libs/rhi/src/frame_queue.cpp`, `libs/rhi/CMakeLists.txt`,
  `tests/rhi/test_frame_queue.cpp`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: M3a's `rhi` (`ClearOp`, `Target`, `FrameList`, `validate`, `Backend`, `NullBackend`, `FrameQueue`); the
  amended spec §4.2/§4.4 (Task 1).
- Produces (later tasks rely on these exact names):
  ```cpp
  namespace rhi {
  // draw_types.h (included by rhi.h; Step 3 has the definitions): TextureId, ArenaRange, TextureFormat, TextureDesc,
  // Prim, CompareFunc, BlendFactor, BlendOp, StencilOp, CullMode, FrontFace, StencilState, PipelineState, Filter,
  // AddressMode, Sampler, TextureBinding, AttribSlot, AttribType, VertexAttribute (members default to Position,
  // Float3, 0), VertexLayout, VertexMode, TexSource, StageOp, StageArg, StageKey, ProgramKey, Viewport, DrawCall, and:
  uint32_t texture_level_size(const TextureDesc& desc, uint32_t mip);
  bool program_stage_active(const ProgramKey& key, int stage);
  bool program_reads_texture(const ProgramKey& key, int stage);
  bool operator==(...)   // StencilState, PipelineState, Sampler, VertexAttribute, VertexLayout, StageKey, ProgramKey
  struct VertexUniforms { float world_view_proj[16]; float world_view[16]; float tex_matrix[2][16];
                          float light_direction[4]; float light_diffuse[4]; float light_ambient[4];
                          float material_diffuse[4]; float material_emissive[4]; float ambient[4]; };   // 352 bytes
  struct PixelUniforms { float alpha_ref = 0.0f; float pad[3] = {0, 0, 0}; };                         // 16 bytes
  // rhi.h
  enum class Command : uint8_t { BeginFrame, BeginPass, EndPass, Present,
                                 CreateTexture, UpdateTexture, DestroyTexture, Clear, Draw };
  struct TextureCreate { TextureId id = 0; TextureDesc desc; };
  struct TextureUpdate { TextureId id = 0; uint32_t mip = 0; ArenaRange data; };
  class FrameList {   // + M3a members
      ArenaRange append(const void* bytes, size_t size);
      void create_texture(TextureId id, const TextureDesc& desc);
      void update_texture(TextureId id, uint32_t mip, ArenaRange data);
      void destroy_texture(TextureId id);
      void clear(const ClearOp& op);
      void draw(const DrawCall& call);
      void absorb_resources(FrameList&& dropped);
      const std::vector<uint8_t>& arena() const;
      const std::vector<TextureCreate>& texture_creates() const;
      const std::vector<TextureUpdate>& texture_updates() const;
      const std::vector<TextureId>& texture_destroys() const;
      const std::vector<ClearOp>& clears() const;
      const std::vector<DrawCall>& draws() const;
  };
  namespace detail { struct TextureTable { std::unordered_map<TextureId, TextureDesc> alive;
                                           std::unordered_set<TextureId> destroyed; }; }
  struct NullBackendStats { /* M3a fields */ uint64_t draws, clears, textures_alive, texture_uploads;
                            std::vector<DrawCall> last_draws; };
  struct ProbeResult { double differs_percent; uint32_t colours; };
  ProbeResult probe_image(const uint8_t* rgba, uint32_t width, uint32_t height, const float clear_rgba[4]);
  std::string format_probe_line(uint64_t frame, const ProbeResult& r, const float clear_rgba[4]);
  void last_color_clear(const FrameList& frame, float rgba[4]);
  }
  // libs/rhi/src (private; the backends and the tests use them)
  namespace rhi::detail {
  std::string apply_texture_commands(const FrameList& frame, TextureTable& table);   // texture_table.h
  struct VertexKeyUniforms; struct PixelKeyUniforms;                                  // sdlgpu/program_uniforms.h
  VertexKeyUniforms vertex_key_uniforms(const ProgramKey& key, const VertexLayout& layout);
  PixelKeyUniforms pixel_key_uniforms(const ProgramKey& key);
  struct ShaderBlob { const uint8_t* data; size_t size; };                             // sdlgpu/fixed_programs.h
  ShaderBlob fixed_vertex_program();
  ShaderBlob fixed_pixel_program();
  constexpr uint32_t kFixedVertexUniformBuffers = 2, kFixedPixelUniformBuffers = 2, kFixedPixelSamplers = 2;
  }
  // Generated: ${CMAKE_CURRENT_BINARY_DIR}/generated/fixed_shaders.h (libs/rhi), namespace rhi::generated:
  //   inline constexpr unsigned char kFixedVertexShader[], kFixedPixelShader[]
  ```

- [ ] **Step 1: Write the failing tests**

A shared helper for the rhi tests: pre-transformed vertices and a draw whose pixels are the vertex colour.

Create `tests/rhi/rhi_test_helpers.h`:

```cpp
#pragma once
// Builders shared by the rhi tests: vertices in the pre-transformed shape (a float4 clip-space position, then a float4
// colour) and a draw whose pixels are the vertex colour.
#include <rhi/rhi.h>

#include <cstdint>
#include <vector>

namespace rhi_test {

struct ColorVertex {
    float position[4];
    float diffuse[4];
};
static_assert(sizeof(ColorVertex) == 32);

inline rhi::VertexLayout color_vertex_layout() {
    rhi::VertexLayout layout;
    layout.stride = sizeof(ColorVertex);
    layout.count = 2;
    layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
    layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::Float4, 16};
    return layout;
}

// A pre-transformed, untextured, non-indexed triangle-list draw of `vertices`: stage 0 selects DIFFUSE for colour and
// alpha. The vertices go into `frame`'s arena.
inline rhi::DrawCall color_draw(rhi::FrameList& frame, const std::vector<ColorVertex>& vertices) {
    rhi::DrawCall d;
    d.program.vertex = rhi::VertexMode::PreTransformed;
    d.program.stages[0].color_op = rhi::StageOp::SelectArg1;
    d.program.stages[0].color_arg1 = rhi::StageArg::Diffuse;
    d.program.stages[0].alpha_op = rhi::StageOp::SelectArg1;
    d.program.stages[0].alpha_arg1 = rhi::StageArg::Diffuse;
    d.layout = color_vertex_layout();
    d.vertices = frame.append(vertices.data(), vertices.size() * sizeof(ColorVertex));
    d.prim = rhi::Prim::TriangleList;
    d.count = uint32_t(vertices.size());
    return d;
}

// One triangle that covers the whole target: clip-space (-1,-1), (-1,3) and (3,-1) enclose the [-1,1] square.
inline std::vector<ColorVertex> full_screen_triangle(float r, float g, float b, float a) {
    return {{{-1, -1, 0.5f, 1}, {r, g, b, a}}, {{-1, 3, 0.5f, 1}, {r, g, b, a}}, {{3, -1, 0.5f, 1}, {r, g, b, a}}};
}

}  // namespace rhi_test
```

Create `tests/rhi/test_frame_commands.cpp`:

```cpp
// rhi::FrameList's M3b commands: the arena, texture commands, clears, draws and absorb_resources (spec M3b §4.2,
// plan rulings R1 and R4).
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include <cstring>

#include "rhi_test_helpers.h"

TEST_CASE("FrameList::append copies bytes into the arena at 4-byte boundaries") {
    rhi::FrameList f;
    const uint8_t three[3] = {1, 2, 3};
    const uint16_t index = 0xBEEF;
    const rhi::ArenaRange a = f.append(three, 3);
    const rhi::ArenaRange b = f.append(&index, 2);
    CHECK(a.offset == 0);
    CHECK(a.size == 3);
    CHECK(b.offset == 4);   // 3 rounded up to the next multiple of 4
    CHECK(b.size == 2);
    REQUIRE(f.arena().size() == 6);
    CHECK(f.arena()[2] == 3);
    uint16_t read_back = 0;
    std::memcpy(&read_back, f.arena().data() + 4, 2);
    CHECK(read_back == 0xBEEF);
    const rhi::ArenaRange none = f.append(three, 0);
    CHECK(none.offset == 0);
    CHECK(none.size == 0);
    CHECK(f.arena().size() == 6);   // nothing recorded
}

TEST_CASE("FrameList records texture commands, clears and draws with their records in order") {
    rhi::FrameList f;
    f.begin_frame(3);
    const uint8_t texels[16] = {};
    f.create_texture(5, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 2, 2, 1});
    f.update_texture(5, 0, f.append(texels, sizeof texels));
    f.begin_pass(rhi::Target::Backbuffer, {});
    rhi::ClearOp depth_only;
    depth_only.depth = true;
    depth_only.z = 0.5f;
    f.clear(depth_only);
    const rhi::DrawCall d = rhi_test::color_draw(f, rhi_test::full_screen_triangle(1, 0, 0, 1));
    f.draw(d);
    f.end_pass();
    f.destroy_texture(5);
    f.present();

    using C = rhi::Command;
    CHECK(f.commands() == std::vector<C>{C::BeginFrame, C::CreateTexture, C::UpdateTexture, C::BeginPass, C::Clear,
                                         C::Draw, C::EndPass, C::DestroyTexture, C::Present});
    REQUIRE(f.texture_creates().size() == 1);
    CHECK(f.texture_creates()[0].id == 5);
    CHECK(f.texture_creates()[0].desc.width == 2);
    REQUIRE(f.texture_updates().size() == 1);
    CHECK(f.texture_updates()[0].data.size == 16);
    CHECK(f.texture_destroys() == std::vector<rhi::TextureId>{5});
    REQUIRE(f.clears().size() == 1);
    CHECK(f.clears()[0].z == 0.5f);
    REQUIRE(f.draws().size() == 1);
    CHECK(f.draws()[0].count == 3);
    CHECK(f.draws()[0].vertices.offset == 16);   // after the 16 texel bytes
    CHECK(rhi::validate(f).empty());
}

TEST_CASE("absorb_resources moves a dropped frame's texture commands and their bytes to the front (ruling R4)") {
    rhi::FrameList dropped;
    dropped.begin_frame(1);
    const uint8_t texels[16] = {9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 1, 2, 3, 4, 5, 6};
    dropped.create_texture(7, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 2, 2, 1});
    dropped.update_texture(7, 0, dropped.append(texels, sizeof texels));
    dropped.begin_pass(rhi::Target::Backbuffer, {});
    dropped.draw(rhi_test::color_draw(dropped, rhi_test::full_screen_triangle(1, 1, 1, 1)));
    dropped.end_pass();
    dropped.destroy_texture(3);
    dropped.present();

    rhi::FrameList next;
    next.begin_frame(2);
    const uint8_t eight[8] = {};
    next.update_texture(9, 0, next.append(eight, sizeof eight));
    next.begin_pass(rhi::Target::Backbuffer, {});
    next.end_pass();
    next.present();

    next.absorb_resources(std::move(dropped));
    using C = rhi::Command;
    CHECK(next.commands() == std::vector<C>{C::BeginFrame, C::CreateTexture, C::UpdateTexture, C::DestroyTexture,
                                            C::UpdateTexture, C::BeginPass, C::EndPass, C::Present});
    CHECK(next.frame_number() == 2);
    REQUIRE(next.texture_creates().size() == 1);
    CHECK(next.texture_creates()[0].id == 7);
    REQUIRE(next.texture_updates().size() == 2);
    CHECK(next.texture_updates()[0].id == 7);         // the moved update comes first ...
    CHECK(next.texture_updates()[0].data.offset == 8);   // ... and its bytes follow next's own 8
    CHECK(next.texture_updates()[0].data.size == 16);
    CHECK(next.texture_updates()[1].id == 9);
    CHECK(std::memcmp(next.arena().data() + 8, texels, sizeof texels) == 0);
    CHECK(next.texture_destroys() == std::vector<rhi::TextureId>{3});
    CHECK(next.draws().empty());   // the dropped frame's draw is not moved
    CHECK(rhi::validate(next).empty());
}

TEST_CASE("absorb_resources of a frame without texture commands changes nothing") {
    rhi::FrameList dropped;
    dropped.begin_frame(1);
    dropped.present();
    rhi::FrameList next;
    next.begin_frame(2);
    next.present();
    next.absorb_resources(std::move(dropped));
    CHECK(next.commands() == std::vector<rhi::Command>{rhi::Command::BeginFrame, rhi::Command::Present});
    CHECK(next.arena().empty());
}
```

Arithmetic in the absorb test: `next` holds 8 bytes at 0..8, so the moved 16-byte level is appended at offset 8 (already
4-aligned); the dropped frame's draw vertices (96 bytes) are not copied.

Create `tests/rhi/test_validate_draws.cpp`:

```cpp
// validate() for the M3b commands (spec M3b §4.2): texture commands, clears and draws.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include "rhi_test_helpers.h"

namespace {

// BeginFrame and BeginPass; the caller records, then finish() closes the pass and presents.
rhi::FrameList open_frame() {
    rhi::FrameList f;
    f.begin_frame(1);
    f.begin_pass(rhi::Target::Backbuffer, {});
    return f;
}

void finish(rhi::FrameList& f) {
    f.end_pass();
    f.present();
}

// validate()'s message for a frame holding one draw that `edit` changes from a valid full-screen triangle.
template <typename Edit>
std::string draw_error(Edit edit) {
    rhi::FrameList f = open_frame();
    rhi::DrawCall d = rhi_test::color_draw(f, rhi_test::full_screen_triangle(1, 0, 0, 1));
    edit(f, d);
    f.draw(d);
    finish(f);
    return rhi::validate(f);
}

}  // namespace

TEST_CASE("validate accepts a draw and a clear inside a pass") {
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall&) {}) == "");
    rhi::FrameList f = open_frame();
    f.clear(rhi::ClearOp{});
    finish(f);
    CHECK(rhi::validate(f) == "");
}

TEST_CASE("validate refuses clears and draws outside a pass") {
    rhi::FrameList clear_outside;
    clear_outside.begin_frame(1);
    clear_outside.clear(rhi::ClearOp{});
    clear_outside.present();
    CHECK(rhi::validate(clear_outside) == "Clear outside a pass");

    rhi::FrameList draw_outside;
    draw_outside.begin_frame(1);
    draw_outside.draw(rhi_test::color_draw(draw_outside, rhi_test::full_screen_triangle(1, 0, 0, 1)));
    draw_outside.present();
    CHECK(rhi::validate(draw_outside) == "Draw outside a pass");
}

TEST_CASE("validate checks texture commands within the frame") {
    const uint8_t texels[16] = {};
    SUBCASE("id 0") {
        rhi::FrameList f = open_frame();
        f.create_texture(0, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 2, 2, 1});
        finish(f);
        CHECK(rhi::validate(f) == "CreateTexture of texture id 0");
    }
    SUBCASE("empty size") {
        rhi::FrameList f = open_frame();
        f.create_texture(4, rhi::TextureDesc{rhi::TextureFormat::BC1, 0, 8, 1});
        finish(f);
        CHECK(rhi::validate(f) == "CreateTexture of texture 4 with an empty size");
    }
    SUBCASE("update without data") {
        rhi::FrameList f = open_frame();
        f.update_texture(4, 0, rhi::ArenaRange{});
        finish(f);
        CHECK(rhi::validate(f) == "UpdateTexture without data");
    }
    SUBCASE("update outside the arena") {
        rhi::FrameList f = open_frame();
        f.append(texels, sizeof texels);
        f.update_texture(4, 0, rhi::ArenaRange{8, 16});   // bytes 8..24 of a 16-byte arena
        finish(f);
        CHECK(rhi::validate(f) == "UpdateTexture data outside the arena");
    }
    SUBCASE("destroy id 0") {
        rhi::FrameList f = open_frame();
        f.destroy_texture(0);
        finish(f);
        CHECK(rhi::validate(f) == "DestroyTexture of texture id 0");
    }
    SUBCASE("texture commands are allowed inside and outside a pass") {
        rhi::FrameList f;
        f.begin_frame(1);
        f.create_texture(4, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 2, 2, 1});
        f.begin_pass(rhi::Target::Backbuffer, {});
        f.update_texture(4, 0, f.append(texels, sizeof texels));
        f.end_pass();
        f.destroy_texture(4);
        f.present();
        CHECK(rhi::validate(f) == "");
    }
}

TEST_CASE("validate checks a draw's layout") {
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) { d.layout.stride = 0; }) ==
          "Draw with a zero vertex stride");
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) { d.layout.count = 7; }) ==
          "Draw layout with more than 6 attributes");
    // A float4 at offset 20 ends at byte 36, past the 32-byte stride.
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) { d.layout.attributes[1].offset = 20; }) ==
          "Draw layout attribute past the vertex stride");
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) {
              d.layout.attributes[1].slot = rhi::AttribSlot::Position;
          }) == "Draw layout names an attribute slot twice");
}

TEST_CASE("validate checks a draw's ranges and counts") {
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) { d.vertices.size = 0; }) == "Draw without vertices");
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) { d.vertices.offset = 4; }) ==
          "Draw vertices outside the arena");   // 4 + 96 bytes in a 96-byte arena
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) { d.count = 2; }) == "Draw count 2 does not fit its primitive");
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) { d.first = 1; }) == "Draw reads past its vertices");
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) {
              d.prim = rhi::Prim::TriangleStrip;   // 3 is enough for a strip
          }) == "");
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) {
              d.prim = rhi::Prim::LineList;   // 3 vertices are not whole segments
          }) == "Draw count 3 does not fit its primitive");
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) {
              d.prim = rhi::Prim::PointList;
              d.count = 1;
          }) == "");
}

TEST_CASE("validate checks indexed draws") {
    const uint16_t good[6] = {0, 1, 2, 2, 1, 0};
    CHECK(draw_error([&](rhi::FrameList& f, rhi::DrawCall& d) {
              d.indices = f.append(good, sizeof good);
              d.count = 6;
          }) == "");
    CHECK(draw_error([&](rhi::FrameList& f, rhi::DrawCall& d) {
              d.indices = f.append(good, sizeof good);
              d.first = 3;
              d.count = 6;   // indices 3..8 of 6
          }) == "Draw reads past its indices");
    CHECK(draw_error([&](rhi::FrameList& f, rhi::DrawCall& d) {
              d.indices = f.append(good, sizeof good);
              d.indices.size = 5;
          }) == "Draw indices are not whole 16-bit values");
    const uint16_t past[3] = {0, 1, 3};   // the draw has 3 vertices: 0, 1 and 2
    CHECK(draw_error([&](rhi::FrameList& f, rhi::DrawCall& d) { d.indices = f.append(past, sizeof past); }) ==
          "Draw index past its vertices");
}

TEST_CASE("validate wants a texture in every stage the program reads") {
    // color_draw's stage 0 selects DIFFUSE; make it MODULATE(TEXTURE, CURRENT).
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) {
              d.program.stages[0].color_op = rhi::StageOp::Modulate;
              d.program.stages[0].color_arg1 = rhi::StageArg::Texture;
          }) == "Draw stage 0 reads a texture but binds none");
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) {
              d.program.stages[0].color_op = rhi::StageOp::Modulate;
              d.program.stages[0].color_arg1 = rhi::StageArg::Texture;
              d.textures[0].texture = 12;
          }) == "");
    // Stage 1 reads its texture only while stage 0 runs.
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) {
              d.program.stages[1].color_op = rhi::StageOp::BlendTextureAlpha;
          }) == "Draw stage 1 reads a texture but binds none");
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) {
              d.program.stages[0].color_op = rhi::StageOp::Disable;
              d.program.stages[1].color_op = rhi::StageOp::BlendTextureAlpha;
          }) == "");
}
```

Arithmetic: `color_draw` appends 3 vertices × 32 bytes = 96 bytes at offset 0, so `vertices.offset = 4` ends at 100,
past the 96-byte arena; `first = 1` with 3 vertices needs vertices 1..3 of 96 / 32 = 3; the indices go at offset 96.

Create `tests/rhi/test_null_backend_textures.cpp`:

```cpp
// The null backend's M3b statistics and its texture checks across frames (spec M3b §4.2, §5.1).
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include "rhi_test_helpers.h"

namespace {

const rhi::TextureDesc kTwoByTwo{rhi::TextureFormat::RGBA8, 2, 2, 2};   // levels: 2x2 (16 bytes) and 1x1 (4 bytes)

// One frame: `record` adds commands between BeginFrame and the pass, `draw` adds commands inside the pass.
template <typename Record, typename Draw>
rhi::FrameList frame(uint64_t n, Record record, Draw draw) {
    rhi::FrameList f;
    f.begin_frame(n);
    record(f);
    f.begin_pass(rhi::Target::Backbuffer, {});
    draw(f);
    f.end_pass();
    f.present();
    return f;
}

void nothing(rhi::FrameList&) {}

}  // namespace

TEST_CASE("the null backend counts draws, clears, uploads and live textures") {
    auto backend = rhi::create_null_backend();
    std::string err;
    const uint8_t level0[16] = {}, level1[4] = {};
    rhi::FrameList first = frame(
        1,
        [&](rhi::FrameList& f) {
            f.create_texture(1, kTwoByTwo);
            f.update_texture(1, 0, f.append(level0, sizeof level0));
            f.update_texture(1, 1, f.append(level1, sizeof level1));
            f.create_texture(2, kTwoByTwo);
        },
        [](rhi::FrameList& f) {
            f.clear(rhi::ClearOp{});
            rhi::DrawCall d = rhi_test::color_draw(f, rhi_test::full_screen_triangle(0, 1, 0, 1));
            d.textures[0].texture = 1;   // bound but unread: allowed, and it must exist
            f.draw(d);
            f.draw(rhi_test::color_draw(f, rhi_test::full_screen_triangle(0, 0, 1, 1)));
        });
    REQUIRE_MESSAGE(backend->execute(first, err), err);
    CHECK(backend->stats().draws == 2);
    CHECK(backend->stats().clears == 1);
    CHECK(backend->stats().texture_uploads == 2);
    CHECK(backend->stats().textures_alive == 2);
    REQUIRE(backend->stats().last_draws.size() == 2);
    CHECK(backend->stats().last_draws[0].textures[0].texture == 1);

    rhi::FrameList second = frame(2, [](rhi::FrameList& f) { f.destroy_texture(2); }, nothing);
    REQUIRE_MESSAGE(backend->execute(second, err), err);
    CHECK(backend->stats().draws == 2);   // totals over every frame
    CHECK(backend->stats().textures_alive == 1);
    CHECK(backend->stats().last_draws.empty());
}

TEST_CASE("the null backend refuses texture commands that do not match earlier frames") {
    auto backend = rhi::create_null_backend();
    std::string err;
    const uint8_t level0[16] = {};
    REQUIRE(backend->execute(frame(1, [](rhi::FrameList& f) { f.create_texture(1, kTwoByTwo); }, nothing), err));

    SUBCASE("create an existing id") {
        CHECK_FALSE(backend->execute(frame(2, [](rhi::FrameList& f) { f.create_texture(1, kTwoByTwo); }, nothing), err));
        CHECK(err == "CreateTexture of texture 1, which already exists");
    }
    SUBCASE("update an unknown id") {
        CHECK_FALSE(backend->execute(
            frame(2, [&](rhi::FrameList& f) { f.update_texture(9, 0, f.append(level0, sizeof level0)); }, nothing), err));
        CHECK(err == "UpdateTexture of texture 9, which does not exist");
    }
    SUBCASE("update a level that does not exist") {
        CHECK_FALSE(backend->execute(
            frame(2, [&](rhi::FrameList& f) { f.update_texture(1, 2, f.append(level0, sizeof level0)); }, nothing), err));
        CHECK(err == "UpdateTexture of texture 1: no mip level 2");
    }
    SUBCASE("update with the wrong size") {
        CHECK_FALSE(backend->execute(
            frame(2, [&](rhi::FrameList& f) { f.update_texture(1, 1, f.append(level0, sizeof level0)); }, nothing), err));
        CHECK(err == "UpdateTexture of texture 1 mip 1: 16 bytes, expected 4");
    }
    SUBCASE("draw with an unknown texture") {
        CHECK_FALSE(backend->execute(frame(2, nothing,
                                           [](rhi::FrameList& f) {
                                               rhi::DrawCall d =
                                                   rhi_test::color_draw(f, rhi_test::full_screen_triangle(1, 1, 1, 1));
                                               d.textures[1].texture = 8;
                                               f.draw(d);
                                           }),
                                     err));
        CHECK(err == "Draw binds texture 8, which does not exist");
    }
    SUBCASE("destroy twice, then create the id again") {
        REQUIRE(backend->execute(frame(2, [](rhi::FrameList& f) { f.destroy_texture(1); }, nothing), err));
        CHECK_FALSE(backend->execute(frame(3, [](rhi::FrameList& f) { f.destroy_texture(1); }, nothing), err));
        CHECK(err == "DestroyTexture of texture 1, which does not exist");
        CHECK_FALSE(backend->execute(frame(4, [](rhi::FrameList& f) { f.create_texture(1, kTwoByTwo); }, nothing), err));
        CHECK(err == "CreateTexture of texture 1, which was destroyed (ids are never reused)");
    }
    SUBCASE("a refused frame changes nothing") {
        // The create of 5 comes before the bad update, but the whole frame is refused, so 5 does not exist after it.
        CHECK_FALSE(backend->execute(frame(2,
                                           [&](rhi::FrameList& f) {
                                               f.create_texture(5, kTwoByTwo);
                                               f.update_texture(9, 0, f.append(level0, sizeof level0));
                                           },
                                           nothing),
                                     err));
        CHECK(backend->stats().textures_alive == 1);
        CHECK(backend->execute(frame(3, [](rhi::FrameList& f) { f.create_texture(5, kTwoByTwo); }, nothing), err));
    }
}
```

Arithmetic: `kTwoByTwo` is RGBA8 2×2 with 2 levels: level 0 is 2·2·4 = 16 bytes, level 1 is 1·1·4 = 4 bytes, so a
16-byte update of mip 1 is refused with "expected 4".

Create `tests/rhi/test_probe.cpp`:

```cpp
// The frame probe's statistics and log line (spec M3b §4.7, M3b-D10), as pure functions.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include <vector>

TEST_CASE("probe_image counts pixels that differ from the clear colour, and distinct colours") {
    const float black[4] = {0, 0, 0, 1};
    // Four pixels: black, black (alpha 7, which is not compared), red, and blue 1.
    const uint8_t pixels[16] = {0, 0, 0, 255, 0, 0, 0, 7, 255, 0, 0, 255, 0, 0, 1, 255};
    const rhi::ProbeResult r = rhi::probe_image(pixels, 2, 2, black);
    CHECK(r.differs_percent == 50.0);   // 2 of 4
    CHECK(r.colours == 3);              // black, red, (0, 0, 1)
    CHECK(rhi::format_probe_line(12, r, black) == "probe frame 12: 50.0% differs from clear 000000, 3 colours");
}

TEST_CASE("probe_image rounds the clear colour to the bytes the target stores") {
    // 64/255, 128/255 and 192/255 are stored as the bytes 0x40, 0x80 and 0xC0.
    const float clear[4] = {64 / 255.0f, 128 / 255.0f, 192 / 255.0f, 1};
    std::vector<uint8_t> image(4 * 6, 0);   // 3 x 2 pixels
    for (size_t i = 0; i < image.size(); i += 4) {
        image[i] = 0x40;
        image[i + 1] = 0x80;
        image[i + 2] = 0xC0;
    }
    const rhi::ProbeResult r = rhi::probe_image(image.data(), 3, 2, clear);
    CHECK(r.differs_percent == 0.0);
    CHECK(r.colours == 1);
    CHECK(rhi::format_probe_line(2700, r, clear) == "probe frame 2700: 0.0% differs from clear 4080c0, 1 colours");
}

TEST_CASE("format_probe_line clamps the clear colour and prints one decimal") {
    const float out_of_range[4] = {2.0f, -1.0f, 1.0f, 1.0f};
    rhi::ProbeResult r{};
    r.differs_percent = 100.0 / 3.0;   // 33.333...
    r.colours = 812;
    CHECK(rhi::format_probe_line(1, r, out_of_range) == "probe frame 1: 33.3% differs from clear ff00ff, 812 colours");
}

TEST_CASE("last_color_clear finds the frame's last colour clear in command order") {
    rhi::FrameList f;
    f.begin_frame(1);
    rhi::ClearOp red;
    red.color = true;
    red.rgba[0] = 1;
    red.rgba[1] = red.rgba[2] = 0;
    f.begin_pass(rhi::Target::Backbuffer, red);
    rhi::ClearOp green = red;
    green.rgba[0] = 0;
    green.rgba[1] = 1;
    f.clear(green);
    rhi::ClearOp depth_only;
    depth_only.depth = true;
    f.clear(depth_only);   // clears no colour, so green stays the last colour clear
    f.end_pass();
    f.present();
    float rgba[4] = {};
    rhi::last_color_clear(f, rgba);
    CHECK(rgba[0] == 0.0f);
    CHECK(rgba[1] == 1.0f);
    CHECK(rgba[2] == 0.0f);

    rhi::FrameList none;
    none.begin_frame(2);
    none.begin_pass(rhi::Target::Backbuffer, depth_only);
    none.end_pass();
    none.present();
    rhi::last_color_clear(none, rgba);
    CHECK(rgba[0] == 0.0f);   // opaque black when the frame clears no colour
    CHECK(rgba[1] == 0.0f);
    CHECK(rgba[2] == 0.0f);
    CHECK(rgba[3] == 1.0f);
}
```

Create `tests/rhi/test_draw_types.cpp`:

```cpp
// rhi's M3b value types: texture level sizes, pixel-stage rules and the cache-key comparisons (spec M3b §4.2).
#include <doctest/doctest.h>
#include <rhi/rhi.h>

TEST_CASE("texture_level_size gives each level's tightly packed bytes") {
    const rhi::TextureDesc rgba{rhi::TextureFormat::RGBA8, 4, 2, 3};
    CHECK(rhi::texture_level_size(rgba, 0) == 32);   // 4 x 2 x 4 bytes
    CHECK(rhi::texture_level_size(rgba, 1) == 8);    // 2 x 1 x 4
    CHECK(rhi::texture_level_size(rgba, 2) == 4);    // 1 x 1 (each side stops at 1)
    const rhi::TextureDesc dxt1{rhi::TextureFormat::BC1, 512, 512, 10};
    CHECK(rhi::texture_level_size(dxt1, 0) == 131072);   // 128 x 128 blocks x 8 bytes
    CHECK(rhi::texture_level_size(dxt1, 8) == 8);        // 2 x 2 texels: one partial block
    CHECK(rhi::texture_level_size(dxt1, 9) == 8);        // 1 x 1
    const rhi::TextureDesc dxt3{rhi::TextureFormat::BC2, 16, 8, 1};
    CHECK(rhi::texture_level_size(dxt3, 0) == 128);   // 4 x 2 blocks x 16 bytes
    CHECK(rhi::texture_level_size(dxt3, 32) == 0);    // no such level
}

TEST_CASE("pixel stages run until a Disable colour op, and read their texture through an argument or the op") {
    rhi::ProgramKey key;   // both stages Disable
    CHECK_FALSE(rhi::program_stage_active(key, 0));
    key.stages[0].color_op = rhi::StageOp::SelectArg2;   // arg2 = CURRENT: no texture
    key.stages[1].color_op = rhi::StageOp::Modulate;     // TEXTURE x CURRENT
    CHECK(rhi::program_stage_active(key, 0));
    CHECK(rhi::program_stage_active(key, 1));
    CHECK_FALSE(rhi::program_reads_texture(key, 0));
    CHECK(rhi::program_reads_texture(key, 1));
    key.stages[0].alpha_op = rhi::StageOp::SelectArg1;   // alpha arg1 = TEXTURE
    CHECK(rhi::program_reads_texture(key, 0));
    key.stages[0].color_op = rhi::StageOp::Disable;      // ends the chain before stage 1
    CHECK_FALSE(rhi::program_stage_active(key, 1));
    CHECK_FALSE(rhi::program_reads_texture(key, 1));
    rhi::ProgramKey blend;
    blend.stages[0].color_op = rhi::StageOp::BlendTextureAlpha;
    blend.stages[0].color_arg1 = blend.stages[0].color_arg2 = rhi::StageArg::Diffuse;
    CHECK(rhi::program_reads_texture(blend, 0));   // the op reads the texture's alpha
}

TEST_CASE("cache keys compare every field that matters") {
    rhi::PipelineState a, b;
    CHECK(a == b);
    b.stencil.pass = rhi::StencilOp::IncrementClamp;
    CHECK_FALSE(a == b);

    rhi::Sampler s1, s2;
    s2.lod_bias = -0.8f;
    CHECK_FALSE(s1 == s2);

    rhi::ProgramKey k1, k2;
    CHECK(k1 == k2);
    k2.tex_matrix[1] = true;
    CHECK_FALSE(k1 == k2);

    // Layouts compare only their used attributes.
    rhi::VertexLayout l1, l2;
    l1.stride = l2.stride = 16;
    l1.count = l2.count = 1;
    l1.attributes[0] = l2.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float3, 0};
    l2.attributes[3] = {rhi::AttribSlot::Tex1, rhi::AttribType::Float2, 8};   // unused
    CHECK(l1 == l2);
    l2.attributes[0].type = rhi::AttribType::Float4;
    CHECK_FALSE(l1 == l2);
}
```

Create `tests/rhi/test_fixed_programs.cpp`:

```cpp
// The fixed GPU programs (spec M3b §4.4, M3b-D3): the embedded DXBC blobs, and how a ProgramKey becomes the integer
// uniform blocks the programs branch on. Neither needs a GPU.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include <cstring>

#include "sdlgpu/fixed_programs.h"
#include "sdlgpu/program_uniforms.h"

namespace {

// A DXBC container starts with "DXBC", a 16-byte checksum and the version 1, then its total size at byte 24.
void check_dxbc(const rhi::detail::ShaderBlob& blob) {
    REQUIRE(blob.size > 28);
    CHECK(std::memcmp(blob.data, "DXBC", 4) == 0);
    uint32_t total_size = 0;
    std::memcpy(&total_size, blob.data + 24, 4);
    CHECK(total_size == blob.size);
}

}  // namespace

TEST_CASE("the fixed programs are embedded as whole DXBC containers") {
    check_dxbc(rhi::detail::fixed_vertex_program());
    check_dxbc(rhi::detail::fixed_pixel_program());
}

TEST_CASE("vertex_key_uniforms carries the vertex half of the key and spots D3DCOLOR attributes") {
    rhi::ProgramKey key;
    key.vertex = rhi::VertexMode::FixedFunction;
    key.lighting = true;
    key.tex_source[0] = rhi::TexSource::CameraSpaceNormal;
    key.tex_source[1] = rhi::TexSource::UV1;
    key.tex_matrix[0] = true;
    rhi::VertexLayout layout;   // FVF 0x042 XYZ | DIFFUSE: a float3 position and a D3DCOLOR
    layout.stride = 16;
    layout.count = 2;
    layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float3, 0};
    layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::UByte4Norm, 12};
    const rhi::detail::VertexKeyUniforms u = rhi::detail::vertex_key_uniforms(key, layout);
    CHECK(u.vertex_mode == 0);
    CHECK(u.lighting == 1);
    CHECK(u.tex_source[0] == 2);
    CHECK(u.tex_source[1] == 1);
    CHECK(u.tex_matrix[0] == 1);
    CHECK(u.tex_matrix[1] == 0);
    CHECK(u.diffuse_bgra == 1);
    CHECK(u.specular_bgra == 0);   // no specular attribute
}

TEST_CASE("vertex_key_uniforms never lights pre-transformed vertices") {
    rhi::ProgramKey key;
    key.vertex = rhi::VertexMode::PreTransformed;
    key.lighting = true;   // LIGHTING = 1 is the default and stays on for some XYZRHW draws (facts §8)
    rhi::VertexLayout layout;
    layout.stride = 32;
    layout.count = 2;
    layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
    layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::Float4, 16};
    const rhi::detail::VertexKeyUniforms u = rhi::detail::vertex_key_uniforms(key, layout);
    CHECK(u.vertex_mode == 1);
    CHECK(u.lighting == 0);
    CHECK(u.diffuse_bgra == 0);   // a float colour is already R, G, B, A
}

TEST_CASE("pixel_key_uniforms carries the active stages and the alpha function") {
    rhi::ProgramKey key;
    // The title's stage chain (facts §8): stage 0 MODULATE(TEXTURE, DIFFUSE) with alpha SELECTARG2 (DIFFUSE), stage 1
    // BLENDTEXTUREALPHA(TEXTURE, CURRENT) with alpha MODULATE; the logos' alpha test is GREATER.
    key.stages[0] = {rhi::StageOp::Modulate, rhi::StageArg::Texture, rhi::StageArg::Diffuse,
                     rhi::StageOp::SelectArg2, rhi::StageArg::Texture, rhi::StageArg::Diffuse};
    key.stages[1] = {rhi::StageOp::BlendTextureAlpha, rhi::StageArg::Texture, rhi::StageArg::Current,
                     rhi::StageOp::Modulate, rhi::StageArg::Texture, rhi::StageArg::Current};
    key.alpha_test = rhi::CompareFunc::Greater;
    const rhi::detail::PixelKeyUniforms u = rhi::detail::pixel_key_uniforms(key);
    // Values: StageOp Modulate 1, SelectArg2 3, BlendTextureAlpha 4; StageArg Texture 0, Current 1, Diffuse 2.
    CHECK(u.stage_color[0][0] == 1);
    CHECK(u.stage_color[0][1] == 0);
    CHECK(u.stage_color[0][2] == 2);
    CHECK(u.stage_alpha[0][0] == 3);
    CHECK(u.stage_alpha[0][2] == 2);
    CHECK(u.stage_color[1][0] == 4);
    CHECK(u.stage_color[1][2] == 1);
    CHECK(u.stage_alpha[1][0] == 1);
    CHECK(u.alpha_test[0] == 4);   // CompareFunc::Greater

    key.stages[0].color_op = rhi::StageOp::Disable;   // ends the chain: stage 1 is not passed on
    const rhi::detail::PixelKeyUniforms off = rhi::detail::pixel_key_uniforms(key);
    CHECK(off.stage_color[0][0] == 0);
    CHECK(off.stage_color[1][0] == 0);
    CHECK(off.stage_alpha[1][0] == 0);
}
```

Append to `tests/rhi/test_frame_queue.cpp`:

```cpp
TEST_CASE("FrameQueue moves a dropped frame's texture commands into the next frame (plan ruling R4)") {
    const uint8_t texels[4] = {1, 2, 3, 4};
    rhi::FrameList with_texture;
    with_texture.begin_frame(1);
    with_texture.create_texture(6, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 1, 1, 1});
    with_texture.update_texture(6, 0, with_texture.append(texels, sizeof texels));
    with_texture.present();

    SUBCASE("into the frame that is now oldest") {
        rhi::FrameQueue q(2);
        q.push(std::move(with_texture));
        q.push(frame(2));
        CHECK(q.push(frame(3)) == 1);
        rhi::FrameList out;
        REQUIRE(q.pop_wait(out, 0));
        CHECK(out.frame_number() == 2);
        using C = rhi::Command;
        CHECK(out.commands() == std::vector<C>{C::BeginFrame, C::CreateTexture, C::UpdateTexture, C::Present});
        REQUIRE(out.texture_updates().size() == 1);
        CHECK(out.arena()[out.texture_updates()[0].data.offset + 3] == 4);
    }
    SUBCASE("into the pushed frame when the queue holds one") {
        rhi::FrameQueue q(1);
        q.push(std::move(with_texture));
        CHECK(q.push(frame(2)) == 1);
        rhi::FrameList out;
        REQUIRE(q.pop_wait(out, 0));
        CHECK(out.frame_number() == 2);
        REQUIRE(out.texture_creates().size() == 1);
        CHECK(out.texture_creates()[0].id == 6);
    }
}
```

In `tests/CMakeLists.txt`, replace:

```cmake
target_sources(jsrf_tests PRIVATE rhi/test_frame_list.cpp rhi/test_frame_queue.cpp rhi/test_null_backend.cpp rhi/test_sdlgpu.cpp)
target_link_libraries(jsrf_tests PRIVATE rhi)
```

with:

```cmake
target_sources(jsrf_tests PRIVATE rhi/test_frame_list.cpp rhi/test_frame_queue.cpp rhi/test_null_backend.cpp rhi/test_sdlgpu.cpp
  rhi/test_frame_commands.cpp rhi/test_validate_draws.cpp rhi/test_null_backend_textures.cpp rhi/test_probe.cpp
  rhi/test_draw_types.cpp rhi/test_fixed_programs.cpp)
target_link_libraries(jsrf_tests PRIVATE rhi)
# rhi tests also reach the backend internals (libs/rhi/src): the fixed programs' blobs and key blocks, and (Task 3) the
# SDL GPU mappings. Every such include is prefixed (sdlgpu/...), so it cannot pick up a same-named xd3d8 or xkrnl file.
target_include_directories(jsrf_tests PRIVATE ${CMAKE_SOURCE_DIR}/libs/rhi/src)
```

- [ ] **Step 2: Run them and see them fail**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug -NoTest
```

Expected: the build of `jsrf_tests` fails, for example `error C2039: 'append': is not a member of 'rhi::FrameList'`,
`error C2039: 'create_texture': is not a member of 'rhi::FrameList'` and `fatal error C1083: Cannot open include file:
'sdlgpu/fixed_programs.h'`.

- [ ] **Step 3: Implement the value types and the frame commands**

Create `libs/rhi/include/rhi/draw_types.h`:

```cpp
#pragma once
// rhi's M3b value types (spec M3b §4.2): textures, pipeline state, samplers, vertex layouts, the program key, the
// uniform blocks and the self-describing draw record (plan ruling R1). rhi.h includes this header; recorders include
// rhi.h.
#include <cstddef>
#include <cstdint>

namespace rhi {

// A texture's id. The recorder allocates ids; they are never reused and stay valid across frames. 0 = no texture.
using TextureId = uint32_t;

// Bytes in a FrameList's arena (FrameList::append). size 0 = none.
struct ArenaRange {
    uint32_t offset = 0;
    uint32_t size = 0;
};

// 2D texture formats (spec M3b §4.3, Textures). RGBA8 texels are R, G, B, A bytes. BC1 and BC2 are the DXT1 and DXT2/3
// blocks the Xbox stores (survey §6), uploaded unchanged.
enum class TextureFormat : uint8_t { RGBA8, BC1, BC2 };
struct TextureDesc {
    TextureFormat format = TextureFormat::RGBA8;
    uint32_t width = 0, height = 0, mip_levels = 1;
};
// The bytes of mip level `mip`, tightly packed. Each level halves the width and height, down to 1. RGBA8 has 4 bytes a
// texel; BC1 has 8 and BC2 16 bytes per 4x4 block, and a partial block counts as a whole one.
uint32_t texture_level_size(const TextureDesc& desc, uint32_t mip);

enum class Prim : uint8_t { TriangleList, TriangleStrip, LineList, LineStrip, PointList };
enum class CompareFunc : uint8_t { Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always };
enum class BlendFactor : uint8_t { Zero, One, SrcColor, OneMinusSrcColor, SrcAlpha, OneMinusSrcAlpha, DstAlpha,
                                   OneMinusDstAlpha, DstColor, OneMinusDstColor, SrcAlphaSaturate };
enum class BlendOp : uint8_t { Add, Subtract, ReverseSubtract, Min, Max };
enum class StencilOp : uint8_t { Keep, Zero, Replace, IncrementClamp, DecrementClamp, Invert, IncrementWrap,
                                 DecrementWrap };
enum class CullMode : uint8_t { None, Front, Back };
enum class FrontFace : uint8_t { CounterClockwise, Clockwise };

struct StencilState {
    bool enable = false;
    CompareFunc func = CompareFunc::Always;
    uint8_t ref = 0, read_mask = 0xFF, write_mask = 0xFF;
    StencilOp fail = StencilOp::Keep, depth_fail = StencilOp::Keep, pass = StencilOp::Keep;
};

// The fixed-function state a draw runs with (spec M3b §4.2). Blending uses the same factors and op for colour and alpha.
struct PipelineState {
    bool blend_enable = false;
    BlendFactor src = BlendFactor::One, dst = BlendFactor::Zero;
    BlendOp blend_op = BlendOp::Add;
    uint8_t color_write_mask = 0xF;            // bit 0 R, 1 G, 2 B, 3 A
    bool depth_enable = false;
    CompareFunc depth_func = CompareFunc::LessEqual;
    bool depth_write = true;
    StencilState stencil;
    CullMode cull = CullMode::None;
    FrontFace front_face = FrontFace::Clockwise;
};

enum class Filter : uint8_t { Point, Linear };
enum class AddressMode : uint8_t { Wrap, Mirror, Clamp };
struct Sampler {
    Filter min = Filter::Linear, mag = Filter::Linear, mip = Filter::Linear;
    bool mipmaps = true;                        // false: sample level 0 only (D3DTEXF_NONE mip filter)
    AddressMode u = AddressMode::Wrap, v = AddressMode::Wrap;
    float lod_bias = 0.0f;
};
struct TextureBinding {
    TextureId texture = 0;
    Sampler sampler;
};

// Vertex attributes. A slot's value is its shader input location (libs/rhi/src/sdlgpu/shaders/fixed.vs.hlsl).
// UByte4Norm is a D3DCOLOR: bytes B, G, R, A in memory; the fixed vertex program reorders it to R, G, B, A.
enum class AttribSlot : uint8_t { Position, Normal, Diffuse, Specular, Tex0, Tex1 };
enum class AttribType : uint8_t { Float1, Float2, Float3, Float4, UByte4Norm };
struct VertexAttribute {
    AttribSlot slot = AttribSlot::Position;
    AttribType type = AttribType::Float3;
    uint16_t offset = 0;                        // bytes from the start of the vertex
};
struct VertexLayout {
    uint16_t stride = 0;
    uint8_t count = 0;                          // attributes[0..count) are used
    VertexAttribute attributes[6];
};

// The fixed program family (spec M3b §4.4). Its fields reach the GPU programs as integer uniforms
// (libs/rhi/src/sdlgpu/program_uniforms.h).
enum class VertexMode : uint8_t { FixedFunction, PreTransformed };
enum class TexSource : uint8_t { UV0, UV1, CameraSpaceNormal };
enum class StageOp : uint8_t { Disable, Modulate, SelectArg1, SelectArg2, BlendTextureAlpha };
enum class StageArg : uint8_t { Texture, Current, Diffuse };
struct StageKey {
    StageOp color_op = StageOp::Disable;
    StageArg color_arg1 = StageArg::Texture, color_arg2 = StageArg::Current;
    StageOp alpha_op = StageOp::Disable;
    StageArg alpha_arg1 = StageArg::Texture, alpha_arg2 = StageArg::Current;
};
struct ProgramKey {
    VertexMode vertex = VertexMode::PreTransformed;
    bool lighting = false;                      // FixedFunction only: one directional light
    TexSource tex_source[2] = {TexSource::UV0, TexSource::UV0};
    bool tex_matrix[2] = {false, false};        // multiply stage n's coordinates by VertexUniforms::tex_matrix[n]
    StageKey stages[2];                         // stage 0 then stage 1; Disable ends the chain
    CompareFunc alpha_test = CompareFunc::Always;   // Always = alpha test off
};

// Whether pixel stage `stage` (0 or 1) runs: its colour op is not Disable, and neither is any earlier stage's
// (Disable ends the chain; spec M3b §4.3).
bool program_stage_active(const ProgramKey& key, int stage);
// Whether pixel stage `stage` runs and one of its ops reads the stage's texture: an argument is Texture, or the op is
// BlendTextureAlpha, which blends by the texture's alpha.
bool program_reads_texture(const ProgramKey& key, int stage);

// Equality for the backend caches' keys. VertexLayout compares stride, count and the first `count` attributes.
bool operator==(const StencilState& a, const StencilState& b);
bool operator==(const PipelineState& a, const PipelineState& b);
bool operator==(const Sampler& a, const Sampler& b);
bool operator==(const VertexAttribute& a, const VertexAttribute& b);
bool operator==(const VertexLayout& a, const VertexLayout& b);
bool operator==(const StageKey& a, const StageKey& b);
bool operator==(const ProgramKey& a, const ProgramKey& b);

// The fixed vertex program's uniforms (FixedFunction draws; spec M3b §4.4). Matrices are D3D's: row-major, multiplying
// row vectors (v * M). HLSL mirror: cbuffer VertexUniforms in libs/rhi/src/sdlgpu/shaders/fixed.vs.hlsl.
struct VertexUniforms {
    float world_view_proj[16];   // WORLD·VIEW·PROJECTION: object space to clip space
    float world_view[16];        // the normal matrix: camera-space normal = (n, 0) * world_view. xd3d8 supplies
                                 // WORLD·VIEW itself; D3D uses its inverse transpose, which is the same for rotations
                                 // and uniform scales (spec M3b §4.4: approximate shading)
    float tex_matrix[2][16];     // stage n's texture matrix, used when ProgramKey::tex_matrix[n]
    float light_direction[4];    // light 0's direction in camera space, normalised, pointing away from the light
    float light_diffuse[4];      // light 0's Diffuse
    float light_ambient[4];      // light 0's Ambient x the material's Ambient
    float material_diffuse[4];   // the material's Diffuse; its alpha is the lit alpha
    float material_emissive[4];  // the material's Emissive
    float ambient[4];            // the AMBIENT render state x the material's Ambient
};
static_assert(sizeof(VertexUniforms) == 352, "22 float4 registers, the size of the HLSL cbuffer");

// The fixed pixel program's uniforms. HLSL mirror: cbuffer PixelUniforms in fixed.ps.hlsl.
struct PixelUniforms {
    float alpha_ref = 0.0f;      // ALPHAREF / 255
    float pad[3] = {0, 0, 0};
};
static_assert(sizeof(PixelUniforms) == 16, "one float4 register");

// Where a draw lands, in pixels of the 640x480 back buffer, and its depth range.
struct Viewport {
    float x = 0, y = 0, width = 640, height = 480, min_z = 0, max_z = 1;
};

// One draw with everything it needs (plan ruling R1): there are no stateful set-commands.
struct DrawCall {
    PipelineState pipeline;
    ProgramKey program;
    VertexLayout layout;
    Viewport viewport;
    TextureBinding textures[2];   // stage n's texture; 0 where the program does not read it
    VertexUniforms vertex_uniforms{};
    PixelUniforms pixel_uniforms{};
    ArenaRange vertices;          // the draw's vertices, already rebased so index 0 is the first byte
    ArenaRange indices;           // uint16 indices; size 0 = non-indexed
    Prim prim = Prim::TriangleList;
    uint32_t first = 0;           // first vertex (non-indexed) or first index (indexed)
    uint32_t count = 0;           // vertices or indices
};

}  // namespace rhi
```

Create `libs/rhi/src/draw_types.cpp`:

```cpp
// Helpers and comparisons for rhi's M3b value types (spec M3b §4.2).
#include <algorithm>

#include "rhi/rhi.h"

namespace rhi {
namespace {

// 4x4 blocks along one side, a partial block counting as a whole one.
uint32_t blocks(uint32_t texels) {
    return (texels + 3) / 4;
}

// Whether `op` reads its stage's texture, given its two arguments.
bool op_reads_texture(StageOp op, StageArg arg1, StageArg arg2) {
    switch (op) {
        case StageOp::Disable: return false;
        case StageOp::Modulate: return arg1 == StageArg::Texture || arg2 == StageArg::Texture;
        case StageOp::SelectArg1: return arg1 == StageArg::Texture;
        case StageOp::SelectArg2: return arg2 == StageArg::Texture;
        case StageOp::BlendTextureAlpha: return true;   // blends by the stage's texture alpha (D3DTOP_BLENDTEXTUREALPHA)
    }
    return false;
}

}  // namespace

uint32_t texture_level_size(const TextureDesc& desc, uint32_t mip) {
    if (mip >= 32) return 0;   // no level: the width or height would shift past its 32 bits
    const uint32_t width = std::max<uint32_t>(1, desc.width >> mip);
    const uint32_t height = std::max<uint32_t>(1, desc.height >> mip);
    switch (desc.format) {
        case TextureFormat::RGBA8: return width * height * 4;
        case TextureFormat::BC1: return blocks(width) * blocks(height) * 8;
        case TextureFormat::BC2: return blocks(width) * blocks(height) * 16;
    }
    return 0;
}

bool program_stage_active(const ProgramKey& key, int stage) {
    for (int s = 0; s <= stage; ++s) {
        if (key.stages[s].color_op == StageOp::Disable) return false;
    }
    return true;
}

bool program_reads_texture(const ProgramKey& key, int stage) {
    if (!program_stage_active(key, stage)) return false;
    const StageKey& s = key.stages[stage];
    return op_reads_texture(s.color_op, s.color_arg1, s.color_arg2) ||
           op_reads_texture(s.alpha_op, s.alpha_arg1, s.alpha_arg2);
}

bool operator==(const StencilState& a, const StencilState& b) {
    return a.enable == b.enable && a.func == b.func && a.ref == b.ref && a.read_mask == b.read_mask &&
           a.write_mask == b.write_mask && a.fail == b.fail && a.depth_fail == b.depth_fail && a.pass == b.pass;
}

bool operator==(const PipelineState& a, const PipelineState& b) {
    return a.blend_enable == b.blend_enable && a.src == b.src && a.dst == b.dst && a.blend_op == b.blend_op &&
           a.color_write_mask == b.color_write_mask && a.depth_enable == b.depth_enable &&
           a.depth_func == b.depth_func && a.depth_write == b.depth_write && a.stencil == b.stencil &&
           a.cull == b.cull && a.front_face == b.front_face;
}

bool operator==(const Sampler& a, const Sampler& b) {
    return a.min == b.min && a.mag == b.mag && a.mip == b.mip && a.mipmaps == b.mipmaps && a.u == b.u && a.v == b.v &&
           a.lod_bias == b.lod_bias;
}

bool operator==(const VertexAttribute& a, const VertexAttribute& b) {
    return a.slot == b.slot && a.type == b.type && a.offset == b.offset;
}

bool operator==(const VertexLayout& a, const VertexLayout& b) {
    if (a.stride != b.stride || a.count != b.count) return false;
    const uint8_t used = std::min<uint8_t>(a.count, 6);
    for (uint8_t i = 0; i < used; ++i) {
        if (!(a.attributes[i] == b.attributes[i])) return false;
    }
    return true;
}

bool operator==(const StageKey& a, const StageKey& b) {
    return a.color_op == b.color_op && a.color_arg1 == b.color_arg1 && a.color_arg2 == b.color_arg2 &&
           a.alpha_op == b.alpha_op && a.alpha_arg1 == b.alpha_arg1 && a.alpha_arg2 == b.alpha_arg2;
}

bool operator==(const ProgramKey& a, const ProgramKey& b) {
    return a.vertex == b.vertex && a.lighting == b.lighting && a.tex_source[0] == b.tex_source[0] &&
           a.tex_source[1] == b.tex_source[1] && a.tex_matrix[0] == b.tex_matrix[0] &&
           a.tex_matrix[1] == b.tex_matrix[1] && a.stages[0] == b.stages[0] && a.stages[1] == b.stages[1] &&
           a.alpha_test == b.alpha_test;
}

}  // namespace rhi
```

Replace the whole of `libs/rhi/include/rhi/rhi.h` with:

```cpp
#pragma once
// rhi: the render interface (umbrella spec §9.1, D5). A frame is recorded as a FrameList on the game's thread, handed
// over through a FrameQueue, and executed by a Backend on the render thread (spec M3a-D2). M3a recorded passes and
// clears; M3b adds textures, an arena for bulk data, clears inside a pass and self-describing draws (spec M3b §4.2,
// plan ruling R1).
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "rhi/draw_types.h"

struct xplat_mutex;
struct xplat_cond;
struct xplat_window;

namespace rhi {

// What a clear writes. rgba is linear 0..1; z is the depth clear value and s the stencil value. A pass begins with
// one (begin_pass); a Clear command inside a pass is another (spec M3b §4.2).
struct ClearOp {
    bool color = false;
    float rgba[4] = {0, 0, 0, 1};
    bool depth = false;
    float z = 1.0f;
    bool stencil = false;
    uint8_t s = 0;
};

// Where a pass draws. M3a and M3b only ever draw to the back buffer.
enum class Target : uint8_t { Backbuffer };

enum class Command : uint8_t { BeginFrame, BeginPass, EndPass, Present,
                               CreateTexture, UpdateTexture, DestroyTexture, Clear, Draw };

// The records of the texture commands.
struct TextureCreate {
    TextureId id = 0;
    TextureDesc desc;
};
struct TextureUpdate {
    TextureId id = 0;
    uint32_t mip = 0;
    ArenaRange data;              // the whole level, tightly packed (texture_level_size)
};

// One frame's commands, in order. Arguments live in side vectors so the command list itself stays a flat sequence:
// the i-th command of a kind uses the i-th record of that kind (the i-th BeginPass the i-th pass, the i-th Draw
// draws()[i], and so on).
class FrameList {
public:
    void begin_frame(uint64_t frame_number);
    void begin_pass(Target target, const ClearOp& clear);
    void end_pass();
    void present();

    // Copies `size` bytes into the arena, starting at a 4-byte boundary, and returns where they went. size 0 records
    // nothing and returns an empty range.
    ArenaRange append(const void* bytes, size_t size);
    void create_texture(TextureId id, const TextureDesc& desc);
    void update_texture(TextureId id, uint32_t mip, ArenaRange data);   // one whole mip level, tightly packed
    void destroy_texture(TextureId id);
    void clear(const ClearOp& op);                                     // inside a pass
    void draw(const DrawCall& call);                                   // inside a pass
    // Plan ruling R4: the texture commands of a frame the FrameQueue dropped, with the arena bytes their updates use,
    // move to the front of this frame (right after its BeginFrame), in their order. Its other commands are discarded.
    void absorb_resources(FrameList&& dropped);

    const std::vector<Command>& commands() const { return commands_; }
    size_t pass_count() const { return passes_.size(); }
    Target pass_target(size_t pass) const { return passes_.at(pass).target; }
    const ClearOp& pass_clear(size_t pass) const { return passes_.at(pass).clear; }
    uint64_t frame_number() const { return frame_number_; }
    const std::vector<uint8_t>& arena() const { return arena_; }
    const std::vector<TextureCreate>& texture_creates() const { return texture_creates_; }
    const std::vector<TextureUpdate>& texture_updates() const { return texture_updates_; }
    const std::vector<TextureId>& texture_destroys() const { return texture_destroys_; }
    const std::vector<ClearOp>& clears() const { return clears_; }
    const std::vector<DrawCall>& draws() const { return draws_; }

private:
    struct Pass {
        Target target;
        ClearOp clear;
    };
    std::vector<Command> commands_;
    std::vector<Pass> passes_;
    uint64_t frame_number_ = 0;
    std::vector<uint8_t> arena_;
    std::vector<TextureCreate> texture_creates_;
    std::vector<TextureUpdate> texture_updates_;
    std::vector<TextureId> texture_destroys_;
    std::vector<ClearOp> clears_;
    std::vector<DrawCall> draws_;
};

// The rules every backend relies on, checked within one frame. Returns "" for a valid frame, otherwise the first
// broken rule:
// - ordering: BeginFrame exactly once and first; passes neither nested nor left open; Clear and Draw only inside a
//   pass; exactly one Present, and nothing after it;
// - textures: ids are nonzero; a CreateTexture has a nonzero size and mip count; an UpdateTexture has data inside the
//   arena;
// - draws: a layout of at most 6 attributes, each inside the stride, no slot twice; vertices (and indices) inside the
//   arena; an index range of whole 16-bit values; first + count inside the indices or vertices; every index inside the
//   vertices; a count that fits the primitive (TriangleList a multiple of 3, TriangleStrip >= 3, LineList even,
//   LineStrip >= 2, PointList >= 1); a texture bound in every slot the program reads (program_reads_texture).
// What needs earlier frames (does a texture exist, does an update fit its level) is the backends' check at execute.
std::string validate(const FrameList& frame);

class Backend {
public:
    virtual ~Backend() = default;
    // Validates `frame`, then runs it. False (with `err` set) if it is invalid or the device failed.
    virtual bool execute(const FrameList& frame, std::string& err) = 0;
    // "null", or the GPU driver's name ("direct3d12") for the SDL GPU backend.
    virtual const char* name() const = 0;
};

namespace detail {
// The textures a backend holds across frames (libs/rhi/src/texture_table.h has the checks that use it).
struct TextureTable {
    std::unordered_map<TextureId, TextureDesc> alive;
    std::unordered_set<TextureId> destroyed;   // ids are never reused, so an id that comes back is a recorder bug
};
}  // namespace detail

// What the null backend has seen, for tests.
struct NullBackendStats {
    uint64_t frames = 0;
    uint64_t passes = 0;
    ClearOp last_clear;                 // the last pass's begin clear in the most recent frame
    std::vector<Command> last_commands;
    uint64_t draws = 0;                 // totals over every frame
    uint64_t clears = 0;                // Clear commands (not pass begins)
    uint64_t textures_alive = 0;        // created and not yet destroyed, after the most recent frame
    uint64_t texture_uploads = 0;       // UpdateTexture commands
    std::vector<DrawCall> last_draws;   // the most recent frame's draws
};

class NullBackend : public Backend {
public:
    bool execute(const FrameList& frame, std::string& err) override;
    const char* name() const override { return "null"; }
    const NullBackendStats& stats() const { return stats_; }

private:
    NullBackendStats stats_;
    detail::TextureTable textures_;
};

std::unique_ptr<NullBackend> create_null_backend();

// The SDL3 GPU backend (spec M3a-D3, umbrella D6) presenting to `window`. It must be created, used and destroyed on
// the thread that created the window: SDL acquires a window's swapchain only on that thread. nullptr with `err` set
// when no GPU device can be created (no Direct3D 12 or Vulkan driver: risk M3a-R3) or the window cannot be claimed.
std::unique_ptr<Backend> create_sdlgpu_backend(xplat_window* window, std::string& err);

// Frame probe statistics (spec M3b §4.7, M3b-D10), a pure function: how many pixels of an RGBA8 image differ from the
// clear colour, and how many distinct colours it has. Only R, G and B are compared and counted: the window shows no
// alpha. The clear colour is rounded to bytes the way the GPU stores it.
struct ProbeResult {
    double differs_percent;
    uint32_t colours;
};
ProbeResult probe_image(const uint8_t* rgba, uint32_t width, uint32_t height, const float clear_rgba[4]);
// "probe frame <n>: <p>% differs from clear <rrggbb>, <k> colours", p with one decimal, rrggbb the clear colour's
// bytes in lowercase hex.
std::string format_probe_line(uint64_t frame, const ProbeResult& r, const float clear_rgba[4]);
// The frame's last colour clear, from a pass begin or a Clear command, in command order (spec M3b §4.7). Opaque black
// when the frame clears no colour.
void last_color_clear(const FrameList& frame, float rgba[4]);

// A bounded hand-off from one producer (the game's D3D thread) to one consumer (the render thread). Pushing never
// blocks the game: when the queue is full the oldest pending frame is dropped, because the newest frame is the one
// worth showing (spec M3a §4.3, Swap); the dropped frame's texture commands move into the next frame (plan ruling
// R4). Thread-safe.
class FrameQueue {
public:
    explicit FrameQueue(size_t capacity = 2);
    ~FrameQueue();
    FrameQueue(const FrameQueue&) = delete;
    FrameQueue& operator=(const FrameQueue&) = delete;

    // Returns how many frames were dropped to make room: 0, or 1 when the queue was full.
    size_t push(FrameList&& frame);
    // Takes the oldest frame, waiting up to timeout_ns for one (0 = do not wait). False on timeout.
    bool pop_wait(FrameList& out, uint64_t timeout_ns);
    uint64_t dropped() const;

private:
    size_t capacity_;
    std::deque<FrameList> frames_;
    uint64_t dropped_ = 0;
    xplat_mutex* lock_;
    xplat_cond* arrived_;
};

}  // namespace rhi
```

Replace the whole of `libs/rhi/src/frame_list.cpp` with:

```cpp
#include <cstring>

#include "rhi/rhi.h"

namespace rhi {

void FrameList::begin_frame(uint64_t frame_number) {
    frame_number_ = frame_number;
    commands_.push_back(Command::BeginFrame);
}

void FrameList::begin_pass(Target target, const ClearOp& clear) {
    passes_.push_back(Pass{target, clear});
    commands_.push_back(Command::BeginPass);
}

void FrameList::end_pass() {
    commands_.push_back(Command::EndPass);
}

void FrameList::present() {
    commands_.push_back(Command::Present);
}

ArenaRange FrameList::append(const void* bytes, size_t size) {
    if (size == 0) return ArenaRange{};
    // Every range starts on a 4-byte boundary. The GPU reads vertices (4-byte floats and colours) and 16-bit indices in
    // place from the uploaded arena, so each element must start naturally aligned.
    const size_t offset = (arena_.size() + 3) & ~size_t(3);
    arena_.resize(offset + size);
    std::memcpy(arena_.data() + offset, bytes, size);
    return ArenaRange{uint32_t(offset), uint32_t(size)};
}

void FrameList::create_texture(TextureId id, const TextureDesc& desc) {
    texture_creates_.push_back(TextureCreate{id, desc});
    commands_.push_back(Command::CreateTexture);
}

void FrameList::update_texture(TextureId id, uint32_t mip, ArenaRange data) {
    texture_updates_.push_back(TextureUpdate{id, mip, data});
    commands_.push_back(Command::UpdateTexture);
}

void FrameList::destroy_texture(TextureId id) {
    texture_destroys_.push_back(id);
    commands_.push_back(Command::DestroyTexture);
}

void FrameList::clear(const ClearOp& op) {
    clears_.push_back(op);
    commands_.push_back(Command::Clear);
}

void FrameList::draw(const DrawCall& call) {
    draws_.push_back(call);
    commands_.push_back(Command::Draw);
}

void FrameList::absorb_resources(FrameList&& dropped) {
    std::vector<Command> moved;
    for (const Command c : dropped.commands_) {
        if (c == Command::CreateTexture || c == Command::UpdateTexture || c == Command::DestroyTexture)
            moved.push_back(c);
    }
    if (moved.empty()) return;
    // The dropped frame's updates point into its own arena; copy each level into this arena and point there.
    std::vector<TextureUpdate> updates;
    for (const TextureUpdate& u : dropped.texture_updates_) {
        const ArenaRange data = append(dropped.arena_.data() + u.data.offset, u.data.size);
        updates.push_back(TextureUpdate{u.id, u.mip, data});
    }
    // The moved commands come before this frame's own commands of each kind, so their records go first too.
    texture_creates_.insert(texture_creates_.begin(), dropped.texture_creates_.begin(), dropped.texture_creates_.end());
    texture_updates_.insert(texture_updates_.begin(), updates.begin(), updates.end());
    texture_destroys_.insert(texture_destroys_.begin(), dropped.texture_destroys_.begin(),
                             dropped.texture_destroys_.end());
    const bool begins_frame = !commands_.empty() && commands_.front() == Command::BeginFrame;
    commands_.insert(commands_.begin() + (begins_frame ? 1 : 0), moved.begin(), moved.end());
}

}  // namespace rhi
```

In `libs/rhi/src/frame_queue.cpp`, add `#include <utility>` after `#include <cstdlib>`, and replace:

```cpp
size_t FrameQueue::push(FrameList&& frame) {
    xplat_mutex_lock(lock_);
    size_t dropped_now = 0;
    if (frames_.size() >= capacity_) {
        frames_.pop_front();
        ++dropped_;
        dropped_now = 1;
    }
    frames_.push_back(std::move(frame));
    xplat_cond_signal(arrived_);
    xplat_mutex_unlock(lock_);
    return dropped_now;
}
```

with:

```cpp
size_t FrameQueue::push(FrameList&& frame) {
    xplat_mutex_lock(lock_);
    size_t dropped_now = 0;
    if (frames_.size() >= capacity_) {
        // The oldest frame is not drawn, but its texture commands must still reach the backend (plan ruling R4): they
        // move to the front of the frame that now runs first, which is the pushed one when the queue holds only one.
        FrameList oldest = std::move(frames_.front());
        frames_.pop_front();
        FrameList& next = frames_.empty() ? frame : frames_.front();
        next.absorb_resources(std::move(oldest));
        ++dropped_;
        dropped_now = 1;
    }
    frames_.push_back(std::move(frame));
    xplat_cond_signal(arrived_);
    xplat_mutex_unlock(lock_);
    return dropped_now;
}
```

- [ ] **Step 4: Implement validation, the texture checks, the null backend and the probe statistics**

Replace the whole of `libs/rhi/src/validate.cpp` with:

```cpp
#include <cstring>

#include "rhi/rhi.h"

namespace rhi {
namespace {

bool inside_arena(const FrameList& frame, ArenaRange range) {
    return uint64_t(range.offset) + range.size <= frame.arena().size();
}

uint32_t attribute_size(AttribType type) {
    switch (type) {
        case AttribType::Float1: return 4;
        case AttribType::Float2: return 8;
        case AttribType::Float3: return 12;
        case AttribType::Float4: return 16;
        case AttribType::UByte4Norm: return 4;
    }
    return 0;
}

// Whole triangles and line segments, and enough vertices for a strip (spec M3b §4.2).
bool count_fits(Prim prim, uint32_t count) {
    switch (prim) {
        case Prim::TriangleList: return count > 0 && count % 3 == 0;
        case Prim::TriangleStrip: return count >= 3;
        case Prim::LineList: return count > 0 && count % 2 == 0;
        case Prim::LineStrip: return count >= 2;
        case Prim::PointList: return count >= 1;
    }
    return false;
}

std::string check_layout(const VertexLayout& layout) {
    if (layout.stride == 0) return "Draw with a zero vertex stride";
    if (layout.count > 6) return "Draw layout with more than 6 attributes";
    for (uint8_t i = 0; i < layout.count; ++i) {
        const VertexAttribute& a = layout.attributes[i];
        if (uint32_t(a.offset) + attribute_size(a.type) > layout.stride)
            return "Draw layout attribute past the vertex stride";
        for (uint8_t j = 0; j < i; ++j) {
            if (layout.attributes[j].slot == a.slot) return "Draw layout names an attribute slot twice";
        }
    }
    return {};
}

// Every index the draw uses must name a vertex inside its vertex range, or the GPU would read other arena bytes as
// vertices. The recorder skips such draws itself (reason "range", spec M3b §4.3); this catches a recorder bug.
bool indices_inside_vertices(const FrameList& frame, const DrawCall& d) {
    const uint32_t vertex_count = d.vertices.size / d.layout.stride;
    const uint8_t* first_index = frame.arena().data() + d.indices.offset + size_t(d.first) * 2;
    for (uint32_t i = 0; i < d.count; ++i) {
        uint16_t index;
        std::memcpy(&index, first_index + size_t(i) * 2, 2);
        if (index >= vertex_count) return false;
    }
    return true;
}

std::string check_draw(const FrameList& frame, const DrawCall& d) {
    const std::string layout_error = check_layout(d.layout);
    if (!layout_error.empty()) return layout_error;
    if (d.vertices.size == 0) return "Draw without vertices";
    if (!inside_arena(frame, d.vertices)) return "Draw vertices outside the arena";
    if (!count_fits(d.prim, d.count)) return "Draw count " + std::to_string(d.count) + " does not fit its primitive";
    const uint64_t end = uint64_t(d.first) + d.count;
    if (d.indices.size != 0) {
        if (!inside_arena(frame, d.indices)) return "Draw indices outside the arena";
        if (d.indices.size % 2 != 0) return "Draw indices are not whole 16-bit values";
        if (end > d.indices.size / 2) return "Draw reads past its indices";
        if (!indices_inside_vertices(frame, d)) return "Draw index past its vertices";
    } else if (end > d.vertices.size / d.layout.stride) {
        return "Draw reads past its vertices";
    }
    for (int stage = 0; stage < 2; ++stage) {
        if (program_reads_texture(d.program, stage) && d.textures[stage].texture == 0)
            return "Draw stage " + std::to_string(stage) + " reads a texture but binds none";
    }
    return {};
}

}  // namespace

std::string validate(const FrameList& frame) {
    const std::vector<Command>& c = frame.commands();
    if (c.empty() || c.front() != Command::BeginFrame) return "a frame must start with BeginFrame";
    bool in_pass = false;
    bool presented = false;
    // The i-th command of each kind uses the i-th record of that kind.
    size_t creates = 0, updates = 0, destroys = 0, draws = 0;
    for (size_t i = 1; i < c.size(); ++i) {
        if (presented) return c[i] == Command::Present ? "more than one Present" : "a command after Present";
        switch (c[i]) {
            case Command::BeginFrame: return "BeginFrame after the start";
            case Command::BeginPass:
                if (in_pass) return "BeginPass inside a pass";
                in_pass = true;
                break;
            case Command::EndPass:
                if (!in_pass) return "EndPass without BeginPass";
                in_pass = false;
                break;
            case Command::Present:
                if (in_pass) return "Present inside a pass";
                presented = true;
                break;
            case Command::CreateTexture: {
                const TextureCreate& create = frame.texture_creates()[creates++];
                if (create.id == 0) return "CreateTexture of texture id 0";
                if (create.desc.width == 0 || create.desc.height == 0 || create.desc.mip_levels == 0)
                    return "CreateTexture of texture " + std::to_string(create.id) + " with an empty size";
                break;
            }
            case Command::UpdateTexture: {
                const TextureUpdate& update = frame.texture_updates()[updates++];
                if (update.id == 0) return "UpdateTexture of texture id 0";
                if (update.data.size == 0) return "UpdateTexture without data";
                if (!inside_arena(frame, update.data)) return "UpdateTexture data outside the arena";
                break;
            }
            case Command::DestroyTexture:
                if (frame.texture_destroys()[destroys++] == 0) return "DestroyTexture of texture id 0";
                break;
            case Command::Clear:
                if (!in_pass) return "Clear outside a pass";
                break;
            case Command::Draw: {
                if (!in_pass) return "Draw outside a pass";
                const std::string error = check_draw(frame, frame.draws()[draws++]);
                if (!error.empty()) return error;
                break;
            }
        }
    }
    if (!presented) return "a frame must end with Present";
    return {};
}

}  // namespace rhi
```

Create `libs/rhi/src/texture_table.h`:

```cpp
#pragma once
// The texture checks that need earlier frames (spec M3b §4.2, §4.6). validate() sees one frame; whether an id exists,
// and whether an update fits its level, depend on what earlier frames created. Both backends run this before they
// execute a frame, so they refuse the same frames with the same messages.
#include <string>

#include "rhi/rhi.h"

namespace rhi::detail {

// Walks `frame` in command order: CreateTexture adds an id (one never seen before), DestroyTexture removes a live one,
// an UpdateTexture must name a live id and an existing mip level and carry exactly texture_level_size() bytes, and
// every texture a Draw binds must be live at that point. Returns "" and updates `table`, or the first problem and
// leaves `table` unchanged.
std::string apply_texture_commands(const FrameList& frame, TextureTable& table);

}  // namespace rhi::detail
```

Create `libs/rhi/src/texture_table.cpp`:

```cpp
#include "texture_table.h"

#include <utility>

namespace rhi::detail {
namespace {

std::string texture_name(TextureId id) {
    return "texture " + std::to_string(id);
}

}  // namespace

std::string apply_texture_commands(const FrameList& frame, TextureTable& table) {
    TextureTable next = table;   // committed only when the whole frame is consistent
    size_t creates = 0, updates = 0, destroys = 0, draws = 0;
    for (const Command c : frame.commands()) {
        switch (c) {
            case Command::CreateTexture: {
                const TextureCreate& create = frame.texture_creates()[creates++];
                if (next.alive.count(create.id) != 0)
                    return "CreateTexture of " + texture_name(create.id) + ", which already exists";
                if (next.destroyed.count(create.id) != 0)
                    return "CreateTexture of " + texture_name(create.id) + ", which was destroyed (ids are never reused)";
                next.alive.emplace(create.id, create.desc);
                break;
            }
            case Command::UpdateTexture: {
                const TextureUpdate& update = frame.texture_updates()[updates++];
                const auto it = next.alive.find(update.id);
                if (it == next.alive.end())
                    return "UpdateTexture of " + texture_name(update.id) + ", which does not exist";
                if (update.mip >= it->second.mip_levels)
                    return "UpdateTexture of " + texture_name(update.id) + ": no mip level " + std::to_string(update.mip);
                const uint32_t expected = texture_level_size(it->second, update.mip);
                if (update.data.size != expected) {
                    return "UpdateTexture of " + texture_name(update.id) + " mip " + std::to_string(update.mip) + ": " +
                           std::to_string(update.data.size) + " bytes, expected " + std::to_string(expected);
                }
                break;
            }
            case Command::DestroyTexture: {
                const TextureId id = frame.texture_destroys()[destroys++];
                if (next.alive.erase(id) == 0) return "DestroyTexture of " + texture_name(id) + ", which does not exist";
                next.destroyed.insert(id);
                break;
            }
            case Command::Draw: {
                const DrawCall& draw = frame.draws()[draws++];
                for (const TextureBinding& binding : draw.textures) {
                    if (binding.texture != 0 && next.alive.count(binding.texture) == 0)
                        return "Draw binds " + texture_name(binding.texture) + ", which does not exist";
                }
                break;
            }
            default:
                break;   // the other commands name no texture
        }
    }
    table = std::move(next);
    return {};
}

}  // namespace rhi::detail
```

Replace the whole of `libs/rhi/src/null_backend.cpp` with:

```cpp
#include "rhi/rhi.h"
#include "texture_table.h"

namespace rhi {

bool NullBackend::execute(const FrameList& frame, std::string& err) {
    err = validate(frame);
    if (!err.empty()) return false;
    err = detail::apply_texture_commands(frame, textures_);
    if (!err.empty()) return false;
    ++stats_.frames;
    stats_.passes += frame.pass_count();
    if (frame.pass_count() > 0) stats_.last_clear = frame.pass_clear(frame.pass_count() - 1);
    stats_.last_commands = frame.commands();
    stats_.draws += frame.draws().size();
    stats_.clears += frame.clears().size();
    stats_.texture_uploads += frame.texture_updates().size();
    stats_.textures_alive = textures_.alive.size();
    stats_.last_draws = frame.draws();
    return true;
}

std::unique_ptr<NullBackend> create_null_backend() {
    return std::make_unique<NullBackend>();
}

}  // namespace rhi
```

Create `libs/rhi/src/probe.cpp`:

```cpp
// Frame probe statistics (spec M3b §4.7, M3b-D10).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "rhi/rhi.h"

namespace rhi {
namespace {

// A 0..1 channel as the byte an RGBA8 target stores: clamped, then rounded to nearest.
uint8_t to_byte(float channel) {
    const float clamped = std::min(1.0f, std::max(0.0f, channel));
    return uint8_t(std::lround(clamped * 255.0f));
}

}  // namespace

ProbeResult probe_image(const uint8_t* rgba, uint32_t width, uint32_t height, const float clear_rgba[4]) {
    const uint8_t clear[3] = {to_byte(clear_rgba[0]), to_byte(clear_rgba[1]), to_byte(clear_rgba[2])};
    const size_t pixels = size_t(width) * height;
    std::vector<bool> seen(size_t(1) << 24);   // one flag per 24-bit RGB colour (2 MB)
    size_t differing = 0;
    uint32_t colours = 0;
    for (size_t i = 0; i < pixels; ++i) {
        const uint8_t* p = rgba + i * 4;
        if (p[0] != clear[0] || p[1] != clear[1] || p[2] != clear[2]) ++differing;
        const uint32_t rgb = uint32_t(p[0]) << 16 | uint32_t(p[1]) << 8 | uint32_t(p[2]);
        if (!seen[rgb]) {
            seen[rgb] = true;
            ++colours;
        }
    }
    ProbeResult result{};
    result.differs_percent = pixels == 0 ? 0.0 : 100.0 * double(differing) / double(pixels);
    result.colours = colours;
    return result;
}

std::string format_probe_line(uint64_t frame, const ProbeResult& r, const float clear_rgba[4]) {
    char line[128];
    std::snprintf(line, sizeof line, "probe frame %llu: %.1f%% differs from clear %02x%02x%02x, %u colours",
                  static_cast<unsigned long long>(frame), r.differs_percent, unsigned(to_byte(clear_rgba[0])),
                  unsigned(to_byte(clear_rgba[1])), unsigned(to_byte(clear_rgba[2])), unsigned(r.colours));
    return line;
}

void last_color_clear(const FrameList& frame, float rgba[4]) {
    const float black[4] = {0, 0, 0, 1};
    std::copy(black, black + 4, rgba);
    size_t passes = 0, clears = 0;
    for (const Command c : frame.commands()) {
        const ClearOp* op = nullptr;
        if (c == Command::BeginPass) op = &frame.pass_clear(passes++);
        if (c == Command::Clear) op = &frame.clears()[clears++];
        if (op && op->color) std::copy(op->rgba, op->rgba + 4, rgba);
    }
}

}  // namespace rhi
```

- [ ] **Step 5: Implement the fixed programs**

The HLSL. `fixed_common.hlsli` holds the key values and the interface between the programs; each program declares the
uniform blocks it reads, mirroring the C++ structs. Two `fxc` rules shape the code: SM 5.1 is needed for SDL's
`register(bN, spaceM)` binding model, and with `/WX` an early `return` inside an `if` is refused (X4000 "use of
potentially uninitialized variable"), so every helper ends in a single `return`.

Create `libs/rhi/src/sdlgpu/shaders/fixed_common.hlsli`:

```hlsl
// Shared by rhi's fixed GPU programs (spec M3b §4.4): the values the program key uses and the interface from the
// vertex program to the pixel program.
//
// Each uniform block is declared in the program that reads it and mirrors a C++ struct whose size is static_asserted:
//   VertexUniforms (fixed.vs.hlsl)  rhi::VertexUniforms                    libs/rhi/include/rhi/draw_types.h
//   VertexKey      (fixed.vs.hlsl)  rhi::detail::VertexKeyUniforms         libs/rhi/src/sdlgpu/program_uniforms.h
//   PixelUniforms  (fixed.ps.hlsl)  rhi::PixelUniforms                     libs/rhi/include/rhi/draw_types.h
//   PixelKey       (fixed.ps.hlsl)  rhi::detail::PixelKeyUniforms          libs/rhi/src/sdlgpu/program_uniforms.h
// Registers follow SDL GPU's DXBC binding model (SDL_gpu.h, SDL_CreateGPUShader): vertex-program uniform buffers are
// (b[n], space1); pixel-program textures and samplers are (t[n], space2) and (s[n], space2), uniform buffers
// (b[n], space3). Slot 0 of each program holds its uniforms, slot 1 its key.

#ifndef RHI_FIXED_COMMON_HLSLI
#define RHI_FIXED_COMMON_HLSLI

// The rhi enums' numeric values. static_asserts in libs/rhi/src/sdlgpu/program_uniforms.cpp pin each one.
#define VERTEX_MODE_FIXED_FUNCTION 0      // rhi::VertexMode
#define VERTEX_MODE_PRE_TRANSFORMED 1
#define TEX_SOURCE_UV0 0                  // rhi::TexSource
#define TEX_SOURCE_UV1 1
#define TEX_SOURCE_CAMERA_SPACE_NORMAL 2
#define OP_DISABLE 0                      // rhi::StageOp
#define OP_MODULATE 1
#define OP_SELECT_ARG1 2
#define OP_SELECT_ARG2 3
#define OP_BLEND_TEXTURE_ALPHA 4
#define ARG_TEXTURE 0                     // rhi::StageArg
#define ARG_CURRENT 1
#define ARG_DIFFUSE 2
#define CMP_NEVER 0                       // rhi::CompareFunc
#define CMP_LESS 1
#define CMP_EQUAL 2
#define CMP_LESS_EQUAL 3
#define CMP_GREATER 4
#define CMP_NOT_EQUAL 5
#define CMP_GREATER_EQUAL 6
#define CMP_ALWAYS 7

// What the vertex program hands the pixel program, interpolated per pixel.
struct Interpolants {
    float4 diffuse : TEXCOORD0;
    float4 specular : TEXCOORD1;
    float2 uv0 : TEXCOORD2;      // stage 0's texture coordinates
    float2 uv1 : TEXCOORD3;      // stage 1's
    float4 position : SV_Position;
};

#endif
```

Create `libs/rhi/src/sdlgpu/shaders/fixed.vs.hlsl`:

```hlsl
// rhi's fixed vertex program (spec M3b §4.4, M3b-D3). One program serves every draw: the ProgramKey arrives as the
// small integer block VertexKey and the program branches on it. The branches depend only on uniforms, so every vertex
// of a draw takes the same path.
//   FixedFunction:  position x WORLD·VIEW·PROJECTION; per stage, UVs from UV set 0 or 1 or from camera-space-normal
//                   texgen, optionally x the stage's texture matrix; D3D lighting with one directional light.
//   PreTransformed: clip-space position, colours and UVs pass through. These are XYZRHW vertices and the
//                   interpreter's output, both already in clip space (plan rulings R5, R7).
#include "fixed_common.hlsli"

// Mirrors rhi::VertexUniforms. row_major: D3D matrices are row-major and multiply row vectors (v * M).
cbuffer VertexUniforms : register(b0, space1) {
    row_major float4x4 world_view_proj;   // object space to clip space
    row_major float4x4 world_view;        // the normal matrix: camera-space normal = (n, 0) * world_view
    row_major float4x4 tex_matrix[2];     // stage n's texture matrix
    float4 light_direction;               // light 0, camera space, normalised, pointing away from the light
    float4 light_diffuse;                 // light 0's Diffuse
    float4 light_ambient;                 // light 0's Ambient x material Ambient
    float4 material_diffuse;              // material Diffuse; its alpha is the lit alpha
    float4 material_emissive;             // material Emissive
    float4 ambient;                       // render state AMBIENT x material Ambient
};

// Mirrors rhi::detail::VertexKeyUniforms.
cbuffer VertexKey : register(b1, space1) {
    int4 vertex_key0;   // x vertex mode, y lighting (0/1), z stage 0's TexSource, w stage 1's TexSource
    int4 vertex_key1;   // x stage 0 uses its texture matrix, y stage 1 does, z diffuse is a D3DCOLOR, w specular is
};

// One input per rhi::AttribSlot, at location = the slot's value. SDL's Direct3D 12 backend names every vertex input
// TEXCOORD<location> (SDL_gpu.h, SDL_CreateGPUShader). The sdlgpu backend feeds an attribute the draw's layout lacks
// from a one-element buffer of defaults: position (0,0,0,1), normal 0, diffuse opaque white, specular 0, UVs (0,0,0,1).
// The input assembler widens narrower formats to (x,0,0,1), (x,y,0,1) or (x,y,z,1).
struct VertexInput {
    float4 position : TEXCOORD0;
    float4 normal : TEXCOORD1;
    float4 diffuse : TEXCOORD2;
    float4 specular : TEXCOORD3;
    float4 uv0 : TEXCOORD4;
    float4 uv1 : TEXCOORD5;
};

// A D3DCOLOR is stored as bytes B, G, R, A; read as UBYTE4_NORM it arrives as (x = B, y = G, z = R, w = A).
float4 vertex_color(float4 value, int is_d3dcolor) {
    return is_d3dcolor != 0 ? value.zyxw : value;
}

// D3D's lit diffuse colour for one directional light (spec M3b §4.4, facts §8):
//   saturate(Emissive + AMBIENT*Ma + La*Ma + max(0, N . -L) * Ld * Md), alpha = Md.a.
// The products that do not depend on the vertex arrive precomputed in `ambient` and `light_ambient`.
// NORMALIZENORMALS is 0 in this game (facts §8), so the normal is used as transformed, as D3D does.
float4 lit_diffuse(float3 camera_normal) {
    float n_dot_l = max(0.0, dot(camera_normal, -light_direction.xyz));
    float3 rgb = material_emissive.rgb + ambient.rgb + light_ambient.rgb
               + n_dot_l * light_diffuse.rgb * material_diffuse.rgb;
    return float4(saturate(rgb), saturate(material_diffuse.a));
}

// One stage's texture coordinates. Camera-space-normal texgen gives (nx, ny, nz, 1). With a texture matrix, D3D
// treats 2D coordinates as (u, v, 1, 0), so the matrix's third row translates them (the D3D convention wined3d also
// models; this game uses texture matrices only with texgen, facts §8). xd3d8 passes the stage's texture matrix as the
// game set it. The stage reads two coordinates (D3DTTFF_COUNT2, the only count the game uses: facts §7).
float2 stage_coordinates(int source, int use_matrix, float4x4 stage_matrix, VertexInput input, float3 camera_normal) {
    float4 coordinates;
    if (source == TEX_SOURCE_CAMERA_SPACE_NORMAL) {
        coordinates = float4(camera_normal, 1.0);
    } else {
        float4 uv = source == TEX_SOURCE_UV1 ? input.uv1 : input.uv0;
        coordinates = use_matrix != 0 ? float4(uv.xy, 1.0, 0.0) : uv;
    }
    if (use_matrix != 0) coordinates = mul(coordinates, stage_matrix);
    return coordinates.xy;
}

// A pre-transformed stage's coordinates: the UV set its key names. The recorders put stage n's coordinates in set n
// and key {UV0, UV1} (plan ruling R8), so this is a pass-through for every draw xd3d8 records.
float2 pre_transformed_uv(int source, VertexInput input) {
    return source == TEX_SOURCE_UV1 ? input.uv1.xy : input.uv0.xy;
}

// Pre-transformed vertices are already in clip space, with their final colours and UVs.
Interpolants pre_transformed(VertexInput input) {
    Interpolants output;
    output.position = input.position;
    output.diffuse = vertex_color(input.diffuse, vertex_key1.z);
    output.specular = vertex_color(input.specular, vertex_key1.w);
    output.uv0 = pre_transformed_uv(vertex_key0.z, input);
    output.uv1 = pre_transformed_uv(vertex_key0.w, input);
    return output;
}

Interpolants fixed_function(VertexInput input) {
    Interpolants output;
    float3 camera_normal = mul(float4(input.normal.xyz, 0.0), world_view).xyz;
    output.position = mul(float4(input.position.xyz, 1.0), world_view_proj);
    // A lit vertex takes the lit diffuse; its specular is 0, because SPECULARENABLE is 0 on every lit draw (facts §8).
    bool lit = vertex_key0.y != 0;
    output.diffuse = lit ? lit_diffuse(camera_normal) : vertex_color(input.diffuse, vertex_key1.z);
    output.specular = lit ? float4(0.0, 0.0, 0.0, 0.0) : vertex_color(input.specular, vertex_key1.w);
    output.uv0 = stage_coordinates(vertex_key0.z, vertex_key1.x, tex_matrix[0], input, camera_normal);
    output.uv1 = stage_coordinates(vertex_key0.w, vertex_key1.y, tex_matrix[1], input, camera_normal);
    return output;
}

Interpolants main(VertexInput input) {
    Interpolants output;
    if (vertex_key0.x == VERTEX_MODE_PRE_TRANSFORMED) {
        output = pre_transformed(input);
    } else {
        output = fixed_function(input);
    }
    return output;
}
```

Create `libs/rhi/src/sdlgpu/shaders/fixed.ps.hlsl`:

```hlsl
// rhi's fixed pixel program (spec M3b §4.4, M3b-D3): up to two texture stages, each op(arg1, arg2) on colour and on
// alpha, then the alpha test. The ProgramKey arrives as the integer block PixelKey; the branches depend only on
// uniforms, so every pixel of a draw takes the same path.
#include "fixed_common.hlsli"

// Mirrors rhi::PixelUniforms.
cbuffer PixelUniforms : register(b0, space3) {
    float alpha_ref;          // ALPHAREF / 255
    float3 pixel_padding;
};

// Mirrors rhi::detail::PixelKeyUniforms.
cbuffer PixelKey : register(b1, space3) {
    int4 stage_color[2];      // per stage: x op, y arg1, z arg2
    int4 stage_alpha[2];      // the same for alpha
    int4 alpha_test;          // x the alpha function (CMP_ALWAYS = alpha test off)
};

// Stage n samples texture n with sampler n. A stage without a texture gets the backend's 1x1 opaque white texture.
Texture2D stage_texture0 : register(t0, space2);
Texture2D stage_texture1 : register(t1, space2);
SamplerState stage_sampler0 : register(s0, space2);
SamplerState stage_sampler1 : register(s1, space2);

// Each helper below ends in a single return: fxc reports early returns from inside an `if` as "use of potentially
// uninitialized variable" (X4000), which /WX makes an error.
float4 stage_argument(int argument, float4 texel, float4 current, float4 diffuse) {
    float4 value = diffuse;   // ARG_DIFFUSE
    if (argument == ARG_TEXTURE) value = texel;
    if (argument == ARG_CURRENT) value = current;
    return value;
}

// D3DTOP semantics (spec M3b §4.3; Xbox numbering in facts §7): MODULATE arg1*arg2, SELECTARG1 arg1, SELECTARG2 arg2,
// BLENDTEXTUREALPHA arg1*At + arg2*(1 - At), where At is the alpha of this stage's texture.
float4 stage_operation(int operation, float4 arg1, float4 arg2, float texel_alpha) {
    float4 result = lerp(arg2, arg1, texel_alpha);   // OP_BLEND_TEXTURE_ALPHA
    if (operation == OP_MODULATE) result = arg1 * arg2;
    if (operation == OP_SELECT_ARG1) result = arg1;
    if (operation == OP_SELECT_ARG2) result = arg2;
    return result;
}

// One stage. Colour and alpha have their own op and arguments; a disabled alpha op keeps CURRENT's alpha.
float4 run_stage(int4 color_key, int4 alpha_key, float4 texel, float4 current, float4 diffuse) {
    float4 color = stage_operation(color_key.x, stage_argument(color_key.y, texel, current, diffuse),
                                   stage_argument(color_key.z, texel, current, diffuse), texel.a);
    float alpha = current.a;
    if (alpha_key.x != OP_DISABLE) {
        alpha = stage_operation(alpha_key.x, stage_argument(alpha_key.y, texel, current, diffuse),
                                stage_argument(alpha_key.z, texel, current, diffuse), texel.a).a;
    }
    return float4(color.rgb, alpha);
}

// The alpha test, in place of the fixed-function one SDL GPU lacks (spec M3b §4.2). It compares 0-255 values, the
// precision of ALPHAREF, which D3D defines as a byte.
bool passes_alpha_test(float alpha) {
    float value = round(saturate(alpha) * 255.0);
    float reference = round(alpha_ref * 255.0);
    int function = alpha_test.x;
    bool passes = true;   // CMP_ALWAYS
    if (function == CMP_NEVER) passes = false;
    if (function == CMP_LESS) passes = value < reference;
    if (function == CMP_EQUAL) passes = value == reference;
    if (function == CMP_LESS_EQUAL) passes = value <= reference;
    if (function == CMP_GREATER) passes = value > reference;
    if (function == CMP_NOT_EQUAL) passes = value != reference;
    if (function == CMP_GREATER_EQUAL) passes = value >= reference;
    return passes;
}

float4 main(Interpolants input) : SV_Target0 {
    // Both stages sample before any branch, so the derivative-based mip selection is never inside flow control.
    float4 texel0 = stage_texture0.Sample(stage_sampler0, input.uv0);
    float4 texel1 = stage_texture1.Sample(stage_sampler1, input.uv1);
    // CURRENT on stage 0 is DIFFUSE (0x00197EF0; facts §7). A Disable colour op ends the chain.
    float4 current = input.diffuse;
    if (stage_color[0].x != OP_DISABLE) {
        current = run_stage(stage_color[0], stage_alpha[0], texel0, current, input.diffuse);
        if (stage_color[1].x != OP_DISABLE) {
            current = run_stage(stage_color[1], stage_alpha[1], texel1, current, input.diffuse);
        }
    }
    if (!passes_alpha_test(current.a)) discard;
    return saturate(current);
}
```

The embedding script, run by CMake after `fxc`:

Create `libs/rhi/cmake/embed_shaders.cmake`:

```cmake
# Writes the fixed GPU programs (spec M3b §4.4, M3b-D3) into a C++ header as byte arrays, so the binary carries them
# and no compiled shader is committed. libs/rhi/CMakeLists.txt runs it after fxc:
#   cmake -DVS=<vertex .dxbc> -DPS=<pixel .dxbc> -DOUT=<header> -P embed_shaders.cmake

# Appends `name` = the bytes of `file` to the variable `header`, 16 bytes a line. CMake's regular expressions have no
# {n} repetition, so the lines are cut with SUBSTRING: 16 bytes are 32 hex digits.
function(append_byte_array name file)
  file(READ "${file}" hex HEX)
  string(LENGTH "${hex}" hex_length)
  if(hex_length EQUAL 0)
    message(FATAL_ERROR "embed_shaders.cmake: ${file} is empty")
  endif()
  string(APPEND header "inline constexpr unsigned char ${name}[] = {\n")
  set(offset 0)
  while(offset LESS hex_length)
    string(SUBSTRING "${hex}" ${offset} 32 line)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," line "${line}")
    string(APPEND header "    ${line}\n")
    math(EXPR offset "${offset} + 32")
  endwhile()
  string(APPEND header "};\n")
  set(header "${header}" PARENT_SCOPE)
endfunction()

foreach(input VS PS OUT)
  if(NOT DEFINED ${input})
    message(FATAL_ERROR "embed_shaders.cmake needs -D${input}=<path>")
  endif()
endforeach()

set(header "// Generated by libs/rhi/cmake/embed_shaders.cmake from fxc's output. Do not edit.\n#pragma once\n\n")
string(APPEND header "namespace rhi::generated {\n\n")
append_byte_array(kFixedVertexShader "${VS}")
append_byte_array(kFixedPixelShader "${PS}")
string(APPEND header "\n}  // namespace rhi::generated\n")
file(WRITE "${OUT}" "${header}")
```

How the key reaches the programs, and the blobs:

Create `libs/rhi/src/sdlgpu/program_uniforms.h`:

```cpp
#pragma once
// How a ProgramKey reaches the fixed GPU programs (spec M3b §4.4). The programs have no compile-time variants: they
// branch on these small integer blocks, which the backend pushes as uniform slot 1 of each program (slot 0 holds
// VertexUniforms or PixelUniforms). HLSL mirrors: cbuffer VertexKey in shaders/fixed.vs.hlsl and cbuffer PixelKey in
// shaders/fixed.ps.hlsl. Every value is the rhi enum's numeric value; program_uniforms.cpp pins them to the
// #defines in shaders/fixed_common.hlsli.
#include <cstdint>

#include "rhi/rhi.h"

namespace rhi::detail {

struct VertexKeyUniforms {
    int32_t vertex_mode = 0;           // VertexMode
    int32_t lighting = 0;              // 1: light the vertex (FixedFunction only)
    int32_t tex_source[2] = {0, 0};    // TexSource of stage 0 and stage 1
    int32_t tex_matrix[2] = {0, 0};    // 1: multiply stage n's coordinates by VertexUniforms::tex_matrix[n]
    int32_t diffuse_bgra = 0;          // 1: the diffuse attribute is a D3DCOLOR (UByte4Norm: bytes B, G, R, A)
    int32_t specular_bgra = 0;         // 1: the specular attribute is
};
static_assert(sizeof(VertexKeyUniforms) == 32, "two int4 registers");

struct PixelKeyUniforms {
    int32_t stage_color[2][4] = {};    // per stage: op, arg1, arg2, unused. An inactive stage is all 0 (Disable)
    int32_t stage_alpha[2][4] = {};
    int32_t alpha_test[4] = {};        // CompareFunc, then unused
};
static_assert(sizeof(PixelKeyUniforms) == 80, "five int4 registers");

VertexKeyUniforms vertex_key_uniforms(const ProgramKey& key, const VertexLayout& layout);
PixelKeyUniforms pixel_key_uniforms(const ProgramKey& key);

}  // namespace rhi::detail
```

Create `libs/rhi/src/sdlgpu/program_uniforms.cpp`:

```cpp
#include "sdlgpu/program_uniforms.h"

namespace rhi::detail {

// The HLSL programs compare these blocks against #defines in shaders/fixed_common.hlsli; these pin the values.
static_assert(int(VertexMode::FixedFunction) == 0 && int(VertexMode::PreTransformed) == 1, "VERTEX_MODE_*");
static_assert(int(TexSource::UV0) == 0 && int(TexSource::UV1) == 1 && int(TexSource::CameraSpaceNormal) == 2,
              "TEX_SOURCE_*");
static_assert(int(StageOp::Disable) == 0 && int(StageOp::Modulate) == 1 && int(StageOp::SelectArg1) == 2 &&
                  int(StageOp::SelectArg2) == 3 && int(StageOp::BlendTextureAlpha) == 4,
              "OP_*");
static_assert(int(StageArg::Texture) == 0 && int(StageArg::Current) == 1 && int(StageArg::Diffuse) == 2, "ARG_*");
static_assert(int(CompareFunc::Never) == 0 && int(CompareFunc::Less) == 1 && int(CompareFunc::Equal) == 2 &&
                  int(CompareFunc::LessEqual) == 3 && int(CompareFunc::Greater) == 4 &&
                  int(CompareFunc::NotEqual) == 5 && int(CompareFunc::GreaterEqual) == 6 &&
                  int(CompareFunc::Always) == 7,
              "CMP_*");

namespace {

// A D3DCOLOR attribute arrives as UByte4Norm (rhi's rule, draw_types.h); a float colour does not need reordering.
bool is_d3dcolor(const VertexLayout& layout, AttribSlot slot) {
    for (uint8_t i = 0; i < layout.count && i < 6; ++i) {
        if (layout.attributes[i].slot == slot) return layout.attributes[i].type == AttribType::UByte4Norm;
    }
    return false;
}

}  // namespace

VertexKeyUniforms vertex_key_uniforms(const ProgramKey& key, const VertexLayout& layout) {
    VertexKeyUniforms u;
    u.vertex_mode = int32_t(key.vertex);
    // Only fixed-function vertices are lit. Pre-transformed ones are XYZRHW vertices, which the XDK's pass-through
    // program never lights, or interpreter output, whose colours the vertex program already computed (facts §1, §8).
    u.lighting = key.vertex == VertexMode::FixedFunction && key.lighting ? 1 : 0;
    for (int stage = 0; stage < 2; ++stage) {
        u.tex_source[stage] = int32_t(key.tex_source[stage]);
        u.tex_matrix[stage] = key.tex_matrix[stage] ? 1 : 0;
    }
    u.diffuse_bgra = is_d3dcolor(layout, AttribSlot::Diffuse) ? 1 : 0;
    u.specular_bgra = is_d3dcolor(layout, AttribSlot::Specular) ? 1 : 0;
    return u;
}

PixelKeyUniforms pixel_key_uniforms(const ProgramKey& key) {
    PixelKeyUniforms u;
    for (int stage = 0; stage < 2; ++stage) {
        if (!program_stage_active(key, stage)) break;   // a Disable stage ends the chain; the rest stay 0 (Disable)
        const StageKey& s = key.stages[stage];
        u.stage_color[stage][0] = int32_t(s.color_op);
        u.stage_color[stage][1] = int32_t(s.color_arg1);
        u.stage_color[stage][2] = int32_t(s.color_arg2);
        u.stage_alpha[stage][0] = int32_t(s.alpha_op);
        u.stage_alpha[stage][1] = int32_t(s.alpha_arg1);
        u.stage_alpha[stage][2] = int32_t(s.alpha_arg2);
    }
    u.alpha_test[0] = int32_t(key.alpha_test);
    return u;
}

}  // namespace rhi::detail
```

Create `libs/rhi/src/sdlgpu/fixed_programs.h`:

```cpp
#pragma once
// The fixed GPU programs (spec M3b §4.4, M3b-D3): DXBC shader model 5.1 that fxc compiles from shaders/*.hlsl at
// build time (libs/rhi/CMakeLists.txt), embedded in the binary through the generated header fixed_shaders.h.
#include <cstddef>
#include <cstdint>

namespace rhi::detail {

struct ShaderBlob {
    const uint8_t* data;
    size_t size;
};
ShaderBlob fixed_vertex_program();
ShaderBlob fixed_pixel_program();

// What the programs declare, which SDL_CreateGPUShader must be told (SDL_gpu.h, SDL_CreateGPUShader).
constexpr uint32_t kFixedVertexUniformBuffers = 2;   // b0 VertexUniforms, b1 VertexKey (space1)
constexpr uint32_t kFixedPixelUniformBuffers = 2;    // b0 PixelUniforms, b1 PixelKey (space3)
constexpr uint32_t kFixedPixelSamplers = 2;          // t0/s0 and t1/s1 (space2): stage 0 and stage 1

}  // namespace rhi::detail
```

Create `libs/rhi/src/sdlgpu/fixed_programs.cpp`:

```cpp
#include "sdlgpu/fixed_programs.h"

#include "fixed_shaders.h"   // generated in the build tree by libs/rhi/cmake/embed_shaders.cmake

namespace rhi::detail {

ShaderBlob fixed_vertex_program() {
    return ShaderBlob{generated::kFixedVertexShader, sizeof generated::kFixedVertexShader};
}

ShaderBlob fixed_pixel_program() {
    return ShaderBlob{generated::kFixedPixelShader, sizeof generated::kFixedPixelShader};
}

}  // namespace rhi::detail
```

Replace the whole of `libs/rhi/CMakeLists.txt` with:

```cmake
# The render interface (umbrella spec §9.1; spec M3a §4.2, M3b §4.2): portable C++17 over xplat.
add_library(rhi STATIC
  src/frame_list.cpp
  src/validate.cpp
  src/frame_queue.cpp
  src/null_backend.cpp
  src/draw_types.cpp
  src/texture_table.cpp
  src/probe.cpp
  src/sdlgpu/sdlgpu_backend.cpp
  src/sdlgpu/program_uniforms.cpp
  src/sdlgpu/fixed_programs.cpp)
target_include_directories(rhi PUBLIC include PRIVATE src)
target_compile_features(rhi PUBLIC cxx_std_17)
target_link_libraries(rhi PUBLIC xplat)
target_link_libraries(rhi PRIVATE SDL3::SDL3-static)

# The fixed GPU programs (spec M3b §4.4, M3b-D3): HLSL compiled at build time by the Windows SDK's fxc to DXBC shader
# model 5.1, then embedded as byte arrays in a generated header, so no compiled shader is committed. The developer
# shell (scripts/build.ps1, or an IDE's Visual Studio environment) puts the SDK's bin folder on PATH and sets
# WindowsSdkVerBinPath (risk M3b-R6).
find_program(JSRF_FXC fxc
  HINTS "$ENV{WindowsSdkVerBinPath}x64" "$ENV{WindowsSdkVerBinPath}x86"
  DOC "fxc.exe, the HLSL compiler of the Windows SDK")
if(NOT JSRF_FXC)
  message(FATAL_ERROR "fxc.exe (the HLSL compiler) was not found. It ships with the Windows SDK: install the "
    "Windows SDK component of Visual Studio or of the Build Tools, then build from their developer shell "
    "(scripts/build.ps1 enters it).")
endif()

set(rhi_shader_dir ${CMAKE_CURRENT_SOURCE_DIR}/src/sdlgpu/shaders)
set(rhi_generated_dir ${CMAKE_CURRENT_BINARY_DIR}/generated)
file(MAKE_DIRECTORY ${rhi_generated_dir})

# One fxc run. /T: the profile. /E main: the entry point. /WX: a shader warning fails the build like a C++ one
# (AGENTS.md: output stays warning-free). /Fo: the compiled DXBC.
function(rhi_compile_hlsl profile source output)
  add_custom_command(
    OUTPUT ${output}
    COMMAND ${JSRF_FXC} /nologo /WX /T ${profile} /E main /I ${rhi_shader_dir} /Fo ${output} ${source}
    DEPENDS ${source} ${rhi_shader_dir}/fixed_common.hlsli
    COMMENT "fxc ${profile} ${source}"
    VERBATIM)
endfunction()
rhi_compile_hlsl(vs_5_1 ${rhi_shader_dir}/fixed.vs.hlsl ${rhi_generated_dir}/fixed.vs.dxbc)
rhi_compile_hlsl(ps_5_1 ${rhi_shader_dir}/fixed.ps.hlsl ${rhi_generated_dir}/fixed.ps.dxbc)
add_custom_command(
  OUTPUT ${rhi_generated_dir}/fixed_shaders.h
  COMMAND ${CMAKE_COMMAND} -DVS=${rhi_generated_dir}/fixed.vs.dxbc -DPS=${rhi_generated_dir}/fixed.ps.dxbc
          -DOUT=${rhi_generated_dir}/fixed_shaders.h -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_shaders.cmake
  DEPENDS ${rhi_generated_dir}/fixed.vs.dxbc ${rhi_generated_dir}/fixed.ps.dxbc
          ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_shaders.cmake
  COMMENT "Embedding the fixed GPU programs"
  VERBATIM)
# Listing the header as a source makes the target depend on it, so it is generated before fixed_programs.cpp compiles.
target_sources(rhi PRIVATE ${rhi_generated_dir}/fixed_shaders.h)
target_include_directories(rhi PRIVATE ${rhi_generated_dir})
```

`fxc` prints `compilation object save succeeded; see <file>` for each program it compiles. That is its success message,
not a warning, and no `fxc` option silences it.

- [ ] **Step 6: Run the tests and see them pass**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug
```

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```

Expected: both builds are warning-free (the two `fxc` success lines aside) and ctest reports `100% tests passed`. To run
only this task's cases:

```powershell
& "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_tests.exe" --test-case="FrameList*,absorb_resources*,validate*,the null backend*,FrameQueue*,probe_image*,format_probe_line*,last_color_clear*,texture_level_size*,pixel stages*,cache keys*,the fixed programs*,vertex_key_uniforms*,pixel_key_uniforms*"
```

Expected: `[doctest] Status: SUCCESS!`, 32 test cases.

- [ ] **Step 7: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/rhi/include/rhi/rhi.h libs/rhi/include/rhi/draw_types.h libs/rhi/src/draw_types.cpp libs/rhi/src/frame_list.cpp libs/rhi/src/validate.cpp libs/rhi/src/texture_table.h libs/rhi/src/texture_table.cpp libs/rhi/src/null_backend.cpp libs/rhi/src/frame_queue.cpp libs/rhi/src/probe.cpp libs/rhi/src/sdlgpu/program_uniforms.h libs/rhi/src/sdlgpu/program_uniforms.cpp libs/rhi/src/sdlgpu/fixed_programs.h libs/rhi/src/sdlgpu/fixed_programs.cpp libs/rhi/src/sdlgpu/shaders libs/rhi/cmake/embed_shaders.cmake libs/rhi/CMakeLists.txt tests/rhi/rhi_test_helpers.h tests/rhi/test_frame_commands.cpp tests/rhi/test_validate_draws.cpp tests/rhi/test_null_backend_textures.cpp tests/rhi/test_probe.cpp tests/rhi/test_draw_types.cpp tests/rhi/test_fixed_programs.cpp tests/rhi/test_frame_queue.cpp tests/CMakeLists.txt
git -c user.email="jaylon@kobo.io" commit -m "rhi: M3b command set, validation, texture checks, null backend stats, probe statistics, fixed GPU programs" -m "FrameList gains the arena, texture commands, clears and self-describing draws (plan ruling R1), and absorb_resources, which FrameQueue uses so a dropped frame's texture commands still reach the backend (ruling R4). validate() checks the new commands within a frame; apply_texture_commands checks what needs earlier frames, for both backends. The fixed vertex and pixel programs are HLSL compiled by the Windows SDK's fxc to DXBC SM 5.1 and embedded through a generated header (spec M3b-D3); the ProgramKey reaches them as integer uniform blocks, so there are no compile-time variants." -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

---

### Task 3: SDL GPU execution, the frame probe, `--probe-frames` and `--probe-dir`

Spec §4.2 (the sdlgpu backend, amended by Task 1 for rulings R2 and R3), §4.7 (the frame probe and the host options),
M3b-D3 (a DXBC-only device, which pins Direct3D 12) and M3b-D10; plan rulings R1, R2 and R3. The backend now runs the
whole M3b command set:
- every frame renders into an offscreen 640×480 RGBA8 back buffer with a depth-stencil texture of the same size
  (D24S8, or D32F-S8 if the device lacks D24S8), which is then blitted to the swapchain (R2);
- one copy pass per frame uploads the arena (vertices and indices, used in place by the draws) and every texture
  level the frame updates, before the render passes (R3); destroyed textures are released after submission;
- draws bind a cached pipeline per (PipelineState with the stencil reference zeroed, VertexLayout, primitive), a
  cached sampler per `Sampler`, the arena buffer at their ranges' offsets, the defaults buffer for missing
  attributes, their textures (a 1×1 white texture for an empty stage) and their four uniform blocks;
- a `Clear` inside a pass ends the SDL render pass and begins another whose load ops clear what the clear names and
  keep (LOAD) the rest; SDL GPU clears only as a render pass begins;
- at a probe frame the back buffer is downloaded, the submission waits on a fence, and the probe line is logged
  through `SdlGpuOptions::log`, with `frame_<n>.bmp` written to `probe_dir` when one is given.

The host gets `--probe-frames` and `--probe-dir` and passes them through `rhi::SdlGpuOptions`. Nothing the game draws
reaches the backend yet (xd3d8 records draws from Task 7), so a boot still shows only clear colours, and its probes
report 0%.

**Files:**
- Create: `libs/rhi/src/sdlgpu/gpu_formats.h`, `libs/rhi/src/sdlgpu/gpu_formats.cpp`,
  `libs/rhi/src/sdlgpu/pipeline_cache.h`, `libs/rhi/src/sdlgpu/pipeline_cache.cpp`,
  `libs/rhi/src/sdlgpu/sampler_cache.h`, `libs/rhi/src/sdlgpu/sampler_cache.cpp`,
  `libs/rhi/src/sdlgpu/texture_store.h`, `libs/rhi/src/sdlgpu/texture_store.cpp`,
  `libs/rhi/src/sdlgpu/frame_upload.h`, `libs/rhi/src/sdlgpu/frame_upload.cpp`,
  `libs/rhi/src/sdlgpu/render_target.h`, `libs/rhi/src/sdlgpu/render_target.cpp`,
  `libs/rhi/src/sdlgpu/fixed_resources.h`, `libs/rhi/src/sdlgpu/fixed_resources.cpp`,
  `libs/rhi/src/sdlgpu/frame_probe.h`, `libs/rhi/src/sdlgpu/frame_probe.cpp`, `tests/rhi/test_sdlgpu_mapping.cpp`
- Modify: `libs/rhi/include/rhi/rhi.h`, `libs/rhi/src/sdlgpu/sdlgpu_backend.cpp` (rewritten),
  `libs/rhi/CMakeLists.txt`, `host/cli.h`, `host/cli.cpp`, `host/boot.cpp`, `tests/rhi/test_sdlgpu.cpp` (rewritten),
  `tests/host/test_log_cli.cpp`, `tests/CMakeLists.txt`, `README.md`

**Interfaces:**
- Consumes: Task 2's `FrameList` commands and records, `validate`, `detail::TextureTable`,
  `detail::apply_texture_commands`, `texture_level_size`, `last_color_clear`, `probe_image`, `format_probe_line`,
  `detail::vertex_key_uniforms`, `detail::pixel_key_uniforms`, `detail::fixed_vertex_program`,
  `detail::fixed_pixel_program`.
- Produces:
  ```cpp
  namespace rhi {
  struct SdlGpuOptions {
      std::vector<uint64_t> probe_frames;   // a listed frame the FrameQueue dropped is probed at the next executed frame
      std::string probe_dir;                // "" = do not save images
      std::function<void(const std::string&)> log;
  };
  std::unique_ptr<Backend> create_sdlgpu_backend(xplat_window* window, const SdlGpuOptions& options, std::string& err);
  }
  namespace host { struct Options { /* + */ std::vector<uint64_t> probe_frames; std::string probe_dir; }; }
  // Log lines: "rhi: SDL GPU device direct3d12" (always Direct3D 12 now);
  //            "probe frame <n>: <p>% differs from clear <rrggbb>, <k> colours".
  // Errors: "--probe-frames needs a comma-separated list of frame numbers", "--probe-dir: folder does not exist".
  ```

- [ ] **Step 1: Write the failing tests**

The GPU tests read what a frame drew through the probe: its log line, and the BMP it saves. Each skips on a machine
without Direct3D 12, as M3a's test did. Replace the whole of `tests/rhi/test_sdlgpu.cpp` with:

```cpp
// The SDL GPU backend (spec M3a-D3, M3b §4.2, §4.7) on a real, hidden window. A machine without Direct3D 12 cannot
// create the device (risk M3b-R5); each test then reports why and skips instead of failing. The frame probe is how
// these tests see what was drawn: its log line, and the BMP it saves.
#include <SDL3/SDL.h>
#include <doctest/doctest.h>
#include <rhi/rhi.h>
#include <xplat/xplat.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "rhi_test_helpers.h"

namespace {

// A hidden window and the SDL GPU backend on it. `lines` collects what the backend logs (the probe lines).
struct GpuFixture {
    xplat_window* window = nullptr;
    std::unique_ptr<rhi::Backend> backend;
    std::vector<std::string> lines;

    explicit GpuFixture(rhi::SdlGpuOptions options = {}) {
        window = xplat_window_create("jsrf sdlgpu test", 64, 64, 1);
        REQUIRE_MESSAGE(window, xplat_last_error());
        options.log = [this](const std::string& line) { lines.push_back(line); };
        std::string err;
        backend = rhi::create_sdlgpu_backend(window, options, err);
        if (!backend) MESSAGE("SDL GPU unavailable, skipping: " << err);
    }
    ~GpuFixture() {
        backend.reset();
        xplat_window_destroy(window);
    }
    GpuFixture(const GpuFixture&) = delete;
    GpuFixture& operator=(const GpuFixture&) = delete;

    void run(const rhi::FrameList& frame) {
        std::string err;
        CHECK_MESSAGE(backend->execute(frame, err), err);
    }
};

rhi::ClearOp color_clear(float r, float g, float b) {
    rhi::ClearOp clear;
    clear.color = true;
    clear.rgba[0] = r;
    clear.rgba[1] = g;
    clear.rgba[2] = b;
    clear.depth = true;
    clear.stencil = true;
    return clear;
}

// A frame: `before` records ahead of the pass (texture commands), `inside` within a pass that begins with `clear`.
template <typename Before, typename Inside>
rhi::FrameList frame(uint64_t n, const rhi::ClearOp& clear, Before before, Inside inside) {
    rhi::FrameList f;
    f.begin_frame(n);
    before(f);
    f.begin_pass(rhi::Target::Backbuffer, clear);
    inside(f);
    f.end_pass();
    f.present();
    return f;
}

void nothing(rhi::FrameList&) {}

// A fresh folder for saved probe images, removed when the test ends.
struct TempDir {
    std::filesystem::path path;
    explicit TempDir(const char* name) {
        path = std::filesystem::temp_directory_path() / (std::string(name) + "_" + std::to_string(SDL_GetTicksNS()));
        std::filesystem::create_directories(path);
    }
    ~TempDir() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

// The RGB of pixel (x, y) of a saved probe image.
struct Rgb {
    int r, g, b;
};
Rgb bmp_pixel(const std::filesystem::path& file, int x, int y) {
    SDL_Surface* surface = SDL_LoadBMP(file.string().c_str());
    REQUIRE_MESSAGE(surface, SDL_GetError());
    Uint8 r = 0, g = 0, b = 0, a = 0;
    CHECK(SDL_ReadSurfacePixel(surface, x, y, &r, &g, &b, &a));
    SDL_DestroySurface(surface);
    return Rgb{r, g, b};
}

}  // namespace

TEST_CASE("the SDL GPU backend clears and presents frames to a window, on Direct3D 12") {
    GpuFixture gpu;
    if (!gpu.backend) return;
    CHECK(std::string(gpu.backend->name()) == "direct3d12");   // DXBC only pins Direct3D 12 (spec M3b-D3)
    for (uint64_t n = 1; n <= 3; ++n) gpu.run(frame(n, color_clear(0, 0.25f * float(n), 0), nothing, nothing));
    rhi::FrameList bad;
    bad.present();
    std::string err;
    CHECK_FALSE(gpu.backend->execute(bad, err));   // validation runs before the GPU sees anything
    CHECK(err == "a frame must start with BeginFrame");
}

TEST_CASE("a frame that only clears probes as 0% different from its clear colour") {
    rhi::SdlGpuOptions options;
    options.probe_frames = {2};
    GpuFixture gpu(options);
    if (!gpu.backend) return;
    // 64/255, 128/255, 192/255: exact bytes 0x40, 0x80, 0xC0, so no rounding question.
    const rhi::ClearOp clear = color_clear(64 / 255.0f, 128 / 255.0f, 192 / 255.0f);
    gpu.run(frame(1, clear, nothing, nothing));
    gpu.run(frame(2, clear, nothing, nothing));
    CHECK(gpu.lines == std::vector<std::string>{"probe frame 2: 0.0% differs from clear 4080c0, 1 colours"});
}

TEST_CASE("a probe listed for a frame that never arrives runs at the next executed frame") {
    rhi::SdlGpuOptions options;
    options.probe_frames = {5};
    GpuFixture gpu(options);
    if (!gpu.backend) return;
    gpu.run(frame(3, color_clear(0, 0, 0), nothing, nothing));
    gpu.run(frame(7, color_clear(0, 0, 0), nothing, nothing));
    gpu.run(frame(8, color_clear(0, 0, 0), nothing, nothing));
    CHECK(gpu.lines == std::vector<std::string>{"probe frame 7: 0.0% differs from clear 000000, 1 colours"});
}

TEST_CASE("a textured pre-transformed triangle shows its texture, and the probe saves the image") {
    TempDir dir("jsrf_probe_test");
    rhi::SdlGpuOptions options;
    options.probe_frames = {1};
    options.probe_dir = dir.path.string();
    GpuFixture gpu(options);
    if (!gpu.backend) return;

    // A 2x2 texture: red, green on the top row; blue, white below.
    const uint8_t texels[16] = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255};
    // A full-screen triangle whose UVs map the [-1, 1] square onto [0, 1]: u = (x + 1) / 2, v = (1 - y) / 2.
    struct TexturedVertex {
        float position[4];
        float uv[2];
    };
    const TexturedVertex vertices[3] = {{{-1, -1, 0.5f, 1}, {0, 1}}, {{-1, 3, 0.5f, 1}, {0, -1}}, {{3, -1, 0.5f, 1}, {2, 1}}};
    gpu.run(frame(
        1, color_clear(0, 0, 0),
        [&](rhi::FrameList& f) {
            f.create_texture(1, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 2, 2, 1});
            f.update_texture(1, 0, f.append(texels, sizeof texels));
        },
        [&](rhi::FrameList& f) {
            rhi::DrawCall d;
            d.program.vertex = rhi::VertexMode::PreTransformed;
            d.program.stages[0] = {rhi::StageOp::SelectArg1, rhi::StageArg::Texture, rhi::StageArg::Current,
                                   rhi::StageOp::SelectArg1, rhi::StageArg::Texture, rhi::StageArg::Current};
            d.layout.stride = sizeof(TexturedVertex);
            d.layout.count = 2;
            d.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
            d.layout.attributes[1] = {rhi::AttribSlot::Tex0, rhi::AttribType::Float2, 16};
            d.textures[0].texture = 1;
            d.textures[0].sampler.min = d.textures[0].sampler.mag = rhi::Filter::Point;
            d.textures[0].sampler.u = d.textures[0].sampler.v = rhi::AddressMode::Clamp;
            d.vertices = f.append(vertices, sizeof vertices);
            d.count = 3;
            f.draw(d);
        }));
    CHECK(gpu.lines == std::vector<std::string>{"probe frame 1: 100.0% differs from clear 000000, 4 colours"});
    const std::filesystem::path bmp = dir.path / "frame_1.bmp";
    REQUIRE(std::filesystem::exists(bmp));
    const Rgb top_left = bmp_pixel(bmp, 160, 120);
    CHECK(top_left.r == 255);
    CHECK(top_left.g == 0);
    CHECK(top_left.b == 0);
    const Rgb bottom_left = bmp_pixel(bmp, 160, 360);
    CHECK(bottom_left.b == 255);
    CHECK(bottom_left.r == 0);

    // The texture lives on into later frames until a frame destroys it.
    gpu.run(frame(2, color_clear(0, 0, 0), [](rhi::FrameList& f) { f.destroy_texture(1); }, nothing));
    rhi::FrameList uses_destroyed = frame(3, color_clear(0, 0, 0), nothing, [](rhi::FrameList& f) {
        rhi::DrawCall d = rhi_test::color_draw(f, rhi_test::full_screen_triangle(1, 1, 1, 1));
        d.textures[0].texture = 1;
        f.draw(d);
    });
    std::string err;
    CHECK_FALSE(gpu.backend->execute(uses_destroyed, err));
    CHECK(err == "Draw binds texture 1, which does not exist");
}

TEST_CASE("a fixed-function indexed quad draws its D3DCOLOR diffuse") {
    TempDir dir("jsrf_probe_test");
    rhi::SdlGpuOptions options;
    options.probe_frames = {1};
    options.probe_dir = dir.path.string();
    GpuFixture gpu(options);
    if (!gpu.backend) return;

    // FVF 0x042 (XYZ | DIFFUSE): a float3 position and a D3DCOLOR. 0xFFFF0000 is opaque red, stored B, G, R, A.
    struct FvfVertex {
        float xyz[3];
        uint32_t color;
    };
    const FvfVertex quad[4] = {{{-1, -1, 0.5f}, 0xFFFF0000u}, {{-1, 1, 0.5f}, 0xFFFF0000u},
                               {{1, -1, 0.5f}, 0xFFFF0000u},  {{1, 1, 0.5f}, 0xFFFF0000u}};
    const uint16_t indices[6] = {0, 1, 2, 2, 1, 3};
    gpu.run(frame(1, color_clear(0, 0, 0), nothing, [&](rhi::FrameList& f) {
        rhi::DrawCall d;
        d.program.vertex = rhi::VertexMode::FixedFunction;
        d.program.stages[0] = {rhi::StageOp::SelectArg1, rhi::StageArg::Diffuse, rhi::StageArg::Current,
                               rhi::StageOp::SelectArg1, rhi::StageArg::Diffuse, rhi::StageArg::Current};
        d.layout.stride = sizeof(FvfVertex);
        d.layout.count = 2;
        d.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float3, 0};
        d.layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::UByte4Norm, 12};
        // WORLD·VIEW·PROJECTION = identity: the positions are already clip space.
        const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        std::copy(identity, identity + 16, d.vertex_uniforms.world_view_proj);
        d.vertices = f.append(quad, sizeof quad);
        d.indices = f.append(indices, sizeof indices);
        d.count = 6;
        f.draw(d);
    }));
    CHECK(gpu.lines == std::vector<std::string>{"probe frame 1: 100.0% differs from clear 000000, 1 colours"});
    const Rgb centre = bmp_pixel(dir.path / "frame_1.bmp", 320, 240);
    CHECK(centre.r == 255);   // the shader turned B, G, R, A back into red
    CHECK(centre.g == 0);
    CHECK(centre.b == 0);
}

TEST_CASE("a clear inside a pass replaces earlier draws for what it names and keeps the rest") {
    rhi::SdlGpuOptions options;
    options.probe_frames = {1, 2};
    GpuFixture gpu(options);
    if (!gpu.backend) return;
    // Frame 1: red everywhere, then a colour clear to green: the whole image is green, the last colour clear.
    gpu.run(frame(1, color_clear(0, 0, 0), nothing, [](rhi::FrameList& f) {
        f.draw(rhi_test::color_draw(f, rhi_test::full_screen_triangle(1, 0, 0, 1)));
        f.clear(color_clear(0, 1, 0));
    }));
    // Frame 2: red everywhere, then a depth-and-stencil clear (the title's mid-frame 0x03 clear, survey §1): red stays.
    gpu.run(frame(2, color_clear(0, 0, 0), nothing, [](rhi::FrameList& f) {
        f.draw(rhi_test::color_draw(f, rhi_test::full_screen_triangle(1, 0, 0, 1)));
        rhi::ClearOp depth_stencil;
        depth_stencil.depth = true;
        depth_stencil.stencil = true;
        f.clear(depth_stencil);
    }));
    CHECK(gpu.lines == std::vector<std::string>{"probe frame 1: 0.0% differs from clear 00ff00, 1 colours",
                                                "probe frame 2: 100.0% differs from clear 000000, 1 colours"});
}
```

Expected values, by hand:
- `4080c0`: the clear (64/255, 128/255, 192/255) stored as bytes 0x40, 0x80, 0xC0; every pixel equals it, so 0.0% and 1
  colour.
- The textured triangle: u = (x + 1)/2 and v = (1 − y)/2 map the screen onto the 2×2 texture, point-sampled, so the
  four quadrants are red, green, blue and white: 4 colours, none black, so 100.0%. Pixel (160, 120) is in the top-left
  quadrant (texel 0, red) and (160, 360) in the bottom-left one (texel 2, blue).
- The FVF quad: `0xFFFF0000` is stored as bytes 00 00 FF FF (B, G, R, A); read as UBYTE4_NORM it is (0, 0, 1, 1), which
  the vertex program reorders (`.zyxw`) to red (1, 0, 0, 1): pixel (320, 240) is (255, 0, 0).
- The mid-pass clears: frame 1's last colour clear is green and covers the red draw, so the image is all 00ff00;
  frame 2's depth-and-stencil clear loads the colour, so the red stays, and its last colour clear is the pass's black.

Create `tests/rhi/test_sdlgpu_mapping.cpp`:

```cpp
// The SDL GPU backend's pure parts (spec M3b §4.2, §4.7): value mappings, a pipeline's vertex input, the pipeline
// cache key, the sampler description and the probe schedule. None of these needs a GPU.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include "sdlgpu/frame_probe.h"
#include "sdlgpu/gpu_formats.h"
#include "sdlgpu/pipeline_cache.h"
#include "sdlgpu/sampler_cache.h"

using namespace rhi::detail;

TEST_CASE("rhi values map to the SDL GPU values the game's states need") {
    CHECK(sdl_compare_op(rhi::CompareFunc::GreaterEqual) == SDL_GPU_COMPAREOP_GREATER_OR_EQUAL);   // ZFUNC 0x206
    CHECK(sdl_stencil_op(rhi::StencilOp::IncrementClamp) == SDL_GPU_STENCILOP_INCREMENT_AND_CLAMP);   // INCRSAT
    CHECK(sdl_stencil_op(rhi::StencilOp::DecrementClamp) == SDL_GPU_STENCILOP_DECREMENT_AND_CLAMP);   // DECRSAT
    CHECK(sdl_texture_format(rhi::TextureFormat::BC1) == SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM);
    CHECK(sdl_texture_format(rhi::TextureFormat::BC2) == SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM);
    CHECK(sdl_vertex_format(rhi::AttribType::UByte4Norm) == SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM);
    CHECK(sdl_color_write_mask(0xF) ==
          (SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B | SDL_GPU_COLORCOMPONENT_A));
    CHECK(sdl_color_write_mask(0x9) == (SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_A));
}

TEST_CASE("alpha blend factors never name a colour, which Direct3D 12 refuses") {
    CHECK(sdl_blend_factor(rhi::BlendFactor::DstColor) == SDL_GPU_BLENDFACTOR_DST_COLOR);
    CHECK(sdl_alpha_blend_factor(rhi::BlendFactor::DstColor) == SDL_GPU_BLENDFACTOR_DST_ALPHA);
    CHECK(sdl_alpha_blend_factor(rhi::BlendFactor::SrcColor) == SDL_GPU_BLENDFACTOR_SRC_ALPHA);
    CHECK(sdl_alpha_blend_factor(rhi::BlendFactor::OneMinusSrcColor) == SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA);
    CHECK(sdl_alpha_blend_factor(rhi::BlendFactor::OneMinusDstColor) == SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA);
    CHECK(sdl_alpha_blend_factor(rhi::BlendFactor::OneMinusSrcAlpha) == SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA);
}

TEST_CASE("a pipeline's vertex input takes missing attributes from the defaults buffer") {
    rhi::VertexLayout layout;   // FVF 0x042: float3 position at 0, D3DCOLOR diffuse at 12
    layout.stride = 16;
    layout.count = 2;
    layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float3, 0};
    layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::UByte4Norm, 12};
    const VertexInput input = vertex_input(layout);
    CHECK(input.buffers[0].slot == 0);
    CHECK(input.buffers[0].pitch == 16);
    CHECK(input.buffers[0].input_rate == SDL_GPU_VERTEXINPUTRATE_VERTEX);
    CHECK(input.buffers[1].slot == 1);
    CHECK(input.buffers[1].pitch == 96);
    CHECK(input.buffers[1].input_rate == SDL_GPU_VERTEXINPUTRATE_INSTANCE);
    // Location = AttribSlot: 0 Position, 1 Normal, 2 Diffuse, 3 Specular, 4 Tex0, 5 Tex1.
    CHECK(input.attributes[0].buffer_slot == 0);
    CHECK(input.attributes[0].format == SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3);
    CHECK(input.attributes[0].offset == 0);
    CHECK(input.attributes[2].buffer_slot == 0);
    CHECK(input.attributes[2].format == SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM);
    CHECK(input.attributes[2].offset == 12);
    for (uint32_t location : {1u, 3u, 4u, 5u}) {
        CAPTURE(location);
        CHECK(input.attributes[location].location == location);
        CHECK(input.attributes[location].buffer_slot == 1);
        CHECK(input.attributes[location].format == SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4);
        CHECK(input.attributes[location].offset == location * 16);   // the slot's float4 in the defaults element
    }
}

TEST_CASE("the pipeline key ignores the stencil reference and the program key, but not the primitive") {
    rhi::DrawCall a;
    a.pipeline.stencil.ref = 1;
    rhi::DrawCall b = a;
    b.pipeline.stencil.ref = 0;                              // set per draw with SDL_SetGPUStencilReference
    b.program.stages[0].color_op = rhi::StageOp::Modulate;   // reaches the programs as uniforms
    CHECK(pipeline_key(a) == pipeline_key(b));
    b.prim = rhi::Prim::TriangleStrip;
    CHECK_FALSE(pipeline_key(a) == pipeline_key(b));
}

TEST_CASE("sampler_info limits a sampler without mipmaps to level 0") {
    rhi::Sampler s;
    s.min = s.mag = rhi::Filter::Linear;
    s.mipmaps = false;   // MIPFILTER NONE on stage 1 (facts §8)
    s.u = rhi::AddressMode::Clamp;
    s.lod_bias = -0.8f;
    const SDL_GPUSamplerCreateInfo info = sampler_info(s);
    CHECK(info.min_filter == SDL_GPU_FILTER_LINEAR);
    CHECK(info.address_mode_u == SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE);
    CHECK(info.address_mode_v == SDL_GPU_SAMPLERADDRESSMODE_REPEAT);
    CHECK(info.mip_lod_bias == -0.8f);
    CHECK(info.max_lod == 0.0f);
    s.mipmaps = true;
    CHECK(sampler_info(s).max_lod == 1000.0f);
}

TEST_CASE("take_due_probes fires once per listed frame, at that frame or the first one after it") {
    std::vector<uint64_t> pending = {100, 200, 201, 500};
    CHECK_FALSE(take_due_probes(pending, 99));
    CHECK(take_due_probes(pending, 100));
    CHECK_FALSE(take_due_probes(pending, 100));
    CHECK(take_due_probes(pending, 205));   // 200 and 201 never arrived: one probe covers both
    CHECK(pending == std::vector<uint64_t>{500});
    CHECK_FALSE(take_due_probes(pending, 499));
    CHECK(take_due_probes(pending, 600));
    CHECK(pending.empty());
}
```

Append to `tests/host/test_log_cli.cpp`:

```cpp
TEST_CASE("parse_cli reads --probe-frames and --probe-dir") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    std::string err;
    const std::string existing = std::filesystem::temp_directory_path().string();
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--probe-frames", a4[] = "1500,2700,3000",
             a5[] = "--probe-dir";
        std::string dir = existing;
        char* argv[] = {a0, a1, a2, a3, a4, a5, dir.data()};
        auto o = host::parse_cli(7, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->probe_frames == std::vector<uint64_t>{1500, 2700, 3000});
        CHECK(o->probe_dir == existing);
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe";
        char* argv[] = {a0, a1, a2};
        auto o = host::parse_cli(3, argv, exe, err);
        REQUIRE(o);
        CHECK(o->probe_frames.empty());   // no probes
        CHECK(o->probe_dir.empty());      // no images saved
    }
    for (const char* bad : {"", "12,,3", "a", "-1", "7,", ",7", "1 2", "0x10"}) {
        CAPTURE(bad);
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--probe-frames";
        std::string value = bad;
        char* argv[] = {a0, a1, a2, a3, value.data()};
        CHECK_FALSE(host::parse_cli(5, argv, exe, err).has_value());
        CHECK(err == "--probe-frames needs a comma-separated list of frame numbers");
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--probe-frames";
        char* argv[] = {a0, a1, a2, a3};
        CHECK_FALSE(host::parse_cli(4, argv, exe, err).has_value());   // the list is missing
        CHECK(err == "--probe-frames needs a comma-separated list of frame numbers");
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--probe-dir", a4[] = "Z:/jsrf/no/such/folder";
        char* argv[] = {a0, a1, a2, a3, a4};
        CHECK_FALSE(host::parse_cli(5, argv, exe, err).has_value());
        CHECK(err == "--probe-dir: folder does not exist");
    }
}
```

In `tests/CMakeLists.txt`, add `rhi/test_sdlgpu_mapping.cpp` to the rhi sources (the list Task 2 extended):

```cmake
target_sources(jsrf_tests PRIVATE rhi/test_frame_list.cpp rhi/test_frame_queue.cpp rhi/test_null_backend.cpp rhi/test_sdlgpu.cpp
  rhi/test_frame_commands.cpp rhi/test_validate_draws.cpp rhi/test_null_backend_textures.cpp rhi/test_probe.cpp
  rhi/test_draw_types.cpp rhi/test_fixed_programs.cpp rhi/test_sdlgpu_mapping.cpp)
```

- [ ] **Step 2: Run them and see them fail**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```

Expected: the build of `jsrf_tests` fails, for example `error C2039: 'SdlGpuOptions': is not a member of 'rhi'`,
`fatal error C1083: Cannot open include file: 'sdlgpu/frame_probe.h'` and `error C2039: 'probe_frames': is not a
member of 'host::Options'`.

- [ ] **Step 3: Implement the SDL GPU pieces**

In `libs/rhi/include/rhi/rhi.h`, add `#include <functional>` after `#include <deque>`, and replace:

```cpp
// The SDL3 GPU backend (spec M3a-D3, umbrella D6) presenting to `window`. It must be created, used and destroyed on
// the thread that created the window: SDL acquires a window's swapchain only on that thread. nullptr with `err` set
// when no GPU device can be created (no Direct3D 12 or Vulkan driver: risk M3a-R3) or the window cannot be claimed.
std::unique_ptr<Backend> create_sdlgpu_backend(xplat_window* window, std::string& err);
```

with:

```cpp
// What the host tells the SDL GPU backend (spec M3b §4.7, M3b-D10).
struct SdlGpuOptions {
    // Frame numbers (FrameList::frame_number()) whose back buffer is read back and logged. A listed frame the
    // FrameQueue dropped is probed at the next frame executed after it.
    std::vector<uint64_t> probe_frames;
    std::string probe_dir;                           // where frame_<n>.bmp files go; "" = do not save images
    std::function<void(const std::string&)> log;     // receives each probe line (the host passes its log)
};

// The SDL3 GPU backend (spec M3a-D3, M3b §4.2, umbrella D6) presenting to `window`. It must be created, used and
// destroyed on the thread that created the window: SDL acquires a window's swapchain only on that thread. Frames render
// into an offscreen 640x480 back buffer that is scaled to the window (plan ruling R2). The device takes DXBC shaders
// only, which pins Direct3D 12 (spec M3b-D3). nullptr with `err` set when no Direct3D 12 device can be created (risk
// M3b-R5), the window cannot be claimed, or the fixed programs and back buffer cannot be created.
std::unique_ptr<Backend> create_sdlgpu_backend(xplat_window* window, const SdlGpuOptions& options, std::string& err);
```

The value mappings, pure so the tests check them without a GPU:

Create `libs/rhi/src/sdlgpu/gpu_formats.h`:

```cpp
#pragma once
// rhi values as SDL GPU values (spec M3b §4.2). Pure functions, so tests check them without a GPU.
#include <SDL3/SDL_gpu.h>

#include "rhi/rhi.h"

namespace rhi::detail {

SDL_GPUCompareOp sdl_compare_op(CompareFunc func);
SDL_GPUBlendFactor sdl_blend_factor(BlendFactor factor);
// The factor for the alpha channel. Direct3D 12 refuses a pipeline whose alpha blend factor is a colour factor
// (D3D12_RENDER_TARGET_BLEND_DESC: "Blend options that end in _COLOR are not allowed" for SrcBlendAlpha and
// DestBlendAlpha), and for the alpha channel a colour factor means that colour's alpha anyway: SrcColor becomes
// SrcAlpha, DstColor becomes DstAlpha, and the same for their complements. The game blends with DESTCOLOR (facts §8).
SDL_GPUBlendFactor sdl_alpha_blend_factor(BlendFactor factor);
SDL_GPUBlendOp sdl_blend_op(BlendOp op);
SDL_GPUStencilOp sdl_stencil_op(StencilOp op);
SDL_GPUCullMode sdl_cull_mode(CullMode mode);
SDL_GPUFrontFace sdl_front_face(FrontFace face);
SDL_GPUPrimitiveType sdl_primitive(Prim prim);
SDL_GPUVertexElementFormat sdl_vertex_format(AttribType type);
SDL_GPUTextureFormat sdl_texture_format(TextureFormat format);
SDL_GPUFilter sdl_filter(Filter filter);
SDL_GPUSamplerMipmapMode sdl_mipmap_mode(Filter filter);
SDL_GPUSamplerAddressMode sdl_address_mode(AddressMode mode);
// PipelineState::color_write_mask (bit 0 R, 1 G, 2 B, 3 A) as SDL's component flags.
SDL_GPUColorComponentFlags sdl_color_write_mask(uint8_t mask);

}  // namespace rhi::detail
```

Create `libs/rhi/src/sdlgpu/gpu_formats.cpp`:

```cpp
#include "sdlgpu/gpu_formats.h"

namespace rhi::detail {

SDL_GPUCompareOp sdl_compare_op(CompareFunc func) {
    switch (func) {
        case CompareFunc::Never: return SDL_GPU_COMPAREOP_NEVER;
        case CompareFunc::Less: return SDL_GPU_COMPAREOP_LESS;
        case CompareFunc::Equal: return SDL_GPU_COMPAREOP_EQUAL;
        case CompareFunc::LessEqual: return SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        case CompareFunc::Greater: return SDL_GPU_COMPAREOP_GREATER;
        case CompareFunc::NotEqual: return SDL_GPU_COMPAREOP_NOT_EQUAL;
        case CompareFunc::GreaterEqual: return SDL_GPU_COMPAREOP_GREATER_OR_EQUAL;
        case CompareFunc::Always: return SDL_GPU_COMPAREOP_ALWAYS;
    }
    return SDL_GPU_COMPAREOP_INVALID;
}

SDL_GPUBlendFactor sdl_blend_factor(BlendFactor factor) {
    switch (factor) {
        case BlendFactor::Zero: return SDL_GPU_BLENDFACTOR_ZERO;
        case BlendFactor::One: return SDL_GPU_BLENDFACTOR_ONE;
        case BlendFactor::SrcColor: return SDL_GPU_BLENDFACTOR_SRC_COLOR;
        case BlendFactor::OneMinusSrcColor: return SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR;
        case BlendFactor::SrcAlpha: return SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        case BlendFactor::OneMinusSrcAlpha: return SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        case BlendFactor::DstAlpha: return SDL_GPU_BLENDFACTOR_DST_ALPHA;
        case BlendFactor::OneMinusDstAlpha: return SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA;
        case BlendFactor::DstColor: return SDL_GPU_BLENDFACTOR_DST_COLOR;
        case BlendFactor::OneMinusDstColor: return SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR;
        case BlendFactor::SrcAlphaSaturate: return SDL_GPU_BLENDFACTOR_SRC_ALPHA_SATURATE;
    }
    return SDL_GPU_BLENDFACTOR_INVALID;
}

SDL_GPUBlendFactor sdl_alpha_blend_factor(BlendFactor factor) {
    switch (factor) {
        case BlendFactor::SrcColor: return SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        case BlendFactor::OneMinusSrcColor: return SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        case BlendFactor::DstColor: return SDL_GPU_BLENDFACTOR_DST_ALPHA;
        case BlendFactor::OneMinusDstColor: return SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA;
        default: return sdl_blend_factor(factor);
    }
}

SDL_GPUBlendOp sdl_blend_op(BlendOp op) {
    switch (op) {
        case BlendOp::Add: return SDL_GPU_BLENDOP_ADD;
        case BlendOp::Subtract: return SDL_GPU_BLENDOP_SUBTRACT;
        case BlendOp::ReverseSubtract: return SDL_GPU_BLENDOP_REVERSE_SUBTRACT;
        case BlendOp::Min: return SDL_GPU_BLENDOP_MIN;
        case BlendOp::Max: return SDL_GPU_BLENDOP_MAX;
    }
    return SDL_GPU_BLENDOP_INVALID;
}

SDL_GPUStencilOp sdl_stencil_op(StencilOp op) {
    switch (op) {
        case StencilOp::Keep: return SDL_GPU_STENCILOP_KEEP;
        case StencilOp::Zero: return SDL_GPU_STENCILOP_ZERO;
        case StencilOp::Replace: return SDL_GPU_STENCILOP_REPLACE;
        case StencilOp::IncrementClamp: return SDL_GPU_STENCILOP_INCREMENT_AND_CLAMP;
        case StencilOp::DecrementClamp: return SDL_GPU_STENCILOP_DECREMENT_AND_CLAMP;
        case StencilOp::Invert: return SDL_GPU_STENCILOP_INVERT;
        case StencilOp::IncrementWrap: return SDL_GPU_STENCILOP_INCREMENT_AND_WRAP;
        case StencilOp::DecrementWrap: return SDL_GPU_STENCILOP_DECREMENT_AND_WRAP;
    }
    return SDL_GPU_STENCILOP_INVALID;
}

SDL_GPUCullMode sdl_cull_mode(CullMode mode) {
    switch (mode) {
        case CullMode::None: return SDL_GPU_CULLMODE_NONE;
        case CullMode::Front: return SDL_GPU_CULLMODE_FRONT;
        case CullMode::Back: return SDL_GPU_CULLMODE_BACK;
    }
    return SDL_GPU_CULLMODE_NONE;
}

SDL_GPUFrontFace sdl_front_face(FrontFace face) {
    return face == FrontFace::Clockwise ? SDL_GPU_FRONTFACE_CLOCKWISE : SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
}

SDL_GPUPrimitiveType sdl_primitive(Prim prim) {
    switch (prim) {
        case Prim::TriangleList: return SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        case Prim::TriangleStrip: return SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP;
        case Prim::LineList: return SDL_GPU_PRIMITIVETYPE_LINELIST;
        case Prim::LineStrip: return SDL_GPU_PRIMITIVETYPE_LINESTRIP;
        case Prim::PointList: return SDL_GPU_PRIMITIVETYPE_POINTLIST;
    }
    return SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
}

SDL_GPUVertexElementFormat sdl_vertex_format(AttribType type) {
    switch (type) {
        case AttribType::Float1: return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT;
        case AttribType::Float2: return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
        case AttribType::Float3: return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
        case AttribType::Float4: return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
        case AttribType::UByte4Norm: return SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
    }
    return SDL_GPU_VERTEXELEMENTFORMAT_INVALID;
}

SDL_GPUTextureFormat sdl_texture_format(TextureFormat format) {
    switch (format) {
        case TextureFormat::RGBA8: return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        case TextureFormat::BC1: return SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM;
        case TextureFormat::BC2: return SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM;
    }
    return SDL_GPU_TEXTUREFORMAT_INVALID;
}

SDL_GPUFilter sdl_filter(Filter filter) {
    return filter == Filter::Point ? SDL_GPU_FILTER_NEAREST : SDL_GPU_FILTER_LINEAR;
}

SDL_GPUSamplerMipmapMode sdl_mipmap_mode(Filter filter) {
    return filter == Filter::Point ? SDL_GPU_SAMPLERMIPMAPMODE_NEAREST : SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
}

SDL_GPUSamplerAddressMode sdl_address_mode(AddressMode mode) {
    switch (mode) {
        case AddressMode::Wrap: return SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
        case AddressMode::Mirror: return SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT;
        case AddressMode::Clamp: return SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    }
    return SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
}

SDL_GPUColorComponentFlags sdl_color_write_mask(uint8_t mask) {
    SDL_GPUColorComponentFlags flags = 0;
    if (mask & 1) flags |= SDL_GPU_COLORCOMPONENT_R;
    if (mask & 2) flags |= SDL_GPU_COLORCOMPONENT_G;
    if (mask & 4) flags |= SDL_GPU_COLORCOMPONENT_B;
    if (mask & 8) flags |= SDL_GPU_COLORCOMPONENT_A;
    return flags;
}

}  // namespace rhi::detail
```

The pipeline cache. The defaults buffer at slot 1 has per-instance rate: SDL's D3D12 backend sets
`InstanceDataStepRate = 1` for instance-rate buffers (`SDL_gpu_d3d12.c`), and every draw is one instance, so every
vertex reads its one element.

Create `libs/rhi/src/sdlgpu/pipeline_cache.h`:

```cpp
#pragma once
// One SDL_GPUGraphicsPipeline per (PipelineState, VertexLayout, primitive) (spec M3b §4.2). SDL fixes the primitive type
// in the pipeline. The fixed programs read the ProgramKey from uniforms (program_uniforms.h), so the key does not pick
// a pipeline, and the stencil reference is set per draw (SDL_SetGPUStencilReference), so it does not either.
#include <SDL3/SDL_gpu.h>

#include <string>
#include <utility>
#include <vector>

#include "rhi/rhi.h"

namespace rhi::detail {

// Every pipeline reads two vertex buffers: the draw's vertices, and a one-element buffer of defaults for the
// attributes the layout lacks (fixed_resources.h; the values are listed in shaders/fixed.vs.hlsl).
constexpr uint32_t kVertexBufferSlot = 0;
constexpr uint32_t kDefaultsBufferSlot = 1;
constexpr uint32_t kDefaultsStride = 6 * 16;   // one float4 per AttribSlot

struct PipelineKey {
    PipelineState state;   // with stencil.ref set to 0
    VertexLayout layout;
    Prim prim = Prim::TriangleList;
};
bool operator==(const PipelineKey& a, const PipelineKey& b);
PipelineKey pipeline_key(const DrawCall& draw);

// The vertex input of a pipeline for `layout`: one shader input per AttribSlot, at location = the slot's value, taken
// from the draw's vertices when the layout has the attribute and from the defaults buffer otherwise.
struct VertexInput {
    SDL_GPUVertexBufferDescription buffers[2];
    SDL_GPUVertexAttribute attributes[6];
};
VertexInput vertex_input(const VertexLayout& layout);

class PipelineCache {
public:
    PipelineCache(SDL_GPUDevice* device, SDL_GPUShader* vertex_shader, SDL_GPUShader* pixel_shader,
                  SDL_GPUTextureFormat color_format, SDL_GPUTextureFormat depth_format);
    ~PipelineCache();
    PipelineCache(const PipelineCache&) = delete;
    PipelineCache& operator=(const PipelineCache&) = delete;

    // The pipeline for `draw`, created on first use. nullptr with `err` set when SDL refuses to create it.
    SDL_GPUGraphicsPipeline* get(const DrawCall& draw, std::string& err);
    size_t size() const { return pipelines_.size(); }

private:
    SDL_GPUGraphicsPipeline* create(const PipelineKey& key, std::string& err);

    SDL_GPUDevice* device_;
    SDL_GPUShader* vertex_shader_;
    SDL_GPUShader* pixel_shader_;
    SDL_GPUTextureFormat color_format_;
    SDL_GPUTextureFormat depth_format_;
    // A frame uses a few dozen pipelines, so a linear search is enough and keeps the key a plain struct.
    std::vector<std::pair<PipelineKey, SDL_GPUGraphicsPipeline*>> pipelines_;
};

}  // namespace rhi::detail
```

Create `libs/rhi/src/sdlgpu/pipeline_cache.cpp`:

```cpp
#include "sdlgpu/pipeline_cache.h"

#include "sdlgpu/gpu_formats.h"

namespace rhi::detail {

bool operator==(const PipelineKey& a, const PipelineKey& b) {
    return a.state == b.state && a.layout == b.layout && a.prim == b.prim;
}

PipelineKey pipeline_key(const DrawCall& draw) {
    PipelineKey key{draw.pipeline, draw.layout, draw.prim};
    key.state.stencil.ref = 0;
    return key;
}

VertexInput vertex_input(const VertexLayout& layout) {
    VertexInput input{};
    input.buffers[0].slot = kVertexBufferSlot;
    input.buffers[0].pitch = layout.stride;
    input.buffers[0].input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    // Per-instance with one instance per draw: every vertex reads the defaults buffer's single element.
    input.buffers[1].slot = kDefaultsBufferSlot;
    input.buffers[1].pitch = kDefaultsStride;
    input.buffers[1].input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE;
    for (uint32_t location = 0; location < 6; ++location) {
        SDL_GPUVertexAttribute& a = input.attributes[location];
        a.location = location;
        a.buffer_slot = kDefaultsBufferSlot;
        a.format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
        a.offset = location * 16;
        for (uint8_t i = 0; i < layout.count && i < 6; ++i) {
            const VertexAttribute& from = layout.attributes[i];
            if (uint32_t(from.slot) != location) continue;
            a.buffer_slot = kVertexBufferSlot;
            a.format = sdl_vertex_format(from.type);
            a.offset = from.offset;
        }
    }
    return input;
}

PipelineCache::PipelineCache(SDL_GPUDevice* device, SDL_GPUShader* vertex_shader, SDL_GPUShader* pixel_shader,
                             SDL_GPUTextureFormat color_format, SDL_GPUTextureFormat depth_format)
    : device_(device), vertex_shader_(vertex_shader), pixel_shader_(pixel_shader), color_format_(color_format),
      depth_format_(depth_format) {}

PipelineCache::~PipelineCache() {
    for (const auto& entry : pipelines_) SDL_ReleaseGPUGraphicsPipeline(device_, entry.second);
}

SDL_GPUGraphicsPipeline* PipelineCache::get(const DrawCall& draw, std::string& err) {
    const PipelineKey key = pipeline_key(draw);
    for (const auto& entry : pipelines_) {
        if (entry.first == key) return entry.second;
    }
    SDL_GPUGraphicsPipeline* pipeline = create(key, err);
    if (pipeline) pipelines_.emplace_back(key, pipeline);
    return pipeline;
}

SDL_GPUGraphicsPipeline* PipelineCache::create(const PipelineKey& key, std::string& err) {
    const PipelineState& s = key.state;
    const VertexInput input = vertex_input(key.layout);

    SDL_GPUColorTargetDescription color{};
    color.format = color_format_;
    color.blend_state.enable_blend = s.blend_enable;
    color.blend_state.src_color_blendfactor = sdl_blend_factor(s.src);
    color.blend_state.dst_color_blendfactor = sdl_blend_factor(s.dst);
    color.blend_state.color_blend_op = sdl_blend_op(s.blend_op);
    color.blend_state.src_alpha_blendfactor = sdl_alpha_blend_factor(s.src);
    color.blend_state.dst_alpha_blendfactor = sdl_alpha_blend_factor(s.dst);
    color.blend_state.alpha_blend_op = sdl_blend_op(s.blend_op);
    color.blend_state.enable_color_write_mask = true;
    color.blend_state.color_write_mask = sdl_color_write_mask(s.color_write_mask);

    // D3D8 has one-sided stencil: both faces use the same ops.
    SDL_GPUStencilOpState stencil{};
    stencil.fail_op = sdl_stencil_op(s.stencil.fail);
    stencil.pass_op = sdl_stencil_op(s.stencil.pass);
    stencil.depth_fail_op = sdl_stencil_op(s.stencil.depth_fail);
    stencil.compare_op = sdl_compare_op(s.stencil.func);

    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vertex_shader_;
    info.fragment_shader = pixel_shader_;
    info.vertex_input_state.vertex_buffer_descriptions = input.buffers;
    info.vertex_input_state.num_vertex_buffers = 2;
    info.vertex_input_state.vertex_attributes = input.attributes;
    info.vertex_input_state.num_vertex_attributes = 6;
    info.primitive_type = sdl_primitive(key.prim);
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = sdl_cull_mode(s.cull);
    info.rasterizer_state.front_face = sdl_front_face(s.front_face);
    info.rasterizer_state.enable_depth_clip = true;
    info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    info.depth_stencil_state.enable_depth_test = s.depth_enable;
    info.depth_stencil_state.enable_depth_write = s.depth_enable && s.depth_write;
    info.depth_stencil_state.compare_op = sdl_compare_op(s.depth_func);
    info.depth_stencil_state.enable_stencil_test = s.stencil.enable;
    info.depth_stencil_state.front_stencil_state = stencil;
    info.depth_stencil_state.back_stencil_state = stencil;
    info.depth_stencil_state.compare_mask = s.stencil.read_mask;
    info.depth_stencil_state.write_mask = s.stencil.write_mask;
    info.target_info.color_target_descriptions = &color;
    info.target_info.num_color_targets = 1;
    info.target_info.depth_stencil_format = depth_format_;
    info.target_info.has_depth_stencil_target = true;

    SDL_GPUGraphicsPipeline* pipeline = SDL_CreateGPUGraphicsPipeline(device_, &info);
    if (!pipeline) err = std::string("SDL_CreateGPUGraphicsPipeline: ") + SDL_GetError();
    return pipeline;
}

}  // namespace rhi::detail
```

Create `libs/rhi/src/sdlgpu/sampler_cache.h`:

```cpp
#pragma once
// One SDL_GPUSampler per rhi::Sampler (spec M3b §4.2).
#include <SDL3/SDL_gpu.h>

#include <string>
#include <utility>
#include <vector>

#include "rhi/rhi.h"

namespace rhi::detail {

// The SDL description of `sampler`. Without mipmaps (MIPFILTER NONE, facts §8) the LOD is clamped to level 0.
SDL_GPUSamplerCreateInfo sampler_info(const Sampler& sampler);

class SamplerCache {
public:
    explicit SamplerCache(SDL_GPUDevice* device) : device_(device) {}
    ~SamplerCache();
    SamplerCache(const SamplerCache&) = delete;
    SamplerCache& operator=(const SamplerCache&) = delete;

    // The sampler for `sampler`, created on first use. nullptr with `err` set when SDL refuses to create it.
    SDL_GPUSampler* get(const Sampler& sampler, std::string& err);

private:
    SDL_GPUDevice* device_;
    std::vector<std::pair<Sampler, SDL_GPUSampler*>> samplers_;   // a handful per frame: a linear search is enough
};

}  // namespace rhi::detail
```

Create `libs/rhi/src/sdlgpu/sampler_cache.cpp`:

```cpp
#include "sdlgpu/sampler_cache.h"

#include "sdlgpu/gpu_formats.h"

namespace rhi::detail {

SDL_GPUSamplerCreateInfo sampler_info(const Sampler& sampler) {
    SDL_GPUSamplerCreateInfo info{};
    info.min_filter = sdl_filter(sampler.min);
    info.mag_filter = sdl_filter(sampler.mag);
    info.mipmap_mode = sdl_mipmap_mode(sampler.mip);
    info.address_mode_u = sdl_address_mode(sampler.u);
    info.address_mode_v = sdl_address_mode(sampler.v);
    info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;   // 2D textures only
    info.mip_lod_bias = sampler.lod_bias;
    info.min_lod = 0.0f;
    info.max_lod = sampler.mipmaps ? 1000.0f : 0.0f;   // 1000: no limit; 0: level 0 only
    return info;
}

SamplerCache::~SamplerCache() {
    for (const auto& entry : samplers_) SDL_ReleaseGPUSampler(device_, entry.second);
}

SDL_GPUSampler* SamplerCache::get(const Sampler& sampler, std::string& err) {
    for (const auto& entry : samplers_) {
        if (entry.first == sampler) return entry.second;
    }
    const SDL_GPUSamplerCreateInfo info = sampler_info(sampler);
    SDL_GPUSampler* created = SDL_CreateGPUSampler(device_, &info);
    if (!created) {
        err = std::string("SDL_CreateGPUSampler: ") + SDL_GetError();
        return nullptr;
    }
    samplers_.emplace_back(sampler, created);
    return created;
}

}  // namespace rhi::detail
```

Create `libs/rhi/src/sdlgpu/texture_store.h`:

```cpp
#pragma once
// The SDL textures behind rhi texture ids (spec M3b §4.3 Textures, §4.6). The backend has already checked every
// command against its TextureTable (texture_table.h), so the store does not check again.
#include <SDL3/SDL_gpu.h>

#include <string>
#include <unordered_map>

#include "rhi/rhi.h"

namespace rhi::detail {

class TextureStore {
public:
    explicit TextureStore(SDL_GPUDevice* device) : device_(device) {}
    ~TextureStore();
    TextureStore(const TextureStore&) = delete;
    TextureStore& operator=(const TextureStore&) = delete;

    bool create(const TextureCreate& create, std::string& err);
    // nullptr / no description for an id the store does not hold.
    SDL_GPUTexture* get(TextureId id) const;
    const TextureDesc* desc(TextureId id) const;
    // Releases the texture. SDL keeps it alive until the command buffers that use it have finished.
    void destroy(TextureId id);

private:
    struct Entry {
        SDL_GPUTexture* texture;
        TextureDesc desc;
    };
    SDL_GPUDevice* device_;
    std::unordered_map<TextureId, Entry> textures_;
};

}  // namespace rhi::detail
```

Create `libs/rhi/src/sdlgpu/texture_store.cpp`:

```cpp
#include "sdlgpu/texture_store.h"

#include "sdlgpu/gpu_formats.h"

namespace rhi::detail {

TextureStore::~TextureStore() {
    for (const auto& entry : textures_) SDL_ReleaseGPUTexture(device_, entry.second.texture);
}

bool TextureStore::create(const TextureCreate& create, std::string& err) {
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = sdl_texture_format(create.desc.format);
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = create.desc.width;
    info.height = create.desc.height;
    info.layer_count_or_depth = 1;
    info.num_levels = create.desc.mip_levels;
    info.sample_count = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTexture* texture = SDL_CreateGPUTexture(device_, &info);
    if (!texture) {
        err = "SDL_CreateGPUTexture for texture " + std::to_string(create.id) + ": " + SDL_GetError();
        return false;
    }
    textures_[create.id] = Entry{texture, create.desc};
    return true;
}

SDL_GPUTexture* TextureStore::get(TextureId id) const {
    const auto it = textures_.find(id);
    return it == textures_.end() ? nullptr : it->second.texture;
}

const TextureDesc* TextureStore::desc(TextureId id) const {
    const auto it = textures_.find(id);
    return it == textures_.end() ? nullptr : &it->second.desc;
}

void TextureStore::destroy(TextureId id) {
    const auto it = textures_.find(id);
    if (it == textures_.end()) return;
    SDL_ReleaseGPUTexture(device_, it->second.texture);
    textures_.erase(it);
}

}  // namespace rhi::detail
```

The copy pass. Texture levels sit in the arena only 4-byte aligned; SDL's D3D12 backend copies a level whose offset is
not 512-aligned (or whose row pitch is not 256-aligned) through a temporary buffer itself (`SDL_gpu_d3d12.c`,
`D3D12_UploadToTexture`), so no padding is needed here.

Create `libs/rhi/src/sdlgpu/frame_upload.h`:

```cpp
#pragma once
// A frame's copy pass (spec M3b §4.2, plan ruling R3). The whole arena goes up once, through one transfer buffer, into
// one GPU buffer that is the frame's vertex and index buffer (draws bind it at their ranges' offsets), and every
// texture level the frame updates is copied from the same transfer buffer. It runs before the frame's render passes.
#include <SDL3/SDL_gpu.h>

#include <string>

#include "rhi/rhi.h"
#include "sdlgpu/texture_store.h"

namespace rhi::detail {

class FrameUpload {
public:
    explicit FrameUpload(SDL_GPUDevice* device) : device_(device) {}
    ~FrameUpload();
    FrameUpload(const FrameUpload&) = delete;
    FrameUpload& operator=(const FrameUpload&) = delete;

    // Records the copy pass into `cmd`. Every texture the frame updates must already be in `textures`. Nothing is
    // recorded for a frame with an empty arena (it then has no draws and no updates).
    bool record(SDL_GPUCommandBuffer* cmd, const FrameList& frame, const TextureStore& textures, std::string& err);
    // The GPU buffer holding the arena of the frame record() last handled.
    SDL_GPUBuffer* arena_buffer() const { return buffer_; }

private:
    bool reserve(uint32_t size, std::string& err);

    SDL_GPUDevice* device_;
    SDL_GPUTransferBuffer* transfer_ = nullptr;
    SDL_GPUBuffer* buffer_ = nullptr;
    uint32_t capacity_ = 0;   // bytes in both
};

}  // namespace rhi::detail
```

Create `libs/rhi/src/sdlgpu/frame_upload.cpp`:

```cpp
#include "sdlgpu/frame_upload.h"

#include <algorithm>
#include <cstring>

namespace rhi::detail {

FrameUpload::~FrameUpload() {
    if (transfer_) SDL_ReleaseGPUTransferBuffer(device_, transfer_);
    if (buffer_) SDL_ReleaseGPUBuffer(device_, buffer_);
}

// Grows both buffers to hold `size` bytes: at least 1 MiB, in powers of two, so a title frame's ~4 MB arena (spec M3b
// §4.6) settles after a few frames. The old buffers are released at once; SDL keeps them until the GPU is done.
bool FrameUpload::reserve(uint32_t size, std::string& err) {
    if (size <= capacity_) return true;
    uint32_t capacity = std::max<uint32_t>(capacity_, 1u << 20);
    while (capacity < size) capacity *= 2;
    if (transfer_) SDL_ReleaseGPUTransferBuffer(device_, transfer_);
    if (buffer_) SDL_ReleaseGPUBuffer(device_, buffer_);
    capacity_ = 0;
    SDL_GPUTransferBufferCreateInfo transfer_info{};
    transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transfer_info.size = capacity;
    transfer_ = SDL_CreateGPUTransferBuffer(device_, &transfer_info);
    SDL_GPUBufferCreateInfo buffer_info{};
    buffer_info.usage = SDL_GPU_BUFFERUSAGE_VERTEX | SDL_GPU_BUFFERUSAGE_INDEX;
    buffer_info.size = capacity;
    buffer_ = SDL_CreateGPUBuffer(device_, &buffer_info);
    if (!transfer_ || !buffer_) {
        err = std::string("cannot create the frame's upload buffers: ") + SDL_GetError();
        return false;
    }
    capacity_ = capacity;
    return true;
}

bool FrameUpload::record(SDL_GPUCommandBuffer* cmd, const FrameList& frame, const TextureStore& textures,
                         std::string& err) {
    const std::vector<uint8_t>& arena = frame.arena();
    if (arena.empty()) return true;
    const uint32_t size = uint32_t(arena.size());
    if (!reserve(size, err)) return false;
    // cycle = true: an earlier frame still on the GPU may be reading the old contents, so SDL gives us fresh memory
    // instead of waiting for it.
    void* mapped = SDL_MapGPUTransferBuffer(device_, transfer_, true);
    if (!mapped) {
        err = std::string("SDL_MapGPUTransferBuffer: ") + SDL_GetError();
        return false;
    }
    std::memcpy(mapped, arena.data(), size);
    SDL_UnmapGPUTransferBuffer(device_, transfer_);

    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    const SDL_GPUTransferBufferLocation source{transfer_, 0};
    const SDL_GPUBufferRegion destination{buffer_, 0, size};
    SDL_UploadToGPUBuffer(copy, &source, &destination, true);   // cycle: the same reason as above
    for (const TextureUpdate& update : frame.texture_updates()) {
        const TextureDesc* desc = textures.desc(update.id);
        // pixels_per_row and rows_per_layer 0: the data is tightly packed (FrameList::update_texture).
        const SDL_GPUTextureTransferInfo texels{transfer_, update.data.offset, 0, 0};
        SDL_GPUTextureRegion level{};
        level.texture = textures.get(update.id);
        level.mip_level = update.mip;
        level.w = std::max<uint32_t>(1, desc->width >> update.mip);
        level.h = std::max<uint32_t>(1, desc->height >> update.mip);
        level.d = 1;
        SDL_UploadToGPUTexture(copy, &texels, &level, false);
    }
    SDL_EndGPUCopyPass(copy);
    return true;
}

}  // namespace rhi::detail
```

Create `libs/rhi/src/sdlgpu/render_target.h`:

```cpp
#pragma once
// The offscreen back buffer (plan ruling R2): a 640x480 RGBA8 colour texture and a depth-stencil texture of the same
// size. Each frame renders here; the backend then blits the colour texture to the window's swapchain image, and a
// probe downloads it (a swapchain image cannot be downloaded).
#include <SDL3/SDL_gpu.h>

#include <string>

#include "rhi/rhi.h"

namespace rhi::detail {

// D24S8 when the device supports it as a depth-stencil target (the Xbox's own format, spec M3b §4.2), else D32F-S8.
SDL_GPUTextureFormat choose_depth_format(SDL_GPUDevice* device);

class RenderTarget {
public:
    static constexpr uint32_t kWidth = 640;
    static constexpr uint32_t kHeight = 480;
    static constexpr SDL_GPUTextureFormat kColorFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;

    explicit RenderTarget(SDL_GPUDevice* device) : device_(device) {}
    ~RenderTarget();
    RenderTarget(const RenderTarget&) = delete;
    RenderTarget& operator=(const RenderTarget&) = delete;

    bool create(std::string& err);
    SDL_GPUTexture* color() const { return color_; }
    SDL_GPUTextureFormat depth_format() const { return depth_format_; }

    // Begins a render pass on both textures that clears what `clear` names and keeps (loads) the rest. SDL GPU clears
    // only as a pass begins, so a Clear inside an rhi pass ends the render pass and calls this again. The first pass
    // ever clears everything it would keep, because a new texture's contents are undefined (SDL_CreateGPUTexture).
    SDL_GPURenderPass* begin(SDL_GPUCommandBuffer* cmd, const ClearOp& clear);

private:
    SDL_GPUDevice* device_;
    SDL_GPUTexture* color_ = nullptr;
    SDL_GPUTexture* depth_ = nullptr;
    SDL_GPUTextureFormat depth_format_ = SDL_GPU_TEXTUREFORMAT_INVALID;
    bool written_ = false;
};

}  // namespace rhi::detail
```

Create `libs/rhi/src/sdlgpu/render_target.cpp`:

```cpp
#include "sdlgpu/render_target.h"

namespace rhi::detail {

SDL_GPUTextureFormat choose_depth_format(SDL_GPUDevice* device) {
    if (SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT, SDL_GPU_TEXTURETYPE_2D,
                                     SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET))
        return SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT;
    return SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT;
}

RenderTarget::~RenderTarget() {
    if (color_) SDL_ReleaseGPUTexture(device_, color_);
    if (depth_) SDL_ReleaseGPUTexture(device_, depth_);
}

bool RenderTarget::create(std::string& err) {
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.width = kWidth;
    info.height = kHeight;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    info.sample_count = SDL_GPU_SAMPLECOUNT_1;
    info.format = kColorFormat;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;   // SAMPLER: a blit source
    color_ = SDL_CreateGPUTexture(device_, &info);
    depth_format_ = choose_depth_format(device_);
    info.format = depth_format_;
    info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    depth_ = SDL_CreateGPUTexture(device_, &info);
    if (!color_ || !depth_) {
        err = std::string("cannot create the 640x480 back buffer: ") + SDL_GetError();
        return false;
    }
    return true;
}

SDL_GPURenderPass* RenderTarget::begin(SDL_GPUCommandBuffer* cmd, const ClearOp& clear) {
    ClearOp what = clear;
    if (!written_) {
        // Nothing to keep yet: what the first pass would load is cleared to opaque black, depth 1 and stencil 0.
        if (!what.color) {
            what.color = true;
            what.rgba[0] = what.rgba[1] = what.rgba[2] = 0.0f;
            what.rgba[3] = 1.0f;
        }
        if (!what.depth) {
            what.depth = true;
            what.z = 1.0f;
        }
        if (!what.stencil) {
            what.stencil = true;
            what.s = 0;
        }
        written_ = true;
    }
    SDL_GPUColorTargetInfo color{};
    color.texture = color_;
    color.load_op = what.color ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
    color.store_op = SDL_GPU_STOREOP_STORE;
    color.clear_color = SDL_FColor{what.rgba[0], what.rgba[1], what.rgba[2], what.rgba[3]};
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = depth_;
    depth.load_op = what.depth ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
    depth.store_op = SDL_GPU_STOREOP_STORE;
    depth.clear_depth = what.z;
    depth.stencil_load_op = what.stencil ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
    depth.stencil_store_op = SDL_GPU_STOREOP_STORE;
    depth.clear_stencil = what.s;
    return SDL_BeginGPURenderPass(cmd, &color, 1, &depth);
}

}  // namespace rhi::detail
```

Create `libs/rhi/src/sdlgpu/fixed_resources.h`:

```cpp
#pragma once
// What every draw binds besides its own data (spec M3b §4.4): the two fixed programs, a 1x1 opaque white texture for
// the stages a draw leaves without a texture (the pixel program samples both stages before branching), and the
// one-element buffer of default vertex attributes (pipeline_cache.h, shaders/fixed.vs.hlsl).
#include <SDL3/SDL_gpu.h>

#include <string>

namespace rhi::detail {

class FixedResources {
public:
    explicit FixedResources(SDL_GPUDevice* device) : device_(device) {}
    ~FixedResources();
    FixedResources(const FixedResources&) = delete;
    FixedResources& operator=(const FixedResources&) = delete;

    // Creates the shaders, the texture and the buffer, and uploads the texture and the buffer (one submitted copy).
    bool create(std::string& err);
    SDL_GPUShader* vertex_shader() const { return vertex_shader_; }
    SDL_GPUShader* pixel_shader() const { return pixel_shader_; }
    SDL_GPUTexture* white_texture() const { return white_texture_; }
    SDL_GPUBuffer* defaults_buffer() const { return defaults_buffer_; }

private:
    bool upload(std::string& err);

    SDL_GPUDevice* device_;
    SDL_GPUShader* vertex_shader_ = nullptr;
    SDL_GPUShader* pixel_shader_ = nullptr;
    SDL_GPUTexture* white_texture_ = nullptr;
    SDL_GPUBuffer* defaults_buffer_ = nullptr;
};

}  // namespace rhi::detail
```

Create `libs/rhi/src/sdlgpu/fixed_resources.cpp`:

```cpp
#include "sdlgpu/fixed_resources.h"

#include <cstring>

#include "sdlgpu/fixed_programs.h"
#include "sdlgpu/pipeline_cache.h"

namespace rhi::detail {
namespace {

// The default of each attribute, one float4 per AttribSlot in slot order (D3D's defaults for a missing attribute):
// position (0,0,0,1), normal 0, diffuse opaque white, specular 0, UV0 and UV1 (0,0,0,1).
const float kDefaultAttributes[6][4] = {
    {0, 0, 0, 1}, {0, 0, 0, 0}, {1, 1, 1, 1}, {0, 0, 0, 0}, {0, 0, 0, 1}, {0, 0, 0, 1},
};
static_assert(sizeof kDefaultAttributes == kDefaultsStride, "one element of the defaults buffer");

const uint8_t kWhiteTexel[4] = {255, 255, 255, 255};

SDL_GPUShader* create_shader(SDL_GPUDevice* device, ShaderBlob blob, SDL_GPUShaderStage stage, uint32_t samplers,
                             uint32_t uniform_buffers) {
    SDL_GPUShaderCreateInfo info{};
    info.code_size = blob.size;
    info.code = blob.data;
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_DXBC;
    info.stage = stage;
    info.num_samplers = samplers;
    info.num_uniform_buffers = uniform_buffers;
    return SDL_CreateGPUShader(device, &info);
}

}  // namespace

FixedResources::~FixedResources() {
    if (vertex_shader_) SDL_ReleaseGPUShader(device_, vertex_shader_);
    if (pixel_shader_) SDL_ReleaseGPUShader(device_, pixel_shader_);
    if (white_texture_) SDL_ReleaseGPUTexture(device_, white_texture_);
    if (defaults_buffer_) SDL_ReleaseGPUBuffer(device_, defaults_buffer_);
}

bool FixedResources::create(std::string& err) {
    vertex_shader_ = create_shader(device_, fixed_vertex_program(), SDL_GPU_SHADERSTAGE_VERTEX, 0,
                                   kFixedVertexUniformBuffers);
    pixel_shader_ = create_shader(device_, fixed_pixel_program(), SDL_GPU_SHADERSTAGE_FRAGMENT, kFixedPixelSamplers,
                                  kFixedPixelUniformBuffers);
    if (!vertex_shader_ || !pixel_shader_) {
        err = std::string("SDL_CreateGPUShader for the fixed programs: ") + SDL_GetError();
        return false;
    }
    SDL_GPUTextureCreateInfo texture_info{};
    texture_info.type = SDL_GPU_TEXTURETYPE_2D;
    texture_info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    texture_info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    texture_info.width = texture_info.height = 1;
    texture_info.layer_count_or_depth = 1;
    texture_info.num_levels = 1;
    white_texture_ = SDL_CreateGPUTexture(device_, &texture_info);
    SDL_GPUBufferCreateInfo buffer_info{};
    buffer_info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    buffer_info.size = kDefaultsStride;
    defaults_buffer_ = SDL_CreateGPUBuffer(device_, &buffer_info);
    if (!white_texture_ || !defaults_buffer_) {
        err = std::string("cannot create the fixed texture and vertex defaults: ") + SDL_GetError();
        return false;
    }
    return upload(err);
}

// One transfer buffer: the attribute defaults at byte 0, the white texel after them.
bool FixedResources::upload(std::string& err) {
    SDL_GPUTransferBufferCreateInfo transfer_info{};
    transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transfer_info.size = kDefaultsStride + sizeof kWhiteTexel;
    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(device_, &transfer_info);
    if (!transfer) {
        err = std::string("SDL_CreateGPUTransferBuffer: ") + SDL_GetError();
        return false;
    }
    auto* mapped = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(device_, transfer, false));
    if (!mapped) {
        err = std::string("SDL_MapGPUTransferBuffer: ") + SDL_GetError();
        SDL_ReleaseGPUTransferBuffer(device_, transfer);
        return false;
    }
    std::memcpy(mapped, kDefaultAttributes, kDefaultsStride);
    std::memcpy(mapped + kDefaultsStride, kWhiteTexel, sizeof kWhiteTexel);
    SDL_UnmapGPUTransferBuffer(device_, transfer);

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (!cmd) {
        err = std::string("SDL_AcquireGPUCommandBuffer: ") + SDL_GetError();
        SDL_ReleaseGPUTransferBuffer(device_, transfer);
        return false;
    }
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    const SDL_GPUTransferBufferLocation defaults_source{transfer, 0};
    const SDL_GPUBufferRegion defaults_destination{defaults_buffer_, 0, kDefaultsStride};
    SDL_UploadToGPUBuffer(copy, &defaults_source, &defaults_destination, false);
    const SDL_GPUTextureTransferInfo texel_source{transfer, kDefaultsStride, 0, 0};
    SDL_GPUTextureRegion texel_destination{};
    texel_destination.texture = white_texture_;
    texel_destination.w = texel_destination.h = texel_destination.d = 1;
    SDL_UploadToGPUTexture(copy, &texel_source, &texel_destination, false);
    SDL_EndGPUCopyPass(copy);
    const bool submitted = SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(device_, transfer);   // SDL keeps it until the copy has run
    if (!submitted) err = std::string("SDL_SubmitGPUCommandBuffer: ") + SDL_GetError();
    return submitted;
}

}  // namespace rhi::detail
```

Create `libs/rhi/src/sdlgpu/frame_probe.h`:

```cpp
#pragma once
// The frame probe (spec M3b §4.7, M3b-D10): at the frames the host lists, the back buffer is downloaded after the
// frame's draws, its statistics are logged through SdlGpuOptions::log, and with a probe folder it is saved as
// frame_<n>.bmp. Saved images show game art; they stay in the user's folder and are never committed (AGENTS rule 3).
#include <SDL3/SDL_gpu.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "rhi/rhi.h"

namespace rhi::detail {

// Removes from `pending` (sorted) every frame number up to `frame` and says whether there was one. A listed frame the
// FrameQueue dropped (it drops frames when the render thread falls behind) is thereby probed at the next frame that
// is executed, and each listed number is probed at most once.
bool take_due_probes(std::vector<uint64_t>& pending, uint64_t frame);

class FrameProbe {
public:
    FrameProbe(SDL_GPUDevice* device, const SdlGpuOptions& options);
    ~FrameProbe();
    FrameProbe(const FrameProbe&) = delete;
    FrameProbe& operator=(const FrameProbe&) = delete;

    bool due(uint64_t frame) { return take_due_probes(pending_, frame); }
    // Records the download of `back_buffer` (RenderTarget's 640x480 RGBA8 texture) into `cmd`, after the frame's
    // render passes.
    bool record_download(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* back_buffer, std::string& err);
    // Once the command buffer has finished: logs the probe line and saves the image. A failure to save is logged,
    // not returned: the probe is a diagnostic and must not end the game.
    void report(uint64_t frame, const float clear_rgba[4]);

private:
    SDL_GPUDevice* device_;
    std::vector<uint64_t> pending_;
    std::string dir_;
    std::function<void(const std::string&)> log_;
    SDL_GPUTransferBuffer* download_ = nullptr;
};

}  // namespace rhi::detail
```

Create `libs/rhi/src/sdlgpu/frame_probe.cpp`:

```cpp
#include "sdlgpu/frame_probe.h"

#include <SDL3/SDL.h>

#include <algorithm>

#include "sdlgpu/render_target.h"

namespace rhi::detail {
namespace {

constexpr uint32_t kBytes = RenderTarget::kWidth * RenderTarget::kHeight * 4;   // RGBA8, rows tightly packed

}  // namespace

bool take_due_probes(std::vector<uint64_t>& pending, uint64_t frame) {
    const auto end = std::upper_bound(pending.begin(), pending.end(), frame);
    const bool due = end != pending.begin();
    pending.erase(pending.begin(), end);
    return due;
}

FrameProbe::FrameProbe(SDL_GPUDevice* device, const SdlGpuOptions& options)
    : device_(device), pending_(options.probe_frames), dir_(options.probe_dir), log_(options.log) {
    std::sort(pending_.begin(), pending_.end());
}

FrameProbe::~FrameProbe() {
    if (download_) SDL_ReleaseGPUTransferBuffer(device_, download_);
}

bool FrameProbe::record_download(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* back_buffer, std::string& err) {
    if (!download_) {
        SDL_GPUTransferBufferCreateInfo info{};
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
        info.size = kBytes;
        download_ = SDL_CreateGPUTransferBuffer(device_, &info);
        if (!download_) {
            err = std::string("SDL_CreateGPUTransferBuffer for the probe: ") + SDL_GetError();
            return false;
        }
    }
    SDL_GPUTextureRegion source{};
    source.texture = back_buffer;
    source.w = RenderTarget::kWidth;
    source.h = RenderTarget::kHeight;
    source.d = 1;
    const SDL_GPUTextureTransferInfo destination{download_, 0, 0, 0};
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    SDL_DownloadFromGPUTexture(copy, &source, &destination);
    SDL_EndGPUCopyPass(copy);
    return true;
}

void FrameProbe::report(uint64_t frame, const float clear_rgba[4]) {
    auto* pixels = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(device_, download_, false));
    if (!pixels) {
        if (log_) log_("probe frame " + std::to_string(frame) + ": cannot read the image: " + SDL_GetError());
        return;
    }
    const ProbeResult result = probe_image(pixels, RenderTarget::kWidth, RenderTarget::kHeight, clear_rgba);
    if (log_) log_(format_probe_line(frame, result, clear_rgba));
    if (!dir_.empty()) {
        const std::string path = dir_ + "/frame_" + std::to_string(frame) + ".bmp";
        // XBGR8888 is R, G, B, X in memory: the same bytes, with the alpha ignored so the BMP is opaque.
        SDL_Surface* surface = SDL_CreateSurfaceFrom(int(RenderTarget::kWidth), int(RenderTarget::kHeight),
                                                     SDL_PIXELFORMAT_XBGR8888, pixels, int(RenderTarget::kWidth * 4));
        const bool saved = surface && SDL_SaveBMP(surface, path.c_str());
        if (!saved && log_) log_("probe frame " + std::to_string(frame) + ": cannot save " + path + ": " + SDL_GetError());
        SDL_DestroySurface(surface);
    }
    SDL_UnmapGPUTransferBuffer(device_, download_);
}

}  // namespace rhi::detail
```

- [ ] **Step 4: Rewrite the backend**

Replace the whole of `libs/rhi/src/sdlgpu/sdlgpu_backend.cpp` with:

```cpp
// rhi on SDL3 GPU (spec M3a-D3, M3b §4.2). Each frame:
//   1. the frame is validated, and its texture commands checked against the textures earlier frames left
//      (texture_table.h); the textures it creates are created;
//   2. one copy pass uploads the arena and every texture level the frame updates (plan ruling R3);
//   3. the passes run on the offscreen 640x480 back buffer (plan ruling R2), a Clear inside a pass restarting the
//      render pass, and each draw binding its own pipeline, viewport, buffers, textures and uniforms (ruling R1);
//   4. at a probe frame the back buffer is downloaded (spec M3b §4.7);
//   5. the back buffer is blitted to the window's swapchain image and the command buffer submitted;
//   6. the textures the frame destroys are released (ruling R3).
#include <SDL3/SDL.h>
#include <xplat/xplat.h>

#include <memory>

#include "rhi/rhi.h"
#include "sdlgpu/fixed_resources.h"
#include "sdlgpu/frame_probe.h"
#include "sdlgpu/frame_upload.h"
#include "sdlgpu/pipeline_cache.h"
#include "sdlgpu/program_uniforms.h"
#include "sdlgpu/render_target.h"
#include "sdlgpu/sampler_cache.h"
#include "sdlgpu/texture_store.h"
#include "texture_table.h"

namespace rhi {
namespace {

using namespace rhi::detail;

bool fail(std::string& err, const char* what) {
    err = std::string(what) + ": " + SDL_GetError();
    return false;
}

// Owns the device and its claim on the window. It is SdlGpuBackend's first member, so it is destroyed last, after
// every member that releases its objects through the device.
struct DeviceOwner {
    SDL_GPUDevice* device;
    SDL_Window* window;
    ~DeviceOwner() {
        SDL_ReleaseWindowFromGPUDevice(device, window);
        SDL_DestroyGPUDevice(device);
    }
};

class SdlGpuBackend : public Backend {
public:
    SdlGpuBackend(SDL_GPUDevice* device, SDL_Window* window, const SdlGpuOptions& options)
        : owner_{device, window}, fixed_(device), target_(device), textures_(device), upload_(device),
          samplers_(device), probe_(device, options) {}

    // Waits for the GPU first, so nothing the members release below is still in use.
    ~SdlGpuBackend() override { SDL_WaitForGPUIdle(owner_.device); }

    bool initialize(std::string& err) {
        if (!fixed_.create(err) || !target_.create(err)) return false;
        pipelines_ = std::make_unique<PipelineCache>(owner_.device, fixed_.vertex_shader(), fixed_.pixel_shader(),
                                                     RenderTarget::kColorFormat, target_.depth_format());
        return true;
    }

    const char* name() const override { return SDL_GetGPUDeviceDriver(owner_.device); }

    bool execute(const FrameList& frame, std::string& err) override {
        err = validate(frame);
        if (!err.empty()) return false;
        err = apply_texture_commands(frame, table_);
        if (!err.empty()) return false;
        for (const TextureCreate& create : frame.texture_creates()) {
            if (!textures_.create(create, err)) return false;
        }
        SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(owner_.device);
        if (!cmd) return fail(err, "SDL_AcquireGPUCommandBuffer");
        // No swapchain image is acquired yet, so a failure here can still cancel the command buffer.
        if (!upload_.record(cmd, frame, textures_, err) || !run_passes(cmd, frame, err)) {
            SDL_CancelGPUCommandBuffer(cmd);
            return false;
        }
        const bool probing = probe_.due(frame.frame_number());
        if (probing && !probe_.record_download(cmd, target_.color(), err)) {
            SDL_CancelGPUCommandBuffer(cmd);
            return false;
        }
        // Waits until a swapchain image is free (the display's own pacing). A minimized window has none; the frame is
        // then rendered but not shown, which is not an error.
        SDL_GPUTexture* swapchain = nullptr;
        Uint32 width = 0, height = 0;
        if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd, owner_.window, &swapchain, &width, &height)) {
            SDL_CancelGPUCommandBuffer(cmd);
            return fail(err, "SDL_WaitAndAcquireGPUSwapchainTexture");
        }
        if (swapchain) blit_to_window(cmd, swapchain, width, height);
        if (!submit(cmd, frame, probing, err)) return false;
        for (const TextureId id : frame.texture_destroys()) textures_.destroy(id);
        return true;
    }

private:
    // Runs the frame's passes, clears and draws in command order. Ends any open render pass before returning.
    bool run_passes(SDL_GPUCommandBuffer* cmd, const FrameList& frame, std::string& err) {
        SDL_GPURenderPass* pass = nullptr;
        size_t passes = 0, clears = 0, draws = 0;
        bool ok = true;
        for (const Command c : frame.commands()) {
            if (!ok) break;
            switch (c) {
                case Command::BeginPass:
                    pass = target_.begin(cmd, frame.pass_clear(passes++));
                    if (!pass) ok = fail(err, "SDL_BeginGPURenderPass");
                    break;
                case Command::Clear:
                    // SDL GPU clears only as a render pass begins (its load ops). So a clear inside a pass ends the
                    // render pass and begins another, which clears what the clear names and keeps the rest.
                    SDL_EndGPURenderPass(pass);
                    pass = target_.begin(cmd, frame.clears()[clears++]);
                    if (!pass) ok = fail(err, "SDL_BeginGPURenderPass");
                    break;
                case Command::Draw:
                    ok = draw(cmd, pass, frame.draws()[draws++], err);
                    break;
                case Command::EndPass:
                    SDL_EndGPURenderPass(pass);
                    pass = nullptr;
                    break;
                default:
                    break;   // BeginFrame, Present and the texture commands have no work here
            }
        }
        if (pass) SDL_EndGPURenderPass(pass);
        return ok;
    }

    bool draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, const DrawCall& d, std::string& err) {
        SDL_GPUGraphicsPipeline* pipeline = pipelines_->get(d, err);
        if (!pipeline) return false;
        SDL_GPUTextureSamplerBinding stages[2];
        for (int s = 0; s < 2; ++s) {
            // A stage without a texture samples the white texture: the pixel program samples both stages always.
            stages[s].texture = d.textures[s].texture != 0 ? textures_.get(d.textures[s].texture) : fixed_.white_texture();
            stages[s].sampler = samplers_.get(d.textures[s].sampler, err);
            if (!stages[s].sampler) return false;
        }
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        const SDL_GPUViewport viewport{d.viewport.x,     d.viewport.y,     d.viewport.width,
                                       d.viewport.height, d.viewport.min_z, d.viewport.max_z};
        SDL_SetGPUViewport(pass, &viewport);
        SDL_SetGPUStencilReference(pass, d.pipeline.stencil.ref);
        const SDL_GPUBufferBinding vertex_buffers[2] = {{upload_.arena_buffer(), d.vertices.offset},
                                                        {fixed_.defaults_buffer(), 0}};
        SDL_BindGPUVertexBuffers(pass, kVertexBufferSlot, vertex_buffers, 2);
        SDL_BindGPUFragmentSamplers(pass, 0, stages, 2);
        // Uniform slot 0 of each program holds its uniforms, slot 1 its part of the ProgramKey (program_uniforms.h).
        const VertexKeyUniforms vertex_key = vertex_key_uniforms(d.program, d.layout);
        const PixelKeyUniforms pixel_key = pixel_key_uniforms(d.program);
        SDL_PushGPUVertexUniformData(cmd, 0, &d.vertex_uniforms, sizeof d.vertex_uniforms);
        SDL_PushGPUVertexUniformData(cmd, 1, &vertex_key, sizeof vertex_key);
        SDL_PushGPUFragmentUniformData(cmd, 0, &d.pixel_uniforms, sizeof d.pixel_uniforms);
        SDL_PushGPUFragmentUniformData(cmd, 1, &pixel_key, sizeof pixel_key);
        if (d.indices.size != 0) {
            const SDL_GPUBufferBinding indices{upload_.arena_buffer(), d.indices.offset};
            SDL_BindGPUIndexBuffer(pass, &indices, SDL_GPU_INDEXELEMENTSIZE_16BIT);
            SDL_DrawGPUIndexedPrimitives(pass, d.count, 1, d.first, 0, 0);
        } else {
            SDL_DrawGPUPrimitives(pass, d.count, 1, d.first, 0);
        }
        return true;
    }

    // Scales the 640x480 back buffer to the swapchain image, whatever the window's size.
    void blit_to_window(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* swapchain, Uint32 width, Uint32 height) {
        SDL_GPUBlitInfo blit{};
        blit.source.texture = target_.color();
        blit.source.w = RenderTarget::kWidth;
        blit.source.h = RenderTarget::kHeight;
        blit.destination.texture = swapchain;
        blit.destination.w = width;
        blit.destination.h = height;
        blit.load_op = SDL_GPU_LOADOP_DONT_CARE;   // the blit writes every pixel
        blit.filter = SDL_GPU_FILTER_LINEAR;
        SDL_BlitGPUTexture(cmd, &blit);
    }

    // Submits the frame. At a probe frame it also waits for the GPU and reports: the download must be complete.
    bool submit(SDL_GPUCommandBuffer* cmd, const FrameList& frame, bool probing, std::string& err) {
        if (!probing) {
            if (!SDL_SubmitGPUCommandBuffer(cmd)) return fail(err, "SDL_SubmitGPUCommandBuffer");
            return true;
        }
        SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        if (!fence) return fail(err, "SDL_SubmitGPUCommandBufferAndAcquireFence");
        const bool finished = SDL_WaitForGPUFences(owner_.device, true, &fence, 1);
        SDL_ReleaseGPUFence(owner_.device, fence);
        if (!finished) return fail(err, "SDL_WaitForGPUFences");
        float clear[4];
        last_color_clear(frame, clear);
        probe_.report(frame.frame_number(), clear);
        return true;
    }

    DeviceOwner owner_;   // first: destroyed last
    FixedResources fixed_;
    RenderTarget target_;
    TextureStore textures_;
    FrameUpload upload_;
    SamplerCache samplers_;
    std::unique_ptr<PipelineCache> pipelines_;   // needs the shaders and the depth format, so made by initialize()
    FrameProbe probe_;
    TextureTable table_;
};

}  // namespace

std::unique_ptr<Backend> create_sdlgpu_backend(xplat_window* window, const SdlGpuOptions& options, std::string& err) {
    auto* sdl_window = static_cast<SDL_Window*>(xplat_window_native(window));
    // DXBC only (spec M3b-D3): of SDL's Windows drivers only Direct3D 12 accepts DXBC (shader model 5.1), so this pins
    // Direct3D 12. Without it, startup is refused (risk M3b-R5).
    SDL_GPUDevice* device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXBC, false, nullptr);
    if (!device) {
        err = std::string("SDL_CreateGPUDevice (Direct3D 12 with DXBC shaders): ") + SDL_GetError();
        return nullptr;
    }
    if (!SDL_ClaimWindowForGPUDevice(device, sdl_window)) {
        err = std::string("SDL_ClaimWindowForGPUDevice: ") + SDL_GetError();
        SDL_DestroyGPUDevice(device);
        return nullptr;
    }
    auto backend = std::make_unique<SdlGpuBackend>(device, sdl_window, options);
    if (!backend->initialize(err)) return nullptr;
    return backend;
}

}  // namespace rhi
```

In `libs/rhi/CMakeLists.txt`, replace:

```cmake
  src/sdlgpu/program_uniforms.cpp
  src/sdlgpu/fixed_programs.cpp)
```

with:

```cmake
  src/sdlgpu/program_uniforms.cpp
  src/sdlgpu/fixed_programs.cpp
  src/sdlgpu/gpu_formats.cpp
  src/sdlgpu/pipeline_cache.cpp
  src/sdlgpu/sampler_cache.cpp
  src/sdlgpu/texture_store.cpp
  src/sdlgpu/frame_upload.cpp
  src/sdlgpu/render_target.cpp
  src/sdlgpu/fixed_resources.cpp
  src/sdlgpu/frame_probe.cpp)
```

- [ ] **Step 5: The host options**

In `host/cli.h`, add `#include <vector>` after `#include <string>`, and add two fields at the end of `Options`, after
`run_for_seconds`:

```cpp
    std::vector<uint64_t> probe_frames;   // --probe-frames <n>[,<n>...]: frames whose image is checked (spec M3b §4.7)
    std::string probe_dir;                // --probe-dir <folder>: an existing folder for frame_<n>.bmp; "" = none
```

In `host/cli.cpp`, add a helper at the top of `namespace host`, before `kUsage`:

```cpp
namespace {

// "1500,2700,3000" -> {1500, 2700, 3000}: decimal frame numbers separated by single commas, nothing else.
bool parse_frame_list(const std::string& text, std::vector<uint64_t>& frames) {
    frames.clear();
    size_t start = 0;
    for (;;) {
        const size_t comma = text.find(',', start);
        const std::string item = text.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        if (item.empty() || item.find_first_not_of("0123456789") != std::string::npos) return false;
        frames.push_back(std::strtoull(item.c_str(), nullptr, 10));
        if (comma == std::string::npos) return true;
        start = comma + 1;
    }
}

}  // namespace
```

extend the usage text:

```cpp
const char* const kUsage =
    "usage: jsrf --xbe <default.xbe> [--data <dir>] [--userdata <dir>] [--log <file>] [--symbols <dir>] [--hidden-window] [--run-for <seconds>]\n"
    "            [--probe-frames <n>[,<n>...]] [--probe-dir <folder>]\n"
    "       jsrf --check-layout\n";
```

and in `parse_cli`, insert before the line `        // Every remaining flag takes one value; pick which field that value goes into.`:

```cpp
        if (a == "--probe-frames") {
            if (i + 1 >= argc || !parse_frame_list(argv[++i], o.probe_frames)) {
                err = "--probe-frames needs a comma-separated list of frame numbers";
                return std::nullopt;
            }
            continue;
        }
        if (a == "--probe-dir") {
            // The folder must exist: the backend writes into it during the run, so a typo fails at startup instead.
            std::error_code ec;
            if (i + 1 >= argc || !std::filesystem::is_directory(argv[i + 1], ec)) {
                err = "--probe-dir: folder does not exist";
                return std::nullopt;
            }
            o.probe_dir = argv[++i];
            continue;
        }
```

In `host/boot.cpp` (Step 11 of `boot()`), replace:

```cpp
    std::unique_ptr<rhi::Backend> backend = rhi::create_sdlgpu_backend(window, err);
```

with:

```cpp
    // The frame probe (spec M3b §4.7): the backend reports its lines through the host log, in order with the rest.
    rhi::SdlGpuOptions gpu_options;
    gpu_options.probe_frames = o.probe_frames;
    gpu_options.probe_dir = o.probe_dir;
    gpu_options.log = [](const std::string& line) { log::write(log::Level::Info, "%s", line.c_str()); };
    std::unique_ptr<rhi::Backend> backend = rhi::create_sdlgpu_backend(window, gpu_options, err);
```

- [ ] **Step 6: Run the tests and see them pass**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug
```

Expected: both warning-free, `100% tests passed`. Check that the GPU tests ran rather than skipped:

```powershell
& "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_tests.exe" --test-case="*SDL GPU*,*probe*,*textured*,*fixed-function indexed*,*clear inside a pass*,rhi values*,alpha blend*,a pipeline's*,the pipeline key*,sampler_info*,take_due_probes*,parse_cli reads --probe*" -s | Select-String "skipping|test cases|Status"
```

Expected: no `SDL GPU unavailable, skipping` line, 17 test cases, and `[doctest] Status: SUCCESS!`.

- [ ] **Step 7: Boot runs with probes**

The game's draws are not recorded yet (Task 7), so the probes see clear colours: frame 400 is in the second logo phase
(white clear, survey §1) and frame 1500 in the warning phase (black clear).

```powershell
$exe = "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\host\jsrf.exe"
$xbe = "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
1..5 | ForEach-Object {
    $u = Join-Path $env:TEMP ("jsrf_ud_" + [guid]::NewGuid())
    $p = Join-Path $env:TEMP ("jsrf_probe_" + [guid]::NewGuid()); New-Item -ItemType Directory $p | Out-Null
    & $exe --xbe $xbe --userdata $u --hidden-window --run-for 60 --log "$env:TEMP\jsrf_m3b_task3_$_.log" --probe-frames 400,1500 --probe-dir $p
    "run $_ exit=$LASTEXITCODE images=$((Get-ChildItem $p -Filter *.bmp).Count)"
    Remove-Item -Recurse -Force $u, $p
}
Select-String -Path "$env:TEMP\jsrf_m3b_task3_*.log" -Pattern "rhi: SDL GPU device|probe frame|TRAP|CRASH"
```

Expected, for each of the 5 runs: `exit=0 images=2`; the log has `rhi: SDL GPU device direct3d12`,
`probe frame 400: 0.0% differs from clear ffffff, 1 colours` and `probe frame 1500: 0.0% differs from clear 000000, 1
colours` (a number a little above 400 or 1500 is correct too: a frame the FrameQueue dropped is probed at the next
frame drawn); no `TRAP` and no `CRASH`. The saved images are game screens: they were in the temporary folder, which the
loop deleted; never copy them into the repository (AGENTS rule 3).

- [ ] **Step 8: Update README.md**

In `README.md`, replace:

```markdown
- **A GPU with Direct3D 12 or Vulkan support** (the host draws through SDL's GPU API; without one it refuses to start, exit code 1, and the log says `rhi: ...`).
```

with:

```markdown
- **A GPU with Direct3D 12 support** (the host draws through SDL's GPU API on Direct3D 12, with shaders compiled to DXBC at build time; without it the host refuses to start, exit code 1, and the log says `rhi: ...`).
- **The Windows SDK**, which the Visual Studio C++ workload and the Build Tools install. Its `fxc.exe` compiles the renderer's shaders during the build; if CMake cannot find it, configuring stops with a message naming the SDK component to install.
```

Replace:

```markdown
| `--check-layout` | Only verify that the XBE address range is reserved correctly, then exit | none |
```

with:

```markdown
| `--probe-frames <n>[,<n>...]` | At each listed frame, read the rendered 640×480 image back and log `probe frame <n>: <p>% differs from clear <rrggbb>, <k> colours`: the share of pixels whose colour differs from the frame's last clear colour, and how many distinct colours the image has. Frame numbers count the game's `Swap` calls (the window title counts the frames shown, which can be fewer). A listed frame that the renderer skipped is probed at the next frame it draws. The integration test uses this | no probes |
| `--probe-dir <folder>` | Also save each probed image as `frame_<n>.bmp` in this folder, which must exist. The images show the game's art: keep them out of the repository | images not saved |
| `--check-layout` | Only verify that the XBE address range is reserved correctly, then exit | none |
```

Replace `the host needs Direct3D 12 or Vulkan, and the log says` with `the host needs Direct3D 12, and the log says` (the
exit-code `1` row). In the exit-code `2` row, replace `Bad command line` with `Bad command line, including a malformed
--probe-frames list or a --probe-dir folder that doesn't exist` (both are `parse_cli` errors, which `host/main.cpp`
turns into exit code 2), with the two option names in backticks.

Replace:

```markdown
  The driver name is `direct3d12` or `vulkan`. If no GPU device can be created the host logs why and exits with 1.
```

with:

```markdown
  The driver name is always `direct3d12`: the renderer's shaders are DXBC, which only SDL's Direct3D 12 driver accepts. If no GPU device can be created the host logs why and exits with 1. With `--probe-frames`, each probed frame adds a `probe frame <n>: ...` line (see the options above).
```

Replace:

```markdown
and for M3a `rhi` (frame list validation, the frame queue, the null backend, and the SDL GPU backend on a hidden window, skipped on a machine with no Direct3D 12 or Vulkan)
```

with:

```markdown
and `rhi` (frame list validation and the M3b commands, the frame queue, the null backend, the probe statistics, the fixed GPU programs, and the SDL GPU backend drawing on a hidden window and reading frames back through the probe, skipped on a machine without Direct3D 12)
```

- [ ] **Step 9: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/rhi/include/rhi/rhi.h libs/rhi/src/sdlgpu libs/rhi/CMakeLists.txt host/cli.h host/cli.cpp host/boot.cpp tests/rhi/test_sdlgpu.cpp tests/rhi/test_sdlgpu_mapping.cpp tests/host/test_log_cli.cpp tests/CMakeLists.txt README.md
git -c user.email="jaylon@kobo.io" commit -m "rhi: SDL GPU backend draws the M3b command set on Direct3D 12; frame probe and --probe-frames/--probe-dir" -m "Frames render into an offscreen 640x480 back buffer with a depth-stencil target and are blitted to the window (plan ruling R2). One copy pass per frame uploads the arena and texture levels before the render passes, and destroyed textures are released after submission (ruling R3). Draws bind cached pipelines (PipelineState, VertexLayout, primitive) and samplers, the arena buffer, a defaults buffer for missing attributes and their uniform blocks; a Clear inside a pass restarts the render pass with matching load ops. The device takes DXBC only, which pins Direct3D 12 (spec M3b-D3). At probe frames the back buffer is read back, its statistics logged and, with --probe-dir, saved as a BMP (spec M3b-D10)." -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

---


### Task 4: `xgraphics` — Morton unswizzle and pixel expansion

Spec §4.1 (`libs/xgraphics`, C++17, no dependencies, umbrella §7.4), §4.3 "Formats" (swizzled A8R8G8B8 and X1R5G5B5 are
unswizzled and expanded to RGBA8 by `xgraphics`), §5.1 (`xgraphics` unit tests: unswizzle of known patterns at sizes
1×1–1024×1024 including non-square sizes; A8R8G8B8 and X1R5G5B5 expansion). Survey §6 confirms the order on the
game's own textures: "A8R8G8B8 / X1R5G5B5 decode correctly with the Morton swizzle (x bit first, interleaved)". The
rule is xemu's `generate_swizzle_masks` (NV2A swizzle): walk the size bits from 1 upward; at each step the x
dimension takes the next output bit if it still has bits, then the y dimension does; when one dimension runs out the
other takes every remaining bit. The two A1R5G5B5 (0x02) and R5G6B5 (0x05) expanders are part of the library's interface and cost a
few lines, so Task 6 can bind those formats too (never bound by this game, survey §6). The library builds for both
presets: it is added outside the `JSRF_BUILD_HOST` guard in the root `CMakeLists.txt`, like `libs/rhi`.

**Files:**
- Create: `libs/xgraphics/CMakeLists.txt`, `libs/xgraphics/include/xgraphics/xgraphics.h`,
  `libs/xgraphics/src/swizzle.cpp`, `libs/xgraphics/src/pixels.cpp`, `tests/xgraphics/test_swizzle.cpp`,
  `tests/xgraphics/test_pixels.cpp`
- Modify: `CMakeLists.txt` (root), `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: nothing (no dependencies).
- Produces (`libs/xgraphics/include/xgraphics/xgraphics.h`, CMake target `xgraphics`):
  ```cpp
  namespace xgraphics {
  uint32_t swizzle_offset(uint32_t x, uint32_t y, uint32_t width, uint32_t height);
  void unswizzle_rect(const void* swizzled, uint32_t width, uint32_t height, uint32_t bytes_per_pixel,
                      void* linear, uint32_t linear_pitch);
  void a8r8g8b8_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst);
  void x1r5g5b5_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst);
  void a1r5g5b5_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst);
  void r5g6b5_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst);
  }
  ```
  `swizzle_offset` returns a texel index (multiply by the bytes per pixel for a byte offset).

- [ ] **Step 1: Write the failing tests**

Create `tests/xgraphics/test_swizzle.cpp`:

```cpp
// Morton (Z-order) swizzle of 2D textures, as the NV2A and XGRAPHC lay them out (spec M3b §4.1, §5.1; survey §6).
// Expected offsets are worked by hand from the rule in xgraphics.h: output bits are handed out from bit 0 upward, x
// first, then y, while each dimension still has size bits left.
#include <doctest/doctest.h>
#include <xgraphics/xgraphics.h>

#include <cstdint>
#include <vector>

TEST_CASE("swizzle_offset 4x4: x takes bit 0, y bit 1, x bit 2, y bit 3") {
    // offset = x0 | y0 << 1 | x1 << 2 | y1 << 3
    const uint32_t expected[4][4] = {
        {0, 1, 4, 5},      // y = 0, x = 0..3
        {2, 3, 6, 7},      // y = 1
        {8, 9, 12, 13},    // y = 2
        {10, 11, 14, 15},  // y = 3
    };
    for (uint32_t y = 0; y < 4; ++y) {
        for (uint32_t x = 0; x < 4; ++x) {
            INFO("x " << x << " y " << y);
            CHECK(xgraphics::swizzle_offset(x, y, 4, 4) == expected[y][x]);
        }
    }
}

TEST_CASE("swizzle_offset 8x2: once y runs out of bits, x takes every remaining bit") {
    // Size bit 1: x -> bit 0, y -> bit 1. Size bits 2 and 4: only x is still wider, so x -> bits 2 and 3.
    // offset = x0 | y0 << 1 | x1 << 2 | x2 << 3
    const uint32_t expected[2][8] = {
        {0, 1, 4, 5, 8, 9, 12, 13},
        {2, 3, 6, 7, 10, 11, 14, 15},
    };
    for (uint32_t y = 0; y < 2; ++y) {
        for (uint32_t x = 0; x < 8; ++x) {
            INFO("x " << x << " y " << y);
            CHECK(xgraphics::swizzle_offset(x, y, 8, 2) == expected[y][x]);
        }
    }
}

TEST_CASE("swizzle_offset 2x8: once x runs out of bits, y takes every remaining bit") {
    // offset = x0 | y0 << 1 | y1 << 2 | y2 << 3, so row y holds offsets 2y and 2y + 1.
    for (uint32_t y = 0; y < 8; ++y) {
        INFO("y " << y);
        CHECK(xgraphics::swizzle_offset(0, y, 2, 8) == 2 * y);
        CHECK(xgraphics::swizzle_offset(1, y, 2, 8) == 2 * y + 1);
    }
}

TEST_CASE("swizzle_offset degenerate and large sizes") {
    CHECK(xgraphics::swizzle_offset(0, 0, 1, 1) == 0);
    for (uint32_t i = 0; i < 4; ++i) {
        CHECK(xgraphics::swizzle_offset(0, i, 1, 4) == i);   // one column: y alone
        CHECK(xgraphics::swizzle_offset(i, 0, 4, 1) == i);   // one row: x alone
    }
    // 1024x1024: x bit n -> output bit 2n, y bit n -> output bit 2n + 1.
    CHECK(xgraphics::swizzle_offset(1, 0, 1024, 1024) == 1);
    CHECK(xgraphics::swizzle_offset(0, 1, 1024, 1024) == 2);
    CHECK(xgraphics::swizzle_offset(512, 0, 1024, 1024) == (1u << 18));   // x bit 9
    CHECK(xgraphics::swizzle_offset(0, 512, 1024, 1024) == (1u << 19));   // y bit 9
    CHECK(xgraphics::swizzle_offset(1023, 1023, 1024, 1024) == 0xFFFFFu);
    // 1024x16: x and y bits 0-3 interleave into output bits 0-7, then x bits 4-9 take output bits 8-13.
    CHECK(xgraphics::swizzle_offset(16, 0, 1024, 16) == (1u << 8));        // x bit 4
    CHECK(xgraphics::swizzle_offset(0, 8, 1024, 16) == (1u << 7));         // y bit 3
    CHECK(xgraphics::swizzle_offset(1023, 15, 1024, 16) == 0x3FFFu);
}

TEST_CASE("swizzle_offset maps every texel of every power-of-two size from 1x1 to 1024x1024 to a distinct offset") {
    // A bijection onto [0, width * height) for all 121 size pairs, square and non-square.
    for (uint32_t w = 1; w <= 1024; w *= 2) {
        for (uint32_t h = 1; h <= 1024; h *= 2) {
            std::vector<bool> seen(size_t(w) * h, false);
            bool ok = true;
            for (uint32_t y = 0; y < h && ok; ++y) {
                for (uint32_t x = 0; x < w && ok; ++x) {
                    const uint32_t o = xgraphics::swizzle_offset(x, y, w, h);
                    ok = o < seen.size() && !seen[o];
                    if (ok) seen[o] = true;
                }
            }
            INFO(w << "x" << h);
            CHECK(ok);
        }
    }
}

TEST_CASE("unswizzle_rect moves each texel from its Morton offset to its row-major place") {
    // 4x4, one byte per texel: the swizzled byte at offset k holds k, so linear texel (x, y) must hold
    // swizzle_offset(x, y), the table of the 4x4 test above.
    uint8_t swizzled[16];
    for (uint8_t k = 0; k < 16; ++k) swizzled[k] = k;
    uint8_t linear[16] = {};
    xgraphics::unswizzle_rect(swizzled, 4, 4, 1, linear, 4);
    const uint8_t expected[16] = {0, 1, 4, 5, 2, 3, 6, 7, 8, 9, 12, 13, 10, 11, 14, 15};
    for (int i = 0; i < 16; ++i) CHECK(linear[i] == expected[i]);
}

TEST_CASE("unswizzle_rect copies whole multi-byte texels and leaves the pitch padding alone") {
    // 8x2, two bytes per texel, a 20-byte pitch (16 bytes of texels + 4 of padding). Swizzled texel k holds
    // {k, 0x80 | k}. Linear texel (x, y) holds the swizzled texel at offset (8x2 table above).
    uint8_t swizzled[32];
    for (uint8_t k = 0; k < 16; ++k) {
        swizzled[2 * k] = k;
        swizzled[2 * k + 1] = uint8_t(0x80 | k);
    }
    uint8_t linear[40];
    for (uint8_t& b : linear) b = 0xEE;
    xgraphics::unswizzle_rect(swizzled, 8, 2, 2, linear, 20);
    // Row 0: x = 5 is offset 9; row 1: x = 7 is offset 15, x = 0 is offset 2.
    CHECK(linear[5 * 2] == 9);
    CHECK(linear[5 * 2 + 1] == (0x80 | 9));
    CHECK(linear[20 + 7 * 2] == 15);
    CHECK(linear[20 + 7 * 2 + 1] == (0x80 | 15));
    CHECK(linear[20 + 0] == 2);
    for (int pad = 16; pad < 20; ++pad) {
        CHECK(linear[pad] == 0xEE);        // row 0 padding
        CHECK(linear[20 + pad] == 0xEE);   // row 1 padding
    }
}
```

Create `tests/xgraphics/test_pixels.cpp`:

```cpp
// Pixel expansion to tightly packed RGBA8 (spec M3b §4.3 Formats, §5.1). 16-bit sources are little-endian, as the
// Xbox stores them; the test arrays are uint16_t on a little-endian host (x86 and x64), so they lie in memory the same
// way. 5-bit channels widen as (v << 3) | (v >> 2) and 6-bit ones as (v << 2) | (v >> 4), so 0 -> 0 and max -> 255.
#include <doctest/doctest.h>
#include <xgraphics/xgraphics.h>

#include <cstdint>

namespace {

void check_rgba(const uint8_t* got, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    CHECK(got[0] == r);
    CHECK(got[1] == g);
    CHECK(got[2] == b);
    CHECK(got[3] == a);
}

}  // namespace

TEST_CASE("a8r8g8b8_to_rgba8 reorders B, G, R, A bytes to R, G, B, A") {
    const uint8_t src[8] = {0x10, 0x20, 0x30, 0x40, 0xFF, 0x00, 0x80, 0x01};   // two pixels, B G R A each
    uint8_t dst[8] = {};
    xgraphics::a8r8g8b8_to_rgba8(src, 2, dst);
    check_rgba(dst, 0x30, 0x20, 0x10, 0x40);
    check_rgba(dst + 4, 0x80, 0x00, 0xFF, 0x01);
}

TEST_CASE("x1r5g5b5_to_rgba8 widens 5-bit channels and makes alpha opaque") {
    // 0x4210: R = G = B = 16 -> (16 << 3) | (16 >> 2) = 128 | 4 = 132. Bit 15 is unused (X), so 0x8000 is black.
    const uint16_t src[6] = {0x7FFF, 0x7C00, 0x03E0, 0x001F, 0x4210, 0x8000};
    uint8_t dst[24] = {};
    xgraphics::x1r5g5b5_to_rgba8(src, 6, dst);
    check_rgba(dst + 0, 255, 255, 255, 255);
    check_rgba(dst + 4, 255, 0, 0, 255);
    check_rgba(dst + 8, 0, 255, 0, 255);
    check_rgba(dst + 12, 0, 0, 255, 255);
    check_rgba(dst + 16, 132, 132, 132, 255);
    check_rgba(dst + 20, 0, 0, 0, 255);
}

TEST_CASE("a1r5g5b5_to_rgba8 takes alpha from bit 15") {
    const uint16_t src[3] = {0x8000, 0x7FFF, 0xFC00};
    uint8_t dst[12] = {};
    xgraphics::a1r5g5b5_to_rgba8(src, 3, dst);
    check_rgba(dst + 0, 0, 0, 0, 255);
    check_rgba(dst + 4, 255, 255, 255, 0);
    check_rgba(dst + 8, 255, 0, 0, 255);
}

TEST_CASE("r5g6b5_to_rgba8 widens 5-6-5 channels") {
    // 0x8410: R = 16 -> 132, G = (0x8410 >> 5) & 63 = 32 -> (32 << 2) | (32 >> 4) = 130, B = 16 -> 132.
    // 0x0841: R = 1 -> 8, G = (0x0841 >> 5) & 63 = 2 -> 8, B = 1 -> 8.
    const uint16_t src[5] = {0xF800, 0x07E0, 0x001F, 0x8410, 0x0841};
    uint8_t dst[20] = {};
    xgraphics::r5g6b5_to_rgba8(src, 5, dst);
    check_rgba(dst + 0, 255, 0, 0, 255);
    check_rgba(dst + 4, 0, 255, 0, 255);
    check_rgba(dst + 8, 0, 0, 255, 255);
    check_rgba(dst + 12, 132, 130, 132, 255);
    check_rgba(dst + 16, 8, 8, 8, 255);
}
```

Register them in `tests/CMakeLists.txt`, after the `rhi` block (line 33):

```cmake
# xgraphics: Morton swizzle and pixel expansion (spec M3b §4.1). Builds on x86 and x64.
target_sources(jsrf_tests PRIVATE xgraphics/test_swizzle.cpp xgraphics/test_pixels.cpp)
target_link_libraries(jsrf_tests PRIVATE xgraphics)
```

- [ ] **Step 2: Run the build and see it fail**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug -NoTest
```

Expected: the compile of `test_swizzle.cpp` fails with `C1083: Cannot open include file: 'xgraphics/xgraphics.h'`
(the `xgraphics` name links as a plain library name until the target exists).

- [ ] **Step 3: Implement**

Create `libs/xgraphics/CMakeLists.txt`:

```cmake
# Xbox graphics helpers (spec M3b §4.1, umbrella §7.4): Morton swizzle and pixel expansion. Portable C++17 with no
# dependencies, built for x86 and x64 alike; xd3d8 uses it to convert textures for rhi.
add_library(xgraphics STATIC
  src/swizzle.cpp
  src/pixels.cpp)
target_include_directories(xgraphics PUBLIC include PRIVATE src)
target_compile_features(xgraphics PUBLIC cxx_std_17)
```

In the root `CMakeLists.txt`, add the library after `libs/rhi` (it is outside the `JSRF_BUILD_HOST` guard, so both
presets build it):

```cmake
add_subdirectory(libs/rhi)
add_subdirectory(libs/xgraphics)
add_subdirectory(libs/xd3d8)
```

Create `libs/xgraphics/include/xgraphics/xgraphics.h`:

```cpp
#pragma once
// xgraphics: what XGRAPHC and the NV2A do to texture memory, for the host (spec M3b §4.1, umbrella §7.4).
//  * Swizzled textures store their texels in Morton (Z) order. The NV2A order (xemu generate_swizzle_masks; survey §6
//    checked it on the game's own A8R8G8B8 and X1R5G5B5 textures): output bits are handed out from bit 0 upward, x
//    first, then y, at each size bit 1, 2, 4, ... where that dimension still has bits; once one dimension runs out, the
//    other takes every remaining bit. Sizes are powers of two up to 4096 (the D3D limit).
//  * The expanders turn Xbox pixel formats into tightly packed RGBA8 (R, G, B, A bytes), which is what rhi uploads.
#include <cstdint>

namespace xgraphics {

// The texel index (not the byte offset) of (x, y) in a swizzled width x height surface. x < width, y < height.
uint32_t swizzle_offset(uint32_t x, uint32_t y, uint32_t width, uint32_t height);

// Copies a whole swizzled width x height surface of bytes_per_pixel texels into row-major order, row y starting at
// linear + y * linear_pitch. Bytes past width * bytes_per_pixel in each row are left untouched.
void unswizzle_rect(const void* swizzled, uint32_t width, uint32_t height, uint32_t bytes_per_pixel, void* linear,
                    uint32_t linear_pitch);

// Source pixels as they lie in Xbox memory (little-endian); destination 4 bytes per pixel, R, G, B, A.
void a8r8g8b8_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst);   // src bytes B, G, R, A
void x1r5g5b5_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst);   // bit 15 unused; alpha = 255
void a1r5g5b5_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst);   // bit 15 alpha: 255 or 0
void r5g6b5_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst);     // alpha = 255

}  // namespace xgraphics
```

Create `libs/xgraphics/src/swizzle.cpp`:

```cpp
// Morton swizzle (spec M3b §4.1; the rule is in xgraphics.h).
#include "xgraphics/xgraphics.h"

#include <cstring>
#include <vector>

namespace xgraphics {
namespace {

// The output bits x and y own in a width x height surface: xemu's generate_swizzle_masks. At each size bit, x takes
// the next output bit if x still has that bit, then y does. size_bit is 64-bit so the loop cannot wrap.
void swizzle_masks(uint32_t width, uint32_t height, uint32_t& x_mask, uint32_t& y_mask) {
    x_mask = 0;
    y_mask = 0;
    uint32_t out_bit = 1;
    for (uint64_t size_bit = 1; size_bit < width || size_bit < height; size_bit <<= 1) {
        if (size_bit < width) {
            x_mask |= out_bit;
            out_bit <<= 1;
        }
        if (size_bit < height) {
            y_mask |= out_bit;
            out_bit <<= 1;
        }
    }
}

// Spreads the bits of `value`, lowest first, over the set bits of `mask`, lowest first (what the x86 PDEP
// instruction does).
uint32_t deposit_bits(uint32_t value, uint32_t mask) {
    uint32_t result = 0;
    for (uint32_t value_bit = 1; mask != 0; value_bit <<= 1) {
        const uint32_t lowest = mask & (~mask + 1);   // the lowest set bit of mask
        if (value & value_bit) result |= lowest;
        mask &= mask - 1;                             // drop that bit
    }
    return result;
}

}  // namespace

uint32_t swizzle_offset(uint32_t x, uint32_t y, uint32_t width, uint32_t height) {
    uint32_t x_mask, y_mask;
    swizzle_masks(width, height, x_mask, y_mask);
    return deposit_bits(x, x_mask) | deposit_bits(y, y_mask);
}

void unswizzle_rect(const void* swizzled, uint32_t width, uint32_t height, uint32_t bytes_per_pixel, void* linear,
                    uint32_t linear_pitch) {
    uint32_t x_mask, y_mask;
    swizzle_masks(width, height, x_mask, y_mask);
    // The two masks share no bit, so offset(x, y) = offset(x, 0) | offset(0, y): one table for the columns, one
    // deposit per row.
    std::vector<uint32_t> column_offset(width);
    for (uint32_t x = 0; x < width; ++x) column_offset[x] = deposit_bits(x, x_mask);
    const auto* src = static_cast<const uint8_t*>(swizzled);
    auto* dst = static_cast<uint8_t*>(linear);
    for (uint32_t y = 0; y < height; ++y) {
        const uint32_t row_offset = deposit_bits(y, y_mask);
        uint8_t* row = dst + size_t(y) * linear_pitch;
        for (uint32_t x = 0; x < width; ++x) {
            const size_t texel = size_t(column_offset[x] | row_offset);
            std::memcpy(row + size_t(x) * bytes_per_pixel, src + texel * bytes_per_pixel, bytes_per_pixel);
        }
    }
}

}  // namespace xgraphics
```

Create `libs/xgraphics/src/pixels.cpp`:

```cpp
// Pixel expansion to RGBA8 (spec M3b §4.3 Formats). Channel layouts are the D3DFMT ones: X1R5G5B5 / A1R5G5B5 =
// bit 15 X/A, 14-10 R, 9-5 G, 4-0 B; R5G6B5 = 15-11 R, 10-5 G, 4-0 B; A8R8G8B8 = bytes B, G, R, A in memory.
#include "xgraphics/xgraphics.h"

namespace xgraphics {
namespace {

// Widening by bit replication: the top bits repeat into the new low bits, so 0 stays 0 and the maximum becomes 255.
uint8_t widen5(uint32_t v) { return uint8_t((v << 3) | (v >> 2)); }
uint8_t widen6(uint32_t v) { return uint8_t((v << 2) | (v >> 4)); }

// One little-endian 16-bit pixel. Read byte by byte: the source has no alignment guarantee.
uint32_t pixel16(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8); }

void put(uint8_t* dst, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    dst[0] = r;
    dst[1] = g;
    dst[2] = b;
    dst[3] = a;
}

}  // namespace

void a8r8g8b8_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst) {
    const auto* s = static_cast<const uint8_t*>(src);
    for (uint32_t i = 0; i < pixel_count; ++i, s += 4, dst += 4) put(dst, s[2], s[1], s[0], s[3]);
}

void x1r5g5b5_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst) {
    const auto* s = static_cast<const uint8_t*>(src);
    for (uint32_t i = 0; i < pixel_count; ++i, s += 2, dst += 4) {
        const uint32_t v = pixel16(s);
        put(dst, widen5((v >> 10) & 31), widen5((v >> 5) & 31), widen5(v & 31), 255);
    }
}

void a1r5g5b5_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst) {
    const auto* s = static_cast<const uint8_t*>(src);
    for (uint32_t i = 0; i < pixel_count; ++i, s += 2, dst += 4) {
        const uint32_t v = pixel16(s);
        put(dst, widen5((v >> 10) & 31), widen5((v >> 5) & 31), widen5(v & 31), (v & 0x8000) ? 255 : 0);
    }
}

void r5g6b5_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst) {
    const auto* s = static_cast<const uint8_t*>(src);
    for (uint32_t i = 0; i < pixel_count; ++i, s += 2, dst += 4) {
        const uint32_t v = pixel16(s);
        put(dst, widen5((v >> 11) & 31), widen6((v >> 5) & 63), widen5(v & 31), 255);
    }
}

}  // namespace xgraphics
```

- [ ] **Step 4: Run the tests and see them pass**

Each preset in its own PowerShell process:

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug
```
```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```

Quick check of just this task's cases:

```powershell
& "C:\Users\jaylo\JSRF Decompilation\build\win-x64-debug\tests\jsrf_tests.exe" --test-case="swizzle_offset*,unswizzle_rect*,*_to_rgba8*"
```

Expected: 11 test cases pass; both builds warning-free; every ctest passes (`unit`, `validate_symbols`, and on x86
`integration`, `header_overwrite`).

- [ ] **Step 5: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xgraphics CMakeLists.txt tests/xgraphics tests/CMakeLists.txt
git -c user.email="jaylon@kobo.io" commit -m "xgraphics: NV2A Morton unswizzle and pixel expansion to RGBA8" -m "New library libs/xgraphics (spec M3b §4.1), C++17 with no dependencies, built for x86 and x64. swizzle_offset follows xemu's generate_swizzle_masks (x bit first, interleaved while both dimensions have bits, then the longer one takes the rest; survey §6). Expanders for A8R8G8B8, X1R5G5B5, A1R5G5B5 and R5G6B5. Tests: hand-computed offsets for 4x4, 8x2, 2x8, 1024x1024 and 1024x16, a bijection check over every power-of-two size pair from 1x1 to 1024x1024, and known pixel values for each expander." -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

---

### Task 5: `xd3d8` default state, draw state and the frame builder

Spec M3b-D7 and §4.3 "Default state" (verified and extended by facts §5 and spec amendment 1: states 57–145 from the
dword table 0x0019A5C0 skipping 116 SWAPFILTER and 135 MULTISAMPLEMODE; ZENABLE from the auto depth surface; complex
states 117–145 through their setters; the byte table 0x0019A5A0 for all four stages, then TEXCOORDINDEX = stage, then
stage 0 COLOROP MODULATE / ALPHAOP SELECTARG1; identity transforms from 0x0019A170; SetScreenSpaceOffset(0, 0) = 0.53125;
a whole-target viewport, carry-over "initial viewport"). Spec §4.3 "Snapshot at each draw" with the value enums of
facts §7 (GL-valued compare, blend, blend-op and stencil-op values; INCRSAT/DECRSAT 0x1E02/0x1E03, amendment 9),
amendment 11 (the culled winding is the one CULLMODE names; FRONTFACE ignored), amendment 10 (BLENDTEXTUREALPHA = 14;
CURRENT on stage 0 is DIFFUSE; the "TEXTURE without a texture passes CURRENT through" rule of 0x00197EF0/0x00197F90),
M3b-D8 (a pixel-shader handle keys stage 0 = TEXTURE × DIFFUSE), and the sampler rules (MIPFILTER NONE → no mipmaps).
Spec §4.3 "Clears" and §4.6: the frame being recorded becomes a FrameList that `xd3d8` begins lazily, each `Clear`
is a `clear` command inside the frame's pass (so the mid-frame Z + stencil clear of survey §2.2 lands between the draws
it separates), and `Swap` ends the pass, presents and pushes. This replaces M3a's `Device::frame_clear`. Draws are not
recorded yet (Task 7).

Plan rulings this task relies on:
- **Tables through `Services`.** The default-state tables are not read through `guest_ptr`: unit tests have no XBE
  mapped at 0x0019A170, and every xd3d8 test creates a device, so the tables are
  reached the way the D3D shadow globals already are: `Services` gains `d3d_tables`, the host address of guest
  0x0019A170 (the mapped XBE's D3D section, 0x0018CB40–0x0019E337 in Ghidra's segment list), and `D3dFixture` passes a
  test buffer. All reads are bounds-checked against 0x0019A170–0x0019A724 like `Shadows`.
- **The fixture's fake tables** hold the identity matrix, the 32 stage bytes and D3D's documented defaults for the
  render states `xd3d8` reads (all from facts §5), written by the test from named values, not copied from the XBE.
- **Dirty bits of the bulk loads are not modelled**: SetRenderStateNotInline ORs dirty bits for states 82–116 and
  SetTextureStageStateNotInline for most stage states; the only reader of 0x0019DED8 is the original draw code, which
  `xd3d8` replaces. The setters the loop calls (complex states, transforms, TexCoordIndex) still OR theirs.
- **Pass-through keeps stage numbers.** rhi stage n is D3D stage n, so its texture slot and texture coordinates stay
  stage n's (no remapping table). A pass-through stage 0 becomes SELECTARG1(DIFFUSE); a pass-through stage 1 becomes
  Disable; any active stage from 2 on warns once and is dropped. Facts §8: after the pass-through rule only stages 0
  and 1 are ever active, so for this game this is exactly the spec's "at most two active stages".
- **Unmapped pipeline values.** `pipeline_state(const Device&)` keeps its plain call shape; a defaulted
  `bool* unmapped` reports a value with no rhi equivalent so Task 7 can skip with reason "state" (spec §4.3).
- **Fixed-function viewport (ruling R7).** `viewport()` is the D3D viewport shifted by `kScreenSpaceOffset` (0.53125)
  in x and y, as the spec text Task 1 writes (§4.3 "Viewport") says: the NV2A adds the screen-space offset to
  fixed-function positions too.

**Files:**
- Create: `libs/xd3d8/src/render_states.h`, `libs/xd3d8/src/default_state.h`, `libs/xd3d8/src/default_state.cpp`,
  `libs/xd3d8/src/draw_state.h`, `libs/xd3d8/src/draw_state.cpp`, `libs/xd3d8/src/frame_builder.h`,
  `libs/xd3d8/src/frame_builder.cpp`, `tests/xd3d8/test_default_state.cpp`, `tests/xd3d8/test_draw_state.cpp`,
  `tests/xd3d8/test_frame_builder.cpp`
- Modify: `libs/xd3d8/include/xd3d8/xd3d8.h`, `libs/xd3d8/src/device.h`, `libs/xd3d8/src/device.cpp`,
  `libs/xd3d8/src/present.cpp`, `libs/xd3d8/CMakeLists.txt`, `host/boot.cpp`, `tests/xd3d8/d3d_fixture.h`,
  `tests/xd3d8/test_present.cpp`, `tests/xd3d8/test_state.cpp`, `tests/xd3d8/test_shaders.cpp`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: Task 2's `rhi` additions: `rhi::PipelineState`, `rhi::StencilState`,
  `rhi::CompareFunc`, `rhi::BlendFactor`, `rhi::BlendOp`, `rhi::StencilOp`, `rhi::CullMode`, `rhi::FrontFace`,
  `rhi::ProgramKey`, `rhi::StageKey`, `rhi::StageOp`, `rhi::StageArg`, `rhi::Sampler`, `rhi::Filter`,
  `rhi::AddressMode`, `rhi::Viewport`, `rhi::PixelUniforms`, `rhi::FrameList::clear(const ClearOp&)` and
  `rhi::FrameList::clears()` (`const std::vector<ClearOp>&`, the i-th record of the i-th Clear command),
  `rhi::Command::Clear`, `rhi::validate` (Clear only inside a pass). M3a: `detail::shadows()`, `kRenderStateBase`,
  `kTextureStateBase`, `kTextureStageStride`, `detail::device()`, the complex render-state setters, `SetTransform`,
  `SetRenderTarget`, the texture-state setters.
- Produces (`libs/xd3d8/src`, namespace `xd3d8::detail`):
  ```cpp
  void load_default_state(Device& d);                               // default_state.h
  rhi::PipelineState pipeline_state(const Device& d, bool* unmapped = nullptr);   // draw_state.h (see rulings)
  bool pixel_key(const Device& d, rhi::ProgramKey& key);            // sets stages[] and alpha_test only
  rhi::Sampler sampler(const Device& d, int stage);
  rhi::Viewport viewport(const Device& d);
  rhi::FrameList& frame();                                          // frame_builder.h
  ```
  Also:
  ```cpp
  // xd3d8.h
  constexpr DWORD kD3DTablesBase = 0x0019A170;   // facts §5: identity, stage bytes, render-state dwords
  constexpr DWORD kD3DTablesEnd = 0x0019A724;
  struct Services { rhi::FrameQueue* frames; uint8_t* d3d_globals; const uint8_t* d3d_tables = nullptr; };
  // render_states.h: named state numbers (enum RenderState kRs*, enum TextureStageState kTss*, D3DTOP kTop*, D3DTA kTa*,
  // D3DTEXF kTexf*, D3DTADDRESS kTaddress*), kStages = 4, and the readers
  DWORD render_state(DWORD state);                // D3D_g_RenderState[state] through shadows()
  DWORD stage_state(DWORD stage, DWORD t);        // D3D_g_DeferredTextureState[stage * 32 + t]
  // default_state.h
  constexpr float kScreenSpaceOffset = 0.53125f;  // SetScreenSpaceOffset(0, 0) (facts §2); used by Tasks 7 and 10
  void attach_default_state_tables(const uint8_t* base);   // set_services calls it
  // draw_state.h
  rhi::PixelUniforms pixel_uniforms(const Device& d);      // alpha_ref = ALPHAREF / 255
  bool stage_uses_texture(const rhi::StageKey& stage);     // which TextureBinding slots a draw must fill
  // frame_builder.h
  rhi::FrameList finish_frame();                           // Swap: EndPass + Present, hands the list over
  // device.h, in Device (replaces frame_clear)
  rhi::FrameList recording; bool recording_open = false;
  ```

- [ ] **Step 1: Write the failing tests**

In `tests/xd3d8/d3d_fixture.h`, give the fixture its default-state tables and three helpers. Replace the struct and
add `default_tables()` above it:

```cpp
// Fake XDK default-state tables for 0x0019A170-0x0019A724 (spec M3b-D7; facts §5), written from named values: the
// identity matrix (0x0019A170), the texture-stage byte table (0x0019A5A0) and, in the render-state dword table
// (0x0019A5C0, state s at + (s - 57) * 4), D3D's defaults for the states xd3d8 reads. Every other state is 0; the two
// entries the loop skips hold the 0xDEADBEEF placeholders, as in the XBE.
inline std::vector<uint8_t> default_tables() {
    using xd3d8::kD3DTablesBase;
    std::vector<uint8_t> t(xd3d8::kD3DTablesEnd - kD3DTablesBase, 0);
    auto put = [&t](uint32_t address, uint32_t value) { std::memcpy(&t[address - kD3DTablesBase], &value, 4); };
    const float one = 1.0f;
    uint32_t one_bits;
    std::memcpy(&one_bits, &one, 4);
    for (uint32_t i = 0; i < 4; ++i) put(0x0019A170 + i * 5 * 4, one_bits);   // m[i][i] = 1
    // ADDRESSU/V/W WRAP, MAG/MIN POINT, MIP NONE, LODBIAS 0, MAXMIP 0, MAXANISO 1, ..., COLOROP DISABLE, COLORARG0
    // CURRENT, COLORARG1 TEXTURE, COLORARG2 CURRENT, ALPHAOP DISABLE, ALPHAARG0 CURRENT, ALPHAARG1 TEXTURE,
    // ALPHAARG2 CURRENT, RESULTARG CURRENT, then zeros (facts §5 byte table).
    const uint8_t stage_bytes[32] = {1, 1, 1, 1, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1, 2, 1, 1, 1, 2, 1, 1};
    std::memcpy(&t[0x0019A5A0 - kD3DTablesBase], stage_bytes, sizeof stage_bytes);
    auto state = [&put](uint32_t s, uint32_t value) { put(0x0019A5C0 + (s - 57) * 4, value); };
    state(57, 0x203);          // ZFUNC LEQUAL
    state(58, 0x207);          // ALPHAFUNC ALWAYS
    state(62, 1);              // SRCBLEND ONE (DESTBLEND 63 stays ZERO)
    state(64, 1);              // ZWRITEENABLE
    state(67, 0x01010101);     // COLORWRITEENABLE: A, R, G, B
    state(68, 0x1E00);         // STENCILZFAIL KEEP
    state(69, 0x1E00);         // STENCILPASS KEEP
    state(70, 0x207);          // STENCILFUNC ALWAYS
    state(72, 0xFFFFFFFF);     // STENCILMASK
    state(73, 0xFFFFFFFF);     // STENCILWRITEMASK
    state(74, 0x8006);         // BLENDOP ADD
    state(92, 1);              // LIGHTING
    state(116, 0xDEADBEEF);    // SWAPFILTER placeholder (skipped)
    state(120, 0x1B02);        // FILLMODE SOLID
    state(121, 0x1B02);        // BACKFILLMODE SOLID
    state(124, 2);             // ZENABLE USEW, overwritten by the auto-depth rule
    state(126, 0x1E00);        // STENCILFAIL KEEP
    state(127, 0x900);         // FRONTFACE CW
    state(128, 0x901);         // CULLMODE CCW
    state(129, 0xFFFFFFFF);    // TEXTUREFACTOR
    state(133, 1);             // MULTISAMPLEANTIALIAS
    state(134, 0xFFFFFFFF);    // MULTISAMPLEMASK
    state(135, 0xDEADBEEF);    // MULTISAMPLEMODE placeholder (skipped)
    return t;
}

struct D3dFixture : KernelFixture {
    rhi::FrameQueue frames{2};
    // Stands in for the XBE's D3D data at 0x0019DCE0-0x0019E340 (spec M3a-D5).
    std::vector<uint8_t> d3d_globals = std::vector<uint8_t>(xd3d8::kD3DGlobalsEnd - xd3d8::kD3DGlobalsBase, 0);
    // Stands in for the default-state tables (spec M3b-D7). A test may change entries before creating the device.
    std::vector<uint8_t> d3d_tables = default_tables();

    explicit D3dFixture(xkrnl::HostHooks hooks = {}) : KernelFixture(hooks) {
        // The same precise-timer request the host makes at startup: the unit-test binary has created hidden windows by
        // now, and without it timed waits wake on the 15.6 ms tick (docs/superpowers/notes/2026-10-02-m3a-surface.md).
        xplat_request_precise_timers();
        kernel->start_services();
        xd3d8::set_services(xd3d8::Services{&frames, d3d_globals.data(), d3d_tables.data()});
    }
    // The shadow dword at guest address `address`, as the game would read it.
    uint32_t shadow(uint32_t address) const {
        uint32_t v;
        std::memcpy(&v, &d3d_globals[address - xd3d8::kD3DGlobalsBase], 4);
        return v;
    }
    // Writes D3D_g_RenderState[state] the way the game mirrors a simple render state itself (notes §2.1).
    void set_render_state(uint32_t state, uint32_t value) {
        std::memcpy(&d3d_globals[0x0019E0E0 + state * 4 - xd3d8::kD3DGlobalsBase], &value, 4);
    }
    // Writes D3D_g_DeferredTextureState[stage * 32 + t], as the game's inlined SetTextureStageState does.
    void set_stage_state(uint32_t stage, uint32_t t, uint32_t value) {
        std::memcpy(&d3d_globals[0x0019DEE0 + stage * 0x80 + t * 4 - xd3d8::kD3DGlobalsBase], &value, 4);
    }
    // Zeroes the dirty word 0x0019DED8, for tests that check which bits one call ORs in.
    void clear_dirty() { std::memset(&d3d_globals[0x0019DED8 - xd3d8::kD3DGlobalsBase], 0, 4); }
    ~D3dFixture() {
        // Before the kernel goes: the device's vblank timer lives in the kernel's timer queue.
        xd3d8::detail::destroy_device();
        xd3d8::set_services(xd3d8::Services{});
    }
};
```

Three M3a tests read the globals as if `CreateDevice` left them untouched; with the defaults loaded they no longer
are. In `tests/xd3d8/test_state.cpp`:
- In "SetRenderState_Simple writes no shadow slot; the game mirrors those 17 states itself", replace the loop that
  checks every byte is 0 with a before/after comparison:
  ```cpp
      const std::vector<uint8_t> before = f.d3d_globals;
      // 0x001507EC-0x001507FA: MOV ECX,0x4037C (shade mode); MOV EDX,ESI; CALL 0x0018E930. notes §2.1.
      D3DDevice_SetRenderState_Simple(0x4037C, 0x1D01);
      CHECK(f.d3d_globals == before);
  ```
- In "texture-stage setters write D3D_g_DeferredTextureState ...", add `f.clear_dirty();` right after
  `create_jsrf_device();` (the default state's setters OR their own bits at CreateDevice).

In `tests/xd3d8/test_shaders.cpp`, in "SetPixelShader(0) adds 0x2000 only after a shader whose def[0x20] | def[0x24]
was non-zero", add `f.clear_dirty();` right after `create_jsrf_device();`.

In `tests/xd3d8/test_present.cpp`, the clear is now a command inside the pass. In the first test case replace
`REQUIRE(frame.pass_count() == 1);` and the `pass_clear(0)` line with:

```cpp
    REQUIRE(frame.pass_count() == 1);
    CHECK_FALSE(frame.pass_clear(0).color);   // the pass itself clears nothing; Clear is a command inside it
    REQUIRE(frame.clears().size() == 1);
    const rhi::ClearOp& clear = frame.clears()[0];
```

and rename the case to "Clear on the back buffer becomes a clear command in the frame, and Swap hands the frame over".
In "a frame without a Clear presents with no colour clear" replace the CHECK with:

```cpp
    CHECK(frame.clears().empty());
    CHECK_FALSE(frame.pass_clear(0).color);
```

Create `tests/xd3d8/test_default_state.cpp`:

```cpp
// The D3D default state at CreateDevice and Reset (spec M3b-D7, §4.3; facts §5: what 0x001919C0 does).
#include <doctest/doctest.h>

#include <cstring>

#include "d3d_fixture.h"

using namespace xd3d8;

namespace {

constexpr uint32_t kRenderStates = 0x0019E0E0;   // D3D_g_RenderState
constexpr uint32_t kStageStates = 0x0019DEE0;    // D3D_g_DeferredTextureState, 0x80 bytes per stage

uint32_t render_slot(const D3dFixture& f, uint32_t state) { return f.shadow(kRenderStates + state * 4); }
uint32_t stage_slot(const D3dFixture& f, uint32_t stage, uint32_t t) { return f.shadow(kStageStates + stage * 0x80 + t * 4); }

uint32_t float_bits(float v) {
    uint32_t bits;
    std::memcpy(&bits, &v, 4);
    return bits;
}

// Table contents that tell entries apart: the "identity" holds 1..16, stage byte t holds 0x40 + t and render state s
// holds 0x00A00000 + s, so every slot shows which table entry reached it.
void fill_sentinel_tables(D3dFixture& f) {
    for (uint32_t i = 0; i < 16; ++i) {
        const uint32_t bits = float_bits(float(i + 1));
        std::memcpy(&f.d3d_tables[0x0019A170 + i * 4 - kD3DTablesBase], &bits, 4);
    }
    for (uint32_t t = 0; t < 32; ++t) f.d3d_tables[0x0019A5A0 + t - kD3DTablesBase] = uint8_t(0x40 + t);
    for (uint32_t s = 57; s <= 145; ++s) {
        const uint32_t v = 0x00A00000 + s;
        std::memcpy(&f.d3d_tables[0x0019A5C0 + (s - 57) * 4 - kD3DTablesBase], &v, 4);
    }
}

}  // namespace

TEST_CASE("CreateDevice loads render states 57-145 from the dword table, skipping SWAPFILTER and MULTISAMPLEMODE") {
    D3dFixture f;
    fill_sentinel_tables(f);
    create_jsrf_device();
    for (uint32_t s = 57; s <= 145; ++s) {
        INFO("state " << s);
        if (s >= 77 && s <= 81) continue;                       // rewritten by ZBias (state 130), checked below
        if (s == 116 || s == 135) CHECK(render_slot(f, s) == 0);   // skipped: the slots keep what they held
        else if (s == 124) CHECK(render_slot(f, s) == 1);       // ZENABLE: the auto depth surface exists
        else CHECK(render_slot(f, s) == 0x00A00000 + s);
    }
    // ZBias (0x0018EE10) ran with its table value: state 0x4D = -(float)v * 0.25, 0x4E = -(float)v, 0x4F-0x51 = v != 0.
    const float zbias = float(0x00A00000u + 130);
    CHECK(render_slot(f, 77) == float_bits(-zbias * 0.25f));
    CHECK(render_slot(f, 78) == float_bits(-zbias));
    for (uint32_t s = 79; s <= 81; ++s) CHECK(render_slot(f, s) == 1);
    // States from 117 on went through their setters, which also record into the state block.
    CHECK(detail::device().state.complex.at(0x0019E2E0) == 0x00A00000u + 128);   // CULLMODE
}

TEST_CASE("CreateDevice loads every stage from the byte table, then TEXCOORDINDEX = stage and stage 0's two ops") {
    D3dFixture f;
    fill_sentinel_tables(f);
    create_jsrf_device();
    for (uint32_t stage = 0; stage < 4; ++stage) {
        for (uint32_t t = 0; t < 31; ++t) {
            INFO("stage " << stage << " state " << t);
            uint32_t expected = 0x40 + t;
            if (t == 28) expected = stage;                        // TEXCOORDINDEX = stage
            if (stage == 0 && t == 12) expected = 4;              // COLOROP MODULATE
            if (stage == 0 && t == 16) expected = 2;              // ALPHAOP SELECTARG1
            CHECK(stage_slot(f, stage, t) == expected);
        }
        CHECK(stage_slot(f, stage, 31) == 0);                    // state 31 is ignored by 0x0018F270
    }
}

TEST_CASE("CreateDevice sets all ten transforms from the table's identity and a whole-target viewport") {
    D3dFixture f;
    fill_sentinel_tables(f);
    create_jsrf_device();
    for (uint32_t t = 0; t < 10; ++t) {
        const D3DMATRIX& m = detail::device().state.transforms[t];
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) CHECK(m.m[r][c] == float(r * 4 + c + 1));
    }
    const D3DVIEWPORT8& vp = detail::device().state.viewport;
    CHECK(vp.X == 0);
    CHECK(vp.Y == 0);
    CHECK(vp.Width == 640);
    CHECK(vp.Height == 480);
    CHECK(vp.MinZ == 0.0f);
    CHECK(vp.MaxZ == 1.0f);
}

TEST_CASE("without an auto depth surface ZENABLE defaults to 0") {
    D3dFixture f;
    D3DPRESENT_PARAMETERS p = jsrf_present_parameters();
    p.EnableAutoDepthStencil = 0;
    void* device = nullptr;
    REQUIRE(Direct3D_CreateDevice(0, 1, 0, 0x40, &p, &device) == kS_OK);
    CHECK(render_slot(f, 124) == 0);
}

TEST_CASE("Reset reloads the default state") {
    D3dFixture f;
    create_jsrf_device();
    CHECK(render_slot(f, 92) == 1);             // LIGHTING defaults to 1 (facts §5)
    CHECK(render_slot(f, 67) == 0x01010101);    // COLORWRITEENABLE: all four channels
    D3DDevice_SetRenderState_CullMode(0);
    f.set_render_state(59, 1);                  // ALPHABLENDENABLE
    f.set_stage_state(0, 12, 2);                // stage 0 COLOROP SELECTARG1
    D3DPRESENT_PARAMETERS same = jsrf_present_parameters();
    REQUIRE(D3DDevice_Reset(&same) == kS_OK);
    CHECK(render_slot(f, 128) == 0x901);
    CHECK(render_slot(f, 59) == 0);
    CHECK(stage_slot(f, 0, 12) == 4);
}
```

Create `tests/xd3d8/test_draw_state.cpp`:

```cpp
// The rhi state of a draw, from what the game reads back (spec M3b §4.3 "Snapshot at each draw"; facts §5, §7, §8).
#include <doctest/doctest.h>

#include <cstring>
#include <utility>

#include "d3d_fixture.h"
#include "draw_state.h"

using namespace xd3d8;

namespace {

// Render-state numbers (facts §5).
constexpr uint32_t kZFunc = 57, kAlphaFunc = 58, kAlphaBlendEnable = 59, kAlphaTestEnable = 60, kAlphaRef = 61,
                   kSrcBlend = 62, kDestBlend = 63, kZWriteEnable = 64, kColorWriteEnable = 67, kStencilZFail = 68,
                   kStencilPass = 69, kStencilFunc = 70, kStencilRef = 71, kStencilMask = 72, kStencilWriteMask = 73,
                   kBlendOp = 74;
// Texture-stage states (facts §7).
constexpr uint32_t kAddressU = 0, kAddressV = 1, kMagFilter = 3, kMinFilter = 4, kMipFilter = 5, kLodBias = 6,
                   kColorOp = 12, kColorArg1 = 14, kColorArg2 = 15, kAlphaOp = 16, kAlphaArg1 = 18, kAlphaArg2 = 19;
// D3DTOP and D3DTA (facts §7).
constexpr uint32_t kSelectArg1 = 2, kSelectArg2 = 3, kModulate = 4, kAdd = 7, kBlendTextureAlpha = 14;
constexpr uint32_t kDiffuse = 0, kCurrent = 1, kTexture = 2;

void set_stage(D3dFixture& f, uint32_t stage, uint32_t color_op, uint32_t c1, uint32_t c2, uint32_t alpha_op,
               uint32_t a1, uint32_t a2) {
    f.set_stage_state(stage, kColorOp, color_op);
    f.set_stage_state(stage, kColorArg1, c1);
    f.set_stage_state(stage, kColorArg2, c2);
    f.set_stage_state(stage, kAlphaOp, alpha_op);
    f.set_stage_state(stage, kAlphaArg1, a1);
    f.set_stage_state(stage, kAlphaArg2, a2);
}

// A DXT1 texture bound to `stage` (the logos' format, survey §2.1). Only its presence matters to the pixel key.
void bind_texture(uint32_t stage) {
    D3DTexture* tex = nullptr;
    REQUIRE(D3DDevice_CreateTexture(64, 64, 1, 0, 0x0C, 0, &tex) == kS_OK);
    D3DDevice_SetTexture(stage, tex);
    D3DResource_Release(tex);   // the stage's internal reference keeps it
}

void check_stage(const rhi::StageKey& s, rhi::StageOp cop, rhi::StageArg c1, rhi::StageArg c2, rhi::StageOp aop,
                 rhi::StageArg a1, rhi::StageArg a2) {
    CHECK(s.color_op == cop);
    CHECK(s.color_arg1 == c1);
    CHECK(s.color_arg2 == c2);
    CHECK(s.alpha_op == aop);
    CHECK(s.alpha_arg1 == a1);
    CHECK(s.alpha_arg2 == a2);
}

using rhi::StageArg;
using rhi::StageOp;

}  // namespace

TEST_CASE("pipeline_state of the default state") {
    D3dFixture f;
    create_jsrf_device();
    bool unmapped = true;
    const rhi::PipelineState p = detail::pipeline_state(detail::device(), &unmapped);
    CHECK_FALSE(unmapped);
    CHECK_FALSE(p.blend_enable);
    CHECK(p.src == rhi::BlendFactor::One);
    CHECK(p.dst == rhi::BlendFactor::Zero);
    CHECK(p.blend_op == rhi::BlendOp::Add);
    CHECK(p.color_write_mask == 0xF);
    CHECK(p.depth_enable);                              // ZENABLE 1: the device has an auto depth surface
    CHECK(p.depth_func == rhi::CompareFunc::LessEqual);
    CHECK(p.depth_write);
    CHECK_FALSE(p.stencil.enable);
    CHECK(p.stencil.func == rhi::CompareFunc::Always);
    CHECK(p.stencil.read_mask == 0xFF);
    CHECK(p.stencil.write_mask == 0xFF);
    CHECK(p.stencil.fail == rhi::StencilOp::Keep);
    CHECK(p.stencil.depth_fail == rhi::StencilOp::Keep);
    CHECK(p.stencil.pass == rhi::StencilOp::Keep);
    CHECK(p.cull == rhi::CullMode::Back);               // CULLMODE 0x901 CCW culls counter-clockwise triangles
    CHECK(p.front_face == rhi::FrontFace::Clockwise);
}

TEST_CASE("pipeline_state maps every GL-valued compare, blend, blend-op and stencil-op value (facts §7)") {
    D3dFixture f;
    create_jsrf_device();
    const detail::Device& d = detail::device();
    const std::pair<uint32_t, rhi::CompareFunc> compares[] = {
        {0x200, rhi::CompareFunc::Never}, {0x201, rhi::CompareFunc::Less}, {0x202, rhi::CompareFunc::Equal},
        {0x203, rhi::CompareFunc::LessEqual}, {0x204, rhi::CompareFunc::Greater}, {0x205, rhi::CompareFunc::NotEqual},
        {0x206, rhi::CompareFunc::GreaterEqual}, {0x207, rhi::CompareFunc::Always}};
    for (const auto& [value, func] : compares) {
        f.set_render_state(kZFunc, value);
        f.set_render_state(kStencilFunc, value);
        CHECK(detail::pipeline_state(d).depth_func == func);
        CHECK(detail::pipeline_state(d).stencil.func == func);
    }
    const std::pair<uint32_t, rhi::BlendFactor> factors[] = {
        {0, rhi::BlendFactor::Zero}, {1, rhi::BlendFactor::One}, {0x300, rhi::BlendFactor::SrcColor},
        {0x301, rhi::BlendFactor::OneMinusSrcColor}, {0x302, rhi::BlendFactor::SrcAlpha},
        {0x303, rhi::BlendFactor::OneMinusSrcAlpha}, {0x304, rhi::BlendFactor::DstAlpha},
        {0x305, rhi::BlendFactor::OneMinusDstAlpha}, {0x306, rhi::BlendFactor::DstColor},
        {0x307, rhi::BlendFactor::OneMinusDstColor}, {0x308, rhi::BlendFactor::SrcAlphaSaturate}};
    for (const auto& [value, factor] : factors) {
        f.set_render_state(kSrcBlend, value);
        f.set_render_state(kDestBlend, value);
        CHECK(detail::pipeline_state(d).src == factor);
        CHECK(detail::pipeline_state(d).dst == factor);
    }
    const std::pair<uint32_t, rhi::BlendOp> ops[] = {{0x8006, rhi::BlendOp::Add}, {0x800A, rhi::BlendOp::Subtract},
                                                     {0x800B, rhi::BlendOp::ReverseSubtract},
                                                     {0x8007, rhi::BlendOp::Min}, {0x8008, rhi::BlendOp::Max}};
    for (const auto& [value, op] : ops) {
        f.set_render_state(kBlendOp, value);
        CHECK(detail::pipeline_state(d).blend_op == op);
    }
    const std::pair<uint32_t, rhi::StencilOp> stencil_ops[] = {
        {0x1E00, rhi::StencilOp::Keep}, {0, rhi::StencilOp::Zero}, {0x1E01, rhi::StencilOp::Replace},
        {0x1E02, rhi::StencilOp::IncrementClamp}, {0x1E03, rhi::StencilOp::DecrementClamp},
        {0x150A, rhi::StencilOp::Invert}, {0x8507, rhi::StencilOp::IncrementWrap},
        {0x8508, rhi::StencilOp::DecrementWrap}};
    for (const auto& [value, op] : stencil_ops) {
        f.set_render_state(kStencilPass, value);
        f.set_render_state(kStencilZFail, value);
        D3DDevice_SetRenderState_StencilFail(value);
        const rhi::StencilState s = detail::pipeline_state(d).stencil;
        CHECK(s.pass == op);
        CHECK(s.depth_fail == op);
        CHECK(s.fail == op);
    }
}

TEST_CASE("pipeline_state for the logo and shadow-volume state sets (survey §4, facts §8)") {
    D3dFixture f;
    create_jsrf_device();
    const detail::Device& d = detail::device();
    // RS 1, logos and warning: SRCALPHA / INVSRCALPHA blending.
    f.set_render_state(kAlphaBlendEnable, 1);
    f.set_render_state(kSrcBlend, 0x302);
    f.set_render_state(kDestBlend, 0x303);
    rhi::PipelineState p = detail::pipeline_state(d);
    CHECK(p.blend_enable);
    CHECK(p.src == rhi::BlendFactor::SrcAlpha);
    CHECK(p.dst == rhi::BlendFactor::OneMinusSrcAlpha);
    // Shadow volume pass 1: ZERO/ONE blend, no Z writes, GEQUAL, stencil INCRSAT, cull CW.
    f.set_render_state(kSrcBlend, 0);
    f.set_render_state(kDestBlend, 1);
    f.set_render_state(kZWriteEnable, 0);
    f.set_render_state(kZFunc, 0x206);
    D3DDevice_SetRenderState_StencilEnable(1);
    f.set_render_state(kStencilPass, 0x1E02);
    f.set_render_state(kStencilRef, 1);
    f.set_render_state(kStencilMask, 0x1FF);       // only the low 8 bits reach the D24S8 stencil
    f.set_render_state(kStencilWriteMask, 0x0F);
    D3DDevice_SetRenderState_CullMode(0x900);
    p = detail::pipeline_state(d);
    CHECK(p.src == rhi::BlendFactor::Zero);
    CHECK(p.dst == rhi::BlendFactor::One);
    CHECK_FALSE(p.depth_write);
    CHECK(p.depth_func == rhi::CompareFunc::GreaterEqual);
    CHECK(p.stencil.enable);
    CHECK(p.stencil.pass == rhi::StencilOp::IncrementClamp);
    CHECK(p.stencil.ref == 1);
    CHECK(p.stencil.read_mask == 0xFF);
    CHECK(p.stencil.write_mask == 0x0F);
    CHECK(p.cull == rhi::CullMode::Front);         // CULLMODE 0x900 CW culls clockwise triangles
    D3DDevice_SetRenderState_CullMode(0);
    CHECK(detail::pipeline_state(d).cull == rhi::CullMode::None);
    // ZENABLE 0: no depth test and no depth writes, whatever ZWRITEENABLE says.
    D3DDevice_SetRenderState_ZEnable(0);
    f.set_render_state(kZWriteEnable, 1);
    CHECK_FALSE(detail::pipeline_state(d).depth_enable);
    CHECK_FALSE(detail::pipeline_state(d).depth_write);
}

TEST_CASE("COLORWRITEENABLE bits (A 24, R 16, G 8, B 0) become the rhi mask (R 0, G 1, B 2, A 3)") {
    D3dFixture f;
    create_jsrf_device();
    f.set_render_state(kColorWriteEnable, 0x00010001);   // red and blue
    CHECK(detail::pipeline_state(detail::device()).color_write_mask == 0x5);
    f.set_render_state(kColorWriteEnable, 0x01000000);   // alpha
    CHECK(detail::pipeline_state(detail::device()).color_write_mask == 0x8);
    f.set_render_state(kColorWriteEnable, 0);
    CHECK(detail::pipeline_state(detail::device()).color_write_mask == 0);
}

TEST_CASE("a render-state value with no rhi equivalent is reported and warned once") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    f.set_render_state(kSrcBlend, 0x8001);   // D3DBLEND_CONSTANTCOLOR: no rhi factor
    bool unmapped = false;
    detail::pipeline_state(detail::device(), &unmapped);
    CHECK(unmapped);
    detail::pipeline_state(detail::device(), &unmapped);
    CHECK(count_log_lines_starting_with("render state SRCBLEND") == 1);
}

TEST_CASE("pixel_key, logos: stage 0 MODULATE(TEXTURE, DIFFUSE) with a texture; stages 1-3 pass through") {
    D3dFixture f;
    create_jsrf_device();
    set_stage(f, 0, kModulate, kTexture, kDiffuse, kModulate, kTexture, kDiffuse);
    for (uint32_t s = 1; s < 4; ++s) set_stage(f, s, kModulate, kTexture, kCurrent, kModulate, kTexture, kCurrent);
    bind_texture(0);
    f.set_render_state(kAlphaTestEnable, 1);
    f.set_render_state(kAlphaFunc, 0x204);   // GREATER
    rhi::ProgramKey key;
    CHECK(detail::pixel_key(detail::device(), key));
    check_stage(key.stages[0], StageOp::Modulate, StageArg::Texture, StageArg::Diffuse, StageOp::Modulate,
                StageArg::Texture, StageArg::Diffuse);
    CHECK(key.stages[1].color_op == StageOp::Disable);
    CHECK(key.alpha_test == rhi::CompareFunc::Greater);
}

TEST_CASE("pixel_key, fade quad: TEXTURE with no texture bound passes CURRENT (= DIFFUSE on stage 0) through") {
    D3dFixture f;
    create_jsrf_device();
    set_stage(f, 0, kModulate, kTexture, kDiffuse, kModulate, kTexture, kDiffuse);
    rhi::ProgramKey key;
    detail::pixel_key(detail::device(), key);
    check_stage(key.stages[0], StageOp::SelectArg1, StageArg::Diffuse, StageArg::Current, StageOp::SelectArg1,
                StageArg::Diffuse, StageArg::Current);
    CHECK(key.stages[1].color_op == StageOp::Disable);
    CHECK(key.alpha_test == rhi::CompareFunc::Always);   // ALPHATESTENABLE 0
}

TEST_CASE("pixel_key, title: stage 1 BLENDTEXTUREALPHA (14) over a textured stage 0; CURRENT on stage 0 is DIFFUSE") {
    D3dFixture f;
    create_jsrf_device();
    set_stage(f, 0, kModulate, kTexture, kCurrent, kSelectArg2, kTexture, kCurrent);
    set_stage(f, 1, kBlendTextureAlpha, kTexture, kCurrent, kSelectArg1, kTexture, kCurrent);
    bind_texture(0);
    bind_texture(1);
    rhi::ProgramKey key;
    detail::pixel_key(detail::device(), key);
    check_stage(key.stages[0], StageOp::Modulate, StageArg::Texture, StageArg::Diffuse, StageOp::SelectArg2,
                StageArg::Texture, StageArg::Diffuse);
    check_stage(key.stages[1], StageOp::BlendTextureAlpha, StageArg::Texture, StageArg::Current, StageOp::SelectArg1,
                StageArg::Texture, StageArg::Current);
    CHECK(detail::stage_uses_texture(key.stages[0]));
    CHECK(detail::stage_uses_texture(key.stages[1]));
}

TEST_CASE("pixel_key: an untextured stage 0 keeps stage 1 at index 1, so stage 1 keeps its texture slot") {
    D3dFixture f;
    create_jsrf_device();
    set_stage(f, 0, kModulate, kTexture, kDiffuse, kModulate, kTexture, kDiffuse);
    set_stage(f, 1, kModulate, kTexture, kCurrent, kModulate, kTexture, kCurrent);
    bind_texture(1);
    rhi::ProgramKey key;
    detail::pixel_key(detail::device(), key);
    CHECK(key.stages[0].color_op == StageOp::SelectArg1);
    CHECK(key.stages[0].color_arg1 == StageArg::Diffuse);
    CHECK_FALSE(detail::stage_uses_texture(key.stages[0]));
    CHECK(key.stages[1].color_op == StageOp::Modulate);
    CHECK(detail::stage_uses_texture(key.stages[1]));
}

TEST_CASE("pixel_key: an active stage past stage 1 warns once and is dropped") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    for (uint32_t s = 0; s < 3; ++s) {
        set_stage(f, s, kModulate, kTexture, kCurrent, kModulate, kTexture, kCurrent);
        bind_texture(s);
    }
    rhi::ProgramKey key;
    detail::pixel_key(detail::device(), key);
    detail::pixel_key(detail::device(), key);
    CHECK(key.stages[0].color_op == StageOp::Modulate);
    CHECK(key.stages[1].color_op == StageOp::Modulate);
    CHECK(count_log_lines_starting_with("pixel_key: an active texture stage past stage 1") == 1);
}

TEST_CASE("pixel_key: an unsupported op warns once and the stage becomes MODULATE(TEXTURE, CURRENT)") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    set_stage(f, 0, kAdd, kTexture, kDiffuse, kModulate, kTexture, kDiffuse);   // D3DTOP_ADD (7)
    bind_texture(0);
    rhi::ProgramKey key;
    detail::pixel_key(detail::device(), key);
    check_stage(key.stages[0], StageOp::Modulate, StageArg::Texture, StageArg::Diffuse, StageOp::Modulate,
                StageArg::Texture, StageArg::Diffuse);
    CHECK(count_log_lines_starting_with("pixel_key: unsupported") == 1);
}

TEST_CASE("pixel_key: a pixel-shader handle keys stage 0 = TEXTURE x DIFFUSE (M3b-D8)") {
    D3dFixture f;
    create_jsrf_device();
    uint8_t def[0xF0] = {};
    DWORD ps = 0;
    REQUIRE(D3DDevice_CreatePixelShader(def, &ps) == kS_OK);
    D3DDevice_SetPixelShader(ps);
    set_stage(f, 0, kSelectArg2, kTexture, kCurrent, kSelectArg2, kTexture, kCurrent);   // ignored under a shader
    bind_texture(0);
    rhi::ProgramKey key;
    detail::pixel_key(detail::device(), key);
    check_stage(key.stages[0], StageOp::Modulate, StageArg::Texture, StageArg::Diffuse, StageOp::Modulate,
                StageArg::Texture, StageArg::Diffuse);
    CHECK(key.stages[1].color_op == StageOp::Disable);
    D3DDevice_SetPixelShader(0);
    D3DDevice_DeletePixelShader(ps);
}

TEST_CASE("pixel_key of the defaults with no texture is stage 0 SELECTARG1(DIFFUSE)") {
    D3dFixture f;
    create_jsrf_device();
    // Stage 0 defaults: COLOROP MODULATE(TEXTURE, CURRENT), ALPHAOP SELECTARG1(TEXTURE) (facts §5).
    rhi::ProgramKey key;
    detail::pixel_key(detail::device(), key);
    check_stage(key.stages[0], StageOp::SelectArg1, StageArg::Diffuse, StageArg::Current, StageOp::SelectArg1,
                StageArg::Diffuse, StageArg::Current);
}

TEST_CASE("pixel_uniforms: ALPHAREF / 255") {
    D3dFixture f;
    create_jsrf_device();
    f.set_render_state(kAlphaRef, 0x80);
    CHECK(detail::pixel_uniforms(detail::device()).alpha_ref == doctest::Approx(128.0f / 255.0f));
}

TEST_CASE("sampler: logo stage 0, title stage 1 and the defaults (survey §5, facts §8)") {
    D3dFixture f;
    create_jsrf_device();
    const detail::Device& d = detail::device();
    // Defaults: MAG/MIN POINT, MIP NONE, WRAP, bias 0.
    rhi::Sampler s = detail::sampler(d, 0);
    CHECK(s.mag == rhi::Filter::Point);
    CHECK(s.min == rhi::Filter::Point);
    CHECK_FALSE(s.mipmaps);
    CHECK(s.u == rhi::AddressMode::Wrap);
    CHECK(s.v == rhi::AddressMode::Wrap);
    CHECK(s.lod_bias == 0.0f);
    // Logos, stage 0: LINEAR / LINEAR / mip LINEAR, WRAP, LODBIAS -0.8 (0xBF4CCCCD).
    f.set_stage_state(0, kMagFilter, 2);
    f.set_stage_state(0, kMinFilter, 2);
    f.set_stage_state(0, kMipFilter, 2);
    f.set_stage_state(0, kLodBias, 0xBF4CCCCD);
    s = detail::sampler(d, 0);
    CHECK(s.mag == rhi::Filter::Linear);
    CHECK(s.min == rhi::Filter::Linear);
    CHECK(s.mip == rhi::Filter::Linear);
    CHECK(s.mipmaps);
    CHECK(s.lod_bias == doctest::Approx(-0.8f));
    // Title, stage 1: mip NONE (the default) and CLAMP (3).
    f.set_stage_state(1, kAddressU, 3);
    f.set_stage_state(1, kAddressV, 3);
    s = detail::sampler(d, 1);
    CHECK_FALSE(s.mipmaps);
    CHECK(s.u == rhi::AddressMode::Clamp);
    CHECK(s.v == rhi::AddressMode::Clamp);
    // MIRROR (2), and CLAMPTOEDGE (5) drawn as Clamp; mip POINT (1).
    f.set_stage_state(2, kAddressU, 2);
    f.set_stage_state(2, kAddressV, 5);
    f.set_stage_state(2, kMipFilter, 1);
    s = detail::sampler(d, 2);
    CHECK(s.u == rhi::AddressMode::Mirror);
    CHECK(s.v == rhi::AddressMode::Clamp);
    CHECK(s.mipmaps);
    CHECK(s.mip == rhi::Filter::Point);
}

TEST_CASE("viewport: D3DVIEWPORT8 shifted by the 0.53125 screen-space offset, MinZ and MaxZ as the depth range") {
    D3dFixture f;
    create_jsrf_device();
    const D3DVIEWPORT8 vp{10, 20, 300, 200, 0.25f, 0.75f};
    D3DDevice_SetViewport(&vp);
    const rhi::Viewport r = detail::viewport(detail::device());
    // Plan ruling R7, spec §4.3 "Viewport": the NV2A adds the screen-space offset to fixed-function positions too
    // (VIEWPORT_OFFSET; facts §2). 10 + 0.53125 and 20 + 0.53125 are exact in float.
    CHECK(r.x == 10.53125f);
    CHECK(r.y == 20.53125f);
    CHECK(r.width == 300.0f);
    CHECK(r.height == 200.0f);
    CHECK(r.min_z == 0.25f);
    CHECK(r.max_z == 0.75f);
}
```

Create `tests/xd3d8/test_frame_builder.cpp`:

```cpp
// The frame being recorded between Swaps (spec M3b §4.3 Clears, §4.6).
#include <doctest/doctest.h>

#include "d3d_fixture.h"
#include "frame_builder.h"

using namespace xd3d8;

TEST_CASE("frame() begins frame n+1 lazily: BeginFrame and one back-buffer pass that clears nothing") {
    D3dFixture f;
    create_jsrf_device();
    rhi::FrameList& frame = detail::frame();
    CHECK(frame.frame_number() == 1);
    REQUIRE(frame.commands().size() == 2);
    CHECK(frame.commands()[0] == rhi::Command::BeginFrame);
    CHECK(frame.commands()[1] == rhi::Command::BeginPass);
    CHECK(frame.pass_target(0) == rhi::Target::Backbuffer);
    CHECK_FALSE(frame.pass_clear(0).color);
    CHECK_FALSE(frame.pass_clear(0).depth);
    CHECK_FALSE(frame.pass_clear(0).stencil);
    CHECK(&detail::frame() == &frame);                 // the same list until Swap
    CHECK(detail::frame().commands().size() == 2);     // and nothing added by asking again
}

TEST_CASE("each Clear is a clear command inside the pass, the mid-frame Z + stencil clear included") {
    D3dFixture f;
    create_jsrf_device();
    // A title frame (survey §1, §2.2): Clear(0xF3) at the start, Clear(0x03) before the title-logo overlay.
    D3DDevice_Clear(0, nullptr, 0xF3, 0xFF000000, 1.0f, 0);
    D3DDevice_Clear(0, nullptr, 0x03, 0, 1.0f, 0);
    D3DDevice_Swap(0);
    rhi::FrameList frame;
    REQUIRE(f.frames.pop_wait(frame, 0));
    CHECK(rhi::validate(frame).empty());
    const std::vector<rhi::Command> expected = {rhi::Command::BeginFrame, rhi::Command::BeginPass, rhi::Command::Clear,
                                                rhi::Command::Clear, rhi::Command::EndPass, rhi::Command::Present};
    CHECK(frame.commands() == expected);
    REQUIRE(frame.clears().size() == 2);
    const rhi::ClearOp& first = frame.clears()[0];
    CHECK(first.color);
    CHECK(first.rgba[0] == 0.0f);
    CHECK(first.rgba[3] == 1.0f);
    CHECK(first.depth);
    CHECK(first.z == 1.0f);
    CHECK(first.stencil);
    CHECK(first.s == 0);
    const rhi::ClearOp& second = frame.clears()[1];
    CHECK_FALSE(second.color);
    CHECK(second.depth);
    CHECK(second.stencil);
}

TEST_CASE("Swap presents the frame; the next command begins the next frame") {
    D3dFixture f;
    create_jsrf_device();
    D3DDevice_Swap(0);                                   // nothing recorded: still a presented frame
    D3DDevice_Clear(0, nullptr, 0xF0, 0xFFFFFFFF, 1.0f, 0);
    CHECK(detail::frame().frame_number() == 2);
    D3DDevice_Swap(0);
    rhi::FrameList one, two;
    REQUIRE(f.frames.pop_wait(one, 0));
    REQUIRE(f.frames.pop_wait(two, 0));
    CHECK(rhi::validate(one).empty());
    CHECK(rhi::validate(two).empty());
    CHECK(one.frame_number() == 1);
    CHECK(one.clears().empty());
    CHECK(two.frame_number() == 2);
    REQUIRE(two.clears().size() == 1);
    CHECK(two.clears()[0].rgba[0] == 1.0f);
}

TEST_CASE("a Clear of a render target other than the back buffer is counted, not recorded") {
    D3dFixture f;
    create_jsrf_device();
    D3DSurface* image = nullptr;
    REQUIRE(D3DDevice_CreateImageSurface(64, 64, 0x12, &image) == kS_OK);
    REQUIRE(D3DDevice_SetRenderTarget(image, nullptr) == kS_OK);
    D3DDevice_Clear(0, nullptr, 0xF0, 0, 1.0f, 0);
    CHECK(detail::device().offscreen_clears == 1);
    CHECK(detail::frame().clears().empty());
    D3DSurface* back = nullptr;
    D3DDevice_GetBackBuffer(0, 0, &back);
    D3DDevice_SetRenderTarget(back, nullptr);
    D3DResource_Release(back);
    D3DResource_Release(image);
}
```

Register the new test files in `tests/CMakeLists.txt` (the xd3d8 `target_sources` line):

```cmake
target_sources(jsrf_tests PRIVATE xd3d8/test_types.cpp xd3d8/test_vblank.cpp xd3d8/test_device.cpp
  xd3d8/test_present.cpp xd3d8/test_replacements.cpp xd3d8/test_resources.cpp xd3d8/test_targets.cpp
  xd3d8/test_state.cpp xd3d8/test_shaders.cpp xd3d8/test_draws.cpp
  xd3d8/test_default_state.cpp xd3d8/test_draw_state.cpp xd3d8/test_frame_builder.cpp)
```

- [ ] **Step 2: Run the build and see it fail**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug -NoTest
```

Expected: compile errors: `kD3DTablesBase` is not a member of `xd3d8`, `Services` has no third member, cannot open
`draw_state.h` / `frame_builder.h`.

- [ ] **Step 3: Implement**

In `libs/xd3d8/include/xd3d8/xd3d8.h`, after `kD3DGlobalsEnd`, add the table region, and extend `Services`:

```cpp
// The XDK's default-state tables in the XBE image (spec M3b-D7; facts §5), all in the D3D section: the 4x4 identity
// matrix at 0x0019A170, the texture-stage byte table at 0x0019A5A0 (32 bytes) and the render-state dword table at
// 0x0019A5C0 (89 dwords, states 57-145, ending at 0x0019A724). xd3d8 reads them at CreateDevice and Reset.
constexpr DWORD kD3DTablesBase = 0x0019A170;
constexpr DWORD kD3DTablesEnd = 0x0019A724;

struct Services {
    rhi::FrameQueue* frames = nullptr;   // where Swap hands frames to the render thread; null drops them (tests)
    uint8_t* d3d_globals = nullptr;      // host address of guest 0x0019DCE0 (the mapped XBE), or a test buffer
    const uint8_t* d3d_tables = nullptr; // host address of guest kD3DTablesBase (the mapped XBE), or a test buffer
};
```

In `host/boot.cpp`, pass the tables too:

```cpp
    // Direct3D (spec M3a §4.3). Swap hands frames to the main thread's render loop through the runtime's queue.
    // The XBE is mapped at its original addresses (spec §6.1), so the D3D shadow globals and the default-state tables
    // (spec M3b-D7) are at their guest addresses.
    xd3d8::set_services(xd3d8::Services{&rt.frames(), reinterpret_cast<uint8_t*>(uintptr_t(xd3d8::kD3DGlobalsBase)),
                                        reinterpret_cast<const uint8_t*>(uintptr_t(xd3d8::kD3DTablesBase))});
```

Create `libs/xd3d8/src/render_states.h`:

```cpp
#pragma once
// Xbox D3D state numbers and value enums xd3d8 reads (XDK 4134, as this binary indexes D3D_g_RenderState and
// D3D_g_DeferredTextureState). Source: docs/superpowers/notes/2026-10-04-m3b-facts.md §5 (render states, checked
// against the setter tables 0x001C4248, 0x001C41B8, 0x0019A1B0) and §7 (texture-stage states, D3DTOP, D3DTA, D3DTEXF,
// D3DTADDRESS). Cxbx's X_D3DRS_* numbers are a different, 5933-based superset and must not be used (facts §5).
#include "shadows.h"

namespace xd3d8::detail {

enum RenderState : DWORD {
    kRsZFunc = 57,
    kRsAlphaFunc = 58,
    kRsAlphaBlendEnable = 59,
    kRsAlphaTestEnable = 60,
    kRsAlphaRef = 61,
    kRsSrcBlend = 62,
    kRsDestBlend = 63,
    kRsZWriteEnable = 64,
    kRsColorWriteEnable = 67,
    kRsStencilZFail = 68,
    kRsStencilPass = 69,
    kRsStencilFunc = 70,
    kRsStencilRef = 71,
    kRsStencilMask = 72,
    kRsStencilWriteMask = 73,
    kRsBlendOp = 74,
    kRsLighting = 92,
    kRsAmbient = 105,
    kRsSwapFilter = 116,          // skipped by the default-state loop
    kRsFirstComplex = 117,        // PSTEXTUREMODES: from here on, every state has a complex setter
    kRsZEnable = 124,
    kRsStencilEnable = 125,
    kRsStencilFail = 126,
    kRsFrontFace = 127,
    kRsCullMode = 128,
    kRsMultiSampleMode = 135,     // skipped by the default-state loop
    kRsLast = 145,                // DONOTCULLUNCOMPRESSED
};
constexpr DWORD kRsFirstDefault = kRsZFunc;   // the default-state loop starts at state 57

enum TextureStageState : DWORD {
    kTssAddressU = 0,
    kTssAddressV = 1,
    kTssMagFilter = 3,
    kTssMinFilter = 4,
    kTssMipFilter = 5,
    kTssMipMapLodBias = 6,        // a float, stored as its bits
    kTssColorOp = 12,
    kTssColorArg1 = 14,
    kTssColorArg2 = 15,
    kTssAlphaOp = 16,
    kTssAlphaArg1 = 18,
    kTssAlphaArg2 = 19,
    kTssTextureTransformFlags = 21,   // D3DTTFF: 0 DISABLE, 2 COUNT2 (the only value the game sets; facts §7, §8)
    kTssBumpEnvFirst = 22,        // BUMPENVMAT00 .. BUMPENVLOFFSET are 22-27
    kTssTexCoordIndex = 28,       // low word: coordinate set; high word: generation mode (0x10000 camera-space normal)
    kTssBorderColor = 29,
    kTssColorKeyColor = 30,
    kTssCount = 32,
};
constexpr DWORD kStages = 4;

// D3DTOP, Xbox numbering (it differs from the PC's after ADDSMOOTH).
enum : DWORD { kTopDisable = 1, kTopSelectArg1 = 2, kTopSelectArg2 = 3, kTopModulate = 4, kTopBlendTextureAlpha = 14 };
// D3DTA. Values with modifier bits (0x10 COMPLEMENT, 0x20 ALPHAREPLICATE) match none of these.
enum : DWORD { kTaDiffuse = 0, kTaCurrent = 1, kTaTexture = 2 };
// D3DTEXF and D3DTADDRESS.
enum : DWORD { kTexfNone = 0, kTexfPoint = 1, kTexfLinear = 2 };
enum : DWORD { kTaddressWrap = 1, kTaddressMirror = 2, kTaddressClamp = 3, kTaddressBorder = 4, kTaddressClampToEdge = 5 };

// D3D_g_RenderState[state] (0x0019E0E0 + 4 * state), the slot the game reads back with GetRenderState.
inline DWORD render_state(DWORD state) { return shadows().read(kRenderStateBase + state * 4); }
// D3D_g_DeferredTextureState[stage * 32 + t] (0x0019DEE0 + stage * 0x80 + t * 4).
inline DWORD stage_state(DWORD stage, DWORD t) {
    return shadows().read(kTextureStateBase + stage * kTextureStageStride + t * 4);
}

}  // namespace xd3d8::detail
```

Create `libs/xd3d8/src/default_state.h`:

```cpp
#pragma once
// The D3D default state (spec M3b-D7, §4.3): what the XDK's 0x001919C0 does at CreateDevice (facts §5), from the XDK's
// own tables in the mapped XBE (kD3DTablesBase..kD3DTablesEnd, reached through Services::d3d_tables).
#include <cstdint>

#include "device.h"

namespace xd3d8::detail {

constexpr DWORD kIdentityMatrix = 0x0019A170;        // 16 floats, the identity (facts §5, verified)
constexpr DWORD kDefaultStageStates = 0x0019A5A0;    // 32 bytes, one per texture-stage state
constexpr DWORD kDefaultRenderStates = 0x0019A5C0;   // 89 dwords, render states 57-145

// SetScreenSpaceOffset(0, 0), the last call of 0x001919C0, stores 0.53125 + 0 in both coordinates (0x0018E3C0; the
// constant at 0x0019A040): the NV2A pixel-centre bias that every pre-transformed position gets (facts §2). xd3d8 does
// not replace SetScreenSpaceOffset (xdk.csv row 0x0018E3C0), so this default is the value the vertex path uses
// (xyzrhw_to_clip, Task 7; c[-37], Task 10).
constexpr float kScreenSpaceOffset = 0.53125f;

// Where the tables are: the host address of guest kD3DTablesBase. set_services calls this.
void attach_default_state_tables(const uint8_t* base);

// Loads the default state into `d`, the current device. Called by Direct3D_CreateDevice and D3DDevice_Reset.
void load_default_state(Device& d);

}  // namespace xd3d8::detail
```

Create `libs/xd3d8/src/default_state.cpp`:

```cpp
// The D3D default state (spec M3b-D7, §4.3; facts §5). The order of the calls is that of 0x001919C0 (decompiled):
// transforms, render states 57-145, ZENABLE, the four stages, stage 0's two ops, SetScreenSpaceOffset.
#include "default_state.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "render_states.h"
#include "shadows.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8::detail {
namespace {

const uint8_t* g_tables = nullptr;

// The host address of `bytes` bytes at guest `address`, which must lie in the tables region. Anything else is an
// xd3d8 bug (or set_services was not called), so it stops the process like Shadows does.
const uint8_t* table_bytes(DWORD address, DWORD bytes) {
    if (!g_tables || address < kD3DTablesBase || address + bytes > kD3DTablesEnd) {
        std::fprintf(stderr, "xd3d8: default-state table read at 0x%08X is outside 0x%08X-0x%08X or not attached\n",
                     address, kD3DTablesBase, kD3DTablesEnd);
        std::abort();
    }
    return g_tables + (address - kD3DTablesBase);
}

DWORD table_dword(DWORD address) {
    DWORD v;
    std::memcpy(&v, table_bytes(address, 4), 4);
    return v;
}

// The complex render-state setters for states 117-145 in state order: the pointer table at 0x0019A1B0, matched by
// address to the xd3d8 replacements (facts §5; their slots are 0x0019E0E0 + 4 * state, state.cpp).
using ComplexSetter = void(XBOXAPI*)(DWORD);
const ComplexSetter kComplexSetters[] = {
    &D3DDevice_SetRenderState_PSTextureModes,        // 117
    &D3DDevice_SetRenderState_VertexBlend,           // 118
    &D3DDevice_SetRenderState_FogColor,              // 119
    &D3DDevice_SetRenderState_FillMode,              // 120
    &D3DDevice_SetRenderState_BackFillMode,          // 121
    &D3DDevice_SetRenderState_TwoSidedLighting,      // 122
    &D3DDevice_SetRenderState_NormalizeNormals,      // 123
    &D3DDevice_SetRenderState_ZEnable,               // 124
    &D3DDevice_SetRenderState_StencilEnable,         // 125
    &D3DDevice_SetRenderState_StencilFail,           // 126
    &D3DDevice_SetRenderState_FrontFace,             // 127
    &D3DDevice_SetRenderState_CullMode,              // 128
    &D3DDevice_SetRenderState_TextureFactor,         // 129
    &D3DDevice_SetRenderState_ZBias,                 // 130
    &D3DDevice_SetRenderState_LogicOp,               // 131
    &D3DDevice_SetRenderState_EdgeAntiAlias,         // 132
    &D3DDevice_SetRenderState_MultiSampleAntiAlias,  // 133
    &D3DDevice_SetRenderState_MultiSampleMask,       // 134
    &D3DDevice_SetRenderState_MultiSampleMode,       // 135 (the loop skips it)
    &D3DDevice_SetRenderState_MultiSampleRenderTargetMode,  // 136
    &D3DDevice_SetRenderState_ShadowFunc,            // 137
    &D3DDevice_SetRenderState_LineWidth,             // 138
    &D3DDevice_SetRenderState_Dxt1NoiseEnable,       // 139
    &D3DDevice_SetRenderState_YuvEnable,             // 140
    &D3DDevice_SetRenderState_OcclusionCullEnable,   // 141
    &D3DDevice_SetRenderState_StencilCullEnable,     // 142
    &D3DDevice_SetRenderState_RopZCmpAlwaysRead,     // 143
    &D3DDevice_SetRenderState_RopZRead,              // 144
    &D3DDevice_SetRenderState_DoNotCullUncompressed, // 145
};
static_assert(sizeof kComplexSetters / sizeof kComplexSetters[0] == kRsLast - kRsFirstComplex + 1);

// SetRenderStateNotInline (0x0018E960) for the states the default loop reaches. Below 117 it stores
// D3D_g_RenderState[state] (states below 82 also push an NV2A method and states 82-116 OR a dirty bit; there is no push
// buffer, and the dirty word is read only by the draw code xd3d8 replaces). From 117 on it calls the complex setter,
// which stores the slot and ORs its own dirty bits.
void set_render_state_not_inline(DWORD state, DWORD value) {
    if (state < kRsFirstComplex) shadows().write(kRenderStateBase + state * 4, value);
    else kComplexSetters[state - kRsFirstComplex](value);
}

// SetTextureStageStateNotInline (0x0018F270): states below 22 store D3D_g_DeferredTextureState (their dirty bits, like
// those above, only matter to the replaced draw code); 22-27 go to SetTextureState_BumpEnv, 28 TexCoordIndex,
// 29 BorderColor, 30 ColorKeyColor; 31 is ignored.
void set_texture_stage_state_not_inline(DWORD stage, DWORD t, DWORD value) {
    if (t < kTssBumpEnvFirst) shadows().write(kTextureStateBase + stage * kTextureStageStride + t * 4, value);
    else if (t < kTssTexCoordIndex) D3DDevice_SetTextureState_BumpEnv(stage, t, value);
    else if (t == kTssTexCoordIndex) D3DDevice_SetTextureState_TexCoordIndex(stage, value);
    else if (t == kTssBorderColor) D3DDevice_SetTextureState_BorderColor(stage, value);
    else if (t == kTssColorKeyColor) D3DDevice_SetTextureState_ColorKeyColor(stage, value);
}

}  // namespace

void attach_default_state_tables(const uint8_t* base) {
    g_tables = base;
}

void load_default_state(Device& d) {
    // FUN_00192090 (CreateDevice's init) calls SetRenderTarget(back buffer, depth) just before 0x001919C0; its tail
    // resets the viewport to the whole target (targets.cpp; carry-over "initial viewport"). Re-running it with the
    // current targets changes no reference.
    D3DDevice_SetRenderTarget(d.render_target, d.depth_target);

    D3DMATRIX identity;
    std::memcpy(&identity, table_bytes(kIdentityMatrix, sizeof identity), sizeof identity);
    for (DWORD t = 0; t < 10; ++t) D3DDevice_SetTransform(t, &identity);   // VIEW, PROJECTION, TEXTURE0-3, WORLD0-3

    // States 57-145, one dword each. The loop skips table offsets 0xEC (116 SWAPFILTER) and 0x138 (135
    // MULTISAMPLEMODE), whose entries are 0xDEADBEEF placeholders.
    for (DWORD state = kRsFirstDefault; state <= kRsLast; ++state) {
        if (state == kRsSwapFilter || state == kRsMultiSampleMode) continue;
        set_render_state_not_inline(state, table_dword(kDefaultRenderStates + (state - kRsFirstDefault) * 4));
    }
    // ZENABLE = whether the device has an auto depth surface (device+0x2088 != 0); the table's 2 is overwritten.
    set_render_state_not_inline(kRsZEnable, d.depth ? 1 : 0);

    // Every stage gets the same 32 byte-sized defaults, then TEXCOORDINDEX = its own number.
    const uint8_t* stage_defaults = table_bytes(kDefaultStageStates, kTssCount);
    for (DWORD stage = 0; stage < kStages; ++stage) {
        for (DWORD t = 0; t < kTssCount; ++t) set_texture_stage_state_not_inline(stage, t, stage_defaults[t]);
        set_texture_stage_state_not_inline(stage, kTssTexCoordIndex, stage);
    }
    // Only stage 0 is enabled: COLOROP MODULATE, ALPHAOP SELECTARG1. Stages 1-3 keep DISABLE.
    set_texture_stage_state_not_inline(0, kTssColorOp, kTopModulate);
    set_texture_stage_state_not_inline(0, kTssAlphaOp, kTopSelectArg1);
    // SetScreenSpaceOffset(0, 0): kScreenSpaceOffset (default_state.h).
}

}  // namespace xd3d8::detail
```

In `libs/xd3d8/src/present.cpp`, `set_services` also attaches the tables (add `#include "default_state.h"`):

```cpp
void set_services(const Services& services) {
    g_services = services;
    detail::shadows().attach(services.d3d_globals);
    detail::attach_default_state_tables(services.d3d_tables);
}
```

In `libs/xd3d8/src/device.cpp` (add `#include "default_state.h"`), `Direct3D_CreateDevice` loads the defaults once the
device counts as created (the setters it calls need `device()`):

```cpp
    d.token = xkrnl::ExAllocatePool(16);
    d.refcount = 1;
    detail::mark_device_created();
    detail::load_default_state(d);   // spec M3b-D7: what 0x001919C0 does inside the original CreateDevice
    d.vblank.start();
```

and `D3DDevice_Reset`'s accepted path reloads them (spec §4.3 "Direct3D_CreateDevice and D3DDevice_Reset perform what
0x001919C0 does"):

```cpp
    if (p && p->BackBufferWidth == cur.BackBufferWidth && p->BackBufferHeight == cur.BackBufferHeight &&
        p->BackBufferFormat == cur.BackBufferFormat && p->BackBufferCount == cur.BackBufferCount) {
        detail::load_default_state(detail::device());
        return kS_OK;
    }
```

In `libs/xd3d8/src/device.h`, replace `rhi::ClearOp frame_clear;` with:

```cpp
    rhi::FrameList recording;             // the frame recorded since the last Swap (frame_builder.cpp)
    bool recording_open = false;          // recording has had BeginFrame + BeginPass and no Present yet
```

Create `libs/xd3d8/src/frame_builder.h`:

```cpp
#pragma once
// The FrameList recorded between two Swaps (spec M3b §4.3 Clears, §4.6), on the game's thread. It replaces M3a's
// Device::frame_clear: clears and draws are commands inside the frame's one back-buffer pass, in the game's order.
#include <rhi/rhi.h>

namespace xd3d8::detail {

// The frame being recorded. The first call after a Swap begins it: BeginFrame (numbered as the frame the next Swap
// presents) and one BeginPass on the back buffer that clears nothing.
rhi::FrameList& frame();

// For Swap: ends the pass, presents, and hands the finished frame over. The next frame() begins a new one. A Swap with
// nothing recorded still presents a frame.
rhi::FrameList finish_frame();

}  // namespace xd3d8::detail
```

Create `libs/xd3d8/src/frame_builder.cpp`:

```cpp
#include "frame_builder.h"

#include <utility>

#include "device.h"

namespace xd3d8::detail {

rhi::FrameList& frame() {
    Device& d = device();
    if (!d.recording_open) {
        d.recording = rhi::FrameList{};
        d.recording.begin_frame(d.frames_presented + 1);
        d.recording.begin_pass(rhi::Target::Backbuffer, rhi::ClearOp{});
        d.recording_open = true;
    }
    return d.recording;
}

rhi::FrameList finish_frame() {
    Device& d = device();
    rhi::FrameList& f = frame();
    f.end_pass();
    f.present();
    d.recording_open = false;
    return std::move(d.recording);
}

}  // namespace xd3d8::detail
```

In `libs/xd3d8/src/present.cpp` (add `#include "frame_builder.h"`), `Clear` records into the frame and `Swap`
finishes it:

```cpp
void XBOXAPI D3DDevice_Clear(DWORD Count, const D3DRECT*, DWORD Flags, D3DCOLOR Color, float Z, DWORD Stencil) {
    detail::Device& d = detail::device();
    // Only clears of the back buffer reach the screen; the game renders to nothing else (survey §7).
    if (d.render_target != d.back[0]) {
        ++d.offscreen_clears;   // counted, not drawn (spec M3a §4.3)
        return;
    }
    if (Count != 0) xkrnl::warn_once("D3DDevice_Clear", Count, "rectangle clears are treated as full clears");
    rhi::ClearOp c;
    if (Flags & kClearTarget) {
        c.color = true;
        c.rgba[0] = channel(Color, 16);
        c.rgba[1] = channel(Color, 8);
        c.rgba[2] = channel(Color, 0);
        c.rgba[3] = channel(Color, 24);
    }
    if (Flags & kClearZBuffer) {
        c.depth = true;
        c.z = Z;
    }
    if (Flags & kClearStencil) {
        c.stencil = true;
        c.s = uint8_t(Stencil);
    }
    // Each Clear is its own command in the frame's pass (spec M3b §4.3 Clears), so the Z + stencil clear the title
    // makes before its logo overlay (survey §2.2) lands between the draws it separates.
    if (c.color || c.depth || c.stencil) detail::frame().clear(c);
}

DWORD XBOXAPI D3DDevice_Swap(DWORD) {
    // Every flag the game passes (0, 2 = BYPASSCOPY, 4 = FINISH; notes §2.4) presents the frame.
    detail::Device& d = detail::device();
    rhi::FrameList frame = detail::finish_frame();
    ++d.frames_presented;   // the number frame() gave this frame's BeginFrame
    if (g_services.frames) g_services.frames->push(std::move(frame));
    d.vblank.note_swap();
    // PresentationInterval ONE: a real Swap waits for the flip at the next vblank, which is the game's only frame
    // limiter (notes survey §4 item 5).
    if (d.params.FullScreen_PresentationInterval == kPresentIntervalOne) d.vblank.wait_for_next_field();
    return DWORD(d.frames_presented);
}
```

Create `libs/xd3d8/src/draw_state.h`:

```cpp
#pragma once
// The rhi state of the next draw, built from what the game can read back (spec M3b §4.3 "Snapshot at each draw"):
// D3D_g_RenderState, D3D_g_DeferredTextureState, the bound textures and the viewport.
#include <rhi/rhi.h>

#include "device.h"

namespace xd3d8::detail {

// Blend, colour mask, depth, stencil and cull. Xbox values are GL enums (facts §7) and map one to one. A value with no
// rhi equivalent warns once (the line starts "render state <NAME>"), sets *unmapped (the caller skips the draw with
// reason "state", spec §4.3) and leaves that field at its rhi default.
rhi::PipelineState pipeline_state(const Device& d, bool* unmapped = nullptr);

// The pixel stages and the alpha test of the key (key.stages, key.alpha_test); the vertex fields are the caller's.
// rhi stage n is D3D stage n. Unsupported ops warn and are approximated, so it always returns true.
bool pixel_key(const Device& d, rhi::ProgramKey& key);

// ALPHAREF / 255, the alpha test's reference (spec §4.3 "Alpha test").
rhi::PixelUniforms pixel_uniforms(const Device& d);

// Whether a keyed stage reads its texture: a used argument is TEXTURE, or the op is BLENDTEXTUREALPHA (which blends
// by the texture's alpha). A draw fills TextureBinding n exactly when this holds for stages[n].
bool stage_uses_texture(const rhi::StageKey& stage);

// MINFILTER, MAGFILTER, MIPFILTER, ADDRESSU, ADDRESSV and MIPMAPLODBIAS of `stage`.
rhi::Sampler sampler(const Device& d, int stage);

// The rhi viewport of a fixed-function draw (plan ruling R7, spec §4.3 "Viewport"): the D3D viewport as SetViewport
// stored it (clipped to the target), shifted by kScreenSpaceOffset in x and y because the NV2A adds that offset to
// fixed-function positions too (VIEWPORT_OFFSET; facts §2), with MinZ and MaxZ as the depth range. Pre-transformed
// draws do not use it: they draw over the full surface (vertex_path.h, Task 7).
rhi::Viewport viewport(const Device& d);

}  // namespace xd3d8::detail
```

Create `libs/xd3d8/src/draw_state.cpp`:

```cpp
// The draw snapshot (spec M3b §4.3; value enums: facts §7; cull rule: facts §5 "Cull and front face"; pixel stages:
// survey §5, facts §7-§8).
#include "draw_state.h"

#include <xkrnl/log.h>

#include <cstring>

#include "default_state.h"
#include "render_states.h"

namespace xd3d8::detail {
namespace {

// ---- pipeline values: GL enums (xemu nv2a_regs.h NV097_*_V_*; facts §7) ----

bool map_compare(DWORD v, rhi::CompareFunc& out) {
    switch (v) {
        case 0x200: out = rhi::CompareFunc::Never; return true;
        case 0x201: out = rhi::CompareFunc::Less; return true;
        case 0x202: out = rhi::CompareFunc::Equal; return true;
        case 0x203: out = rhi::CompareFunc::LessEqual; return true;
        case 0x204: out = rhi::CompareFunc::Greater; return true;
        case 0x205: out = rhi::CompareFunc::NotEqual; return true;
        case 0x206: out = rhi::CompareFunc::GreaterEqual; return true;
        case 0x207: out = rhi::CompareFunc::Always; return true;
        default: return false;
    }
}

bool map_blend_factor(DWORD v, rhi::BlendFactor& out) {
    switch (v) {
        case 0: out = rhi::BlendFactor::Zero; return true;
        case 1: out = rhi::BlendFactor::One; return true;
        case 0x300: out = rhi::BlendFactor::SrcColor; return true;
        case 0x301: out = rhi::BlendFactor::OneMinusSrcColor; return true;
        case 0x302: out = rhi::BlendFactor::SrcAlpha; return true;
        case 0x303: out = rhi::BlendFactor::OneMinusSrcAlpha; return true;
        case 0x304: out = rhi::BlendFactor::DstAlpha; return true;
        case 0x305: out = rhi::BlendFactor::OneMinusDstAlpha; return true;
        case 0x306: out = rhi::BlendFactor::DstColor; return true;
        case 0x307: out = rhi::BlendFactor::OneMinusDstColor; return true;
        case 0x308: out = rhi::BlendFactor::SrcAlphaSaturate; return true;
        default: return false;   // 0x8001.. constant colour / alpha: no rhi factor
    }
}

bool map_blend_op(DWORD v, rhi::BlendOp& out) {
    switch (v) {
        case 0x8006: out = rhi::BlendOp::Add; return true;
        case 0x800A: out = rhi::BlendOp::Subtract; return true;
        case 0x800B: out = rhi::BlendOp::ReverseSubtract; return true;
        case 0x8007: out = rhi::BlendOp::Min; return true;
        case 0x8008: out = rhi::BlendOp::Max; return true;
        default: return false;
    }
}

// Note ZERO is 0, not a 0x1E0x value; INCRSAT / DECRSAT saturate, INCR / DECR (0x8507 / 0x8508) wrap (facts §7,
// amendment 9: the shadow volumes use the saturating pair).
bool map_stencil_op(DWORD v, rhi::StencilOp& out) {
    switch (v) {
        case 0x1E00: out = rhi::StencilOp::Keep; return true;
        case 0: out = rhi::StencilOp::Zero; return true;
        case 0x1E01: out = rhi::StencilOp::Replace; return true;
        case 0x1E02: out = rhi::StencilOp::IncrementClamp; return true;
        case 0x1E03: out = rhi::StencilOp::DecrementClamp; return true;
        case 0x150A: out = rhi::StencilOp::Invert; return true;
        case 0x8507: out = rhi::StencilOp::IncrementWrap; return true;
        case 0x8508: out = rhi::StencilOp::DecrementWrap; return true;
        default: return false;
    }
}

// CULLMODE names the winding that is culled, in window coordinates with y down: 0x900 CW, 0x901 CCW (CullMode
// 0x0018EBD0 with FrontFace 0x0018EC40; facts §5). rhi keeps front_face = Clockwise, so culling Back removes
// counter-clockwise triangles and culling Front removes clockwise ones. FRONTFACE is not read: with both values CW or
// CCW it cannot change the culled winding, and the game never changes it (facts §8).
bool map_cull(DWORD v, rhi::CullMode& out) {
    switch (v) {
        case 0: out = rhi::CullMode::None; return true;
        case 0x900: out = rhi::CullMode::Front; return true;
        case 0x901: out = rhi::CullMode::Back; return true;
        default: return false;
    }
}

// COLORWRITEENABLE: A bit 24, R bit 16, G bit 8, B bit 0 (facts §5, state 67) -> rhi bit 0 R, 1 G, 2 B, 3 A.
uint8_t map_color_mask(DWORD v) {
    return uint8_t(((v >> 16) & 1) | (((v >> 8) & 1) << 1) | ((v & 1) << 2) | (((v >> 24) & 1) << 3));
}

// Reads render state `state` into `field` through `map`; on a value with no mapping, warns once and records it.
template <typename T>
void map_state(const char* name, DWORD state, bool (*map)(DWORD, T&), T& field, bool& unmapped) {
    const DWORD value = render_state(state);
    if (map(value, field)) return;
    xkrnl::warn_once(name, value, "render-state value with no rhi equivalent; draws are skipped (reason state)");
    unmapped = true;
}

// ---- pixel stages (survey §5; facts §7, §8) ----

bool map_op(DWORD op, rhi::StageOp& out) {
    switch (op) {
        case kTopSelectArg1: out = rhi::StageOp::SelectArg1; return true;
        case kTopSelectArg2: out = rhi::StageOp::SelectArg2; return true;
        case kTopModulate: out = rhi::StageOp::Modulate; return true;
        case kTopBlendTextureAlpha: out = rhi::StageOp::BlendTextureAlpha; return true;
        default: return false;
    }
}

// CURRENT on stage 0 is the diffuse colour: 0x00197EF0 maps it to combiner register v0 there (facts §7).
bool map_arg(DWORD arg, DWORD stage, rhi::StageArg& out) {
    switch (arg) {
        case kTaDiffuse: out = rhi::StageArg::Diffuse; return true;
        case kTaCurrent: out = stage == 0 ? rhi::StageArg::Diffuse : rhi::StageArg::Current; return true;
        case kTaTexture: out = rhi::StageArg::Texture; return true;
        default: return false;   // TFACTOR, SPECULAR, TEMP, and any value with a modifier bit
    }
}

bool uses_arg1(rhi::StageOp op) {
    return op == rhi::StageOp::SelectArg1 || op == rhi::StageOp::Modulate || op == rhi::StageOp::BlendTextureAlpha;
}
bool uses_arg2(rhi::StageOp op) {
    return op == rhi::StageOp::SelectArg2 || op == rhi::StageOp::Modulate || op == rhi::StageOp::BlendTextureAlpha;
}

bool operation_uses_texture(rhi::StageOp op, rhi::StageArg arg1, rhi::StageArg arg2) {
    if (op == rhi::StageOp::Disable) return false;
    if (op == rhi::StageOp::BlendTextureAlpha) return true;
    return (uses_arg1(op) && arg1 == rhi::StageArg::Texture) || (uses_arg2(op) && arg2 == rhi::StageArg::Texture);
}

// One colour or alpha operation of stage `stage`. An op or used argument rhi cannot express warns once and becomes
// MODULATE(TEXTURE, CURRENT) (spec §4.3). An alpha op of DISABLE under an enabled colour op (D3D leaves it undefined)
// passes the alpha through.
void key_operation(DWORD stage, DWORD op, DWORD arg1, DWORD arg2, rhi::StageOp& kop, rhi::StageArg& karg1,
                   rhi::StageArg& karg2) {
    const rhi::StageArg current = stage == 0 ? rhi::StageArg::Diffuse : rhi::StageArg::Current;
    if (op == kTopDisable) {
        kop = rhi::StageOp::SelectArg1;
        karg1 = current;
        return;
    }
    bool ok = map_op(op, kop);
    if (ok && uses_arg1(kop)) ok = map_arg(arg1, stage, karg1);
    if (ok && uses_arg2(kop)) ok = map_arg(arg2, stage, karg2);
    if (ok) return;
    xkrnl::warn_once("pixel_key", op | (arg1 << 8) | (arg2 << 16),
                     "unsupported texture-stage op or argument (value = op | arg1 << 8 | arg2 << 16); drawn as "
                     "MODULATE(TEXTURE, CURRENT)");
    kop = rhi::StageOp::Modulate;
    karg1 = rhi::StageArg::Texture;
    karg2 = current;
}

// What a stage that passes CURRENT through outputs on stage 0: the diffuse colour, for colour and alpha.
rhi::StageKey diffuse_only() {
    rhi::StageKey s;
    s.color_op = rhi::StageOp::SelectArg1;
    s.color_arg1 = rhi::StageArg::Diffuse;
    s.alpha_op = rhi::StageOp::SelectArg1;
    s.alpha_arg1 = rhi::StageArg::Diffuse;
    return s;
}

// ---- samplers (facts §7 D3DTEXF, D3DTADDRESS) ----

rhi::Filter map_filter(DWORD v, const char* name) {
    if (v == kTexfLinear) return rhi::Filter::Linear;
    if (v == kTexfPoint || v == kTexfNone) return rhi::Filter::Point;
    xkrnl::warn_once(name, v, "texture filter drawn as LINEAR (anisotropic, quincunx and Gaussian are approximated)");
    return rhi::Filter::Linear;
}

rhi::AddressMode map_address(DWORD v, const char* name) {
    switch (v) {
        case kTaddressWrap: return rhi::AddressMode::Wrap;
        case kTaddressMirror: return rhi::AddressMode::Mirror;
        case kTaddressClamp:
        case kTaddressClampToEdge: return rhi::AddressMode::Clamp;
        default:
            xkrnl::warn_once(name, v, "texture address mode drawn as CLAMP (BORDER) or WRAP (unknown)");
            return v == kTaddressBorder ? rhi::AddressMode::Clamp : rhi::AddressMode::Wrap;
    }
}

}  // namespace

rhi::PipelineState pipeline_state(const Device&, bool* unmapped_out) {
    rhi::PipelineState p;
    bool unmapped = false;
    p.blend_enable = render_state(kRsAlphaBlendEnable) != 0;
    map_state("render state SRCBLEND", kRsSrcBlend, map_blend_factor, p.src, unmapped);
    map_state("render state DESTBLEND", kRsDestBlend, map_blend_factor, p.dst, unmapped);
    map_state("render state BLENDOP", kRsBlendOp, map_blend_op, p.blend_op, unmapped);
    p.color_write_mask = map_color_mask(render_state(kRsColorWriteEnable));
    // ZENABLE: 0 off, 1 Z buffer, 2 W buffer (D3DZB_USEW), which is drawn as a Z buffer.
    const DWORD zenable = render_state(kRsZEnable);
    if (zenable == 2) xkrnl::warn_once("render state ZENABLE", zenable, "W-buffering is drawn as Z-buffering");
    p.depth_enable = zenable != 0;
    map_state("render state ZFUNC", kRsZFunc, map_compare, p.depth_func, unmapped);
    p.depth_write = p.depth_enable && render_state(kRsZWriteEnable) != 0;   // D3D writes depth only while testing it
    p.stencil.enable = render_state(kRsStencilEnable) != 0;
    map_state("render state STENCILFUNC", kRsStencilFunc, map_compare, p.stencil.func, unmapped);
    // The D24S8 stencil has 8 bits, so only the low byte of the reference and the masks matters.
    p.stencil.ref = uint8_t(render_state(kRsStencilRef));
    p.stencil.read_mask = uint8_t(render_state(kRsStencilMask));
    p.stencil.write_mask = uint8_t(render_state(kRsStencilWriteMask));
    map_state("render state STENCILFAIL", kRsStencilFail, map_stencil_op, p.stencil.fail, unmapped);
    map_state("render state STENCILZFAIL", kRsStencilZFail, map_stencil_op, p.stencil.depth_fail, unmapped);
    map_state("render state STENCILPASS", kRsStencilPass, map_stencil_op, p.stencil.pass, unmapped);
    map_state("render state CULLMODE", kRsCullMode, map_cull, p.cull, unmapped);
    p.front_face = rhi::FrontFace::Clockwise;
    if (unmapped_out) *unmapped_out = unmapped;
    return p;
}

bool pixel_key(const Device& d, rhi::ProgramKey& key) {
    key.alpha_test = rhi::CompareFunc::Always;   // Always = alpha test off
    if (render_state(kRsAlphaTestEnable) != 0) {
        const DWORD func = render_state(kRsAlphaFunc);
        if (!map_compare(func, key.alpha_test)) {
            xkrnl::warn_once("render state ALPHAFUNC", func, "unknown alpha-test function; alpha test off");
            key.alpha_test = rhi::CompareFunc::Always;
        }
    }
    key.stages[0] = rhi::StageKey{};
    key.stages[1] = rhi::StageKey{};

    if (d.state.pixel_shader != 0) {
        // M3b-D8: the game's pixel shaders (PS 1 and PS 4, survey §5) are approximated as stage 0 = TEXTURE x DIFFUSE.
        rhi::StageKey s;
        s.color_op = s.alpha_op = rhi::StageOp::Modulate;
        s.color_arg1 = s.alpha_arg1 = rhi::StageArg::Texture;
        s.color_arg2 = s.alpha_arg2 = rhi::StageArg::Diffuse;
        key.stages[0] = d.state.textures[0] ? s : diffuse_only();
        return true;
    }

    for (DWORD stage = 0; stage < kStages; ++stage) {
        const DWORD color_op = stage_state(stage, kTssColorOp);
        if (color_op == kTopDisable) break;   // the combiner builder 0x00197F90 stops at the first DISABLE (0x001983E9)
        rhi::StageKey s;
        key_operation(stage, color_op, stage_state(stage, kTssColorArg1), stage_state(stage, kTssColorArg2), s.color_op,
                      s.color_arg1, s.color_arg2);
        key_operation(stage, stage_state(stage, kTssAlphaOp), stage_state(stage, kTssAlphaArg1),
                      stage_state(stage, kTssAlphaArg2), s.alpha_op, s.alpha_arg1, s.alpha_arg2);
        // 0x00197EF0 returns -1 for TEXTURE when Textures[stage] (0x0019BC78 + 4 * stage) is NULL, and
        // 0x0019835E-0x00198388 then make the stage pass CURRENT through. Such a stage is dropped.
        if (stage_uses_texture(s) && d.state.textures[stage] == nullptr) continue;
        if (stage >= 2) {
            // rhi keys two stages, and stage n keeps D3D stage n's texture slot and coordinates. After the
            // pass-through rule this game never has an active stage past 1 (facts §8).
            xkrnl::warn_once("pixel_key", stage, "an active texture stage past stage 1 is dropped");
            continue;
        }
        key.stages[stage] = s;
    }
    // A stage 0 that passed through (or a chain that ended at stage 0) outputs CURRENT, which on stage 0 is DIFFUSE. A
    // pass-through stage 1 stays Disable, which ends the chain.
    if (key.stages[0].color_op == rhi::StageOp::Disable) key.stages[0] = diffuse_only();
    return true;
}

rhi::PixelUniforms pixel_uniforms(const Device&) {
    rhi::PixelUniforms u;
    u.alpha_ref = float(render_state(kRsAlphaRef) & 0xFF) / 255.0f;
    return u;
}

bool stage_uses_texture(const rhi::StageKey& s) {
    return operation_uses_texture(s.color_op, s.color_arg1, s.color_arg2) ||
           operation_uses_texture(s.alpha_op, s.alpha_arg1, s.alpha_arg2);
}

rhi::Sampler sampler(const Device&, int stage) {
    const DWORD n = DWORD(stage);
    rhi::Sampler s;
    s.mag = map_filter(stage_state(n, kTssMagFilter), "sampler MAGFILTER");
    s.min = map_filter(stage_state(n, kTssMinFilter), "sampler MINFILTER");
    const DWORD mip = stage_state(n, kTssMipFilter);
    s.mipmaps = mip != kTexfNone;   // MIPFILTER NONE samples level 0 only (facts §8: stage 1's default)
    s.mip = mip == kTexfPoint ? rhi::Filter::Point : rhi::Filter::Linear;
    s.u = map_address(stage_state(n, kTssAddressU), "sampler ADDRESSU");
    s.v = map_address(stage_state(n, kTssAddressV), "sampler ADDRESSV");
    const DWORD bias_bits = stage_state(n, kTssMipMapLodBias);   // a float stored as its bits (-0.8 = 0xBF4CCCCD)
    std::memcpy(&s.lod_bias, &bias_bits, sizeof s.lod_bias);
    return s;
}

rhi::Viewport viewport(const Device& d) {
    const D3DVIEWPORT8& v = d.state.viewport;
    rhi::Viewport r;
    // + 0.53125: the screen-space offset, so fixed-function draws line up with the pre-transformed ones (ruling R7).
    r.x = float(v.X) + kScreenSpaceOffset;
    r.y = float(v.Y) + kScreenSpaceOffset;
    r.width = float(v.Width);
    r.height = float(v.Height);
    r.min_z = v.MinZ;
    r.max_z = v.MaxZ;
    return r;
}

}  // namespace xd3d8::detail
```

In `libs/xd3d8/CMakeLists.txt`, add the three sources after `src/draws.cpp`:

```cmake
  src/draws.cpp
  src/default_state.cpp
  src/draw_state.cpp
  src/frame_builder.cpp
  src/replacements.cpp)
```

- [ ] **Step 4: Run the tests and see them pass**

Each preset in its own PowerShell process:

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug
```
```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```

Quick check of the new and changed cases:

```powershell
& "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_tests.exe" --test-case="CreateDevice loads*,CreateDevice sets*,without an auto*,Reset reloads*,pipeline_state*,COLORWRITEENABLE*,a render-state value*,pixel_key*,pixel_uniforms*,sampler*,viewport*,frame()*,each Clear*,Swap presents*,a Clear of*,Clear on the back buffer*,a frame without*,SetRenderState_Simple*,texture-stage setters*,SetPixelShader(0)*"
```

Expected: all pass, both builds warning-free, every ctest passes. The x86 `integration` test still passes: the window
shows the clear colours as before (Task 3's backend runs the `Clear` commands), the game still reaches the title with
no `TRAP`, and pacing holds.

- [ ] **Step 5: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xd3d8 host/boot.cpp tests/xd3d8 tests/CMakeLists.txt
git -c user.email="jaylon@kobo.io" commit -m "xd3d8: D3D default state, the draw-state snapshot and the frame builder" -m "CreateDevice and Reset load what 0x001919C0 loads, from the XDK's tables in the mapped XBE (Services::d3d_tables, 0x0019A170-0x0019A724; facts §5): identity transforms, render states 57-145 without SWAPFILTER and MULTISAMPLEMODE, the complex ones through their setters, ZENABLE from the auto depth surface, the four stages from the byte table, TEXCOORDINDEX = stage, stage 0 MODULATE / SELECTARG1, and the whole-target viewport. draw_state maps the GL-valued render states to rhi::PipelineState (unmapped values reported for a state skip), keys the pixel stages with the pass-through rule of 0x00197EF0 (rhi stage n = D3D stage n), approximates pixel shaders as TEXTURE x DIFFUSE, and maps samplers and the viewport (shifted by the 0.53125 screen-space offset, plan ruling R7). Clears are now commands inside a lazily begun frame; Swap ends the pass, presents and pushes (replaces Device::frame_clear)." -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

---

### Task 6: `xd3d8` texture cache — upload on first bind and after a Lock

Spec M3b-D6 and §4.3 "Textures": a side table keyed by header address holds the rhi id, the format, the size and a
dirty flag; a texture is created on its first bind; `LockRect`/`LockBox` mark it dirty; a bind of a dirty texture
uploads every level; destroying the resource records `destroy_texture` (lifetime §4.6: ids are created in the frame of
their first bind, destroyed in the frame of the release). Formats (§4.3, survey §6, facts §8 item 4): DXT1 (0x0C) and
DXT2/3 (0x0E) go up unchanged as BC1 and BC2 (they are stored block-linear, survey §6); swizzled A8R8G8B8 (0x06) and
X1R5G5B5 (0x03) are unswizzled and expanded by Task 4's `xgraphics`, and so are A1R5G5B5 (0x02) and R5G6B5 (0x05),
which cost nothing more; any other bound format (DXT4/5 0x0F has no BC3 in `rhi`; linear, cube and
volume textures; P8) warns once and binds one shared opaque magenta 1×1 RGBA8 texture. Levels are read with M3a's
`level_layout` (`libs/xd3d8/src/resources.h`: levels packed from `Data`, level 0 first, each level swizzled or
block-coded on its own). Ruling R3 applies: the backend runs every upload of a frame before its draws.

Plan rulings this task relies on:
- **The cache lives in the device.** `textures()` returns `device().texture_cache`, so a destroyed device (tests) takes
  its ids with it; ids count up from 1 and are never reused.
- **One hook for every destroy.** `destroy_resource` (`surfaces.cpp`) is the one place that frees a resource, reached
  from `D3DResource_Release` and from `drop_internal_ref` (a released texture unbound by `SetTexture`), so it calls
  `forget_texture`, which records `destroy_texture` into the current frame only if the texture was ever bound.
- **`TextureEntry::format` is the header's whole `Format` dword**: when a header is rebuilt in place with another
  format, size or level count, the old id is destroyed and a new one created.
- **A `D3DSurface_LockRect` of a surface level** marks the parent texture dirty (its `Parent` field), since it writes
  the parent's memory.

**Files:**
- Create: `libs/xd3d8/src/texture_cache.h`, `libs/xd3d8/src/texture_cache.cpp`, `tests/xd3d8/test_texture_cache.cpp`
- Modify: `libs/xd3d8/src/device.h`, `libs/xd3d8/src/surfaces.cpp`, `libs/xd3d8/src/resources.cpp`,
  `libs/xd3d8/CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: Task 4 `xgraphics::unswizzle_rect`, `a8r8g8b8_to_rgba8`, `x1r5g5b5_to_rgba8`, `a1r5g5b5_to_rgba8`,
  `r5g6b5_to_rgba8`. Task 2 `rhi::TextureId`, `rhi::TextureFormat`, `rhi::TextureDesc`, `rhi::ArenaRange`,
  `FrameList::append`, `create_texture`, `update_texture`, `destroy_texture`, `arena()`, and the accessors
  `texture_creates()` (`std::vector<rhi::TextureCreate>`: `.id`, `.desc`), `texture_updates()`
  (`std::vector<rhi::TextureUpdate>`: `.id`, `.mip`, `.data`) and `texture_destroys()` (`std::vector<rhi::TextureId>`);
  Task 2's `validate` accepts texture commands anywhere between BeginFrame and Present, so the cache records them
  mid-pass, and the backends refuse a re-created id, so ids come from a counter that never goes back. Task 5
  `detail::frame()`. M3a `level_layout`, `format_info`, `is_dxt`, `guest_ptr`, `destroy_resource`, `current_device()`.
- Produces (`texture_cache.h`, namespace `xd3d8::detail`):
  ```cpp
  struct TextureEntry { rhi::TextureId id = 0; DWORD format = 0; uint32_t width = 0, height = 0, levels = 0;
                        bool dirty = true; };
  class TextureCache {
  public:
      rhi::TextureId bind(D3DBaseTexture* texture, rhi::FrameList& frame);
      void mark_dirty(const void* header);
      void forget(const void* header, rhi::FrameList& frame);
  };
  TextureCache& textures();
  ```
  Also:
  ```cpp
  const TextureEntry* TextureCache::find(const void* header) const;   // nullptr: never bound (or forgotten)
  void forget_texture(const void* resource);       // destroy_resource: forget into frame() if the device has it
  void mark_texture_dirty(const void* resource);   // the Lock functions; no-op without a device
  // device.h, in Device:
  TextureCache texture_cache;
  ```

- [ ] **Step 1: Write the failing tests**

Create `tests/xd3d8/test_texture_cache.cpp`:

```cpp
// The texture side table (spec M3b-D6, §4.3 Textures, §4.6): created on first bind, re-uploaded after a Lock,
// destroyed with the resource; formats converted for rhi or replaced by magenta.
#include <doctest/doctest.h>
#include <xgraphics/xgraphics.h>

#include <cstring>
#include <vector>

#include "d3d_fixture.h"
#include "frame_builder.h"
#include "guest_ptr.h"
#include "resources.h"
#include "texture_cache.h"

using namespace xd3d8;

namespace {

// Writes `level` of `texture` through LockRect, as the game's upload helper does (survey §6), with byte i =
// i * 7 + seed, and returns what it wrote.
std::vector<uint8_t> fill_level(D3DTexture* texture, UINT level, uint8_t seed) {
    D3DLOCKED_RECT locked{};
    REQUIRE(D3DTexture_LockRect(texture, level, &locked, nullptr, 0) == kS_OK);
    const uint32_t bytes = detail::level_layout(*texture, level).bytes;
    std::vector<uint8_t> data(bytes);
    for (uint32_t i = 0; i < bytes; ++i) data[i] = uint8_t(i * 7 + seed);
    std::memcpy(detail::guest_ptr<uint8_t>(locked.pBits), data.data(), bytes);
    return data;
}

const uint8_t* arena_at(const rhi::FrameList& frame, rhi::ArenaRange range) {
    return frame.arena().data() + range.offset;
}

D3DTexture* create(UINT width, UINT height, UINT levels, DWORD format) {
    D3DTexture* tex = nullptr;
    REQUIRE(D3DDevice_CreateTexture(width, height, levels, 0, format, 0, &tex) == kS_OK);
    return tex;
}

}  // namespace

TEST_CASE("the first bind of a DXT1 texture creates a BC1 texture and uploads every level unchanged") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = create(64, 64, 2, 0x0C);
    const std::vector<uint8_t> level0 = fill_level(tex, 0, 1);
    const std::vector<uint8_t> level1 = fill_level(tex, 1, 2);
    rhi::FrameList& frame = detail::frame();
    const rhi::TextureId id = detail::textures().bind(tex, frame);
    CHECK(id == 1);
    REQUIRE(frame.texture_creates().size() == 1);
    CHECK(frame.texture_creates()[0].id == 1);
    CHECK(frame.texture_creates()[0].desc.format == rhi::TextureFormat::BC1);
    CHECK(frame.texture_creates()[0].desc.width == 64);
    CHECK(frame.texture_creates()[0].desc.height == 64);
    CHECK(frame.texture_creates()[0].desc.mip_levels == 2);
    REQUIRE(frame.texture_updates().size() == 2);
    // Level 0: 64x64 = 16 x 16 blocks of 8 bytes = 2048 bytes. Level 1: 32x32 = 8 x 8 blocks = 512 bytes.
    const auto& u0 = frame.texture_updates()[0];
    const auto& u1 = frame.texture_updates()[1];
    CHECK(u0.id == 1);
    CHECK(u0.mip == 0);
    REQUIRE(u0.data.size == 2048);
    CHECK(std::memcmp(arena_at(frame, u0.data), level0.data(), 2048) == 0);
    CHECK(u1.mip == 1);
    REQUIRE(u1.data.size == 512);
    CHECK(std::memcmp(arena_at(frame, u1.data), level1.data(), 512) == 0);
    // A second bind of an unchanged texture records nothing.
    CHECK(detail::textures().bind(tex, frame) == id);
    CHECK(frame.texture_creates().size() == 1);
    CHECK(frame.texture_updates().size() == 2);
    REQUIRE(detail::textures().find(tex));
    CHECK_FALSE(detail::textures().find(tex)->dirty);
    // The texture commands make a valid frame.
    D3DDevice_Swap(0);
    rhi::FrameList presented;
    REQUIRE(f.frames.pop_wait(presented, 0));
    CHECK(rhi::validate(presented).empty());
}

TEST_CASE("DXT2/3 goes up as BC2 blocks") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = create(32, 32, 1, 0x0E);
    const std::vector<uint8_t> level0 = fill_level(tex, 0, 3);
    rhi::FrameList& frame = detail::frame();
    detail::textures().bind(tex, frame);
    REQUIRE(frame.texture_creates().size() == 1);
    CHECK(frame.texture_creates()[0].desc.format == rhi::TextureFormat::BC2);
    REQUIRE(frame.texture_updates().size() == 1);
    // 32x32 = 8 x 8 blocks of 16 bytes = 1024 bytes.
    REQUIRE(frame.texture_updates()[0].data.size == 1024);
    CHECK(std::memcmp(arena_at(frame, frame.texture_updates()[0].data), level0.data(), 1024) == 0);
}

TEST_CASE("a LockRect after the first bind makes the next bind upload every level again") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = create(64, 64, 2, 0x0C);
    rhi::FrameList& frame = detail::frame();
    detail::textures().bind(tex, frame);
    REQUIRE(frame.texture_updates().size() == 2);
    const std::vector<uint8_t> changed = fill_level(tex, 1, 9);   // LockRect marks the texture dirty
    CHECK(detail::textures().find(tex)->dirty);
    CHECK(detail::textures().bind(tex, frame) == 1);
    CHECK(frame.texture_creates().size() == 1);                 // same id, no new texture
    REQUIRE(frame.texture_updates().size() == 4);               // both levels again
    CHECK(frame.texture_updates()[3].mip == 1);
    CHECK(std::memcmp(arena_at(frame, frame.texture_updates()[3].data), changed.data(), 512) == 0);
    // A lock of one of its surface levels writes the same memory, so it marks the texture dirty too.
    D3DSurface* level = nullptr;
    REQUIRE(D3DTexture_GetSurfaceLevel(tex, 0, &level) == kS_OK);
    CHECK_FALSE(detail::textures().find(tex)->dirty);
    D3DLOCKED_RECT locked{};
    D3DSurface_LockRect(level, &locked, nullptr, 0);
    CHECK(detail::textures().find(tex)->dirty);
    D3DResource_Release(level);
}

TEST_CASE("swizzled A8R8G8B8 is unswizzled and expanded to RGBA8") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = create(4, 4, 1, 0x06);
    // Texel k of the swizzled memory holds B = k, G = k + 16, R = k + 32, A = k + 64.
    D3DLOCKED_RECT locked{};
    REQUIRE(D3DTexture_LockRect(tex, 0, &locked, nullptr, 0) == kS_OK);
    uint8_t* p = detail::guest_ptr<uint8_t>(locked.pBits);
    for (uint8_t k = 0; k < 16; ++k) {
        p[4 * k + 0] = k;
        p[4 * k + 1] = uint8_t(k + 16);
        p[4 * k + 2] = uint8_t(k + 32);
        p[4 * k + 3] = uint8_t(k + 64);
    }
    rhi::FrameList& frame = detail::frame();
    detail::textures().bind(tex, frame);
    REQUIRE(frame.texture_creates().size() == 1);
    CHECK(frame.texture_creates()[0].desc.format == rhi::TextureFormat::RGBA8);
    CHECK(frame.texture_creates()[0].desc.mip_levels == 1);
    REQUIRE(frame.texture_updates().size() == 1);
    REQUIRE(frame.texture_updates()[0].data.size == 64);   // 16 texels x 4 bytes
    const uint8_t* rgba = arena_at(frame, frame.texture_updates()[0].data);
    // Linear texel (x, y) is swizzled texel k = swizzle_offset(x, y, 4, 4) (Task 4's 4x4 table), as R, G, B, A.
    auto check_texel = [rgba](uint32_t x, uint32_t y, uint8_t k) {
        const uint8_t* t = rgba + (y * 4 + x) * 4;
        CHECK(t[0] == k + 32);
        CHECK(t[1] == k + 16);
        CHECK(t[2] == k);
        CHECK(t[3] == k + 64);
    };
    check_texel(1, 0, 1);
    check_texel(0, 1, 2);
    check_texel(2, 1, 6);
    check_texel(3, 3, 15);
    for (uint32_t y = 0; y < 4; ++y)
        for (uint32_t x = 0; x < 4; ++x) check_texel(x, y, uint8_t(xgraphics::swizzle_offset(x, y, 4, 4)));
}

TEST_CASE("swizzled X1R5G5B5 of a non-square size is unswizzled and expanded to RGBA8") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = create(8, 2, 1, 0x03);
    D3DLOCKED_RECT locked{};
    REQUIRE(D3DTexture_LockRect(tex, 0, &locked, nullptr, 0) == kS_OK);
    auto* p = detail::guest_ptr<uint16_t>(locked.pBits);
    std::memset(p, 0, 32);
    // 8x2 Morton (Task 4): (7, 1) is texel 15, (4, 0) is texel 8.
    p[15] = 0x7C00;   // red
    p[8] = 0x001F;    // blue
    rhi::FrameList& frame = detail::frame();
    detail::textures().bind(tex, frame);
    REQUIRE(frame.texture_updates().size() == 1);
    REQUIRE(frame.texture_updates()[0].data.size == 64);   // 16 texels x 4 bytes
    const uint8_t* rgba = arena_at(frame, frame.texture_updates()[0].data);
    const uint8_t* red = rgba + (1 * 8 + 7) * 4;
    const uint8_t* blue = rgba + (0 * 8 + 4) * 4;
    const uint8_t* black = rgba;
    CHECK((red[0] == 255 && red[1] == 0 && red[2] == 0 && red[3] == 255));
    CHECK((blue[0] == 0 && blue[1] == 0 && blue[2] == 255 && blue[3] == 255));
    CHECK((black[0] == 0 && black[1] == 0 && black[2] == 0 && black[3] == 255));
}

TEST_CASE("a format xd3d8 cannot convert binds one shared opaque magenta texture and warns once per format") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    D3DTexture* dxt5 = create(16, 16, 1, 0x0F);       // DXT4/5: rhi has no BC3
    D3DTexture* argb4444 = create(16, 16, 1, 0x04);   // A4R4G4B4: no expander
    rhi::FrameList& frame = detail::frame();
    const rhi::TextureId magenta = detail::textures().bind(dxt5, frame);
    CHECK(magenta != 0);
    CHECK(detail::textures().bind(dxt5, frame) == magenta);
    CHECK(detail::textures().bind(argb4444, frame) == magenta);
    REQUIRE(frame.texture_creates().size() == 1);
    CHECK(frame.texture_creates()[0].desc.format == rhi::TextureFormat::RGBA8);
    CHECK(frame.texture_creates()[0].desc.width == 1);
    CHECK(frame.texture_creates()[0].desc.height == 1);
    REQUIRE(frame.texture_updates().size() == 1);
    REQUIRE(frame.texture_updates()[0].data.size == 4);
    const uint8_t* texel = arena_at(frame, frame.texture_updates()[0].data);
    CHECK((texel[0] == 255 && texel[1] == 0 && texel[2] == 255 && texel[3] == 255));
    CHECK(detail::textures().find(dxt5) == nullptr);   // no entry: nothing to destroy for it later
    CHECK(count_log_lines_starting_with("TextureCache format") == 2);
}

TEST_CASE("releasing a bound texture records destroy_texture; ids are not reused") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = create(32, 32, 1, 0x0C);
    D3DTexture* never_bound = create(32, 32, 1, 0x0C);
    rhi::FrameList& frame = detail::frame();
    const rhi::TextureId id = detail::textures().bind(tex, frame);
    CHECK(D3DResource_Release(tex) == 0);         // the last reference: destroyed
    REQUIRE(frame.texture_destroys().size() == 1);
    CHECK(frame.texture_destroys()[0] == id);
    D3DResource_Release(never_bound);             // never bound: nothing recorded
    CHECK(frame.texture_destroys().size() == 1);
    D3DTexture* next = create(32, 32, 1, 0x0C);
    CHECK(detail::textures().bind(next, frame) == id + 1);
}

TEST_CASE("a texture released while SetTexture holds it is destroyed when the stage lets it go") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = create(32, 32, 1, 0x0C);
    D3DDevice_SetTexture(0, tex);
    rhi::FrameList& frame = detail::frame();
    const rhi::TextureId id = detail::textures().bind(tex, frame);
    D3DResource_Release(tex);                     // D3D's internal reference keeps it alive
    CHECK(frame.texture_destroys().empty());
    D3DDevice_SetTexture(0, nullptr);             // drop_internal_ref -> destroy_resource
    REQUIRE(frame.texture_destroys().size() == 1);
    CHECK(frame.texture_destroys()[0] == id);
    CHECK(detail::textures().find(tex) == nullptr);
}
```

Register it in `tests/CMakeLists.txt` by appending it to the xd3d8 `target_sources` list (`jsrf_tests` already links
`xgraphics` since Task 4, for the test's direct use of `swizzle_offset`):

```cmake
  xd3d8/test_default_state.cpp xd3d8/test_draw_state.cpp xd3d8/test_frame_builder.cpp xd3d8/test_texture_cache.cpp)
```

- [ ] **Step 2: Run the build and see it fail**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug -NoTest
```

Expected: `C1083: Cannot open include file: 'texture_cache.h'`.

- [ ] **Step 3: Implement**

Create `libs/xd3d8/src/texture_cache.h`:

```cpp
#pragma once
// The texture side table (spec M3b-D6, §4.3 Textures, §4.6): which rhi texture stands for each guest texture header.
// Every texture the game binds before the title is written through D3DTexture_LockRect before first use and never
// changed without a Lock (survey §6; facts §8 to frame 12300), so a texture is uploaded at its first bind and again
// at the first bind after a Lock.
#include <rhi/rhi.h>

#include <cstdint>
#include <unordered_map>

#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

struct TextureEntry {
    rhi::TextureId id = 0;
    DWORD format = 0;                       // the header's whole Format dword when the entry was made
    uint32_t width = 0, height = 0, levels = 0;
    bool dirty = true;                      // a Lock since the last upload
};

class TextureCache {
public:
    // The rhi id for `texture` at a draw: creates it and records its upload into `frame` on first use or when dirty.
    // A texture xd3d8 cannot convert gets the shared opaque magenta 1x1 texture instead (warn_once per format). 0 for
    // no texture.
    rhi::TextureId bind(D3DBaseTexture* texture, rhi::FrameList& frame);
    // D3DTexture_LockRect / D3DVolumeTexture_LockBox (and a surface level's lock): upload again at the next bind.
    void mark_dirty(const void* header);
    // The resource was destroyed: records destroy_texture into `frame` and drops the entry.
    void forget(const void* header, rhi::FrameList& frame);
    // The entry for `header`, or nullptr when it was never bound (or was forgotten).
    const TextureEntry* find(const void* header) const;

private:
    rhi::TextureId magenta(rhi::FrameList& frame);

    std::unordered_map<const void*, TextureEntry> entries_;
    rhi::TextureId next_id_ = 1;            // ids are never reused while the device lives
    rhi::TextureId magenta_id_ = 0;         // created at the first unconvertible bind
};

// The current device's cache.
TextureCache& textures();

// For destroy_resource (surfaces.cpp): forgets `resource` into the current frame if a device exists and the texture
// was ever bound; otherwise nothing.
void forget_texture(const void* resource);

// For the Lock functions (resources.cpp): marks `resource` dirty if a device exists.
void mark_texture_dirty(const void* resource);

}  // namespace xd3d8::detail
```

Create `libs/xd3d8/src/texture_cache.cpp`:

```cpp
// Texture uploads (spec M3b §4.3 Textures; formats: survey §6, facts §8 item 4).
#include "texture_cache.h"

#include <xgraphics/xgraphics.h>
#include <xkrnl/log.h>

#include <algorithm>
#include <vector>

#include "device.h"
#include "formats.h"
#include "frame_builder.h"
#include "guest_ptr.h"
#include "resources.h"

namespace xd3d8::detail {
namespace {

// How a bound format reaches rhi.
struct Conversion {
    rhi::TextureFormat format = rhi::TextureFormat::RGBA8;
    bool swizzled = false;            // Morton-ordered texels to unswizzle and expand; false: DXT blocks as they are
    uint32_t bytes_per_pixel = 0;     // swizzled formats
    void (*expand)(const void*, uint32_t, uint8_t*) = nullptr;
};

// Xbox D3DFORMAT codes (bits 8-15 of Format; the per-format table at 0x0019A058, formats.h).
bool conversion_for(DWORD code, Conversion& c) {
    switch (code) {
        // DXT levels are stored block-linear, which is exactly BC1/BC2's layout (survey §6: decoded correctly).
        case 0x0C: c = Conversion{rhi::TextureFormat::BC1, false, 0, nullptr}; return true;   // DXT1
        case 0x0E: c = Conversion{rhi::TextureFormat::BC2, false, 0, nullptr}; return true;   // DXT2/3
        case 0x02: c = Conversion{rhi::TextureFormat::RGBA8, true, 2, &xgraphics::a1r5g5b5_to_rgba8}; return true;
        case 0x03: c = Conversion{rhi::TextureFormat::RGBA8, true, 2, &xgraphics::x1r5g5b5_to_rgba8}; return true;
        case 0x05: c = Conversion{rhi::TextureFormat::RGBA8, true, 2, &xgraphics::r5g6b5_to_rgba8}; return true;
        case 0x06: c = Conversion{rhi::TextureFormat::RGBA8, true, 4, &xgraphics::a8r8g8b8_to_rgba8}; return true;
        default: return false;   // 0x0F DXT4/5 (no BC3 in rhi) and every format the game never binds (survey §6)
    }
}

// Whether `t` can be converted, and how. Each refusal warns once per format code.
bool convertible(const D3DBaseTexture& t, Conversion& c) {
    const DWORD code = format_code(t.Format);
    if (t.Size != 0 || format_dimension(t.Format) != 2 || format_is_cube(t.Format)) {
        xkrnl::warn_once("TextureCache layout", code,
                         "linear, cube and volume textures are not converted; bound as opaque magenta");
        return false;
    }
    if (!conversion_for(code, c)) {
        xkrnl::warn_once("TextureCache format", code, "a texture format xd3d8 cannot convert; bound as opaque magenta");
        return false;
    }
    const uint32_t width = 1u << format_log2_width(t.Format), height = 1u << format_log2_height(t.Format);
    if (is_dxt(code) && (width % 4 != 0 || height % 4 != 0)) {
        // Direct3D 12 needs BC textures whose top level is whole 4x4 blocks; the game's are 32-1024 (survey §6).
        xkrnl::warn_once("TextureCache size", code, "a DXT texture smaller than a 4x4 block; bound as opaque magenta");
        return false;
    }
    return true;
}

// Records the upload of every level of `t` (spec §4.3: "a bind of a dirty texture uploads every level").
void upload_levels(const D3DBaseTexture& t, const Conversion& c, const TextureEntry& e, rhi::FrameList& frame) {
    std::vector<uint8_t> linear, rgba;
    for (uint32_t level = 0; level < e.levels; ++level) {
        const LevelLayout l = level_layout(t, level);
        const uint8_t* src = guest_ptr<const uint8_t>(t.Data + l.offset);
        if (!c.swizzled) {
            frame.update_texture(e.id, level, frame.append(src, l.bytes));   // BC blocks, tightly packed
            continue;
        }
        // Each level is a swizzled surface of its own size (resources.cpp level_layout).
        linear.resize(size_t(l.width) * l.height * c.bytes_per_pixel);
        xgraphics::unswizzle_rect(src, l.width, l.height, c.bytes_per_pixel, linear.data(), l.width * c.bytes_per_pixel);
        rgba.resize(size_t(l.width) * l.height * 4);
        c.expand(linear.data(), l.width * l.height, rgba.data());
        frame.update_texture(e.id, level, frame.append(rgba.data(), rgba.size()));
    }
}

}  // namespace

rhi::TextureId TextureCache::bind(D3DBaseTexture* texture, rhi::FrameList& frame) {
    if (!texture) return 0;
    auto it = entries_.find(texture);
    if (it != entries_.end() && it->second.format != texture->Format) {
        // The header now describes another texture (rebuilt in place): its old rhi texture goes, a new one comes.
        frame.destroy_texture(it->second.id);
        entries_.erase(it);
        it = entries_.end();
    }
    Conversion conversion;
    if (!convertible(*texture, conversion)) return magenta(frame);
    if (it == entries_.end()) {
        TextureEntry e;
        e.id = next_id_++;
        e.format = texture->Format;
        e.width = 1u << format_log2_width(texture->Format);
        e.height = 1u << format_log2_height(texture->Format);
        e.levels = std::max<uint32_t>(1, format_levels(texture->Format));
        frame.create_texture(e.id, rhi::TextureDesc{conversion.format, e.width, e.height, e.levels});
        it = entries_.emplace(texture, e).first;
    }
    TextureEntry& e = it->second;
    if (e.dirty) {
        upload_levels(*texture, conversion, e, frame);
        e.dirty = false;
    }
    return e.id;
}

void TextureCache::mark_dirty(const void* header) {
    const auto it = entries_.find(header);
    if (it != entries_.end()) it->second.dirty = true;
}

void TextureCache::forget(const void* header, rhi::FrameList& frame) {
    const auto it = entries_.find(header);
    if (it == entries_.end()) return;
    frame.destroy_texture(it->second.id);
    entries_.erase(it);
}

const TextureEntry* TextureCache::find(const void* header) const {
    const auto it = entries_.find(header);
    return it == entries_.end() ? nullptr : &it->second;
}

rhi::TextureId TextureCache::magenta(rhi::FrameList& frame) {
    if (magenta_id_ == 0) {
        magenta_id_ = next_id_++;
        frame.create_texture(magenta_id_, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 1, 1, 1});
        const uint8_t texel[4] = {255, 0, 255, 255};   // opaque magenta (spec M3b-D9)
        frame.update_texture(magenta_id_, 0, frame.append(texel, sizeof texel));
    }
    return magenta_id_;
}

TextureCache& textures() {
    return device().texture_cache;
}

void forget_texture(const void* resource) {
    Device* d = current_device();
    if (d && d->texture_cache.find(resource)) d->texture_cache.forget(resource, frame());
}

void mark_texture_dirty(const void* resource) {
    if (Device* d = current_device()) d->texture_cache.mark_dirty(resource);
}

}  // namespace xd3d8::detail
```

In `libs/xd3d8/src/device.h`, include the cache and add it to `Device` (after `ImmediateDraw immediate;`):

```cpp
#include "texture_cache.h"
...
    TextureCache texture_cache;           // rhi ids of the textures bound so far (spec M3b-D6)
```

In `libs/xd3d8/src/surfaces.cpp` (add `#include "texture_cache.h"`), `destroy_resource` tells the cache first:

```cpp
void destroy_resource(D3DResource* resource) {
    const DWORD common = resource->Common;
    // Every destroy comes through here (D3DResource_Release, and drop_internal_ref when a stage lets go of a released
    // texture), so this is where a bound texture's rhi texture is destroyed (spec M3b §4.6).
    if (common_type(common) == kCommonTypeTexture) forget_texture(resource);
    const bool created = (common & kCommonD3DCreated) != 0;
    ...
```

In `libs/xd3d8/src/resources.cpp` (add `#include "texture_cache.h"`), the three locks mark dirty (spec M3b-D6):

```cpp
HRESULT XBOXAPI D3DTexture_LockRect(D3DTexture* pTexture, UINT Level, D3DLOCKED_RECT* pLockedRect,
                                    const D3DRECT* pRect, DWORD) {
    detail::mark_texture_dirty(pTexture);   // spec M3b-D6: upload again at the next bind
    return lock_level(pTexture, Level, pLockedRect, pRect, "D3DTexture_LockRect");
}

HRESULT XBOXAPI D3DSurface_LockRect(D3DSurface* pSurface, D3DLOCKED_RECT* pLockedRect, const D3DRECT* pRect, DWORD) {
    // A surface level writes its parent texture's memory (Parent, notes §C).
    if (pSurface->Parent) detail::mark_texture_dirty(guest_ptr<void>(pSurface->Parent));
    return lock_level(reinterpret_cast<D3DPixelContainer*>(pSurface), 0, pLockedRect, pRect, "D3DSurface_LockRect");
}
```

and in `D3DVolumeTexture_LockBox`, as its first statement:

```cpp
    detail::mark_texture_dirty(pVolume);   // spec M3b-D6 (volume textures themselves bind as magenta: never bound, survey §6)
```

In `libs/xd3d8/CMakeLists.txt`, add `src/texture_cache.cpp` after `src/frame_builder.cpp`, and link `xgraphics`:

```cmake
target_link_libraries(xd3d8 PUBLIC rhi xkrnl xgraphics)
```

- [ ] **Step 4: Run the tests and see them pass**

Each preset in its own PowerShell process:

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug
```
```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```

```powershell
& "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_tests.exe" --test-case="the first bind*,DXT2/3*,a LockRect after*,swizzled*,a format xd3d8*,releasing a bound*,a texture released*"
```

Expected: 8 test cases pass; both builds warning-free; every ctest passes (the M3a device, resource and state tests
are unchanged: `destroy_resource` only adds a lookup, and the locks only flag a cache entry).

- [ ] **Step 5: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xd3d8 tests/xd3d8/test_texture_cache.cpp tests/CMakeLists.txt
git -c user.email="jaylon@kobo.io" commit -m "xd3d8: texture cache, uploaded on first bind and after a Lock" -m "TextureCache (spec M3b-D6): rhi ids by header address, created and uploaded at the first bind, uploaded again after LockRect/LockBox (or a surface level's LockRect), destroyed through destroy_resource when the resource goes. DXT1 and DXT2/3 go up as BC1/BC2 blocks; swizzled A8R8G8B8, X1R5G5B5, A1R5G5B5 and R5G6B5 are unswizzled and expanded with xgraphics; anything else binds one shared opaque magenta texture with a warning per format." -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

---

### Task 7: `xd3d8` vertex path for FVF and XYZRHW draws — the logos and the warning appear

Spec §4.3 "Vertex path" (inputs copied per draw into the arena with the base vertex applied, M3b-D5; fixed-function
FVF draws; XYZRHW draws; primitives; immediate mode), §4.6 (copies bounded by the buffer, garbage indices skip with
reason "range"), M3b-D9 and §4.3 "Counters" (the `d3d: draws` line every 600 frames, logged by `xd3d8` from `Swap`).
Facts §6 and spec amendment 2 (the FVF bit layout; 0x1000, 0x020 and 0x001 ignored as the XDK ignores them; XYZB1–B4
decoded, weights unused; FVF 0x1118 is 40 bytes), facts §1–§2 and amendment 3 with ruling R7 (XYZRHW: `x_hw = x +
0.53125`, `y_hw = y + 0.53125`, both truncated to 1/16 pixel, `z_hw = z · zscale`, `w = 1/rhw` clamped to ±[2^-64, 2^64], then `ndc = (2x_hw/W − 1,
1 − 2y_hw/H)`, `depth = z_hw/zscale`, clip = `(ndc·w, depth·w, w)` with a full-surface viewport), ruling R5 (both
pre-transformed sources write `ClipVertex` and draw with `VertexMode::PreTransformed`), facts §9 (D3DPT 1–10), facts §8
items 8–9 (primitives the game draws; the immediate-mode registers: −1 VERTEX emits, 3 DIFFUSE, 4 SPECULAR, 9
TEXCOORD0, values taken as given). Survey §1 gives the probe frames of the final boot step (one per phase: logos 1–4
and the warning).

**What this task fills for fixed-function draws, and what Task 10 adds:**
- Task 7 (`fixed_function.cpp`, `fixed_function_program(d, fvf, key, uniforms)`, called after `pixel_key`):
  `ProgramKey::vertex = FixedFunction`, `lighting = false`; for each stage `pixel_key` left active (ruling R8),
  `tex_source[n]` from its TEXCOORDINDEX set (low word 0 → UV0, 1 → UV1 when the FVF has two sets; a set the vertices
  lack warns once and reads UV0; texture-coordinate generation in the high word warns once and the stage reads the
  low word's set); an inactive stage gets UV0; `tex_matrix[n] = false`; and
  `VertexUniforms::world_view_proj = WORLD0 · VIEW · PROJECTION` (row vectors, row-major, as `VertexUniforms` is
  defined; survey §2.2: WORLD holds view × world, VIEW is identity). Every other uniform is 0.
- Task 10 rewrites the same function, with the same signature: `lighting` with one directional light and its
  uniforms (`world_view`, `light_*`, `material_*`, `ambient`), camera-space-normal texgen
  (`TexSource::CameraSpaceNormal`, through `world_view`), and the texture matrices (`tex_matrix[n]` and
  `VertexUniforms::tex_matrix[n]` for COUNT2).
- Until Task 10, the lit draws (FVF 0x1118 and some 0x112, about 1–2 a frame at the title) draw unlit. They have no
  vertex colour, so they read opaque white, which is what D3D's lighting gives them anyway (facts §8: the lit colour
  saturates to white). Environment-mapped draws (~42 a frame, TCI 0x10000) read their UV set instead of generated
  coordinates.
- Vertex-program draws (a shader handle in `SetVertexShader`) are skipped with reason "vsh" until Task 10.

Plan rulings this task relies on:
- **Readable extent of a vertex buffer.** A vertex buffer header has no size field. `xd3d8` creates every buffer with
  `MmAllocateContiguousMemoryEx` (`resources.cpp`), so `MmQueryAllocationSize(Data)` gives the allocation's
  page-rounded size, all of which is readable. A draw reading past it is skipped with reason "range". A buffer whose
  `Data` is not an allocation start (a `Register`ed header; none at run time, survey §7) reads as size 0 and is skipped
  the same way, with its warning, rather than reading memory of unknown extent.
- **Draw counters are per interval.** Each `d3d: draws` line counts the draws since the previous line, then the
  counters restart. Criterion 2's check ("no skips at the title except range") can then read the lines after the title
  directly. Task 12 reads them this way.
- **The *UP draws** go through the same path (the survey never sees them): the call's own data bounds what is read.
- **Immediate mode draws only XYZRHW FVFs** (the game's only Begin/End FVF is 0x1C4, facts §8 item 7); any other FVF
  skips with reason "fvf" and a warning.
- **`hw_to_clip` is implemented here** (xyzrhw_to_clip is built on it) and Task 10 calls it for interpreter output.

**Files:**
- Create: `libs/xd3d8/src/vertex_path.h`, `libs/xd3d8/src/vertex_path.cpp`, `libs/xd3d8/src/draw_stats.h`,
  `libs/xd3d8/src/draw_stats.cpp`, `libs/xd3d8/src/fixed_function.h`, `libs/xd3d8/src/fixed_function.cpp`,
  `libs/xd3d8/src/draw_recorder.h`, `libs/xd3d8/src/draw_recorder.cpp`, `tests/xd3d8/test_vertex_path.cpp`,
  `tests/xd3d8/test_draw_recording.cpp`
- Modify: `libs/xd3d8/src/device.h`, `libs/xd3d8/src/draws.cpp`, `libs/xd3d8/src/present.cpp`,
  `libs/xd3d8/CMakeLists.txt`, `tests/CMakeLists.txt`, `README.md`

**Interfaces:**
- Consumes: Task 2 `rhi::DrawCall`, `rhi::VertexLayout` / `VertexAttribute` / `AttribSlot` / `AttribType`,
  `rhi::Prim`, `rhi::VertexMode`, `rhi::TexSource`, `rhi::TextureBinding`, `rhi::VertexUniforms`, `rhi::Viewport`,
  `FrameList::append`, `FrameList::draw`, `FrameList::draws()` (`const std::vector<DrawCall>&`), `arena()`,
  `operator==` for `VertexLayout` and `Sampler`. Task 3 `--probe-frames` and the `probe frame` line (boot step).
  Task 5 `frame()`, `finish_frame()`, `pipeline_state(d, &unmapped)`, `pixel_key`, `pixel_uniforms`,
  `stage_uses_texture`, `sampler`, `viewport`, `stage_state`, `kTssTexCoordIndex`, `kScreenSpaceOffset`. Task 6
  `textures().bind`. M3a `StateBlock` (streams, base_vertex, vertex_shader, textures, transforms), `DrawCounters`,
  `ImmediateDraw`, `guest_ptr`, `format_code`; the kernel's `xkrnl::MmQueryAllocationSize` (`xkrnl/functions.h`).
- Produces (namespace `xd3d8::detail`):
  ```cpp
  struct ClipVertex { float position[4]; float diffuse[4]; float specular[4]; float uv0[2]; float uv1[2]; };   // 64 B
  rhi::VertexLayout clip_vertex_layout();
  bool fvf_layout(DWORD fvf, rhi::VertexLayout& layout);
  void xyzrhw_to_clip(const float xyzrhw[4], float width, float height, float zscale, float clip[4]);   // R7
  void hw_to_clip(const float hw[4], float width, float height, float zscale, float clip[4]);           // R7
  enum class PrimConversion { Direct, QuadListToTriangles, FanToTriangles, Unsupported };
  PrimConversion convert_primitive(DWORD d3dpt, rhi::Prim& prim);
  void quad_list_indices(uint32_t vertex_count, std::vector<uint16_t>& out);
  void fan_indices(uint32_t vertex_count, std::vector<uint16_t>& out);
  enum class SkipReason : uint8_t { State, Fvf, Prim, Vsh, Decl, Range, kCount };
  struct DrawStats { uint64_t executed = 0; uint64_t skipped[size_t(SkipReason::kCount)] = {}; };
  std::string format_draw_stats(const DrawStats&);
  ```
  Also:
  ```cpp
  // vertex_path.h
  struct FvfInfo { bool xyzrhw; uint32_t stride; int normal, diffuse, specular; uint32_t tex_count;
                   uint32_t tex_offset[4], tex_floats[4]; };
  bool fvf_info(DWORD fvf, FvfInfo& info);                  // fvf_layout = fvf_info + fvf_vertex_layout
  rhi::VertexLayout fvf_vertex_layout(const FvfInfo& info);
  float depth_scale(const Device& d);                       // zscale of the depth target (facts §1); Task 10 too
  void xyzrhw_vertex(const uint8_t* vertex, const FvfInfo& info, const uint32_t tex_set[2], float width,
                     float height, float zscale, ClipVertex& out);
  uint32_t drawable_count(rhi::Prim prim, uint32_t count);  // drops a trailing partial primitive
  // draw_stats.h
  constexpr uint64_t kDrawStatsFrames = 600;
  const char* skip_reason_name(SkipReason reason);          // "state", "fvf", "prim", "vsh", "decl", "range"
  // fixed_function.h (Task 10 rewrites fixed_function_program's body, same signature)
  void multiply(const D3DMATRIX& a, const D3DMATRIX& b, D3DMATRIX& out);   // out = a · b
  void fixed_function_program(const Device& d, DWORD fvf, rhi::ProgramKey& key, rhi::VertexUniforms& uniforms);
  // draw_recorder.h (Task 10 adds the vertex-program branch)
  struct VertexSource { const uint8_t* base = nullptr; uint32_t readable = 0; uint32_t stride = 0; };
  struct DrawRequest { DWORD primitive = 0; VertexSource source; uint32_t first_vertex = 0; uint32_t vertex_count = 0;
                       const uint16_t* indices = nullptr; uint32_t index_count = 0; };
  void record_draw(Device& d, const DrawRequest& request);
  void record_immediate(Device& d);                         // End: the Begin/End vertices
  // draw_recorder.cpp, internal (Task 10 edits them): struct DrawSetup, prepare(), begin_call() (the prepared
  // pipeline, pixel_key and pixel_uniforms, before the vertex half), submit() (indices, primitive, textures, record), skip()
  // device.h
  struct ImmediateVertex { float position[4]; float diffuse[4]; float specular[4]; float tex[4][2]; };
  // ImmediateDraw gains: ImmediateVertex current; std::vector<ImmediateVertex> vertices;
  // Device gains: DrawStats stats;   (counts since the last d3d: draws line)
  ```

- [ ] **Step 1: Write the failing tests**

Create `tests/xd3d8/test_vertex_path.cpp`:

```cpp
// FVF layouts, the XYZRHW mapping, primitive conversion and the draw-counter line (spec M3b §4.3; facts §1, §2, §6,
// §9; rulings R5, R7).
#include <doctest/doctest.h>

#include <cmath>
#include <vector>

#include "d3d_fixture.h"
#include "draw_stats.h"
#include "vertex_path.h"

using namespace xd3d8;
using rhi::AttribSlot;
using rhi::AttribType;

namespace {

void check_attribute(const rhi::VertexLayout& l, uint8_t i, AttribSlot slot, AttribType type, uint16_t offset) {
    REQUIRE(i < l.count);
    INFO("attribute " << int(i));
    CHECK(l.attributes[i].slot == slot);
    CHECK(l.attributes[i].type == type);
    CHECK(l.attributes[i].offset == offset);
}

}  // namespace

TEST_CASE("fvf_layout of every FVF the game draws with (survey §2, facts §6, §8)") {
    D3dFixture f;   // fvf_layout may warn, which needs a kernel
    rhi::VertexLayout l;
    // 0x1C4 XYZRHW | DIFFUSE | SPECULAR | TEX1: 16 + 4 + 4 + 8 = 32 (logos, warning, Begin/End).
    REQUIRE(detail::fvf_layout(0x1C4, l));
    CHECK(l.stride == 32);
    CHECK(l.count == 4);
    check_attribute(l, 0, AttribSlot::Position, AttribType::Float4, 0);
    check_attribute(l, 1, AttribSlot::Diffuse, AttribType::UByte4Norm, 16);
    check_attribute(l, 2, AttribSlot::Specular, AttribType::UByte4Norm, 20);
    check_attribute(l, 3, AttribSlot::Tex0, AttribType::Float2, 24);
    // 0x202 XYZ | TEX2: 12 + 8 + 8 = 28 (the city).
    REQUIRE(detail::fvf_layout(0x202, l));
    CHECK(l.stride == 28);
    CHECK(l.count == 3);
    check_attribute(l, 0, AttribSlot::Position, AttribType::Float3, 0);
    check_attribute(l, 1, AttribSlot::Tex0, AttribType::Float2, 12);
    check_attribute(l, 2, AttribSlot::Tex1, AttribType::Float2, 20);
    // 0x112 XYZ | NORMAL | TEX1: 12 + 12 + 8 = 32.
    REQUIRE(detail::fvf_layout(0x112, l));
    CHECK(l.stride == 32);
    check_attribute(l, 1, AttribSlot::Normal, AttribType::Float3, 12);
    check_attribute(l, 2, AttribSlot::Tex0, AttribType::Float2, 24);
    // 0x042 XYZ | DIFFUSE = 16; 0x142 adds TEX1 = 24; 0x1C2 XYZ | DIFFUSE | SPECULAR | TEX1 = 28.
    REQUIRE(detail::fvf_layout(0x042, l));
    CHECK(l.stride == 16);
    REQUIRE(detail::fvf_layout(0x142, l));
    CHECK(l.stride == 24);
    REQUIRE(detail::fvf_layout(0x1C2, l));
    CHECK(l.stride == 28);
    check_attribute(l, 3, AttribSlot::Tex0, AttribType::Float2, 20);
    // 0x1118 = XYZB2 (0x008: FLOAT3 + 2 weight floats = 20 bytes) | NORMAL | TEX1, bit 0x1000 ignored:
    // 20 + 12 + 8 = 40, the survey's stride. The weights are not in the layout (VERTEXBLEND stays 0).
    REQUIRE(detail::fvf_layout(0x1118, l));
    CHECK(l.stride == 40);
    CHECK(l.count == 3);
    check_attribute(l, 0, AttribSlot::Position, AttribType::Float3, 0);
    check_attribute(l, 1, AttribSlot::Normal, AttribType::Float3, 20);
    check_attribute(l, 2, AttribSlot::Tex0, AttribType::Float2, 32);
}

TEST_CASE("fvf_layout: texture-coordinate sizes, blend weights and the ignored bits") {
    D3dFixture f;
    rhi::VertexLayout l;
    // TEX1 with size code 3 in bits 16-17: one float (table 0x0019A488 = {2, 3, 4, 1}). 12 + 4 = 16.
    REQUIRE(detail::fvf_layout(0x00030102, l));
    CHECK(l.stride == 16);
    check_attribute(l, 1, AttribSlot::Tex0, AttribType::Float1, 12);
    // TEX2, set 0 code 1 (3 floats), set 1 code 2 (4 floats): bits 16-19 = 0b1001. 12 + 12 + 16 = 40.
    REQUIRE(detail::fvf_layout(0x00090202, l));
    CHECK(l.stride == 40);
    check_attribute(l, 1, AttribSlot::Tex0, AttribType::Float3, 12);
    check_attribute(l, 2, AttribSlot::Tex1, AttribType::Float4, 24);
    // TEX3: the third set counts in the stride but rhi has two UV slots. 12 + 3 * 8 = 36.
    REQUIRE(detail::fvf_layout(0x302, l));
    CHECK(l.stride == 36);
    CHECK(l.count == 3);
    // XYZB1 (0x006): 12 + 4; XYZB4 (0x00C): 12 + 16; 0x00E (five weights): 12 + 20.
    REQUIRE(detail::fvf_layout(0x006, l));
    CHECK(l.stride == 16);
    REQUIRE(detail::fvf_layout(0x00C, l));
    CHECK(l.stride == 28);
    REQUIRE(detail::fvf_layout(0x00E, l));
    CHECK(l.stride == 32);
    // The XDK parser (0x0018FA90) never tests 0x1000, 0x020 or 0x001, so they change nothing (facts §6).
    rhi::VertexLayout plain;
    REQUIRE(detail::fvf_layout(0x1C4, plain));
    REQUIRE(detail::fvf_layout(0x1C4 | 0x1000 | 0x020 | 0x001, l));
    CHECK(l == plain);
}

TEST_CASE("fvf_layout refuses an FVF it cannot read, warning once per code") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    rhi::VertexLayout l;
    CHECK_FALSE(detail::fvf_layout(0x040, l));    // DIFFUSE without a position
    CHECK_FALSE(detail::fvf_layout(0x2042, l));   // bit 0x2000: not an FVF bit
    CHECK_FALSE(detail::fvf_layout(0x502, l));    // TEXCOUNT 5: the Xbox has four sets
    CHECK_FALSE(detail::fvf_layout(0x2042, l));
    CHECK(count_log_lines_starting_with("fvf_layout") == 3);
}

TEST_CASE("clip_vertex_layout describes ClipVertex") {
    const rhi::VertexLayout l = detail::clip_vertex_layout();
    CHECK(l.stride == sizeof(detail::ClipVertex));
    CHECK(l.count == 5);
    check_attribute(l, 0, AttribSlot::Position, AttribType::Float4, 0);
    check_attribute(l, 1, AttribSlot::Diffuse, AttribType::Float4, 16);
    check_attribute(l, 2, AttribSlot::Specular, AttribType::Float4, 32);
    check_attribute(l, 3, AttribSlot::Tex0, AttribType::Float2, 48);
    check_attribute(l, 4, AttribSlot::Tex1, AttribType::Float2, 56);
}

TEST_CASE("xyzrhw_to_clip: window pixels + 0.53125, snapped to 1/16, to clip space, z in [0, 1], w = 1/rhw (R7)") {
    const float d24 = 16777215.0f, d16 = 65535.0f;
    float clip[4];
    // (319.46875, 239.46875) + 0.53125 = (320, 240), the centre: ndc (0, 0). rhw 1: w 1.
    const float centre[4] = {319.46875f, 239.46875f, 0.25f, 1.0f};
    detail::xyzrhw_to_clip(centre, 640, 480, d24, clip);
    CHECK(clip[0] == doctest::Approx(0.0f));
    CHECK(clip[1] == doctest::Approx(0.0f));
    CHECK(clip[2] == doctest::Approx(0.25f));
    CHECK(clip[3] == 1.0f);
    // (639.46875, 479.46875) lands on the bottom-right corner: ndc (1, -1).
    const float corner[4] = {639.46875f, 479.46875f, 1.0f, 1.0f};
    detail::xyzrhw_to_clip(corner, 640, 480, d24, clip);
    CHECK(clip[0] == doctest::Approx(1.0f));
    CHECK(clip[1] == doctest::Approx(-1.0f));
    CHECK(clip[2] == doctest::Approx(1.0f));
    // (0, 0), z 0.5, rhw 0.5: w = 2. x_hw = y_hw = 0.53125, snapped to 1/16: trunc(8.5) / 16 = 0.5, the pixel centre
    // (facts §2). ndc.x = 2 * 0.5 / 640 - 1 = -0.9984375, ndc.y = 1 - 2 * 0.5 / 480 = 0.997916666667;
    // clip = ndc * 2, depth 0.5 * 2 = 1.
    const float origin[4] = {0.0f, 0.0f, 0.5f, 0.5f};
    detail::xyzrhw_to_clip(origin, 640, 480, d24, clip);
    CHECK(clip[0] == doctest::Approx(-1.996875));
    CHECK(clip[1] == doctest::Approx(1.995833333333));
    CHECK(clip[2] == doctest::Approx(1.0f));
    CHECK(clip[3] == 2.0f);
    // The depth does not depend on the depth format: z_hw / zscale = z (facts §1).
    detail::xyzrhw_to_clip(origin, 640, 480, d16, clip);
    CHECK(clip[2] == doctest::Approx(1.0f));
    // rhw 0: w = +inf, clamped to 2^64; rhw -1e30: w = -1e-30, clamped to -2^-64 (xemu clampAwayZeroInf).
    const float flat[4] = {10.0f, 10.0f, 0.5f, 0.0f};
    detail::xyzrhw_to_clip(flat, 640, 480, d24, clip);
    CHECK(clip[3] == std::ldexp(1.0f, 64));
    const float behind[4] = {10.0f, 10.0f, 0.5f, -1e30f};
    detail::xyzrhw_to_clip(behind, 640, 480, d24, clip);
    CHECK(clip[3] == -std::ldexp(1.0f, -64));
}

TEST_CASE("hw_to_clip divides z by the depth scale and keeps w") {
    // Hardware coordinates as the vertex-program fix-up leaves them (facts §2): (320, 240) is the centre.
    const float hw[4] = {320.0f, 240.0f, 8388607.5f, 4.0f};
    float clip[4];
    detail::hw_to_clip(hw, 640, 480, 16777215.0f, clip);
    CHECK(clip[0] == doctest::Approx(0.0f));
    CHECK(clip[1] == doctest::Approx(0.0f));
    CHECK(clip[2] == doctest::Approx(2.0f));   // 8388607.5 / 16777215 = 0.5, times w = 4
    CHECK(clip[3] == 4.0f);
}

TEST_CASE("hw_to_clip truncates x and y to 1/16 pixel, z untouched (xemu roundScreenCoords; facts §2)") {
    // x 320.09 -> trunc(5121.44) / 16 = 320.0625; y 240.03 -> trunc(3840.48) / 16 = 240.
    // ndc.x = 2 * 320.0625 / 640 - 1 = 0.0001953125; ndc.y = 1 - 2 * 240 / 480 = 0.
    const float hw[4] = {320.09f, 240.03f, 0.0f, 1.0f};
    float clip[4];
    detail::hw_to_clip(hw, 640, 480, 16777215.0f, clip);
    CHECK(clip[0] == doctest::Approx(0.0001953125).epsilon(1e-6));
    CHECK(clip[1] == doctest::Approx(0.0f));
    CHECK(clip[2] == 0.0f);
    // Truncation goes toward zero: -0.09 -> trunc(-1.44) / 16 = -0.0625. ndc.x = 2 * -0.0625 / 640 - 1.
    const float left[4] = {-0.09f, 0.0f, 0.0f, 1.0f};
    detail::hw_to_clip(left, 640, 480, 16777215.0f, clip);
    CHECK(clip[0] == doctest::Approx(-1.0001953125));
}

TEST_CASE("depth_scale follows the depth surface's format (facts §1: FUN_00192D90)") {
    D3dFixture f;
    create_jsrf_device();   // LIN_D24S8 (0x2E)
    CHECK(detail::depth_scale(detail::device()) == 16777215.0f);
}

TEST_CASE("convert_primitive: Xbox D3DPT 1-10 (facts §9)") {
    rhi::Prim p;
    CHECK(detail::convert_primitive(1, p) == detail::PrimConversion::Direct);
    CHECK(p == rhi::Prim::PointList);
    CHECK(detail::convert_primitive(2, p) == detail::PrimConversion::Direct);
    CHECK(p == rhi::Prim::LineList);
    CHECK(detail::convert_primitive(4, p) == detail::PrimConversion::Direct);
    CHECK(p == rhi::Prim::LineStrip);
    CHECK(detail::convert_primitive(5, p) == detail::PrimConversion::Direct);
    CHECK(p == rhi::Prim::TriangleList);
    CHECK(detail::convert_primitive(6, p) == detail::PrimConversion::Direct);
    CHECK(p == rhi::Prim::TriangleStrip);
    CHECK(detail::convert_primitive(7, p) == detail::PrimConversion::FanToTriangles);
    CHECK(p == rhi::Prim::TriangleList);
    CHECK(detail::convert_primitive(8, p) == detail::PrimConversion::QuadListToTriangles);
    CHECK(p == rhi::Prim::TriangleList);
    CHECK(detail::convert_primitive(3, p) == detail::PrimConversion::Unsupported);    // LINELOOP
    CHECK(detail::convert_primitive(9, p) == detail::PrimConversion::Unsupported);    // QUADSTRIP
    CHECK(detail::convert_primitive(10, p) == detail::PrimConversion::Unsupported);   // POLYGON
    CHECK(detail::convert_primitive(0, p) == detail::PrimConversion::Unsupported);
}

TEST_CASE("quad lists and fans become triangle lists with the same winding") {
    std::vector<uint16_t> out;
    // Quad (a, b, c, d) -> (a, b, c), (a, c, d); a trailing partial quad is dropped.
    detail::quad_list_indices(10, out);
    CHECK(out == std::vector<uint16_t>{0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7});
    // Fan of 5 -> (0, 1, 2), (0, 2, 3), (0, 3, 4).
    detail::fan_indices(5, out);
    CHECK(out == std::vector<uint16_t>{0, 1, 2, 0, 2, 3, 0, 3, 4});
    detail::fan_indices(2, out);
    CHECK(out.empty());
}

TEST_CASE("drawable_count drops a trailing partial primitive") {
    CHECK(detail::drawable_count(rhi::Prim::TriangleList, 7) == 6);
    CHECK(detail::drawable_count(rhi::Prim::TriangleList, 2) == 0);
    CHECK(detail::drawable_count(rhi::Prim::TriangleStrip, 2) == 0);
    CHECK(detail::drawable_count(rhi::Prim::TriangleStrip, 4) == 4);
    CHECK(detail::drawable_count(rhi::Prim::LineList, 5) == 4);
    CHECK(detail::drawable_count(rhi::Prim::LineStrip, 1) == 0);
    CHECK(detail::drawable_count(rhi::Prim::PointList, 1) == 1);
}

TEST_CASE("format_draw_stats lists only the nonzero reasons, in enum order") {
    detail::DrawStats s;
    CHECK(detail::format_draw_stats(s) == "d3d: draws 0 executed, 0 skipped (none)");
    s.executed = 563;
    s.skipped[size_t(detail::SkipReason::Range)] = 2;
    s.skipped[size_t(detail::SkipReason::Prim)] = 1;
    CHECK(detail::format_draw_stats(s) == "d3d: draws 563 executed, 3 skipped (prim: 1, range: 2)");
    s.skipped[size_t(detail::SkipReason::State)] = 4;
    s.skipped[size_t(detail::SkipReason::Fvf)] = 5;
    s.skipped[size_t(detail::SkipReason::Vsh)] = 6;
    s.skipped[size_t(detail::SkipReason::Decl)] = 7;
    CHECK(detail::format_draw_stats(s) ==
          "d3d: draws 563 executed, 25 skipped (state: 4, fvf: 5, prim: 1, vsh: 6, decl: 7, range: 2)");
}
```

Create `tests/xd3d8/test_draw_recording.cpp`:

```cpp
// D3D draws recorded as self-contained rhi draws (spec M3b §4.3 "Vertex path", §4.6, M3b-D5, M3b-D9; rulings R1, R5,
// R7). Every expected clip-space value is worked out in test_vertex_path.cpp's xyzrhw_to_clip case.
#include <doctest/doctest.h>

#include <cstring>
#include <vector>

#include "d3d_fixture.h"
#include "draw_state.h"
#include "frame_builder.h"
#include "vertex_path.h"

using namespace xd3d8;

namespace {

// FVF 0x1C4 (XYZRHW | DIFFUSE | SPECULAR | TEX1), 32 bytes: the logos' vertex (survey §2.1).
struct RhwVertex {
    float x, y, z, rhw;
    uint32_t diffuse, specular;
    float u, v;
};
static_assert(sizeof(RhwVertex) == 32);

// FVF 0x042 (XYZ | DIFFUSE), 16 bytes: the shadow volumes' vertex.
struct ColorVertex {
    float x, y, z;
    uint32_t diffuse;
};

// FVF 0x142 (XYZ | DIFFUSE | TEX1), 24 bytes: the sparkles' quad-list vertex.
struct ColorUvVertex {
    float x, y, z;
    uint32_t diffuse;
    float u, v;
};

// A vertex buffer holding `vertices`, bound as stream 0 with their size as the stride.
template <typename V, size_t N>
void bind_stream(const V (&vertices)[N]) {
    D3DVertexBuffer* vb = nullptr;
    REQUIRE(D3DDevice_CreateVertexBuffer(sizeof vertices, 0, 0, 0, &vb) == kS_OK);
    BYTE* p = nullptr;
    D3DVertexBuffer_Lock(vb, 0, sizeof vertices, &p, 0);
    std::memcpy(p, vertices, sizeof vertices);
    D3DDevice_SetStreamSource(0, vb, sizeof(V));
    D3DResource_Release(vb);   // the stream's internal reference keeps it
}

const rhi::DrawCall& only_draw() {
    const rhi::FrameList& frame = detail::frame();
    REQUIRE(frame.draws().size() == 1);
    return frame.draws()[0];
}

detail::ClipVertex clip_vertex(const rhi::DrawCall& c, uint32_t i) {
    detail::ClipVertex v;
    std::memcpy(&v, detail::frame().arena().data() + c.vertices.offset + i * sizeof v, sizeof v);
    return v;
}

std::vector<uint16_t> indices_of(const rhi::DrawCall& c) {
    std::vector<uint16_t> out(c.indices.size / 2);
    std::memcpy(out.data(), detail::frame().arena().data() + c.indices.offset, c.indices.size);
    return out;
}

// The logo quad: corners (0, 0), (639.46875, 0), (0, 479.46875), (639.46875, 479.46875). + 0.53125 and the 1/16 snap
// (R7) put 0 on 0.5, the first pixel centre, and 639.46875 / 479.46875 on the window's right and bottom edges.
// Vertex 0's diffuse 0x80FF4020 is A 0x80, R 0xFF, G 0x40, B 0x20.
const RhwVertex kLogoQuad[4] = {
    {0.0f, 0.0f, 0.5f, 1.0f, 0x80FF4020, 0, 0.25f, 0.75f},
    {639.46875f, 0.0f, 0.5f, 1.0f, 0xFFFFFFFF, 0, 1.0f, 0.0f},
    {0.0f, 479.46875f, 0.5f, 1.0f, 0xFFFFFFFF, 0, 0.0f, 1.0f},
    {639.46875f, 479.46875f, 0.5f, 1.0f, 0xFFFFFFFF, 0, 1.0f, 1.0f},
};

// Render-state set RS 1 of the logos (survey §4): SRCALPHA / INVSRCALPHA, alpha test GREATER 0.
void logo_render_states(D3dFixture& f) {
    f.set_render_state(59, 1);       // ALPHABLENDENABLE
    f.set_render_state(62, 0x302);   // SRCBLEND SRCALPHA
    f.set_render_state(63, 0x303);   // DESTBLEND INVSRCALPHA
    f.set_render_state(60, 1);       // ALPHATESTENABLE
    f.set_render_state(58, 0x204);   // ALPHAFUNC GREATER
}

// Stage 0 MODULATE(TEXTURE, DIFFUSE) for colour and alpha (survey §5, TS 1).
void logo_stage(D3dFixture& f) {
    f.set_stage_state(0, 12, 4);
    f.set_stage_state(0, 14, 2);
    f.set_stage_state(0, 15, 0);
    f.set_stage_state(0, 16, 4);
    f.set_stage_state(0, 18, 2);
    f.set_stage_state(0, 19, 0);
}

}  // namespace

TEST_CASE("an XYZRHW indexed triangle list (the logos) becomes one pre-transformed draw in clip space") {
    D3dFixture f;
    create_jsrf_device();
    bind_stream(kLogoQuad);
    D3DDevice_SetVertexShader(0x1C4);
    logo_render_states(f);
    const uint16_t indices[6] = {0, 1, 2, 2, 1, 3};
    D3DDevice_DrawIndexedVertices(5, 6, indices);
    const rhi::DrawCall& c = only_draw();
    CHECK(c.program.vertex == rhi::VertexMode::PreTransformed);
    CHECK_FALSE(c.program.lighting);
    CHECK(c.layout == detail::clip_vertex_layout());
    CHECK(c.prim == rhi::Prim::TriangleList);
    CHECK(c.first == 0);
    CHECK(c.count == 6);
    CHECK(c.vertices.size == 4 * sizeof(detail::ClipVertex));
    CHECK(indices_of(c) == std::vector<uint16_t>{0, 1, 2, 2, 1, 3});
    CHECK(c.viewport.x == 0.0f);
    CHECK(c.viewport.width == 640.0f);
    CHECK(c.viewport.height == 480.0f);
    CHECK(c.viewport.min_z == 0.0f);
    CHECK(c.viewport.max_z == 1.0f);
    CHECK(c.pipeline.src == rhi::BlendFactor::SrcAlpha);
    CHECK(c.pipeline.dst == rhi::BlendFactor::OneMinusSrcAlpha);
    CHECK(c.program.alpha_test == rhi::CompareFunc::Greater);
    const detail::ClipVertex v0 = clip_vertex(c, 0);
    CHECK(v0.position[0] == doctest::Approx(-0.9984375));       // w = 1, so clip = ndc; 0.53125 snaps to 0.5
    CHECK(v0.position[1] == doctest::Approx(0.997916666667));
    CHECK(v0.position[2] == doctest::Approx(0.5f));
    CHECK(v0.position[3] == 1.0f);
    CHECK(v0.diffuse[0] == doctest::Approx(1.0f));               // R 0xFF
    CHECK(v0.diffuse[1] == doctest::Approx(0x40 / 255.0f));
    CHECK(v0.diffuse[2] == doctest::Approx(0x20 / 255.0f));
    CHECK(v0.diffuse[3] == doctest::Approx(0x80 / 255.0f));
    CHECK(v0.specular[3] == 0.0f);
    CHECK(v0.uv0[0] == 0.25f);                                   // stage 0 reads set 0 (TEXCOORDINDEX 0)
    CHECK(v0.uv0[1] == 0.75f);
    CHECK(v0.uv1[0] == 0.0f);                                    // stage 1 reads set 1, which TEX1 lacks
    const detail::ClipVertex v3 = clip_vertex(c, 3);
    CHECK(v3.position[0] == doctest::Approx(1.0f));
    CHECK(v3.position[1] == doctest::Approx(-1.0f));
    CHECK(detail::device().stats.executed == 1);
    // The frame with the draw is valid rhi.
    D3DDevice_Swap(0);
    rhi::FrameList presented;
    REQUIRE(f.frames.pop_wait(presented, 0));
    CHECK(rhi::validate(presented).empty());
}

TEST_CASE("a draw binds the textures its keyed stages read, with their samplers") {
    D3dFixture f;
    create_jsrf_device();
    bind_stream(kLogoQuad);
    D3DDevice_SetVertexShader(0x1C4);
    logo_stage(f);
    D3DTexture* tex = nullptr;
    REQUIRE(D3DDevice_CreateTexture(64, 64, 1, 0, 0x0C, 0, &tex) == kS_OK);
    D3DDevice_SetTexture(0, tex);
    D3DDevice_DrawVertices(6, 0, 4);
    const rhi::DrawCall& c = only_draw();
    CHECK(c.prim == rhi::Prim::TriangleStrip);
    CHECK(c.indices.size == 0);
    CHECK(c.textures[0].texture == 1);                 // the cache's first id
    CHECK(c.textures[0].sampler == detail::sampler(detail::device(), 0));
    CHECK(c.textures[1].texture == 0);                 // stage 1 is not keyed
    CHECK(detail::frame().texture_creates().size() == 1);
    D3DDevice_SetTexture(0, nullptr);
    D3DResource_Release(tex);
}

TEST_CASE("an indexed fixed-function draw copies only the vertices it reads and rebases its indices") {
    D3dFixture f;
    create_jsrf_device();
    ColorVertex vertices[10];
    for (uint32_t k = 0; k < 10; ++k) vertices[k] = {float(k), 0.0f, 0.0f, 0xFF000000u | k};
    bind_stream(vertices);
    D3DDevice_SetVertexShader(0x042);
    D3DDevice_SetIndices(nullptr, 4);   // base vertex 4
    // Indices {2, 5, 3} + base 4 read vertices 6, 9 and 7: the copied range is 6..9, rebased to {0, 3, 1}.
    const uint16_t indices[3] = {2, 5, 3};
    D3DDevice_DrawIndexedVertices(5, 3, indices);
    const rhi::DrawCall& c = only_draw();
    CHECK(c.program.vertex == rhi::VertexMode::FixedFunction);
    rhi::VertexLayout expected;
    REQUIRE(detail::fvf_layout(0x042, expected));
    CHECK(c.layout == expected);
    REQUIRE(c.vertices.size == 4 * sizeof(ColorVertex));
    CHECK(std::memcmp(detail::frame().arena().data() + c.vertices.offset, &vertices[6], 4 * sizeof(ColorVertex)) == 0);
    CHECK(indices_of(c) == std::vector<uint16_t>{0, 3, 1});
    CHECK(c.count == 3);
}

TEST_CASE("a fixed-function draw carries WORLD x VIEW x PROJECTION and the D3D viewport") {
    D3dFixture f;
    create_jsrf_device();
    const ColorVertex tri[3] = {{0, 0, 0, 0}, {1, 0, 0, 0}, {0, 1, 0, 0}};
    bind_stream(tri);
    D3DDevice_SetVertexShader(0x042);
    // WORLD translates x by 10, VIEW translates y by 3, PROJECTION scales x, y, z by 2 (row vectors, translation in
    // row 3). WORLD x VIEW has row 3 = (10, 3, 0, 1); times PROJECTION: (20, 6, 0, 1). The reverse order would give
    // row 3 = (10, 3, 0, 1), so the product's order is checked.
    D3DMATRIX world{}, view{}, projection{};
    for (int i = 0; i < 4; ++i) world.m[i][i] = view.m[i][i] = 1.0f;
    world.m[3][0] = 10.0f;
    view.m[3][1] = 3.0f;
    projection.m[0][0] = projection.m[1][1] = projection.m[2][2] = 2.0f;
    projection.m[3][3] = 1.0f;
    D3DDevice_SetTransform(6, &world);
    D3DDevice_SetTransform(0, &view);
    D3DDevice_SetTransform(1, &projection);
    const D3DVIEWPORT8 vp{0, 0, 320, 240, 0.0f, 1.0f};
    D3DDevice_SetViewport(&vp);
    D3DDevice_DrawVertices(5, 0, 3);
    const rhi::DrawCall& c = only_draw();
    const float* m = c.vertex_uniforms.world_view_proj;
    CHECK(m[0] == 2.0f);
    CHECK(m[5] == 2.0f);
    CHECK(m[10] == 2.0f);
    CHECK(m[12] == 20.0f);
    CHECK(m[13] == 6.0f);
    CHECK(m[14] == 0.0f);
    CHECK(m[15] == 1.0f);
    CHECK(m[1] == 0.0f);
    CHECK(c.viewport.x == 0.53125f);       // the D3D viewport shifted by the screen-space offset (ruling R7)
    CHECK(c.viewport.y == 0.53125f);
    CHECK(c.viewport.width == 320.0f);
    CHECK(c.viewport.height == 240.0f);
    CHECK_FALSE(c.program.lighting);       // Task 10 adds lighting
    CHECK_FALSE(c.program.tex_matrix[0]);
}

TEST_CASE("fixed-function draws read each stage's TEXCOORDINDEX set") {
    D3dFixture f;
    create_jsrf_device();
    struct CityVertex { float x, y, z, u0, v0, u1, v1; };   // FVF 0x202, 28 bytes
    const CityVertex tri[3] = {};
    bind_stream(tri);
    D3DDevice_SetVertexShader(0x202);
    // Stage 1 must be active for its coordinates to matter (ruling R8): SELECTARG1(DIFFUSE) needs no texture. Its
    // default COLOROP is DISABLE (facts §5), which would end the chain at stage 0.
    f.set_stage_state(1, 12, 2);   // COLOROP SELECTARG1
    f.set_stage_state(1, 14, 0);   // COLORARG1 DIFFUSE
    D3DDevice_DrawVertices(5, 0, 3);
    CHECK(only_draw().program.tex_source[0] == rhi::TexSource::UV0);   // defaults: TEXCOORDINDEX = stage
    CHECK(only_draw().program.tex_source[1] == rhi::TexSource::UV1);
    D3DDevice_SetTextureState_TexCoordIndex(0, 1);
    D3DDevice_DrawVertices(5, 0, 3);
    CHECK(detail::frame().draws()[1].program.tex_source[0] == rhi::TexSource::UV1);
}

TEST_CASE("a quad list (prim 8) becomes an indexed triangle list") {
    D3dFixture f;
    create_jsrf_device();
    ColorUvVertex quads[8] = {};
    bind_stream(quads);
    D3DDevice_SetVertexShader(0x142);
    D3DDevice_DrawVertices(8, 0, 8);
    const rhi::DrawCall& c = only_draw();
    CHECK(c.prim == rhi::Prim::TriangleList);
    CHECK(c.count == 12);
    CHECK(c.vertices.size == 8 * sizeof(ColorUvVertex));
    CHECK(indices_of(c) == std::vector<uint16_t>{0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7});
}

TEST_CASE("a triangle fan (prim 7) becomes an indexed triangle list") {
    D3dFixture f;
    create_jsrf_device();
    ColorVertex fan[5] = {};
    bind_stream(fan);
    D3DDevice_SetVertexShader(0x042);
    D3DDevice_DrawVertices(7, 0, 5);
    CHECK(indices_of(only_draw()) == std::vector<uint16_t>{0, 1, 2, 0, 2, 3, 0, 3, 4});
}

TEST_CASE("draws the design cannot render are skipped, counted by reason and warned once") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    const ColorVertex quad[4] = {};
    bind_stream(quad);
    D3DDevice_SetVertexShader(0x042);
    D3DDevice_DrawVertices(9, 0, 4);                     // QUADSTRIP: prim
    f.set_render_state(62, 0x8001);                       // SRCBLEND CONSTANTCOLOR: state
    D3DDevice_DrawVertices(5, 0, 3);
    f.set_render_state(62, 1);
    // Index 1000 at stride 16 reads up to byte 16016; the 64-byte buffer's allocation is one 4096-byte page: range.
    const uint16_t wild[3] = {0, 1, 1000};
    D3DDevice_DrawIndexedVertices(5, 3, wild);
    D3DDevice_SetVertexShader(0x2042);                    // an unknown FVF bit: fvf
    D3DDevice_DrawVertices(5, 0, 3);
    // A vertex-shader handle (bit 0) xd3d8 never issued: vsh now, and still vsh once vertex programs are drawn.
    D3DDevice_SetVertexShader(0x00000001 | 0x1000);
    D3DDevice_DrawVertices(5, 0, 3);
    D3DDevice_SetVertexShader(0x042);
    D3DDevice_SetStreamSource(0, nullptr, 0);             // no vertex buffer: range
    D3DDevice_DrawVertices(5, 0, 3);
    const detail::DrawStats& s = detail::device().stats;
    CHECK(s.executed == 0);
    CHECK(s.skipped[size_t(detail::SkipReason::Prim)] == 1);
    CHECK(s.skipped[size_t(detail::SkipReason::State)] == 1);
    CHECK(s.skipped[size_t(detail::SkipReason::Range)] == 2);
    CHECK(s.skipped[size_t(detail::SkipReason::Fvf)] == 1);
    CHECK(s.skipped[size_t(detail::SkipReason::Vsh)] == 1);
    CHECK(detail::frame().draws().empty());
    CHECK(count_log_lines_starting_with("draw: a primitive type") == 1);
    CHECK(count_log_lines_starting_with("render state SRCBLEND") == 1);
    CHECK(count_log_lines_starting_with("draw: vertices outside") == 1);   // two range skips, one warning
    CHECK(count_log_lines_starting_with("fvf_layout") == 1);
    CHECK(count_log_lines_starting_with("draw: a vertex-program draw") == 1);
}

TEST_CASE("Begin/End with FVF 0x1C4 (the stencil darkening quad) draws its emitted vertices") {
    D3dFixture f;
    create_jsrf_device();
    D3DDevice_SetVertexShader(0x1C4);
    // The title's Begin(6)/End (survey §2.2, facts §8 item 9): diffuse and specular once, then per corner a
    // TEXCOORD0 and a VERTEX (x, y, z 0.5, rhw 0.5), which emits the vertex.
    D3DDevice_Begin(6);
    D3DDevice_SetVertexData4f(3, 0.0f, 0.0f, 0.0f, 0.498f);
    D3DDevice_SetVertexData4f(4, 0.0f, 0.0f, 0.0f, 0.0f);
    const float corners[4][2] = {{0, 0}, {640, 0}, {0, 480}, {640, 480}};
    for (const auto& xy : corners) {
        D3DDevice_SetVertexData2f(9, xy[0] / 640.0f, xy[1] / 480.0f);
        D3DDevice_SetVertexData4f(-1, xy[0], xy[1], 0.5f, 0.5f);
    }
    D3DDevice_End();
    const rhi::DrawCall& c = only_draw();
    CHECK(c.prim == rhi::Prim::TriangleStrip);
    CHECK(c.count == 4);
    CHECK(c.program.vertex == rhi::VertexMode::PreTransformed);
    const detail::ClipVertex v1 = clip_vertex(c, 1);
    // (640, 0), rhw 0.5: w = 2; x_hw = 640.53125 snaps to 640.5, y_hw = 0.53125 to 0.5 (1/16 grid);
    // ndc.x = 2 * 640.5 / 640 - 1 = 1.0015625; ndc.y = 1 - 2 * 0.5 / 480 = 0.997916666667.
    CHECK(v1.position[0] == doctest::Approx(2.003125));
    CHECK(v1.position[1] == doctest::Approx(1.995833333333));
    CHECK(v1.position[2] == doctest::Approx(1.0f));
    CHECK(v1.position[3] == 2.0f);
    CHECK(v1.diffuse[0] == 0.0f);                         // the floats as given, (r, g, b, a)
    CHECK(v1.diffuse[3] == doctest::Approx(0.498f));
    CHECK(v1.uv0[0] == 1.0f);
    CHECK(v1.uv0[1] == 0.0f);
    CHECK(detail::device().draws.by_kind[detail::kDrawBeginEnd] == 1);
}

TEST_CASE("DrawVerticesUP draws the vertices the call hands over") {
    D3dFixture f;
    create_jsrf_device();
    D3DDevice_SetVertexShader(0x1C4);
    D3DDevice_DrawVerticesUP(6, 4, kLogoQuad, sizeof(RhwVertex));
    const rhi::DrawCall& c = only_draw();
    CHECK(c.count == 4);
    CHECK(clip_vertex(c, 3).position[0] == doctest::Approx(1.0f));
}

TEST_CASE("Swap logs the d3d: draws line every 600th presented frame, then counts afresh") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    D3DPRESENT_PARAMETERS p = jsrf_present_parameters();
    p.FullScreen_PresentationInterval = kPresentIntervalImmediate;   // no vblank wait: 600 Swaps in a moment
    void* device = nullptr;
    REQUIRE(Direct3D_CreateDevice(0, 1, 0, 0x40, &p, &device) == kS_OK);
    const ColorVertex tri[3] = {};
    bind_stream(tri);
    D3DDevice_SetVertexShader(0x042);
    D3DDevice_DrawVertices(5, 0, 3);                      // executed
    D3DDevice_SetVertexShader(0x00000001 | 0x1000);       // a handle xd3d8 never issued: still a vertex program, vsh
    D3DDevice_DrawVertices(5, 0, 3);
    for (int i = 0; i < 599; ++i) D3DDevice_Swap(0);
    CHECK(count_log_lines_starting_with("d3d: draws") == 0);
    D3DDevice_Swap(0);                                    // the 600th
    CHECK(count_log_lines_starting_with("d3d: draws 1 executed, 1 skipped (vsh: 1)") == 1);
    CHECK(detail::device().stats.executed == 0);
    CHECK(detail::device().stats.skipped[size_t(detail::SkipReason::Vsh)] == 0);
}
```

Register both files in `tests/CMakeLists.txt` (append to the xd3d8 `target_sources` list):

```cmake
  xd3d8/test_default_state.cpp xd3d8/test_draw_state.cpp xd3d8/test_frame_builder.cpp xd3d8/test_texture_cache.cpp
  xd3d8/test_vertex_path.cpp xd3d8/test_draw_recording.cpp)
```

M3a's `tests/xd3d8/test_draws.cpp` stays as it is and must keep passing: its draws bind no stream and leave the FVF
at 0, so they are counted and logged as before and then skipped (reasons fvf and range), and its Begin/End writes no
VERTEX register, so it emits no vertex.

- [ ] **Step 2: Run the build and see it fail**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug -NoTest
```

Expected: `C1083: Cannot open include file: 'draw_stats.h'` (and `vertex_path.h`).

- [ ] **Step 3: Implement**

Create `libs/xd3d8/src/draw_stats.h`:

```cpp
#pragma once
// Executed and skipped draws (spec M3b-D9, §4.3 "Counters"): a draw xd3d8 cannot render is skipped with a reason,
// counted, and its cause warned once; never silent. Swap logs the counts every kDrawStatsFrames presented frames.
#include <cstddef>
#include <cstdint>
#include <string>

namespace xd3d8::detail {

enum class SkipReason : uint8_t { State, Fvf, Prim, Vsh, Decl, Range, kCount };

struct DrawStats {
    uint64_t executed = 0;
    uint64_t skipped[size_t(SkipReason::kCount)] = {};
};

constexpr uint64_t kDrawStatsFrames = 600;   // about 10 s at 59.94 Hz, like the host's pacing line

// "state", "fvf", "prim", "vsh", "decl", "range".
const char* skip_reason_name(SkipReason reason);

// "d3d: draws <e> executed, <s> skipped (<reason>: <n>, ...)" with only the nonzero reasons, in enum order, or
// "(none)" when nothing was skipped.
std::string format_draw_stats(const DrawStats& stats);

}  // namespace xd3d8::detail
```

Create `libs/xd3d8/src/draw_stats.cpp`:

```cpp
#include "draw_stats.h"

namespace xd3d8::detail {

const char* skip_reason_name(SkipReason reason) {
    switch (reason) {
        case SkipReason::State: return "state";
        case SkipReason::Fvf: return "fvf";
        case SkipReason::Prim: return "prim";
        case SkipReason::Vsh: return "vsh";
        case SkipReason::Decl: return "decl";
        case SkipReason::Range: return "range";
        case SkipReason::kCount: break;
    }
    return "?";
}

std::string format_draw_stats(const DrawStats& stats) {
    uint64_t skipped = 0;
    std::string reasons;
    for (size_t i = 0; i < size_t(SkipReason::kCount); ++i) {
        if (stats.skipped[i] == 0) continue;
        skipped += stats.skipped[i];
        if (!reasons.empty()) reasons += ", ";
        reasons += skip_reason_name(SkipReason(i));
        reasons += ": ";
        reasons += std::to_string(stats.skipped[i]);
    }
    if (reasons.empty()) reasons = "none";
    return "d3d: draws " + std::to_string(stats.executed) + " executed, " + std::to_string(skipped) + " skipped (" +
           reasons + ")";
}

}  // namespace xd3d8::detail
```

In `libs/xd3d8/src/device.h`, add `#include <vector>` and `#include "draw_stats.h"`, replace `ImmediateDraw`, and add
the counters to `Device` (after `DrawCounters draws;`):

```cpp
// One vertex of Begin/End: the attribute registers as they were when D3DVSDE_VERTEX (-1) was written. Before any
// write a vertex is white with no specular, at (0, 0, 0, 1).
struct ImmediateVertex {
    float position[4] = {0, 0, 0, 1};
    float diffuse[4] = {1, 1, 1, 1};
    float specular[4] = {0, 0, 0, 0};
    float tex[4][2] = {};                 // TEXCOORD0-3 (registers 9-12)
};

struct ImmediateDraw {   // Begin ... End (0x001996A0, 0x001996E0)
    bool active = false;
    DWORD primitive = 0;
    UINT data_calls = 0;                  // SetVertexData2f/4f calls, for M3a's "d3d: first Begin/End" line
    ImmediateVertex current;              // what SetVertexData last wrote to each register
    std::vector<ImmediateVertex> vertices;   // one per VERTEX write
};
...
    DrawCounters draws;                   // draws the game issued, by kind (M3a, draws.cpp)
    DrawStats stats;                      // executed and skipped draws since the last `d3d: draws` line (M3b-D9)
```

Create `libs/xd3d8/src/vertex_path.h`:

```cpp
#pragma once
// The CPU side of the vertex path (spec M3b §4.3 "Vertex path"; rulings R5, R7): FVF layouts (facts §6),
// pre-transformed vertices in clip space (facts §1, §2), and primitive conversion (facts §9).
#include <rhi/rhi.h>

#include <cstdint>
#include <vector>

#include "device.h"

namespace xd3d8::detail {

// A pre-transformed vertex as the CPU writes it (ruling R5): XYZRHW vertices here, interpreter output in Task 10.
// position is in clip space; diffuse and specular are (R, G, B, A) floats, not BGRA bytes; uv0 and uv1 are the
// coordinates stages 0 and 1 read.
struct ClipVertex {
    float position[4];
    float diffuse[4];
    float specular[4];
    float uv0[2];
    float uv1[2];
};
static_assert(sizeof(ClipVertex) == 64);

rhi::VertexLayout clip_vertex_layout();

// What an FVF code puts in a vertex, in the order the XDK's parser 0x0018FA90 accumulates offsets (facts §6).
struct FvfInfo {
    bool xyzrhw = false;              // position FLOAT4 (x, y in pixels, z in [0, 1], 1/w), otherwise FLOAT3
    uint32_t stride = 0;              // bytes per vertex
    int normal = -1;                  // byte offsets; -1 = absent
    int diffuse = -1;                 // D3DCOLOR: bytes B, G, R, A
    int specular = -1;
    uint32_t tex_count = 0;           // texture-coordinate sets (TEXCOUNT), at most 4
    uint32_t tex_offset[4] = {};
    uint32_t tex_floats[4] = {};      // 1-4 floats per set
};

// False, with a warning once per code, for an FVF xd3d8 cannot read: no position, more than four sets, or bits that
// are not FVF bits (0xE000). 0x1000, 0x020 and 0x001 are ignored, as the XDK ignores them.
bool fvf_info(DWORD fvf, FvfInfo& info);
// Position, normal, diffuse, specular (UByte4Norm, BGRA: the fixed vertex shader swizzles, spec §4.3) and the first
// two coordinate sets. Weights of XYZB1-B4 and sets past the second are in the stride only.
rhi::VertexLayout fvf_vertex_layout(const FvfInfo& info);
bool fvf_layout(DWORD fvf, rhi::VertexLayout& layout);

// Ruling R7: NV2A hardware window coordinates (x_hw, y_hw, z_hw, w) to clip space for a width x height surface.
// x_hw and y_hw are first truncated to 1/16 pixel (xemu roundScreenCoords; facts §2), then ndc.x = 2 x_hw / W - 1,
// ndc.y = 1 - 2 y_hw / H, depth = z_hw / zscale, clip = (ndc.x w, ndc.y w, depth w, w), with w first clamped away
// from 0 and infinity to +-[2^-64, 2^64] as xemu does (clampAwayZeroInf; facts §1, §4). XYZRHW and vertex-program
// draws (Task 10) both go through it.
void hw_to_clip(const float hw[4], float width, float height, float zscale, float clip[4]);
// An XYZRHW position: x_hw = x + 0.53125, y_hw = y + 0.53125 (kScreenSpaceOffset), z_hw = z * zscale (z is D3D depth
// in [0, 1]; the viewport's MinZ/MaxZ do not apply), w = 1 / rhw; then hw_to_clip (with its 1/16 snap).
void xyzrhw_to_clip(const float xyzrhw[4], float width, float height, float zscale, float clip[4]);
// The depth buffer's scale for the device's depth target (FUN_00192D90; facts §1).
float depth_scale(const Device& d);
// One XYZRHW vertex of `info`'s layout as a ClipVertex. uv0 / uv1 take coordinate sets tex_set[0] / tex_set[1] (each
// stage's TEXCOORDINDEX); a set the vertex lacks reads (0, 0). Missing DIFFUSE reads opaque white, missing SPECULAR 0
// (spec §4.3).
void xyzrhw_vertex(const uint8_t* vertex, const FvfInfo& info, const uint32_t tex_set[2], float width, float height,
                   float zscale, ClipVertex& out);

// D3DPRIMITIVETYPE (Xbox numbering = NV097_SET_BEGIN_END_OP 1-10, facts §9) to rhi. Quad lists and fans draw as
// triangle lists over generated indices; line loops, quad strips and polygons have no conversion (spec §4.3).
enum class PrimConversion { Direct, QuadListToTriangles, FanToTriangles, Unsupported };
PrimConversion convert_primitive(DWORD d3dpt, rhi::Prim& prim);
// Quad (a, b, c, d) -> triangles (a, b, c), (a, c, d), keeping the quad's winding; a trailing partial quad is dropped.
void quad_list_indices(uint32_t vertex_count, std::vector<uint16_t>& out);
// Fan -> (0, i, i + 1) for i = 1 .. n - 2.
void fan_indices(uint32_t vertex_count, std::vector<uint16_t>& out);
// The vertex or index count rhi accepts for `prim` (rhi validate): lists drop a trailing partial primitive; a strip
// too short for one primitive draws nothing (0).
uint32_t drawable_count(rhi::Prim prim, uint32_t count);

}  // namespace xd3d8::detail
```

Create `libs/xd3d8/src/vertex_path.cpp`:

```cpp
// The CPU side of the vertex path (spec M3b §4.3; facts §1, §2, §6, §9; rulings R5, R7).
#include "vertex_path.h"

#include <xkrnl/log.h>

#include <cmath>
#include <cstddef>
#include <cstring>

#include "default_state.h"

namespace xd3d8::detail {
namespace {

// FVF bits (XDK 4134, parser 0x0018FA90; Cxbx X_D3DFVF_*; facts §6).
constexpr DWORD kFvfPositionMask = 0x00E;   // 0x002 XYZ, 0x004 XYZRHW, 0x006-0x00E XYZB1-B5
constexpr DWORD kFvfXyz = 0x002;
constexpr DWORD kFvfXyzrhw = 0x004;
constexpr DWORD kFvfXyzb1 = 0x006;
constexpr DWORD kFvfNormal = 0x010;
constexpr DWORD kFvfDiffuse = 0x040;
constexpr DWORD kFvfSpecular = 0x080;
constexpr DWORD kFvfTexCountMask = 0xF00;
constexpr DWORD kFvfTexCountShift = 8;
constexpr DWORD kFvfTexSizes = 0xFFFF0000;   // 2 bits per set at 16 + 2i
// Bits the XDK's parser never tests (0x1000 is on FVF 0x1118; facts §6, spec amendment 2): ignored like it does.
constexpr DWORD kFvfIgnored = 0x1000 | 0x020 | 0x001;
constexpr DWORD kFvfKnown =
    kFvfPositionMask | kFvfNormal | kFvfDiffuse | kFvfSpecular | kFvfTexCountMask | kFvfTexSizes | kFvfIgnored;
constexpr uint32_t kMaxTexSets = 4;           // v9-v12
// Floats per texture-coordinate set by its 2-bit size code: the table at 0x0019A488 (facts §6).
constexpr uint32_t kTexCoordFloats[4] = {2, 3, 4, 1};

rhi::AttribType float_type(uint32_t floats) {
    switch (floats) {
        case 1: return rhi::AttribType::Float1;
        case 2: return rhi::AttribType::Float2;
        case 3: return rhi::AttribType::Float3;
        default: return rhi::AttribType::Float4;
    }
}

void add(rhi::VertexLayout& l, rhi::AttribSlot slot, rhi::AttribType type, uint32_t offset) {
    l.attributes[l.count++] = rhi::VertexAttribute{slot, type, uint16_t(offset)};
}

float read_float(const uint8_t* p) {
    float v;
    std::memcpy(&v, p, sizeof v);   // vertex data has no alignment guarantee
    return v;
}

// D3DCOLOR bytes B, G, R, A to (R, G, B, A) in 0..1.
void read_color(const uint8_t* p, float out[4]) {
    out[0] = p[2] / 255.0f;
    out[1] = p[1] / 255.0f;
    out[2] = p[0] / 255.0f;
    out[3] = p[3] / 255.0f;
}

void set4(float out[4], float a, float b, float c, float d) {
    out[0] = a;
    out[1] = b;
    out[2] = c;
    out[3] = d;
}

// xemu clampAwayZeroInf: w >= 0 (both zeros included, since -0 == 0) goes to [2^-64, 2^64], negative w to
// [-2^64, -2^-64] (0x1F800000 / 0x5F800000 and their negatives; facts §2, §4). NaN stays NaN: garbage vertices
// (survey §7) may draw garbage, never crash.
float clamp_w(float w) {
    const float lo = std::ldexp(1.0f, -64), hi = std::ldexp(1.0f, 64);
    if (w >= 0.0f) return w < lo ? lo : (w > hi ? hi : w);
    if (w < 0.0f) return w > -lo ? -lo : (w < -hi ? -hi : w);
    return w;
}

}  // namespace

rhi::VertexLayout clip_vertex_layout() {
    rhi::VertexLayout l;
    l.stride = uint16_t(sizeof(ClipVertex));
    add(l, rhi::AttribSlot::Position, rhi::AttribType::Float4, uint32_t(offsetof(ClipVertex, position)));
    add(l, rhi::AttribSlot::Diffuse, rhi::AttribType::Float4, uint32_t(offsetof(ClipVertex, diffuse)));
    add(l, rhi::AttribSlot::Specular, rhi::AttribType::Float4, uint32_t(offsetof(ClipVertex, specular)));
    add(l, rhi::AttribSlot::Tex0, rhi::AttribType::Float2, uint32_t(offsetof(ClipVertex, uv0)));
    add(l, rhi::AttribSlot::Tex1, rhi::AttribType::Float2, uint32_t(offsetof(ClipVertex, uv1)));
    return l;
}

bool fvf_info(DWORD fvf, FvfInfo& info) {
    info = FvfInfo{};
    if ((fvf & ~kFvfKnown) != 0) {
        xkrnl::warn_once("fvf_layout", fvf, "an FVF with bits that are not FVF bits; draws are skipped (reason fvf)");
        return false;
    }
    const DWORD position = fvf & kFvfPositionMask;
    uint32_t offset = 0;
    if (position == kFvfXyz) {
        offset = 12;
    } else if (position == kFvfXyzrhw) {
        info.xyzrhw = true;
        offset = 16;
    } else if (position >= kFvfXyzb1) {
        // XYZB1-B4 (and 0x00E, five weights): a FLOAT3 position, then n weight floats, n = ((p - 6) >> 1) + 1. They
        // stay unused: VERTEXBLEND is always 0 in this game (facts §8).
        offset = 12 + 4 * (((position - kFvfXyzb1) >> 1) + 1);
    } else {
        xkrnl::warn_once("fvf_layout", fvf, "an FVF without a position; draws are skipped (reason fvf)");
        return false;
    }
    if (fvf & kFvfNormal) {
        info.normal = int(offset);
        offset += 12;
    }
    if (fvf & kFvfDiffuse) {
        info.diffuse = int(offset);
        offset += 4;
    }
    if (fvf & kFvfSpecular) {
        info.specular = int(offset);
        offset += 4;
    }
    info.tex_count = (fvf & kFvfTexCountMask) >> kFvfTexCountShift;
    if (info.tex_count > kMaxTexSets) {
        xkrnl::warn_once("fvf_layout", fvf, "an FVF with more than four texture-coordinate sets; draws are skipped "
                                            "(reason fvf)");
        return false;
    }
    for (uint32_t i = 0; i < info.tex_count; ++i) {
        info.tex_offset[i] = offset;
        info.tex_floats[i] = kTexCoordFloats[(fvf >> (16 + 2 * i)) & 3];
        offset += 4 * info.tex_floats[i];
    }
    info.stride = offset;
    return true;
}

rhi::VertexLayout fvf_vertex_layout(const FvfInfo& info) {
    rhi::VertexLayout l;
    l.stride = uint16_t(info.stride);
    add(l, rhi::AttribSlot::Position, info.xyzrhw ? rhi::AttribType::Float4 : rhi::AttribType::Float3, 0);
    if (info.normal >= 0) add(l, rhi::AttribSlot::Normal, rhi::AttribType::Float3, uint32_t(info.normal));
    if (info.diffuse >= 0) add(l, rhi::AttribSlot::Diffuse, rhi::AttribType::UByte4Norm, uint32_t(info.diffuse));
    if (info.specular >= 0) add(l, rhi::AttribSlot::Specular, rhi::AttribType::UByte4Norm, uint32_t(info.specular));
    const rhi::AttribSlot uv_slots[2] = {rhi::AttribSlot::Tex0, rhi::AttribSlot::Tex1};
    for (uint32_t i = 0; i < info.tex_count && i < 2; ++i)
        add(l, uv_slots[i], float_type(info.tex_floats[i]), info.tex_offset[i]);
    return l;
}

bool fvf_layout(DWORD fvf, rhi::VertexLayout& layout) {
    FvfInfo info;
    if (!fvf_info(fvf, info)) return false;
    layout = fvf_vertex_layout(info);
    return true;
}

void hw_to_clip(const float hw[4], float width, float height, float zscale, float clip[4]) {
    const float w = clamp_w(hw[3]);
    // The NV2A's subpixel grid: window x and y are truncated to 1/16 pixel (xemu roundScreenCoords,
    // trunc(pos * 16) / 16; facts §2). With the 0.53125 bias, an integer D3D x lands exactly on x + 0.5, the pixel
    // centre on D3D12 as on the NV2A.
    const float x_hw = std::trunc(hw[0] * 16.0f) / 16.0f;
    const float y_hw = std::trunc(hw[1] * 16.0f) / 16.0f;
    const float ndc_x = 2.0f * x_hw / width - 1.0f;
    const float ndc_y = 1.0f - 2.0f * y_hw / height;
    const float depth = hw[2] / zscale;
    set4(clip, ndc_x * w, ndc_y * w, depth * w, w);
}

void xyzrhw_to_clip(const float xyzrhw[4], float width, float height, float zscale, float clip[4]) {
    // The XDK's pass-through program (0x0019A3C8, facts §1): rcp of rhw (unclamped; hw_to_clip clamps like xemu), and
    // (x, y) * aa + sso with aa = 1 (no multisampling) and sso = 0.53125.
    const float hw[4] = {xyzrhw[0] + kScreenSpaceOffset, xyzrhw[1] + kScreenSpaceOffset, xyzrhw[2] * zscale,
                         1.0f / xyzrhw[3]};
    hw_to_clip(hw, width, height, zscale, clip);
}

float depth_scale(const Device& d) {
    const DWORD code = d.depth_target ? format_code(d.depth_target->Format) : 0;
    switch (code) {
        case 0x2A: case 0x2E: return 16777215.0f;   // D24S8, LIN_D24S8: 0x4B7FFFFF
        case 0x2C: return 65535.0f;                 // D16: 0x477FFF00
        case 0x2B: case 0x2F: return 1.0e30f;       // F24S8: 0x7149F2CA
        case 0x2D: return 511.984375f;              // F16: 0x43FFF800
        default:
            // No depth target, or a format FUN_00192D90 has no entry for here: the D24S8 scale. XYZRHW depth does not
            // depend on it (z_hw / zscale = z).
            return 16777215.0f;
    }
}

void xyzrhw_vertex(const uint8_t* vertex, const FvfInfo& info, const uint32_t tex_set[2], float width, float height,
                   float zscale, ClipVertex& out) {
    const float xyzrhw[4] = {read_float(vertex), read_float(vertex + 4), read_float(vertex + 8),
                             read_float(vertex + 12)};
    xyzrhw_to_clip(xyzrhw, width, height, zscale, out.position);
    if (info.diffuse >= 0) read_color(vertex + info.diffuse, out.diffuse);
    else set4(out.diffuse, 1, 1, 1, 1);
    if (info.specular >= 0) read_color(vertex + info.specular, out.specular);
    else set4(out.specular, 0, 0, 0, 0);
    float* uv[2] = {out.uv0, out.uv1};
    for (int n = 0; n < 2; ++n) {
        uv[n][0] = uv[n][1] = 0.0f;
        const uint32_t set = tex_set[n];
        if (set >= info.tex_count) continue;
        uv[n][0] = read_float(vertex + info.tex_offset[set]);
        if (info.tex_floats[set] >= 2) uv[n][1] = read_float(vertex + info.tex_offset[set] + 4);
    }
}

PrimConversion convert_primitive(DWORD d3dpt, rhi::Prim& prim) {
    switch (d3dpt) {
        case 1: prim = rhi::Prim::PointList; return PrimConversion::Direct;       // drawn as points of size 1
        case 2: prim = rhi::Prim::LineList; return PrimConversion::Direct;
        case 4: prim = rhi::Prim::LineStrip; return PrimConversion::Direct;
        case 5: prim = rhi::Prim::TriangleList; return PrimConversion::Direct;
        case 6: prim = rhi::Prim::TriangleStrip; return PrimConversion::Direct;
        case 7: prim = rhi::Prim::TriangleList; return PrimConversion::FanToTriangles;
        case 8: prim = rhi::Prim::TriangleList; return PrimConversion::QuadListToTriangles;
        default: return PrimConversion::Unsupported;   // 3 LINELOOP, 9 QUADSTRIP, 10 POLYGON, and anything else
    }
}

void quad_list_indices(uint32_t vertex_count, std::vector<uint16_t>& out) {
    out.clear();
    for (uint32_t q = 0; q + 4 <= vertex_count; q += 4) {
        const uint16_t a = uint16_t(q), b = uint16_t(q + 1), c = uint16_t(q + 2), d = uint16_t(q + 3);
        out.insert(out.end(), {a, b, c, a, c, d});
    }
}

void fan_indices(uint32_t vertex_count, std::vector<uint16_t>& out) {
    out.clear();
    for (uint32_t i = 1; i + 1 < vertex_count; ++i) out.insert(out.end(), {uint16_t(0), uint16_t(i), uint16_t(i + 1)});
}

uint32_t drawable_count(rhi::Prim prim, uint32_t count) {
    switch (prim) {
        case rhi::Prim::TriangleList: return count - count % 3;
        case rhi::Prim::LineList: return count - count % 2;
        case rhi::Prim::TriangleStrip: return count >= 3 ? count : 0;
        case rhi::Prim::LineStrip: return count >= 2 ? count : 0;
        case rhi::Prim::PointList: return count;
    }
    return 0;
}

}  // namespace xd3d8::detail
```

Create `libs/xd3d8/src/fixed_function.h`:

```cpp
#pragma once
// The vertex half of a fixed-function draw (spec M3b §4.4 "Vertex shader, fixed-function mode"; ruling R6): what the
// fixed GPU program needs besides the vertices.
#include <rhi/rhi.h>

#include "device.h"
#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

// out = a x b for D3D's row-vector convention (v x M): applying a, then b. out may alias a or b.
void multiply(const D3DMATRIX& a, const D3DMATRIX& b, D3DMATRIX& out);

// For a draw with FVF `fvf`: sets key.vertex = FixedFunction, key.lighting, key.tex_source[0..1] and
// key.tex_matrix[0..1], and every field of `uniforms`. Call it after pixel_key(): a stage the key leaves inactive
// (colour and alpha op Disable) gets UV0 and no texture matrix, without warnings. tex_source[n] and tex_matrix[n]
// describe D3D stage n (ruling R8).
//
// What the fixed vertex program does with them (libs/rhi/src/sdlgpu/shaders/fixed.vs.hlsl):
//  * position x world_view_proj (WORLD0 x VIEW x PROJECTION, row vectors);
//  * stage n reads UV set 0 or 1, as tex_source[n] names it.
// Lighting (key.lighting stays false), texture-coordinate generation (the stage reads the set in TEXCOORDINDEX's low
// word, with a warning) and texture matrices (tex_matrix stays false) are not drawn yet.
void fixed_function_program(const Device& d, DWORD fvf, rhi::ProgramKey& key, rhi::VertexUniforms& uniforms);

}  // namespace xd3d8::detail
```

Create `libs/xd3d8/src/fixed_function.cpp`:

```cpp
// Fixed-function vertex processing, CPU side (spec M3b §4.4; survey §2.2: WORLD holds view x world, VIEW is
// identity, PROJECTION a standard D3D projection with z/w in [0, 1]).
#include "fixed_function.h"

#include <xkrnl/log.h>

#include <cstring>

#include "render_states.h"

namespace xd3d8::detail {
namespace {

// StateBlock::transforms slots: D3DTS_VIEW 0, PROJECTION 1, TEXTURE0-3 2-5, WORLD0-3 6-9 (state.h).
constexpr size_t kView = 0, kProjection = 1, kWorld0 = 6;
// TEXCOORDINDEX: the UV set in the low word, the generation mode in the high word (facts §7 "TCI high word").
constexpr DWORD kTexgenMask = 0xFFFF0000;
constexpr DWORD kUvSetMask = 0x0000FFFF;
// FVF TEXCOUNT, bits 8-11 (facts §6).
constexpr DWORD kFvfTexCountShift = 8;
constexpr DWORD kFvfTexCountMask = 0xF;

void store(const D3DMATRIX& m, float (&out)[16]) {
    std::memcpy(out, m.m, sizeof out);   // D3DMATRIX is row-major, as VertexUniforms is
}

// Whether pixel_key left stage `stage` active (ruling R8: rhi stage n is D3D stage n).
bool stage_used(const rhi::ProgramKey& key, DWORD stage) {
    return key.stages[stage].color_op != rhi::StageOp::Disable || key.stages[stage].alpha_op != rhi::StageOp::Disable;
}

// Where stage `stage` takes its texture coordinates from, for the FVF's vertices.
rhi::TexSource texture_source(DWORD stage, DWORD fvf) {
    const DWORD index = stage_state(stage, kTssTexCoordIndex);
    if ((index & kTexgenMask) != 0)
        xkrnl::warn_once("fixed-function texgen", index,
                         "texture-coordinate generation is not drawn yet; the stage reads the UV set in the low word");
    const DWORD set = index & kUvSetMask;
    const DWORD sets = (fvf >> kFvfTexCountShift) & kFvfTexCountMask;
    if (set == 1 && sets >= 2) return rhi::TexSource::UV1;
    if (set != 0 && sets != 0)
        xkrnl::warn_once("fixed-function texgen", index,
                         "TEXCOORDINDEX names a UV set the vertices do not have (or one past set 1); UV set 0 is used");
    return rhi::TexSource::UV0;   // also when the vertices have no UV set at all: the stage reads nothing useful
}

}  // namespace

void multiply(const D3DMATRIX& a, const D3DMATRIX& b, D3DMATRIX& out) {
    D3DMATRIX r{};
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) sum += a.m[i][k] * b.m[k][j];
            r.m[i][j] = sum;
        }
    }
    out = r;   // through a temporary, so out may alias a or b
}

void fixed_function_program(const Device& d, DWORD fvf, rhi::ProgramKey& key, rhi::VertexUniforms& uniforms) {
    const StateBlock& s = d.state;
    key.vertex = rhi::VertexMode::FixedFunction;
    // Lighting is not drawn yet. The game's lit draws (FVF 0x1118 and some 0x112, without vertex colour) then read
    // opaque white, which is what their lighting saturates to anyway (facts §8).
    key.lighting = false;
    std::memset(&uniforms, 0, sizeof uniforms);
    for (DWORD stage = 0; stage < 2; ++stage) {
        key.tex_source[stage] = stage_used(key, stage) ? texture_source(stage, fvf) : rhi::TexSource::UV0;
        key.tex_matrix[stage] = false;
    }
    // The game keeps VIEW at identity and puts view x world into WORLD0 (survey §2.2); the product covers both.
    D3DMATRIX world_view, world_view_proj;
    multiply(s.transforms[kWorld0], s.transforms[kView], world_view);
    multiply(world_view, s.transforms[kProjection], world_view_proj);
    store(world_view_proj, uniforms.world_view_proj);
}

}  // namespace xd3d8::detail
```

Create `libs/xd3d8/src/draw_recorder.h`:

```cpp
#pragma once
// One D3D draw becomes one self-contained rhi::DrawCall in the current frame (ruling R1; spec M3b §4.3 "Vertex path",
// M3b-D5: the vertices and indices a draw reads are copied into the frame's arena).
#include <cstdint>

#include "device.h"

namespace xd3d8::detail {

// Where a draw's vertices come from: stream 0's vertex buffer, or the pointer a *UP draw passes.
struct VertexSource {
    const uint8_t* base = nullptr;   // vertex 0 of the stream
    uint32_t readable = 0;           // bytes that may be read from base; 0 = unknown, which skips the draw (range)
    uint32_t stride = 0;
};

struct DrawRequest {
    DWORD primitive = 0;             // D3DPRIMITIVETYPE, already checked to be 1-10
    VertexSource source;
    uint32_t first_vertex = 0;       // non-indexed: the first vertex; indexed: added to every index (base vertex)
    uint32_t vertex_count = 0;       // non-indexed draws
    const uint16_t* indices = nullptr;   // indexed draws: 16-bit indices (survey §2.2)
    uint32_t index_count = 0;
};

// Records `request` as one draw, or skips it with a reason (counted in d.stats; its cause warned once).
void record_draw(Device& d, const DrawRequest& request);

// Records the vertices collected between Begin and End (d.immediate).
void record_immediate(Device& d);

}  // namespace xd3d8::detail
```

Create `libs/xd3d8/src/draw_recorder.cpp`:

```cpp
// One D3D draw becomes one rhi::DrawCall (ruling R1; spec M3b §4.3 "Vertex path", §4.6; M3b-D5, M3b-D9).
#include "draw_recorder.h"

#include <xkrnl/log.h>

#include <algorithm>
#include <vector>

#include "draw_state.h"
#include "fixed_function.h"
#include "frame_builder.h"
#include "render_states.h"
#include "texture_cache.h"
#include "vertex_path.h"

namespace xd3d8::detail {
namespace {

// SetVertexShader takes an FVF code or a vertex-shader handle, and a handle has bit 0 set (shaders.cpp).
constexpr DWORD kVertexShaderHandleBit = 1;
// rhi indices are 16-bit, so a generated index list can address at most 65536 vertices.
constexpr uint64_t kMaxIndexableVertices = 65536;

// What a draw settles before it reads any vertex.
struct DrawSetup {
    FvfInfo fvf;
    rhi::Prim prim = rhi::Prim::TriangleList;
    PrimConversion conversion = PrimConversion::Direct;
    rhi::PipelineState pipeline;
};

void skip(Device& d, SkipReason reason) {
    ++d.stats.skipped[size_t(reason)];
}

void skip_range(Device& d) {
    xkrnl::warn_once("draw", 2, "vertices outside their buffer, or a buffer of unknown size; skipped (reason range)");
    skip(d, SkipReason::Range);
}

// The checks that need no vertex data. False when the draw is skipped: counted here, its cause warned once (here, by
// fvf_info or by pipeline_state).
bool prepare(Device& d, DWORD primitive, DrawSetup& s) {
    if (d.state.vertex_shader & kVertexShaderHandleBit) {
        xkrnl::warn_once("draw", 0, "a vertex-program draw; skipped until the vertex-program path (reason vsh)");
        skip(d, SkipReason::Vsh);
        return false;
    }
    if (!fvf_info(d.state.vertex_shader, s.fvf)) {
        skip(d, SkipReason::Fvf);
        return false;
    }
    s.conversion = convert_primitive(primitive, s.prim);
    if (s.conversion == PrimConversion::Unsupported) {
        xkrnl::warn_once("draw", primitive,
                         "a primitive type with no rhi conversion (line loop, quad strip, polygon); skipped (reason prim)");
        skip(d, SkipReason::Prim);
        return false;
    }
    if (d.render_target != d.back[0]) {
        // The game renders only to the back buffer (survey §7, facts §8); render-to-texture is out of scope (spec §1).
        xkrnl::warn_once("draw", 1, "a draw to a render target other than the back buffer; skipped (reason state)");
        skip(d, SkipReason::State);
        return false;
    }
    bool unmapped = false;
    s.pipeline = pipeline_state(d, &unmapped);
    if (unmapped) {
        skip(d, SkipReason::State);
        return false;
    }
    return true;
}

// The indices the draw records: its own (already rebased to the copied range) or, for quad lists and fans,
// triangle-list indices built over them (spec §4.3 Primitives). Empty for a direct non-indexed draw. `n` is the
// number of input indices, or of vertices for a non-indexed draw.
std::vector<uint16_t> primitive_indices(PrimConversion conversion, const std::vector<uint16_t>& local, uint32_t n) {
    std::vector<uint16_t> pattern;
    if (conversion == PrimConversion::QuadListToTriangles) quad_list_indices(n, pattern);
    else if (conversion == PrimConversion::FanToTriangles) fan_indices(n, pattern);
    else return local;
    if (local.empty()) return pattern;   // non-indexed: the pattern indexes the copied vertices directly
    for (uint16_t& i : pattern) i = local[i];
    return pattern;
}

// The coordinate set stages 0 and 1 read: TEXCOORDINDEX's low word (facts §7).
void stage_tex_sets(uint32_t sets[2]) {
    for (DWORD n = 0; n < 2; ++n) sets[n] = stage_state(n, kTssTexCoordIndex) & 0xFFFF;
}

// Pre-transformed vertices (rulings R5, R7): clip space computed on the CPU, a full-surface viewport, depth 0..1.
void use_clip_vertices(const Device& d, const std::vector<ClipVertex>& clip, rhi::DrawCall& call) {
    call.vertices = frame().append(clip.data(), clip.size() * sizeof(ClipVertex));
    call.layout = clip_vertex_layout();
    call.program.vertex = rhi::VertexMode::PreTransformed;
    call.program.lighting = false;                       // XYZRHW is never lit (facts §8: the pass-through program)
    call.program.tex_source[0] = rhi::TexSource::UV0;    // the CPU put each stage's set into uv0 / uv1
    call.program.tex_source[1] = rhi::TexSource::UV1;
    call.viewport = rhi::Viewport{0.0f, 0.0f, float(d.params.BackBufferWidth), float(d.params.BackBufferHeight),
                                  0.0f, 1.0f};
}

// The pipeline and the pixel half of the call, which every kind of draw shares. It comes before the vertex half:
// fixed_function_program reads which stages pixel_key left active (ruling R8).
rhi::DrawCall begin_call(const Device& d, const DrawSetup& s) {
    rhi::DrawCall call;
    call.pipeline = s.pipeline;
    pixel_key(d, call.program);
    call.pixel_uniforms = pixel_uniforms(d);
    return call;
}

// The rest of the call (indices, primitive, textures), then the record.
void submit(Device& d, const DrawSetup& s, const std::vector<uint16_t>& indices, uint32_t count, rhi::DrawCall& call) {
    rhi::FrameList& f = frame();
    if (!indices.empty()) call.indices = f.append(indices.data(), indices.size() * sizeof(uint16_t));
    call.prim = s.prim;
    call.first = 0;
    call.count = count;
    // Only the slots a keyed stage reads get a texture; rhi stage n is D3D stage n (draw_state.cpp).
    for (int n = 0; n < 2; ++n) {
        if (!stage_uses_texture(call.program.stages[n])) continue;
        call.textures[n].texture = textures().bind(d.state.textures[n], f);
        call.textures[n].sampler = sampler(d, n);
    }
    f.draw(call);
    ++d.stats.executed;
}

}  // namespace

void record_draw(Device& d, const DrawRequest& r) {
    DrawSetup s;
    if (!prepare(d, r.primitive, s)) return;
    const bool indexed = r.indices != nullptr;
    const uint32_t n = indexed ? r.index_count : r.vertex_count;
    if (n == 0) return;   // D3D draws nothing either; not counted

    // The vertex range the draw reads (spec §4.3 Inputs): min..max index plus the base vertex for indexed draws.
    uint64_t lo = r.first_vertex;
    uint64_t hi = uint64_t(r.first_vertex) + n - 1;
    std::vector<uint16_t> local;
    if (indexed) {
        const auto [min_it, max_it] = std::minmax_element(r.indices, r.indices + n);
        lo = uint64_t(r.first_vertex) + *min_it;
        hi = uint64_t(r.first_vertex) + *max_it;
        local.resize(n);
        for (uint32_t k = 0; k < n; ++k) local[k] = uint16_t(r.indices[k] - *min_it);
    }
    const uint32_t stride = r.source.stride;
    const uint64_t vertex_count = hi - lo + 1;
    // Bounded by the buffer (spec §4.6): indices into reused memory (survey §7) skip the draw instead of reading past
    // it. A generated index list must also fit 16 bits.
    if (stride < s.fvf.stride || (hi + 1) * stride > r.source.readable ||
        (!indexed && s.conversion != PrimConversion::Direct && vertex_count > kMaxIndexableVertices)) {
        skip_range(d);
        return;
    }
    const std::vector<uint16_t> indices = primitive_indices(s.conversion, local, n);
    const uint32_t count = drawable_count(s.prim, indices.empty() ? n : uint32_t(indices.size()));
    if (count == 0) return;

    rhi::DrawCall call = begin_call(d, s);
    const uint8_t* first = r.source.base + size_t(lo) * stride;
    if (s.fvf.xyzrhw) {
        uint32_t sets[2];
        stage_tex_sets(sets);
        const float width = float(d.params.BackBufferWidth), height = float(d.params.BackBufferHeight);
        const float zscale = depth_scale(d);
        std::vector<ClipVertex> clip(size_t(vertex_count));
        for (size_t i = 0; i < clip.size(); ++i)
            xyzrhw_vertex(first + i * stride, s.fvf, sets, width, height, zscale, clip[i]);
        use_clip_vertices(d, clip, call);
    } else {
        // Fixed function (spec §4.3, M3b-D5): the raw vertex bytes, transformed on the GPU.
        call.vertices = frame().append(first, size_t(vertex_count) * stride);
        call.layout = fvf_vertex_layout(s.fvf);
        call.layout.stride = uint16_t(stride);   // D3D steps by the stream's stride, even past the FVF's own size
        fixed_function_program(d, d.state.vertex_shader, call.program, call.vertex_uniforms);
        call.viewport = viewport(d);
    }
    submit(d, s, indices, count, call);
}

void record_immediate(Device& d) {
    DrawSetup s;
    if (!prepare(d, d.immediate.primitive, s)) return;
    if (!s.fvf.xyzrhw) {
        xkrnl::warn_once("D3DDevice_End", d.state.vertex_shader,
                         "Begin/End with a non-XYZRHW FVF is not drawn (the game uses 0x1C4 only); skipped (reason fvf)");
        skip(d, SkipReason::Fvf);
        return;
    }
    const std::vector<ImmediateVertex>& in = d.immediate.vertices;
    const uint32_t n = uint32_t(in.size());
    if (n == 0) return;
    if (s.conversion != PrimConversion::Direct && n > kMaxIndexableVertices) {
        skip_range(d);
        return;
    }
    const std::vector<uint16_t> indices = primitive_indices(s.conversion, {}, n);
    const uint32_t count = drawable_count(s.prim, indices.empty() ? n : uint32_t(indices.size()));
    if (count == 0) return;

    uint32_t sets[2];
    stage_tex_sets(sets);
    const float width = float(d.params.BackBufferWidth), height = float(d.params.BackBufferHeight);
    const float zscale = depth_scale(d);
    std::vector<ClipVertex> clip(n);
    for (uint32_t i = 0; i < n; ++i) {
        const ImmediateVertex& v = in[i];
        ClipVertex& out = clip[i];
        xyzrhw_to_clip(v.position, width, height, zscale, out.position);   // VERTEX is (x, y, z, rhw) for XYZRHW
        std::copy(v.diffuse, v.diffuse + 4, out.diffuse);
        std::copy(v.specular, v.specular + 4, out.specular);
        float* uv[2] = {out.uv0, out.uv1};
        for (int k = 0; k < 2; ++k) {
            const bool known = sets[k] < 4;   // TEXCOORD0-3
            uv[k][0] = known ? v.tex[sets[k]][0] : 0.0f;
            uv[k][1] = known ? v.tex[sets[k]][1] : 0.0f;
        }
    }
    rhi::DrawCall call = begin_call(d, s);
    use_clip_vertices(d, clip, call);
    submit(d, s, indices, count, call);
}

}  // namespace xd3d8::detail
```

Replace `libs/xd3d8/src/draws.cpp`:

```cpp
// Draws (spec M3a §4.3, §5.4; spec M3b §4.3 "Vertex path"). Each entry point is validated, counted and logged once per
// kind as in M3a, then recorded as an rhi draw (draw_recorder.cpp). The originals only fill the push buffer (notes §1:
// DrawVertices 0x00199300, DrawIndexedVertices 0x001993A0, DrawVerticesUP 0x00199060, DrawIndexedVerticesUP
// 0x001991C0, Begin 0x001996A0, End 0x001996E0, SetVertexData2f 0x00199600, SetVertexData4f 0x00199640); none writes
// a shadow or dirty bit (notes §2.2).
#include <xkrnl/functions.h>
#include <xkrnl/log.h>

#include <algorithm>
#include <cstring>

#include "device.h"
#include "draw_recorder.h"
#include "guest_ptr.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8 {
namespace {

constexpr DWORD kMaxPrimitive = 10;   // XDK D3DPRIMITIVETYPE: 1 point list ... 10 polygon (facts §9)

const char* const kKindNames[detail::kDrawKinds] = {"DrawVertices", "DrawIndexedVertices", "DrawVerticesUP",
                                                    "DrawIndexedVerticesUP", "Begin/End"};

bool valid_primitive(DWORD prim, const char* function) {
    if (prim >= 1 && prim <= kMaxPrimitive) return true;
    xkrnl::warn_once(function, prim, "unknown primitive type; nothing drawn");
    return false;
}

void count(detail::DrawKind kind, DWORD prim, DWORD vertices) {
    detail::DrawCounters& c = detail::device().draws;
    if (c.by_kind[kind]++ == 0)
        xkrnl::log(xkrnl::LogLevel::Info, "d3d: first %s (prim %u, %u)", kKindNames[kind], prim, vertices);
    c.vertices += vertices;
}

// Stream 0, the only stream the game uses (survey §2.2). Every vertex buffer is one MmAllocateContiguousMemoryEx
// block starting at Data (resources.cpp), so MmQueryAllocationSize(Data) is how much may be read (page-rounded). For a
// Data that is not an allocation start it is 0, and the draw is skipped (reason range) rather than read blind.
detail::VertexSource stream_zero(const detail::Device& d) {
    const detail::StreamSlot& s = d.state.streams[0];
    if (!s.buffer) return {};
    void* data = detail::guest_ptr<void>(s.buffer->Data);
    return detail::VertexSource{static_cast<const uint8_t*>(data), xkrnl::MmQueryAllocationSize(data), s.stride};
}

// The D3DVSDE registers (facts §8 item 9): -1 (VERTEX) writes the position and emits a vertex (NV097_SET_VERTEX4F);
// the others write one attribute (NV097_SET_VERTEX_DATA4F_M + 16 * reg): 0 POSITION, 3 DIFFUSE, 4 SPECULAR,
// 9-12 TEXCOORD0-3. Values are taken as given: DIFFUSE is (r, g, b, a), not BGRA.
void write_register(detail::ImmediateDraw& im, INT reg, const float v[4], const char* function) {
    detail::ImmediateVertex& c = im.current;
    switch (reg) {
        case -1:
            std::copy(v, v + 4, c.position);
            im.vertices.push_back(c);
            break;
        case 0: std::copy(v, v + 4, c.position); break;
        case 3: std::copy(v, v + 4, c.diffuse); break;
        case 4: std::copy(v, v + 4, c.specular); break;
        case 9:
        case 10:
        case 11:
        case 12:
            c.tex[reg - 9][0] = v[0];
            c.tex[reg - 9][1] = v[1];
            break;
        default:
            xkrnl::warn_once(function, DWORD(reg), "a vertex-data register the vertex path does not use; ignored");
    }
}

}  // namespace

void XBOXAPI D3DDevice_DrawVertices(DWORD PrimitiveType, UINT StartVertex, UINT VertexCount) {
    if (!valid_primitive(PrimitiveType, "D3DDevice_DrawVertices")) return;
    count(detail::kDrawVertices, PrimitiveType, VertexCount);
    detail::Device& d = detail::device();
    detail::DrawRequest r;
    r.primitive = PrimitiveType;
    r.source = stream_zero(d);
    r.first_vertex = StartVertex;
    r.vertex_count = VertexCount;
    detail::record_draw(d, r);
}

void XBOXAPI D3DDevice_DrawIndexedVertices(DWORD PrimitiveType, UINT VertexCount, const uint16_t* pIndexData) {
    if (!valid_primitive(PrimitiveType, "D3DDevice_DrawIndexedVertices")) return;
    count(detail::kDrawIndexedVertices, PrimitiveType, VertexCount);
    if (!pIndexData) {
        xkrnl::warn_once("D3DDevice_DrawIndexedVertices", 0, "no index data; nothing drawn");
        return;
    }
    detail::Device& d = detail::device();
    detail::DrawRequest r;
    r.primitive = PrimitiveType;
    r.source = stream_zero(d);
    // VertexCount counts indices; each is offset by SetIndices' BaseVertexIndex (the game passes the index buffer's
    // Data + start * 2, notes §A).
    r.first_vertex = d.state.base_vertex;
    r.indices = pIndexData;
    r.index_count = VertexCount;
    detail::record_draw(d, r);
}

void XBOXAPI D3DDevice_DrawVerticesUP(DWORD PrimitiveType, UINT VertexCount, const void* pVertexStreamZeroData,
                                      UINT VertexStreamZeroStride) {
    if (!valid_primitive(PrimitiveType, "D3DDevice_DrawVerticesUP")) return;
    count(detail::kDrawVerticesUP, PrimitiveType, VertexCount);
    // The *UP draws hand their vertices over: the call itself bounds what is read (the game never uses them, survey
    // §2.2).
    detail::DrawRequest r;
    r.primitive = PrimitiveType;
    r.source = detail::VertexSource{static_cast<const uint8_t*>(pVertexStreamZeroData),
                                    VertexCount * VertexStreamZeroStride, VertexStreamZeroStride};
    r.vertex_count = VertexCount;
    detail::record_draw(detail::device(), r);
}

void XBOXAPI D3DDevice_DrawIndexedVerticesUP(DWORD PrimitiveType, UINT VertexCount, const void* pIndexData,
                                             const void* pVertexStreamZeroData, UINT VertexStreamZeroStride) {
    if (!valid_primitive(PrimitiveType, "D3DDevice_DrawIndexedVerticesUP")) return;
    count(detail::kDrawIndexedVerticesUP, PrimitiveType, VertexCount);
    if (!pIndexData || VertexCount == 0) return;
    const auto* indices = static_cast<const uint16_t*>(pIndexData);
    // D3D reads up to the largest index, so that is the extent the call vouches for.
    const uint32_t largest = *std::max_element(indices, indices + VertexCount);
    detail::DrawRequest r;
    r.primitive = PrimitiveType;
    r.source = detail::VertexSource{static_cast<const uint8_t*>(pVertexStreamZeroData),
                                    (largest + 1) * VertexStreamZeroStride, VertexStreamZeroStride};
    r.indices = indices;
    r.index_count = VertexCount;
    detail::record_draw(detail::device(), r);
}

void XBOXAPI D3DDevice_Begin(DWORD PrimitiveType) {
    detail::Device& d = detail::device();
    if (d.immediate.active) xkrnl::warn_once("D3DDevice_Begin", PrimitiveType, "Begin inside Begin/End; restarted");
    d.immediate = detail::ImmediateDraw{};
    d.immediate.active = true;
    d.immediate.primitive = PrimitiveType;
}

void XBOXAPI D3DDevice_SetVertexData2f(INT Register, float a, float b) {
    detail::Device& d = detail::device();
    if (!d.immediate.active) {
        xkrnl::warn_once("D3DDevice_SetVertexData2f", 0, "vertex data outside Begin/End; ignored");
        return;
    }
    ++d.immediate.data_calls;
    const float v[4] = {a, b, 0.0f, 1.0f};   // the 2-component form leaves z = 0, w = 1
    write_register(d.immediate, Register, v, "D3DDevice_SetVertexData2f");
}

void XBOXAPI D3DDevice_SetVertexData4f(INT Register, float a, float b, float c, float dd) {
    detail::Device& d = detail::device();
    if (!d.immediate.active) {
        xkrnl::warn_once("D3DDevice_SetVertexData4f", DWORD(Register), "vertex data outside Begin/End; ignored");
        return;
    }
    ++d.immediate.data_calls;
    const float v[4] = {a, b, c, dd};
    write_register(d.immediate, Register, v, "D3DDevice_SetVertexData4f");
}

void XBOXAPI D3DDevice_End() {
    detail::Device& d = detail::device();
    if (!d.immediate.active) {
        xkrnl::warn_once("D3DDevice_End", 0, "End without Begin; ignored");
        return;
    }
    // The "d3d: first Begin/End" line keeps M3a's count of SetVertexData calls.
    if (valid_primitive(d.immediate.primitive, "D3DDevice_End")) {
        count(detail::kDrawBeginEnd, d.immediate.primitive, d.immediate.data_calls);
        detail::record_immediate(d);
    }
    d.immediate = detail::ImmediateDraw{};
}

}  // namespace xd3d8
```

In `libs/xd3d8/src/present.cpp`, `Swap` logs the counters after pushing the frame (`device.h` already brings
`draw_stats.h`):

```cpp
    if (g_services.frames) g_services.frames->push(std::move(frame));
    // M3b-D9: every 600th presented frame, the draws since the last line, then the counters restart.
    if (d.frames_presented % detail::kDrawStatsFrames == 0) {
        xkrnl::log(xkrnl::LogLevel::Info, "%s", detail::format_draw_stats(d.stats).c_str());
        d.stats = detail::DrawStats{};
    }
    d.vblank.note_swap();
```

In `libs/xd3d8/CMakeLists.txt`, add the four sources after `src/texture_cache.cpp`:

```cmake
  src/texture_cache.cpp
  src/vertex_path.cpp
  src/draw_stats.cpp
  src/fixed_function.cpp
  src/draw_recorder.cpp
  src/replacements.cpp)
```

- [ ] **Step 4: Run the tests and see them pass**

Each preset in its own PowerShell process:

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug
```
```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```

```powershell
& "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_tests.exe" --test-case="fvf_layout*,clip_vertex_layout*,xyzrhw_to_clip*,hw_to_clip*,depth_scale*,convert_primitive*,quad lists*,drawable_count*,format_draw_stats*,an XYZRHW*,a draw binds*,an indexed fixed*,a fixed-function*,fixed-function draws*,a quad list*,a triangle fan*,draws the design*,Begin/End with*,DrawVerticesUP*,Swap logs*,each draw kind*,a draw with an unknown*,End without*"
```

Expected: all pass, both builds warning-free, every ctest passes (the x86 `integration` test included: the game
still reaches the title with no `TRAP` and holds its pacing).

- [ ] **Step 5: The boot check — logos and warning visible (exit criterion 1)**

Five runs, each with a fresh `--userdata`, probing one frame inside each of the five phases of survey §1: logo 1
(frames 9–370) at 190, logo 2 (371–733) at 550, logo 3 (734–1096) at 915, logo 4 (1097–1459) at 1280, and the warning
(1460–2422) at 1940, each the middle of its phase, away from the fade ramps. Frame 1940 comes about 33 s into a run, so
`--run-for 40` covers it. In one PowerShell process:

```powershell
foreach ($i in 1..5) {
  $u = Join-Path $env:TEMP ("jsrf_ud_" + [guid]::NewGuid())
  $log = "$env:TEMP\jsrf_m3b_t7_$i.log"
  & "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\host\jsrf.exe" --xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe" --userdata $u --hidden-window --run-for 40 --probe-frames 190,550,915,1280,1940 --log $log
  "run $i exit=$LASTEXITCODE"
  Remove-Item -Recurse -Force $u
  Select-String -Path $log -Pattern "probe frame|d3d: draws|TRAP|CRASH" | ForEach-Object { $_.Line }
}
```

Expected, on every run: `exit=0`; no `TRAP` or `CRASH` line; five `probe frame <n>: <p>% differs from clear <rrggbb>,
<k> colours` lines (clear `000000` for 190, 915 and 1940, `ffffff` for 550, `231f20` for 1280) with every `p` at least
2.0; and `d3d: draws <e> executed, 0 skipped (none)` at frames 600, 1200 and 1800 (the logos and the warning draw
only XYZRHW FVF 0x1C4, all of which the path supports). If a probe reads below 2%, the task is not done: find the
cause (state, texture, mapping) with the unit tests and a `--probe-dir` image of that frame in a temporary folder
outside the repository; never commit such an image (AGENTS rule 3). Write the 25 probe lines (the `p` and `k` of each)
into the commit message body.

- [ ] **Step 6: Update `README.md`**

In the paragraph that begins "`jsrf.exe` opens a 640×480 window", replace the text from "Each of the game's `Swap`
calls presents the colour the game last cleared the back buffer to; nothing else is drawn yet (milestone M3b)."
through "A frame in which the game does not clear the colour buffer presents black." with:

> Each of the game's `Swap` calls presents what the game cleared and drew in that frame. The four boot logos (from
> about frame 9) and the anti-graffiti warning (about frames 1460 to 2422) are drawn as on the Xbox. At the title
> screen (about frame 2462 on) only the fixed-function draws appear so far, mainly the city: the characters, the 3D
> title logo and the sparkles are vertex-program draws, which are skipped and counted (reason `vsh`, see
> `d3d: draws` below) until the vertex-program path arrives later in milestone M3b.

and change the sentence that points at the capture to "`docs/superpowers/notes/2026-10-02-m3a-window.png` is a capture
of M3a's white clear, before anything was drawn."

In the bullet that begins "once the game draws, one line per kind of draw", delete "`xd3d8` counts draws but draws
nothing yet (milestone M3b); " so the sentence reads "...the first time it uses it. The numbers are the primitive
type and ...". After that bullet's example lines and its paragraph, add a new bullet:

```markdown
- every 600 presented frames (about 10 s), the draws of those 600 frames, logged by `xd3d8`'s `Swap`:

      d3d: draws <executed> executed, <skipped> skipped (<reason>: <n>, ...)

  For example `<the line at frame 600 of run 1 of the boot check>`. A skipped draw is one `xd3d8` cannot render yet.
  Each reason is listed with its count, only when it is nonzero, and `(none)` stands for no skips. The reasons are
  `state` (a render-state value with no equivalent), `fvf` (a vertex format it cannot read), `prim` (line loops, quad
  strips and polygons), `vsh` (vertex-program draws, until the vertex-program path), `decl` (a vertex-shader
  declaration type it cannot read) and `range` (vertices outside their buffer, which happens when the game reuses
  memory in a transition frame). Each cause also gets one warning line the first time it happens. During the logos
  and the warning the line reads `0 skipped (none)`;
```

Replace the `<...>` placeholder with the real line from the boot check before committing.

- [ ] **Step 7: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xd3d8 tests/xd3d8 tests/CMakeLists.txt README.md
git -c user.email="jaylon@kobo.io" commit -m "xd3d8: vertex path for FVF and XYZRHW draws; the logos and the warning are drawn" -m "Every draw entry point now records one self-contained rhi::DrawCall (ruling R1): FVF layouts per the XDK parser (facts §6; 0x1000/0x020/0x001 ignored, XYZB1-B4 decoded), XYZRHW converted on the CPU to clip space with the 0.53125 pixel-centre bias, the 1/16-pixel snap and z in [0, 1] (ruling R7), the used vertex range and rebased indices copied into the arena, quad lists and fans turned into triangle lists, Begin/End collected per D3DVSDE register. Fixed-function draws carry WORLD x VIEW x PROJECTION (Task 10 adds lighting, texgen and texture matrices). Unrenderable draws are skipped by reason (state, fvf, prim, vsh, range) and Swap logs 'd3d: draws ...' every 600 frames. Boot check, 5 runs with --probe-frames 190,550,915,1280,1940: <the 25 probe lines' p and k>." -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

---


### Task 8: `xshader` decoder — NV2A vertex-program microcode to `Instruction`s

Spec §4.1 (`libs/xshader`, new, C++17, no dependencies), §4.5 "Decoder", §5.1 (`xshader`: decoder field tests on
hand-encoded words). Facts note §3 (the program header, the field table from xemu `vsh-prog.c` `field_mapping[]`,
opcode tables, swizzle/mux/output encodings, the constant bias +96, the destination rules) and §2 (the XDK fix-up
words, quoted verbatim there; they are XDK code that D3D appends to every program, not game data). Facts amendment 7
(decoder confirmed; 0x7378 is a vertex *state* shader). The library builds in every preset: `libs/` is added
unconditionally by the root `CMakeLists.txt`, so `xshader` and its tests build on `win-x86-*` and `win-x64-debug`
alike; only `host/` and the `tests/host/*` sources are x86-only (`JSRF_BUILD_HOST`).

No game microcode goes into the repository (AGENTS rule 3): the tests build instructions from field values with a
small test-side encoder, and the encoder itself is checked against the two XDK fix-up instructions of facts §2.

**Files:**
- Create: `libs/xshader/CMakeLists.txt`, `libs/xshader/include/xshader/xshader.h`, `libs/xshader/src/decode.cpp`,
  `tests/xshader/microcode_builder.h`, `tests/xshader/test_decode.cpp`
- Modify: `CMakeLists.txt` (root), `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: nothing (a new library with no dependencies).
- Produces (`libs/xshader/include/xshader/xshader.h`):
  ```cpp
  namespace xshader {
  enum class MacOp : uint8_t { Nop, Mov, Mul, Add, Mad, Dp3, Dph, Dp4, Dst, Min, Max, Slt, Sge, Arl };
  enum class IluOp : uint8_t { Nop, Mov, Rcp, Rcc, Rsq, Exp, Log, Lit };
  enum class RegType : uint8_t { Temp, Input, Constant };
  struct Source { RegType type = RegType::Temp; uint8_t index = 0; uint8_t swizzle[4] = {0, 1, 2, 3}; bool negate = false; };
  enum class Output : uint8_t { Pos, D0, D1, Fog, Pts, B0, B1, T0, T1, T2, T3, None };
  struct Instruction { MacOp mac; IluOp ilu; Source a, b, c; int constant_index; bool relative; uint8_t input_index;
                       uint8_t mac_temp, mac_temp_mask; uint8_t ilu_temp_mask; Output output; bool output_from_ilu;
                       uint8_t output_mask; bool final; };
  struct Program { std::vector<Instruction> code; };
  bool decode(const uint32_t* words, size_t word_count, Program& out, std::string& err);
  }
  ```
  Test helper (used again by Tasks 9 and 10): `tests/xshader/microcode_builder.h`, namespace `xshader_test`:
  `struct Fields`, `std::array<uint32_t, 4> encode(const Fields&)`, `std::vector<uint32_t> program(...)`,
  `kFixupMul`, `kFixupMad`, the swizzle/mux/opcode constants and `output_address(index)`.

- [ ] **Step 1: Write the failing test**

Create `tests/xshader/microcode_builder.h`:

```cpp
#pragma once
// Builds NV2A vertex-program microcode from field values, for tests (spec M3b §5.1: "decoder field tests on
// hand-encoded words"). Bit positions: docs/superpowers/notes/2026-10-04-m3b-facts.md §3, the table taken from xemu
// hw/xbox/nv2a/pgraph/glsl/vsh-prog.c field_mapping[] ("DWORD BitPos BitSize"). The test "the test microcode builder
// reproduces the XDK fix-up words" checks this encoder against two real XDK instructions, so a decoder test that uses
// it is not just checking the encoder against itself.
#include <array>
#include <cstdint>
#include <initializer_list>
#include <vector>

namespace xshader_test {

// Source swizzle bytes: x in bits 6-7, y 4-5, z 2-3, w 0-1, each 0 = x, 1 = y, 2 = z, 3 = w (facts §3).
constexpr uint32_t kXYZW = 0x1B, kXXXX = 0x00, kYYYY = 0x55, kZZZZ = 0xAA, kWWWW = 0xFF;
// Source register files (a source's 2-bit mux field; 0 selects nothing).
constexpr uint32_t kMuxTemp = 1, kMuxInput = 2, kMuxConstant = 3;
// Opcode numbers (facts §3 table).
constexpr uint32_t kMacMov = 1, kMacMul = 2, kMacAdd = 3, kMacMad = 4, kMacDph = 6, kMacDp4 = 7, kMacArl = 13;
constexpr uint32_t kIluMov = 1, kIluRcc = 3, kIluRsq = 4;
// The 8-bit output address the XDK assembler writes for output register `index` (index + 0xF0; facts §3). The decoder
// reads only the low four bits, so the XDK fix-up's plain 0 means oPos too.
constexpr uint32_t output_address(uint32_t index) { return 0xF0 | index; }
constexpr uint32_t kNoOutput = 0xFF;

// Every field of one instruction. The defaults are an instruction that does nothing: no ops, every source a temp
// (r0.xyzw, mux 1), no writes, no END.
struct Fields {
    uint32_t ilu = 0, mac = 0;
    uint32_t constant = 0;          // the constant field: register + 96 (c[-96..95] -> 0..191)
    uint32_t input = 0;             // v0-v15
    uint32_t a_neg = 0, a_swizzle = kXYZW, a_temp = 0, a_mux = kMuxTemp;
    uint32_t b_neg = 0, b_swizzle = kXYZW, b_temp = 0, b_mux = kMuxTemp;
    uint32_t c_neg = 0, c_swizzle = kXYZW, c_temp = 0, c_mux = kMuxTemp;
    uint32_t mac_mask = 0;          // write masks: x = 8, y = 4, z = 2, w = 1
    uint32_t out_temp = 0;          // OUT_R
    uint32_t ilu_mask = 0, out_mask = 0;
    uint32_t out_is_register = 1;   // ORB: 1 = output register, 0 = constant (vertex state shaders only)
    uint32_t out_address = kNoOutput;
    uint32_t out_from_ilu = 0;      // output mux: 0 = MAC result, 1 = ILU result
    uint32_t relative = 0;          // a0-relative constant read
    uint32_t final = 0;             // END
};

// D0 is unused (always 0). "D1:25-27" in the facts table means dword 1, bits 25-27.
inline std::array<uint32_t, 4> encode(const Fields& f) {
    const uint32_t d1 = f.ilu << 25 | f.mac << 21 | f.constant << 13 | f.input << 9 | f.a_neg << 8 | f.a_swizzle;
    const uint32_t d2 = f.a_temp << 28 | f.a_mux << 26 | f.b_neg << 25 | f.b_swizzle << 17 | f.b_temp << 13 |
                        f.b_mux << 11 | f.c_neg << 10 | f.c_swizzle << 2 | f.c_temp >> 2;   // C temp: high 2 bits here
    const uint32_t d3 = (f.c_temp & 3) << 30 | f.c_mux << 28 | f.mac_mask << 24 | f.out_temp << 20 | f.ilu_mask << 16 |
                        f.out_mask << 12 | f.out_is_register << 11 | f.out_address << 3 | f.out_from_ilu << 2 |
                        f.relative << 1 | f.final;                                          // ... low 2 bits here
    return {0, d1, d2, d3};
}

// A whole program: the header (type 0x2078 "xvs" in the low 16 bits, the instruction count in the high 16; facts §3),
// then the instructions.
inline std::vector<uint32_t> program(std::initializer_list<std::array<uint32_t, 4>> instructions) {
    std::vector<uint32_t> words = {uint32_t(instructions.size()) << 16 | 0x2078};
    for (const std::array<uint32_t, 4>& ins : instructions) words.insert(words.end(), ins.begin(), ins.end());
    return words;
}

// The XDK's viewport fix-up, byte-identical in all 154 of the game's programs (facts §2). XDK code, which D3D's
// shader assembler appends to every program, quoted verbatim in the facts note:
//   mul oPos.xyz, r12, c[-38]  +  rcc r1.x, r12.w
//   mad oPos.xyz, r12, r1.x, c[-37]                    (END)
constexpr std::array<uint32_t, 4> kFixupMul = {0x00000000, 0x0647401B, 0xC4361BFF, 0x1078E800};
constexpr std::array<uint32_t, 4> kFixupMad = {0x00000000, 0x0087601B, 0xC400286C, 0x3070E801};

}  // namespace xshader_test
```

Create `tests/xshader/test_decode.cpp`:

```cpp
// The NV2A vertex-program decoder (spec M3b §4.5, §5.1; facts note §3: the field table from xemu vsh-prog.c, checked
// on all 154 of the game's programs).
#include <doctest/doctest.h>
#include <xshader/xshader.h>

#include <array>
#include <string>
#include <utility>
#include <vector>

#include "microcode_builder.h"

using namespace xshader;
using namespace xshader_test;

namespace {

void check_source(const Source& s, RegType type, int index, std::array<int, 4> swizzle, bool negate) {
    CHECK(s.type == type);
    CHECK(int(s.index) == index);
    for (int k = 0; k < 4; ++k) CHECK(int(s.swizzle[k]) == swizzle[k]);
    CHECK(s.negate == negate);
}

// Decodes a one-instruction program; END is set here so each test sets only the fields it checks.
Instruction decode_one(Fields f) {
    f.final = 1;
    const std::vector<uint32_t> words = program({encode(f)});
    Program p;
    std::string err;
    REQUIRE_MESSAGE(decode(words.data(), words.size(), p, err), err);
    REQUIRE(p.code.size() == 1);
    return p.code[0];
}

// The error for a program decode() must refuse; the output program is left empty.
std::string decode_error(const std::vector<uint32_t>& words) {
    Program p;
    p.code.resize(3);   // stale contents a failed decode must clear
    std::string err;
    CHECK_FALSE(decode(words.data(), words.size(), p, err));
    CHECK(p.code.empty());
    return err;
}

}  // namespace

TEST_CASE("the test microcode builder reproduces the XDK fix-up words") {
    // mul oPos.xyz, r12, c[-38] + rcc r1.x, r12.w: ILU 3 (RCC), MAC 2 (MUL), constant field 58 (-38 + 96), A = r12,
    // B = constant, C = r12.wwww, OUT_R 7 (unused), ILU mask x, output mask xyz to address 0 (oPos).
    Fields mul;
    mul.ilu = kIluRcc;
    mul.mac = kMacMul;
    mul.constant = 58;
    mul.a_temp = 12;
    mul.b_mux = kMuxConstant;
    mul.c_swizzle = kWWWW;
    mul.c_temp = 12;
    mul.out_temp = 7;
    mul.ilu_mask = 8;
    mul.out_mask = 0xE;
    mul.out_address = 0;
    CHECK(encode(mul) == kFixupMul);
    // mad oPos.xyz, r12, r1.x, c[-37] (END): MAC 4 (MAD), constant field 59, A = r12, B = r1.xxxx, C = constant.
    Fields mad;
    mad.mac = kMacMad;
    mad.constant = 59;
    mad.a_temp = 12;
    mad.b_swizzle = kXXXX;
    mad.b_temp = 1;
    mad.c_mux = kMuxConstant;
    mad.out_temp = 7;
    mad.out_mask = 0xE;
    mad.out_address = 0;
    mad.final = 1;
    CHECK(encode(mad) == kFixupMad);
}

TEST_CASE("decode reads every field of the XDK fix-up") {
    const std::vector<uint32_t> words = program({kFixupMul, kFixupMad});
    CHECK(words[0] == 0x00022078);
    Program p;
    std::string err;
    REQUIRE_MESSAGE(decode(words.data(), words.size(), p, err), err);
    REQUIRE(p.code.size() == 2);

    // Facts §3 "Swizzle check against real words", second example.
    const Instruction& mul = p.code[0];
    CHECK(mul.mac == MacOp::Mul);                                   // (0x0647401B >> 21) & 0xF = 2
    CHECK(mul.ilu == IluOp::Rcc);                                   // (0x0647401B >> 25) & 7 = 3
    check_source(mul.a, RegType::Temp, 12, {0, 1, 2, 3}, false);    // r12 (0xC4361BFF >> 28), mux 1, swizzle 0x1B
    check_source(mul.b, RegType::Constant, 58, {0, 1, 2, 3}, false);   // c[-38]: index = the raw field 58
    check_source(mul.c, RegType::Temp, 12, {3, 3, 3, 3}, false);    // rC = (0xFF & 3) << 2 | 0x1078E800 >> 30 = 12; .wwww
    CHECK(mul.constant_index == -38);
    CHECK_FALSE(mul.relative);
    CHECK(mul.input_index == 0);
    CHECK(mul.mac_temp == 7);
    CHECK(mul.mac_temp_mask == 0);
    CHECK(mul.ilu_temp_mask == 8);                                  // x: r1.x, because the ILU is paired
    CHECK(mul.output == Output::Pos);
    CHECK_FALSE(mul.output_from_ilu);                               // the MAC's product goes to oPos
    CHECK(mul.output_mask == 0xE);                                  // xyz
    CHECK_FALSE(mul.final);

    const Instruction& mad = p.code[1];
    CHECK(mad.mac == MacOp::Mad);                                   // (0x0087601B >> 21) & 0xF = 4
    CHECK(mad.ilu == IluOp::Nop);
    check_source(mad.a, RegType::Temp, 12, {0, 1, 2, 3}, false);
    check_source(mad.b, RegType::Temp, 1, {0, 0, 0, 0}, false);     // r1.xxxx: B temp (0xC400286C >> 13) & 0xF = 1
    check_source(mad.c, RegType::Constant, 59, {0, 1, 2, 3}, false);   // c[-37], C mux (0x3070E801 >> 28) & 3 = 3
    CHECK(mad.constant_index == -37);
    CHECK_FALSE(mad.relative);
    CHECK(mad.mac_temp == 7);
    CHECK(mad.mac_temp_mask == 0);
    CHECK(mad.ilu_temp_mask == 0);
    CHECK(mad.output == Output::Pos);
    CHECK_FALSE(mad.output_from_ilu);
    CHECK(mad.output_mask == 0xE);
    CHECK(mad.final);
}

TEST_CASE("MAC and ILU opcode fields decode to their opcodes") {
    for (uint32_t op = 0; op <= 13; ++op) {
        CAPTURE(op);
        Fields f;
        f.mac = op;
        CHECK(decode_one(f).mac == MacOp(op));
    }
    for (uint32_t op = 0; op <= 7; ++op) {
        CAPTURE(op);
        Fields f;
        f.ilu = op;
        CHECK(decode_one(f).ilu == IluOp(op));
    }
}

TEST_CASE("each source's swizzle, negation, register file and index") {
    Fields f;
    f.mac = kMacMad;   // reads A, B and C
    f.a_swizzle = 0xE4;  // 11 10 01 00: x <- w, y <- z, z <- y, w <- x
    f.a_neg = 1;
    f.a_temp = 11;
    f.b_mux = kMuxInput;
    f.input = 7;
    f.b_swizzle = 0x4E;  // 01 00 11 10: y x w z
    f.c_mux = kMuxConstant;
    f.constant = 0;      // c[-96]
    f.c_swizzle = 0x93;  // 10 01 00 11: z y x w
    f.c_neg = 1;
    const Instruction ins = decode_one(f);
    check_source(ins.a, RegType::Temp, 11, {3, 2, 1, 0}, true);
    check_source(ins.b, RegType::Input, 7, {1, 0, 3, 2}, false);
    check_source(ins.c, RegType::Constant, 0, {2, 1, 0, 3}, true);
    CHECK(ins.input_index == 7);
    CHECK(ins.constant_index == -96);

    f.constant = 191;    // the last field value is c[95]
    CHECK(decode_one(f).constant_index == 95);
}

TEST_CASE("C's temp register is split between D2 bits 0-1 and D3 bits 30-31") {
    Fields f;
    f.ilu = kIluMov;   // the ILU reads C
    f.c_temp = 9;      // 0b10'01
    const std::array<uint32_t, 4> words = encode(f);
    CHECK((words[2] & 3) == 2);    // the high two bits
    CHECK((words[3] >> 30) == 1);  // the low two bits
    CHECK(decode_one(f).c.index == 9);
}

TEST_CASE("a hand-encoded mov oD0, c[a0.x + 11] decodes the relative bit and the output") {
    // D1 0x002D601B = MAC 1 (MOV) << 21 | constant field 107 (11 + 96) << 13 | A swizzle 0x1B.
    // D2 0x0C000000 = A mux 3 (constant) << 26; B and C are unused by MOV (mux 0 is allowed there).
    // D3 0x0000FF9B = output mask 0xF << 12 | ORB 1 << 11 | address 0xF3 (oD0) << 3 | a0-relative 1 << 1 | END 1.
    const std::vector<uint32_t> words = {0x00012078, 0x00000000, 0x002D601B, 0x0C000000, 0x0000FF9B};
    Program p;
    std::string err;
    REQUIRE_MESSAGE(decode(words.data(), words.size(), p, err), err);
    REQUIRE(p.code.size() == 1);
    const Instruction& ins = p.code[0];
    CHECK(ins.mac == MacOp::Mov);
    CHECK(ins.ilu == IluOp::Nop);
    check_source(ins.a, RegType::Constant, 107, {0, 1, 2, 3}, false);
    CHECK(ins.constant_index == 11);
    CHECK(ins.relative);
    CHECK(ins.output == Output::D0);
    CHECK(ins.output_mask == 0xF);
    CHECK_FALSE(ins.output_from_ilu);
    CHECK(ins.mac_temp_mask == 0);
    CHECK(ins.final);
}

TEST_CASE("output addresses map to the NV2A output registers") {
    // Facts §3 "Output register index" (xemu out_reg_name).
    const std::pair<uint32_t, Output> table[] = {
        {0, Output::Pos}, {3, Output::D0},  {4, Output::D1},  {5, Output::Fog},  {6, Output::Pts}, {7, Output::B0},
        {8, Output::B1},  {9, Output::T0},  {10, Output::T1}, {11, Output::T2}, {12, Output::T3}};
    for (const auto& entry : table) {
        CAPTURE(entry.first);
        Fields f;
        f.mac = kMacMov;
        f.out_mask = 0xF;
        f.out_address = output_address(entry.first);
        CHECK(decode_one(f).output == entry.second);
        f.out_address = entry.first;   // only the low four bits name the register (xemu: address & 0xF)
        CHECK(decode_one(f).output == entry.second);
    }
}

TEST_CASE("write masks, OUT_R and the output mux are kept as encoded") {
    Fields f;
    f.mac = kMacMov;
    f.ilu = kIluRsq;
    f.mac_mask = 0x9;      // x, w
    f.out_temp = 5;
    f.ilu_mask = 0x6;      // y, z
    f.out_mask = 0x3;      // z, w
    f.out_address = output_address(9);
    f.out_from_ilu = 1;
    const Instruction ins = decode_one(f);
    CHECK(ins.mac_temp == 5);
    CHECK(ins.mac_temp_mask == 0x9);
    CHECK(ins.ilu_temp_mask == 0x6);
    CHECK(ins.output == Output::T0);
    CHECK(ins.output_mask == 0x3);
    CHECK(ins.output_from_ilu);
}

TEST_CASE("an output whose selected unit is idle writes nothing") {
    // xemu decode_token emits the muxed output write only for a non-NOP op.
    Fields f;
    f.mac = kMacMov;
    f.out_mask = 0xF;
    f.out_address = output_address(3);
    f.out_from_ilu = 1;   // the mux picks the ILU, which is NOP
    const Instruction ins = decode_one(f);
    CHECK(ins.output == Output::None);
    CHECK(ins.output_mask == 0);
}

TEST_CASE("decoding stops at the first END instruction") {
    Fields first;
    first.mac = kMacMov;
    first.final = 1;
    Fields second;
    second.mac = kMacMul;
    const std::vector<uint32_t> words = program({encode(first), encode(second)});
    Program p;
    std::string err;
    REQUIRE(decode(words.data(), words.size(), p, err));
    CHECK(p.code.size() == 1);   // the NV2A stops at END; so does xemu's decoder
}

TEST_CASE("a malformed program header or length is refused") {
    CHECK(decode_error({}) == "no program header");
    CHECK(decode_error({0x00017378, 0, 0, 0, 1}) == "program type 0x7378 is not supported (only 0x2078, xvs)");
    CHECK(decode_error({0x00002078}) == "the header promises no instructions");
    CHECK(decode_error({0x00022078, 0, 0, 0, 1}) ==
          "the header promises 2 instructions (9 dwords) but the program has 5");
}

TEST_CASE("instructions the NV2A cannot execute are refused, naming the instruction") {
    Fields bad_op;
    bad_op.mac = 14;   // 14 and 15 are not NV2A MAC opcodes
    bad_op.final = 1;
    CHECK(decode_error(program({encode(bad_op)})) == "instruction 0: MAC opcode 14 is not an NV2A opcode");

    Fields good;
    good.mac = kMacMov;
    CHECK(decode_error(program({encode(good), encode(bad_op)})) == "instruction 1: MAC opcode 14 is not an NV2A opcode");

    Fields mux0;
    mux0.mac = kMacMul;   // reads A and B
    mux0.b_mux = 0;
    mux0.final = 1;
    CHECK(decode_error(program({encode(mux0)})) ==
          "instruction 0: source B uses register mux 0, which selects no register file");

    Fields read13;
    read13.mac = kMacMov;
    read13.a_temp = 13;
    read13.final = 1;
    CHECK(decode_error(program({encode(read13)})) == "instruction 0: source A reads r13; the NV2A has r0-r12");

    Fields write13;
    write13.mac = kMacMov;
    write13.mac_mask = 0xF;
    write13.out_temp = 13;
    write13.final = 1;
    CHECK(decode_error(program({encode(write13)})) == "instruction 0: writes r13; the NV2A has r0-r12");

    Fields constant_write;
    constant_write.mac = kMacMov;
    constant_write.out_mask = 0xF;
    constant_write.out_is_register = 0;
    constant_write.out_address = 0x10;
    constant_write.final = 1;
    CHECK(decode_error(program({encode(constant_write)})) ==
          "instruction 0: writes a constant register, which only vertex state shaders do");

    Fields no_register;
    no_register.mac = kMacMov;
    no_register.out_mask = 0xF;
    no_register.out_address = output_address(1);
    no_register.final = 1;
    CHECK(decode_error(program({encode(no_register)})) ==
          "instruction 0: writes output address 0xF1, which is no output register");

    Fields arl_output;
    arl_output.mac = kMacArl;
    arl_output.out_mask = 0xF;
    arl_output.out_address = output_address(9);
    arl_output.final = 1;
    CHECK(decode_error(program({encode(arl_output)})) == "instruction 0: ARL cannot write an output register");

    Fields no_end;
    no_end.mac = kMacMov;
    CHECK(decode_error(program({encode(no_end)})) == "no instruction has the END bit");
}
```

Register the test in `tests/CMakeLists.txt`, after the `rhi` block:

```cmake
# xshader: the NV2A vertex-program decoder and interpreter (spec M3b §4.5); built by every preset.
target_sources(jsrf_tests PRIVATE xshader/test_decode.cpp)
target_link_libraries(jsrf_tests PRIVATE xshader)
```

- [ ] **Step 2: Run it and see it fail**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```

Expected: `test_decode.cpp` fails to compile with `Cannot open include file: 'xshader/xshader.h'` (the library does
not exist yet).

- [ ] **Step 3: Implement**

Create `libs/xshader/CMakeLists.txt`:

```cmake
# NV2A vertex programs (spec M3b §4.5; umbrella spec §9.3): the microcode decoder and the CPU interpreter. Portable
# C++17 with no dependencies; built by every preset (x86 and x64).
add_library(xshader STATIC
  src/decode.cpp)
target_include_directories(xshader PUBLIC include PRIVATE src)
target_compile_features(xshader PUBLIC cxx_std_17)
```

In the root `CMakeLists.txt`, add the library after `add_subdirectory(libs/rhi)` and before `add_subdirectory(libs/xd3d8)`
(Task 4's `libs/xgraphics` sits in the same group; the order between the two does not matter):

```cmake
add_subdirectory(libs/xshader)
```

Create `libs/xshader/include/xshader/xshader.h`:

```cpp
#pragma once
// xshader: NV2A vertex programs (spec M3b §4.5; umbrella spec §9.3). decode() turns the XDK's microcode into
// Instructions once, at CreateVertexShader; the interpreter (Task 9) runs one vertex at a time on the CPU. Portable
// C++17, no dependencies.
//
// Bit layout and semantics: docs/superpowers/notes/2026-10-04-m3b-facts.md §3 (xemu vsh-prog.c field_mapping[],
// checked on all 154 of the game's programs) and §4.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace xshader {

// MAC (vector unit) opcodes, numbered as their 4-bit field D1:21-24 (facts §3).
enum class MacOp : uint8_t { Nop, Mov, Mul, Add, Mad, Dp3, Dph, Dp4, Dst, Min, Max, Slt, Sge, Arl };
// ILU (scalar/special-function unit) opcodes, numbered as their 3-bit field D1:25-27 (facts §3).
enum class IluOp : uint8_t { Nop, Mov, Rcp, Rcc, Rsq, Exp, Log, Lit };
// A source's register file, from its 2-bit mux field: 1 temp (r), 2 input (v), 3 constant (c). 0 is invalid.
enum class RegType : uint8_t { Temp, Input, Constant };

// One source operand.
//   index: r0-r12 for Temp (r12 is oPos); the instruction's input_index for Input; the instruction's raw constant
//          field (constant_index + 96, 0-191) for Constant. The interpreter reads Input and Constant through the
//          instruction's shared slots, as the NV2A does.
//   swizzle[k]: the component (0 x, 1 y, 2 z, 3 w) that feeds component k.
struct Source {
    RegType type = RegType::Temp;
    uint8_t index = 0;
    uint8_t swizzle[4] = {0, 1, 2, 3};
    bool negate = false;
};

// Output registers. The NV2A output address (its low 4 bits) is 0 oPos, 3 oD0, 4 oD1, 5 oFog, 6 oPts, 7 oB0, 8 oB1,
// 9-12 oT0-oT3 (facts §3, xemu out_reg_name).
enum class Output : uint8_t { Pos, D0, D1, Fog, Pts, B0, B1, T0, T1, T2, T3, None };

// One decoded 128-bit instruction. Write masks use the NV2A bit order: x = 8, y = 4, z = 2, w = 1.
struct Instruction {
    MacOp mac = MacOp::Nop;
    IluOp ilu = IluOp::Nop;
    Source a, b, c;                  // MAC uses a, b, c as its op needs; ILU uses c
    int constant_index = 0;          // -96..95 (the instruction's one constant slot)
    bool relative = false;           // constant read is c[a0.x + constant_index]
    uint8_t input_index = 0;         // the instruction's one input slot
    // mac_temp is the OUT_R field (D3:20-23). The decoder keeps the raw fields; the interpreter applies the NV2A
    // destination rules (facts §3 "Destinations per instruction"): the MAC writes r[mac_temp] with mac_temp_mask; an
    // ILU without a MAC also writes r[mac_temp]; an ILU paired with a MAC writes r1 instead; a paired MAC write to r1
    // is dropped; ARL writes a0.x.
    uint8_t mac_temp = 0, mac_temp_mask = 0;
    uint8_t ilu_temp_mask = 0;
    // output is None (and output_mask 0) when the output mask is 0 or the unit the output mux selects is NOP.
    Output output = Output::None;
    bool output_from_ilu = false;
    uint8_t output_mask = 0;
    bool final = false;
};

struct Program {
    std::vector<Instruction> code;   // up to and including the first END instruction
};

// microcode: the record's words including the header dword (type 0x2078 in the low 16 bits, the instruction count in
// the high 16), then 4 dwords per instruction. False, with err set and `out` empty, on a malformed program: another
// header type, a length short of what the header promises, no END, or an instruction the NV2A cannot execute (MAC
// opcode 14 or 15, a used source with mux 0, r13-r15, a constant or invalid output register, ARL writing an output).
bool decode(const uint32_t* words, size_t word_count, Program& out, std::string& err);

}  // namespace xshader
```

Create `libs/xshader/src/decode.cpp`:

```cpp
// NV2A vertex-program decoder (spec M3b §4.5 "Decoder"). Every field position below is from the facts note §3 table,
// which is xemu's field_mapping[] (hw/xbox/nv2a/pgraph/glsl/vsh-prog.c, "DWORD BitPos BitSize") cross-checked on all
// 154 of the game's programs: dword 0 is always 0, END is set exactly on the last instruction, no used source has
// mux 0, and no output targets a constant.
#include <cstdio>
#include <string>

#include "xshader/xshader.h"

namespace xshader {
namespace {

constexpr uint32_t kProgramTypeXvs = 0x2078;   // header low 16 bits: "xvs" (xemu VSH_VERSION_XVS; facts §3)
constexpr size_t kWordsPerInstruction = 4;     // 128-bit instructions, D0..D3
constexpr int kConstantBias = 96;              // the constant field is register + 96: c[-96..95] -> 0..191
constexpr uint32_t kLastTemp = 12;             // r0-r11, plus r12, which is oPos (facts §4)
constexpr uint32_t kLastMacOp = 13;            // ARL; 14 and 15 are not opcodes (xemu mac_opcode[])

// Where a field lives: dword `word` (0-3), lowest bit `shift`, `bits` wide.
struct Field {
    uint8_t word, shift, bits;
};
constexpr Field kIluOp{1, 25, 3};
constexpr Field kMacOp{1, 21, 4};
constexpr Field kConstant{1, 13, 8};
constexpr Field kInput{1, 9, 4};
constexpr Field kATemp{2, 28, 4};
constexpr Field kBTemp{2, 13, 4};
constexpr Field kCTempHigh{2, 0, 2};   // C's temp register is split: high two bits in D2 ...
constexpr Field kCTempLow{3, 30, 2};   // ... low two bits in D3
constexpr Field kMacMask{3, 24, 4};
constexpr Field kOutTemp{3, 20, 4};    // OUT_R
constexpr Field kIluMask{3, 16, 4};
constexpr Field kOutMask{3, 12, 4};
constexpr Field kOutIsRegister{3, 11, 1};   // ORB: 1 = output register, 0 = constant (vertex state shaders only)
constexpr Field kOutAddress{3, 3, 8};
constexpr Field kOutFromIlu{3, 2, 1};  // output mux: 0 = MAC, 1 = ILU
constexpr Field kRelative{3, 1, 1};    // constant reads are c[a0.x + field - 96]
constexpr Field kFinal{3, 0, 1};       // END

// A source's negate bit sits just above its 8-bit swizzle (A: D1:8 over D1:0-7, B: D2:25 over D2:17-24, C: D2:10 over
// D2:2-9); within the swizzle, x is the top two bits and w the bottom two.
struct SourceFields {
    Field negate, swizzle, mux;
};
constexpr SourceFields kSourceA{{1, 8, 1}, {1, 0, 8}, {2, 26, 2}};
constexpr SourceFields kSourceB{{2, 25, 1}, {2, 17, 8}, {2, 11, 2}};
constexpr SourceFields kSourceC{{2, 10, 1}, {2, 2, 8}, {3, 28, 2}};

uint32_t field(const uint32_t* d, Field f) {
    return (d[f.word] >> f.shift) & ((1u << f.bits) - 1u);
}

std::string hex(uint32_t value, int digits) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%0*X", digits, unsigned(value));
    return text;
}

bool fail(std::string& err, size_t instruction, const std::string& what) {
    err = "instruction " + std::to_string(instruction) + ": " + what;
    return false;
}

// Which sources each MAC op reads (facts §3 "Opcode operands", xemu mac_opcode_params[]). Every non-NOP MAC reads A;
// ADD reads A and C, not B. Every non-NOP ILU reads C.
bool mac_reads_b(MacOp op) {
    switch (op) {
    case MacOp::Mul: case MacOp::Mad: case MacOp::Dp3: case MacOp::Dph: case MacOp::Dp4: case MacOp::Dst:
    case MacOp::Min: case MacOp::Max: case MacOp::Slt: case MacOp::Sge:
        return true;
    default:
        return false;
    }
}
bool mac_reads_c(MacOp op) {
    return op == MacOp::Add || op == MacOp::Mad;
}

// The output register an address names (its low four bits; facts §3 "Output register index"). False for 1, 2 and
// 13-15, which name no register.
bool output_register(uint32_t address, Output& out) {
    switch (address & 0xF) {
    case 0: out = Output::Pos; return true;
    case 3: out = Output::D0; return true;
    case 4: out = Output::D1; return true;
    case 5: out = Output::Fog; return true;
    case 6: out = Output::Pts; return true;
    case 7: out = Output::B0; return true;
    case 8: out = Output::B1; return true;
    case 9: out = Output::T0; return true;
    case 10: out = Output::T1; return true;
    case 11: out = Output::T2; return true;
    case 12: out = Output::T3; return true;
    default: return false;
    }
}

// One source. Unused sources keep the defaults: their fields hold whatever the assembler left there.
bool decode_source(const uint32_t* d, const SourceFields& f, uint32_t temp, bool used, const char* name, size_t n,
                   const Instruction& ins, Source& s, std::string& err) {
    s = Source{};
    if (!used) return true;
    const uint32_t swizzle = field(d, f.swizzle);
    for (int k = 0; k < 4; ++k) s.swizzle[k] = uint8_t((swizzle >> (6 - 2 * k)) & 3);
    s.negate = field(d, f.negate) != 0;
    switch (field(d, f.mux)) {
    case 1:
        if (temp > kLastTemp)
            return fail(err, n, std::string("source ") + name + " reads r" + std::to_string(temp) + "; the NV2A has r0-r12");
        s.type = RegType::Temp;
        s.index = uint8_t(temp);
        return true;
    case 2:
        s.type = RegType::Input;
        s.index = ins.input_index;
        return true;
    case 3:
        s.type = RegType::Constant;
        s.index = uint8_t(ins.constant_index + kConstantBias);
        return true;
    default:
        return fail(err, n, std::string("source ") + name + " uses register mux 0, which selects no register file");
    }
}

bool decode_instruction(const uint32_t* d, size_t n, Instruction& ins, std::string& err) {
    const uint32_t mac = field(d, kMacOp);
    if (mac > kLastMacOp) return fail(err, n, "MAC opcode " + std::to_string(mac) + " is not an NV2A opcode");
    ins.mac = MacOp(mac);
    ins.ilu = IluOp(field(d, kIluOp));   // all eight 3-bit values are ILU opcodes
    ins.constant_index = int(field(d, kConstant)) - kConstantBias;
    ins.input_index = uint8_t(field(d, kInput));
    ins.relative = field(d, kRelative) != 0;
    ins.final = field(d, kFinal) != 0;

    const bool has_mac = ins.mac != MacOp::Nop;
    const bool has_ilu = ins.ilu != IluOp::Nop;
    const uint32_t c_temp = field(d, kCTempHigh) << 2 | field(d, kCTempLow);
    if (!decode_source(d, kSourceA, field(d, kATemp), has_mac, "A", n, ins, ins.a, err)) return false;
    if (!decode_source(d, kSourceB, field(d, kBTemp), mac_reads_b(ins.mac), "B", n, ins, ins.b, err)) return false;
    if (!decode_source(d, kSourceC, c_temp, mac_reads_c(ins.mac) || has_ilu, "C", n, ins, ins.c, err)) return false;

    ins.mac_temp = uint8_t(field(d, kOutTemp));
    ins.mac_temp_mask = uint8_t(field(d, kMacMask));
    ins.ilu_temp_mask = uint8_t(field(d, kIluMask));
    // The temp writes that land in r[OUT_R]: the MAC's (ARL writes a0.x instead) and a lone ILU's. A paired ILU
    // writes r1, which always exists.
    const bool writes_out_r = (has_mac && ins.mac != MacOp::Arl && ins.mac_temp_mask != 0) ||
                              (has_ilu && !has_mac && ins.ilu_temp_mask != 0);
    if (writes_out_r && ins.mac_temp > kLastTemp)
        return fail(err, n, "writes r" + std::to_string(ins.mac_temp) + "; the NV2A has r0-r12");

    ins.output_from_ilu = field(d, kOutFromIlu) != 0;
    const uint32_t out_mask = field(d, kOutMask);
    if (out_mask != 0) {
        const uint32_t address = field(d, kOutAddress);
        if (field(d, kOutIsRegister) == 0) return fail(err, n, "writes a constant register, which only vertex state shaders do");
        Output out = Output::None;
        if (!output_register(address, out))
            return fail(err, n, "writes output address " + hex(address, 2) + ", which is no output register");
        if (ins.mac == MacOp::Arl && !ins.output_from_ilu) return fail(err, n, "ARL cannot write an output register");
        // xemu decode_token emits the muxed write only for a non-NOP op, so a mux that picks an idle unit writes nothing.
        if (ins.output_from_ilu ? has_ilu : has_mac) {
            ins.output = out;
            ins.output_mask = uint8_t(out_mask);
        }
    }
    return true;
}

}  // namespace

bool decode(const uint32_t* words, size_t word_count, Program& out, std::string& err) {
    out.code.clear();
    if (word_count == 0) {
        err = "no program header";
        return false;
    }
    // The header (0x0018FF90 reads it the same way; facts §3 "Program header").
    const uint32_t type = words[0] & 0xFFFF;
    const uint32_t count = words[0] >> 16;
    if (type != kProgramTypeXvs) {
        err = "program type " + hex(type, 4) + " is not supported (only 0x2078, xvs)";
        return false;
    }
    if (count == 0) {
        err = "the header promises no instructions";
        return false;
    }
    const size_t needed = 1 + size_t(count) * kWordsPerInstruction;
    if (word_count < needed) {
        err = "the header promises " + std::to_string(count) + " instructions (" + std::to_string(needed) +
              " dwords) but the program has " + std::to_string(word_count);
        return false;
    }
    out.code.reserve(count);
    for (size_t n = 0; n < count; ++n) {
        Instruction ins;
        if (!decode_instruction(words + 1 + n * kWordsPerInstruction, n, ins, err)) {
            out.code.clear();
            return false;
        }
        out.code.push_back(ins);
        if (ins.final) return true;   // the NV2A stops at END (xemu stops decoding there too)
    }
    out.code.clear();
    err = "no instruction has the END bit";
    return false;
}

}  // namespace xshader
```

- [ ] **Step 4: Run the tests and see them pass**

Each preset in its own PowerShell process:

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug
```

Focused run while iterating:

```powershell
& "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_tests.exe" --test-case="*fix-up*,*opcode fields*,*swizzle*,*temp register is split*,*mov oD0*,*output addresses*,*write masks*,*idle*,*first END*,*malformed*,*cannot execute*"
```

Expected: all test cases pass on both presets; the full `ctest` run passes; the build output has no `warning`.

- [ ] **Step 5: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xshader CMakeLists.txt tests/xshader tests/CMakeLists.txt
git -c user.email="jaylon@kobo.io" commit -m "xshader: NV2A vertex-program decoder" -m "New library libs/xshader (C++17, no dependencies, every preset). decode() reads the XVS header (type 0x2078, instruction count) and each 128-bit instruction with the field layout of the facts note §3 (xemu field_mapping[]): MAC/ILU opcodes, three sources (register file, index, swizzle, negation), the shared constant (+96 bias) and input slots, a0-relative reads, temp/ILU/output masks, OUT_R, the output register and mux, END. It refuses what the NV2A cannot execute. Tests build instructions with a test-side encoder that is checked against the two XDK fix-up instructions quoted in the facts note; no game microcode is committed." -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

---

### Task 9: `xshader` interpreter — one vertex under NV2A semantics, compiled optimised in every configuration

Spec §4.5 "Interpreter" and "Cost", §5.1 (`xshader`: one test per opcode, dual issue, `arl` floor, relative
out-of-range, output clamps, vs144 end to end), risk M3b-R1 (optimised in every configuration). Facts note §4 (every
rule, with its source: dual issue, paired ILU → r1, paired MAC write to r1 dropped, `rcc` clamp with sign, `rsq`
rules, 0 × anything = 0, `arl` floor, initial register values, relative out-of-range → (0, 0, 0, 0), r12 = oPos,
output clamps, oFog), §3 (operands per opcode; scalar ILU ops read C's x-swizzle component; the output mux selects
which unit's result reaches the output) and §2 (the 640×480 fix-up constants, the vs144 structure). Facts amendment 5
(the implemented set is 11 MAC ops + ILU `mov`, `rcc`, `rsq`; `dph`, `dst`, `rcp`, `exp`, `log`, `lit` are refused).

**Files:**
- Create: `libs/xshader/src/interpreter.cpp`, `tests/xshader/test_interpreter.cpp`
- Modify: `libs/xshader/include/xshader/xshader.h`, `libs/xshader/CMakeLists.txt`, `tests/xshader/microcode_builder.h`,
  `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: Task 8 (`xshader::decode`, `Program`, `Instruction`, the test builder `xshader_test::*`).
- Produces:
  ```cpp
  namespace xshader {
  struct VertexIn { float v[16][4] = {}; };
  struct VertexOut { float pos[4] = {0, 0, 0, 1}; float d0[4] = {0, 0, 0, 1}; float d1[4] = {0, 0, 0, 0};
                     float t[4][4] = {}; float fog = 0; };
  bool run(const Program& program, const float (&constants)[192][4], const VertexIn& in, VertexOut& out,
           const char** unsupported);
  float clamp_away_zero_inf(float t);   // rcc's clamp, also used by xd3d8 for oPos.w (Task 10)
  }
  ```
  Test helpers in `tests/xshader/microcode_builder.h` (used by Task 10): `std::vector<uint32_t> vs144_like_program()`,
  `struct ConstantValue { int reg; float x, y, z, w; }`, `std::vector<ConstantValue> vs144_like_constants()`.

- [ ] **Step 1: Write the failing test**

Append to `tests/xshader/microcode_builder.h`, before the closing `}  // namespace xshader_test`:

```cpp
// A hand-built program with vs144's structure (facts §3 "vs144", survey §3): the title logo's shader re-encoded from
// its description, not copied from the game. 12 instructions:
//   dp4 r0.x/y/z, v0, c11/c12/c13
//   dp4 r0.w, v0, c14  +  mov oFog.x, r0.z      (ILU paired; it reads r0.z before the MAC writes r0.w)
//   mov oD0, c1
//   mov oT0.xy, v2
//   dp4 oPos.x/y/z/w, r0, c7/c8/c9/c10
//   the XDK fix-up (kFixupMul, kFixupMad), which turns clip space into window coordinates (facts §2).
inline std::vector<uint32_t> vs144_like_program() {
    auto dp4_r0 = [](uint32_t constant_register, uint32_t mask) {
        Fields f;
        f.mac = kMacDp4;
        f.constant = constant_register + 96;
        f.a_mux = kMuxInput;     // v0 (input field 0)
        f.b_mux = kMuxConstant;
        f.mac_mask = mask;
        f.out_temp = 0;          // r0
        return f;
    };
    Fields w = dp4_r0(14, 1);
    w.ilu = kIluMov;
    w.c_swizzle = kZZZZ;         // C = r0.zzzz (temp r0, mux 1: the defaults)
    w.out_mask = 8;
    w.out_address = output_address(5);   // oFog
    w.out_from_ilu = 1;
    Fields d0;
    d0.mac = kMacMov;
    d0.constant = 1 + 96;
    d0.a_mux = kMuxConstant;
    d0.out_mask = 0xF;
    d0.out_address = output_address(3);  // oD0
    Fields t0;
    t0.mac = kMacMov;
    t0.input = 2;
    t0.a_mux = kMuxInput;
    t0.out_mask = 0xC;                   // xy
    t0.out_address = output_address(9);  // oT0
    auto dp4_pos = [](uint32_t constant_register, uint32_t mask) {
        Fields f;
        f.mac = kMacDp4;
        f.constant = constant_register + 96;
        f.b_mux = kMuxConstant;          // A = r0 (the defaults)
        f.out_mask = mask;
        f.out_address = output_address(0);   // oPos
        return f;
    };
    return program({encode(dp4_r0(11, 8)), encode(dp4_r0(12, 4)), encode(dp4_r0(13, 2)), encode(w), encode(d0),
                    encode(t0), encode(dp4_pos(7, 8)), encode(dp4_pos(8, 4)), encode(dp4_pos(9, 2)),
                    encode(dp4_pos(10, 1)), kFixupMul, kFixupMad});
}

// The constants the game would set for vs144-like draws, chosen so every step is exact in float32:
//   c1 = the constant colour;
//   c11..c14 = a world-view matrix as dp4 rows: r0 = (x, y, z + 5, 1);
//   c7..c10 = a projection as dp4 rows: clip = (2 r0.x, 2 r0.y, 0.5 r0.z, r0.z).
// c[-38] and c[-37] are not here: xd3d8 writes them from the viewport (Task 10); the interpreter test sets them.
struct ConstantValue {
    int reg;
    float x, y, z, w;
};
inline std::vector<ConstantValue> vs144_like_constants() {
    return {{1, 0.5f, 0.25f, 1.0f, 0.75f},
            {7, 2, 0, 0, 0},  {8, 0, 2, 0, 0},  {9, 0, 0, 0.5f, 0}, {10, 0, 0, 1, 0},
            {11, 1, 0, 0, 0}, {12, 0, 1, 0, 0}, {13, 0, 0, 1, 5},   {14, 0, 0, 0, 1}};
}
```

Create `tests/xshader/test_interpreter.cpp`:

```cpp
// The NV2A vertex-program interpreter (spec M3b §4.5, §5.1; facts note §4): one test per opcode and per rule, with
// values worked out by hand, then a whole program shaped like vs144 run from hand-encoded microcode.
#include <doctest/doctest.h>
#include <xshader/xshader.h>

#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "microcode_builder.h"

using namespace xshader;

namespace {

const float kInf = std::numeric_limits<float>::infinity();
const float kNaN = std::numeric_limits<float>::quiet_NaN();

// Write masks in the NV2A bit order (facts §3).
constexpr uint8_t kX = 8, kY = 4, kZ = 2, kW = 1, kXYZW = 15;

// Sources, written the way the assembly reads: r(2, "xxyy"), v(0), c(5, "zzzz"), neg(...).
void set_swizzle(Source& s, const char* swizzle) {
    for (int k = 0; k < 4; ++k)
        s.swizzle[k] = uint8_t(swizzle[k] == 'x' ? 0 : swizzle[k] == 'y' ? 1 : swizzle[k] == 'z' ? 2 : 3);
}
Source r(int index, const char* swizzle = "xyzw") {
    Source s;
    s.type = RegType::Temp;
    s.index = uint8_t(index);
    set_swizzle(s, swizzle);
    return s;
}
Source v(int index, const char* swizzle = "xyzw") {
    Source s;
    s.type = RegType::Input;
    s.index = uint8_t(index);
    set_swizzle(s, swizzle);
    return s;
}
Source c(int reg, const char* swizzle = "xyzw") {
    Source s;
    s.type = RegType::Constant;
    s.index = uint8_t(reg + 96);
    set_swizzle(s, swizzle);
    return s;
}
Source neg(Source s) {
    s.negate = true;
    return s;
}

// An NV2A instruction has one constant slot and one input slot (facts §3); copy them from the sources that name one.
Instruction with_slots(Instruction ins) {
    for (const Source* s : {&ins.a, &ins.b, &ins.c}) {
        if (s->type == RegType::Constant) ins.constant_index = int(s->index) - 96;
        if (s->type == RegType::Input) ins.input_index = s->index;
    }
    return ins;
}
// A MAC op writing temp `dst` with `mask`.
Instruction mac(MacOp op, int dst, uint8_t mask, Source a, Source b = {}, Source cc = {}) {
    Instruction ins;
    ins.mac = op;
    ins.a = a;
    ins.b = b;
    ins.c = cc;
    ins.mac_temp = uint8_t(dst);
    ins.mac_temp_mask = mask;
    return with_slots(ins);
}
// A MAC op writing an output register instead.
Instruction mac_out(MacOp op, Output o, uint8_t mask, Source a, Source b = {}, Source cc = {}) {
    Instruction ins = mac(op, 0, 0, a, b, cc);
    ins.output = o;
    ins.output_mask = mask;
    return ins;
}
// An ILU op alone, writing temp `dst` (a lone ILU writes r[OUT_R]).
Instruction ilu(IluOp op, int dst, uint8_t mask, Source cc) {
    Instruction ins;
    ins.ilu = op;
    ins.c = cc;
    ins.mac_temp = uint8_t(dst);
    ins.ilu_temp_mask = mask;
    return with_slots(ins);
}
// An ILU op alone, writing an output register.
Instruction ilu_out(IluOp op, Output o, uint8_t mask, Source cc) {
    Instruction ins = ilu(op, 0, 0, cc);
    ins.output = o;
    ins.output_mask = mask;
    ins.output_from_ilu = true;
    return ins;
}
Instruction arl(Source a) {
    Instruction ins;
    ins.mac = MacOp::Arl;
    ins.a = a;
    return with_slots(ins);
}
Instruction relative(Instruction ins) {
    ins.relative = true;
    return ins;
}

// One vertex's constants and inputs, and a runner that marks the last instruction END and expects run() to succeed.
struct Machine {
    float constants[192][4] = {};
    VertexIn in;

    void set_c(int reg, float x, float y, float z, float w) {
        float* p = constants[reg + 96];
        p[0] = x;
        p[1] = y;
        p[2] = z;
        p[3] = w;
    }
    void set_v(int reg, float x, float y, float z, float w) {
        float* p = in.v[reg];
        p[0] = x;
        p[1] = y;
        p[2] = z;
        p[3] = w;
    }
    VertexOut execute(std::vector<Instruction> code) {
        code.back().final = true;
        Program p;
        p.code = code;
        VertexOut out;
        const char* unsupported = nullptr;
        REQUIRE(xshader::run(p, constants, in, out, &unsupported));
        return out;
    }
    // The name run() reports for a program it refuses.
    std::string refused(Instruction ins) {
        ins.final = true;
        Program p;
        p.code = {ins};
        VertexOut out;
        const char* unsupported = nullptr;
        CHECK_FALSE(xshader::run(p, constants, in, out, &unsupported));
        return unsupported ? unsupported : "";
    }
};

void check4(const float* got, float x, float y, float z, float w) {
    CHECK(got[0] == x);
    CHECK(got[1] == y);
    CHECK(got[2] == z);
    CHECK(got[3] == w);
}

}  // namespace

// ---- One test per opcode ----

TEST_CASE("mov copies its source") {
    Machine m;
    m.set_c(5, 1, 2, 3, 4);
    check4(m.execute({mac_out(MacOp::Mov, Output::T0, kXYZW, c(5))}).t[0], 1, 2, 3, 4);
}

TEST_CASE("mul multiplies per component") {
    Machine m;
    m.set_c(5, 1, 2, 3, 4);
    m.set_v(0, 0.5f, -2, 10, 0.25f);
    check4(m.execute({mac_out(MacOp::Mul, Output::T0, kXYZW, c(5), v(0))}).t[0], 0.5f, -4, 30, 1);
}

TEST_CASE("add adds A and C, not B") {
    Machine m;
    m.set_v(0, 1, 2, 3, 4);
    m.set_c(5, 10, 20, 30, 40);
    // B = v0 as well: if add read B, the result would be v0 + v0 = (2, 4, 6, 8).
    check4(m.execute({mac_out(MacOp::Add, Output::T0, kXYZW, v(0), v(0), c(5))}).t[0], 11, 22, 33, 44);
}

TEST_CASE("mad computes A * B + C") {
    Machine m;
    m.set_v(0, 1, 2, 3, 4);
    m.set_c(5, 2, 3, 4, 5);
    m.set_c(6, 0.5f, 0.5f, 0.5f, 0.5f);
    // One constant slot per instruction: r1 = c6 first, then v0 * c5 + r1 = (2.5, 6.5, 12.5, 20.5).
    const VertexOut out =
        m.execute({mac(MacOp::Mov, 1, kXYZW, c(6)), mac_out(MacOp::Mad, Output::T0, kXYZW, v(0), c(5), r(1))});
    check4(out.t[0], 2.5f, 6.5f, 12.5f, 20.5f);
}

TEST_CASE("dp3 and dp4 replicate the dot product") {
    Machine m;
    m.set_v(0, 1, 2, 3, 100);
    m.set_c(5, 4, 5, 6, 100);
    // dp3 ignores w: 1*4 + 2*5 + 3*6 = 32.
    check4(m.execute({mac_out(MacOp::Dp3, Output::T0, kXYZW, v(0), c(5))}).t[0], 32, 32, 32, 32);
    m.set_v(0, 1, 2, 3, 4);
    m.set_c(5, 5, 6, 7, 8);
    // 5 + 12 + 21 + 32 = 70.
    check4(m.execute({mac_out(MacOp::Dp4, Output::T0, kXYZW, v(0), c(5))}).t[0], 70, 70, 70, 70);
}

TEST_CASE("min and max work per component") {
    Machine m;
    m.set_v(0, 1, 5, -3, 0);
    m.set_c(5, 2, 4, -4, 0);
    check4(m.execute({mac_out(MacOp::Min, Output::T0, kXYZW, v(0), c(5))}).t[0], 1, 4, -4, 0);
    check4(m.execute({mac_out(MacOp::Max, Output::T0, kXYZW, v(0), c(5))}).t[0], 2, 5, -3, 0);
}

TEST_CASE("slt and sge give 1.0 or 0.0 per component") {
    Machine m;
    m.set_v(0, 1, 2, 3, -1);
    m.set_c(5, 2, 2, 2, -1);
    check4(m.execute({mac_out(MacOp::Slt, Output::T0, kXYZW, v(0), c(5))}).t[0], 1, 0, 0, 0);
    check4(m.execute({mac_out(MacOp::Sge, Output::T0, kXYZW, v(0), c(5))}).t[0], 0, 1, 1, 1);
}

TEST_CASE("arl floors A.x into a0.x, which offsets relative constant reads") {
    Machine m;
    m.set_c(4, 4, 4, 4, 4);
    m.set_c(7, 7, 7, 7, 7);
    m.set_c(8, 8, 8, 8, 8);
    const std::vector<Instruction> program = {arl(v(0)), relative(mac_out(MacOp::Mov, Output::T0, kXYZW, c(5)))};
    m.set_v(0, 2.7f, 0, 0, 0);    // floor(2.7) = 2: c[2 + 5] = c7
    check4(m.execute(program).t[0], 7, 7, 7, 7);
    m.set_v(0, -0.5f, 0, 0, 0);   // floor(-0.5) = -1: c[-1 + 5] = c4
    check4(m.execute(program).t[0], 4, 4, 4, 4);
    m.set_v(0, 3.0f, 0, 0, 0);    // floor(3) = 3: c8
    check4(m.execute(program).t[0], 8, 8, 8, 8);
}

TEST_CASE("the ILU's mov copies all four components of C") {
    Machine m;
    m.set_c(5, 0.125f, 0.25f, 0.5f, 0.75f);
    check4(m.execute({ilu_out(IluOp::Mov, Output::D0, kXYZW, c(5))}).d0, 0.125f, 0.25f, 0.5f, 0.75f);
}

TEST_CASE("rcc is 1/x clamped to [2^-64, 2^64] by magnitude, keeping the sign") {
    // Facts §4: t = 1/x; t > 0 or t == +0 -> clamp to [2^-64, 2^64]; otherwise -> [-2^64, -2^-64].
    const float big = std::ldexp(1.0f, 64), small = std::ldexp(1.0f, -64);
    struct Case {
        float x, expected;
    };
    const Case cases[] = {{4.0f, 0.25f},  {-4.0f, -0.25f},  {0.0f, big},     {-0.0f, -big},
                          {kInf, small},  {-kInf, -small},  {1e-30f, big},   {-1e30f, -small}};
    for (const Case& k : cases) {
        CAPTURE(k.x);
        Machine m;
        m.set_c(5, k.x, 0, 0, 0);
        check4(m.execute({ilu_out(IluOp::Rcc, Output::T0, kXYZW, c(5, "xxxx"))}).t[0], k.expected, k.expected,
               k.expected, k.expected);
    }
}

TEST_CASE("rsq is 1/sqrt(|x|), with rsq(0) = +inf and rsq(inf) = 0") {
    struct Case {
        float x, expected;
    };
    const Case cases[] = {{4.0f, 0.5f}, {-4.0f, 0.5f}, {0.0f, kInf}, {-0.0f, kInf}, {kInf, 0.0f}, {-kInf, 0.0f}};
    for (const Case& k : cases) {
        CAPTURE(k.x);
        Machine m;
        m.set_c(5, k.x, 0, 0, 0);
        check4(m.execute({ilu_out(IluOp::Rsq, Output::T0, kXYZW, c(5, "xxxx"))}).t[0], k.expected, k.expected,
               k.expected, k.expected);
    }
}

TEST_CASE("scalar ILU ops read C's x-swizzle component and replicate the result") {
    Machine m;
    m.set_c(5, 4, 9, 16, 25);
    const float third = 1.0f / std::sqrt(9.0f);   // C.yxzw: the x slot holds c5.y = 9
    check4(m.execute({ilu_out(IluOp::Rsq, Output::T0, kXYZW, c(5, "yxzw"))}).t[0], third, third, third, third);
}

// ---- NV2A rules ----

TEST_CASE("a zero factor makes mul, mad, dp3 and dp4 give +0, even against inf and NaN") {
    Machine m;
    m.set_c(5, 0.0f, -0.0f, 0.0f, 2.0f);
    m.set_v(0, kInf, kNaN, 5.0f, 3.0f);
    const VertexOut out = m.execute({mac_out(MacOp::Mul, Output::T0, kXYZW, c(5), v(0)),
                                     mac_out(MacOp::Dp4, Output::T1, kXYZW, c(5), v(0)),
                                     mac_out(MacOp::Dp3, Output::T2, kXYZW, c(5), v(0)),
                                     mac_out(MacOp::Mad, Output::T3, kXYZW, c(5), v(0), r(0))});
    check4(out.t[0], 0, 0, 0, 6);                // 0*inf, -0*NaN, 0*5 -> +0; 2*3 = 6
    CHECK_FALSE(std::signbit(out.t[0][1]));      // +0, not -0
    check4(out.t[1], 6, 6, 6, 6);                // 0 + 0 + 0 + 6
    check4(out.t[2], 0, 0, 0, 0);                // xyz only
    check4(out.t[3], 0, 0, 0, 6);                // + r0 = 0
}

TEST_CASE("dual issue: the ILU reads a temp before the paired MAC writes it") {
    Machine m;
    m.set_c(5, 4, 1, 1, 1);
    m.set_c(6, 4, 4, 4, 4);
    Instruction pair = mac(MacOp::Mul, 2, kX, r(2), c(6));   // r2.x = r2.x * 4
    pair.ilu = IluOp::Rcc;
    pair.c = r(2, "xxxx");                                    // r1.x = 1 / r2.x
    pair.ilu_temp_mask = kX;
    const VertexOut out = m.execute({mac(MacOp::Mov, 2, kXYZW, c(5)), pair, mac_out(MacOp::Mov, Output::T0, kXYZW, r(1)),
                                     mac_out(MacOp::Mov, Output::T1, kXYZW, r(2))});
    CHECK(out.t[0][0] == 0.25f);   // 1/4: the old r2.x (1/16 would mean the MAC wrote first)
    CHECK(out.t[1][0] == 16.0f);
}

TEST_CASE("dual issue: the MAC reads r1 before the paired ILU writes it") {
    Machine m;
    m.set_c(5, 2, 2, 2, 2);
    Instruction pair = mac(MacOp::Mul, 3, kXYZW, r(1), r(1));   // r3 = r1 * r1
    pair.ilu = IluOp::Rcc;
    pair.c = r(1, "xxxx");                                       // r1 = 1 / r1.x
    pair.ilu_temp_mask = kXYZW;
    const VertexOut out = m.execute({mac(MacOp::Mov, 1, kXYZW, c(5)), pair, mac_out(MacOp::Mov, Output::T0, kXYZW, r(3)),
                                     mac_out(MacOp::Mov, Output::T1, kXYZW, r(1))});
    check4(out.t[0], 4, 4, 4, 4);              // 2 * 2 (0.25 would mean the ILU wrote first)
    check4(out.t[1], 0.5f, 0.5f, 0.5f, 0.5f);
}

TEST_CASE("a paired ILU writes r1 whatever OUT_R says; a lone ILU writes r[OUT_R]") {
    Machine m;
    m.set_c(5, 2, 3, 4, 5);
    Instruction pair = mac(MacOp::Mov, 3, kXYZW, c(5));   // OUT_R = 3
    pair.ilu = IluOp::Rcc;
    pair.c = c(5, "xxxx");
    pair.ilu_temp_mask = kXYZW;
    const VertexOut out =
        m.execute({pair, ilu(IluOp::Rcc, 4, kXYZW, c(5, "xxxx")), mac_out(MacOp::Mov, Output::T0, kXYZW, r(1)),
                   mac_out(MacOp::Mov, Output::T1, kXYZW, r(3)), mac_out(MacOp::Mov, Output::T2, kXYZW, r(4))});
    check4(out.t[0], 0.5f, 0.5f, 0.5f, 0.5f);   // the paired ILU's 1/2 went to r1
    check4(out.t[1], 2, 3, 4, 5);               // r3 holds only the MAC's result
    check4(out.t[2], 0.5f, 0.5f, 0.5f, 0.5f);   // the lone ILU wrote r4 = r[OUT_R]
}

TEST_CASE("a paired MAC write to r1 is dropped") {
    Machine m;
    m.set_c(5, 2, 3, 4, 5);
    Instruction pair = mac(MacOp::Mov, 1, kXYZW, c(5));   // MAC -> r1 ...
    pair.ilu = IluOp::Rcc;                                // ... paired with an ILU: the write is dropped
    pair.c = c(5, "xxxx");
    const VertexOut out = m.execute({pair, mac_out(MacOp::Mov, Output::T0, kXYZW, r(1)), mac(MacOp::Mov, 1, kXYZW, c(5)),
                                     mac_out(MacOp::Mov, Output::T1, kXYZW, r(1))});
    check4(out.t[0], 0, 0, 0, 0);   // r1 untouched
    check4(out.t[1], 2, 3, 4, 5);   // the same MAC write without an ILU lands
}

TEST_CASE("registers start as the NV2A defines them") {
    Machine m;
    m.set_c(5, 9, 9, 9, 9);
    const VertexOut out = m.execute({mac_out(MacOp::Mov, Output::T0, kXYZW, r(5)),
                                     mac_out(MacOp::Mov, Output::T1, kXYZW, r(12)),
                                     relative(mac_out(MacOp::Mov, Output::T2, kXYZW, c(5)))});
    check4(out.t[0], 0, 0, 0, 0);   // temps start at 0
    check4(out.t[1], 0, 0, 0, 1);   // r12 is oPos, and outputs start at (0, 0, 0, 1)
    check4(out.t[2], 9, 9, 9, 9);   // a0 starts at 0: c[0 + 5]
    check4(out.t[3], 0, 0, 0, 1);   // untouched outputs
    check4(out.d0, 0, 0, 0, 1);
    check4(out.d1, 0, 0, 0, 1);
    check4(out.pos, 0, 0, 0, 1);
    CHECK(out.fog == 0.0f);
}

TEST_CASE("relative constant reads outside c[-96..95] read (0, 0, 0, 0)") {
    Machine m;
    m.set_c(95, 1, 2, 3, 4);
    m.set_c(-96, 5, 6, 7, 8);
    const std::vector<Instruction> top = {arl(v(0)), relative(mac_out(MacOp::Mov, Output::T0, kXYZW, c(95)))};
    const std::vector<Instruction> bottom = {arl(v(0)), relative(mac_out(MacOp::Mov, Output::T0, kXYZW, c(-95)))};
    m.set_v(0, 0, 0, 0, 0);
    check4(m.execute(top).t[0], 1, 2, 3, 4);      // slot 0 + 95 + 96 = 191: the last one
    m.set_v(0, 1, 0, 0, 0);
    check4(m.execute(top).t[0], 0, 0, 0, 0);      // slot 192: out of range
    m.set_v(0, 100, 0, 0, 0);
    check4(m.execute(top).t[0], 0, 0, 0, 0);      // slot 291
    m.set_v(0, -1, 0, 0, 0);
    check4(m.execute(bottom).t[0], 5, 6, 7, 8);   // slot -1 - 95 + 96 = 0: the first one
    m.set_v(0, -2, 0, 0, 0);
    check4(m.execute(bottom).t[0], 0, 0, 0, 0);   // slot -1
}

TEST_CASE("r12 and oPos are one register") {
    Machine m;
    m.set_c(5, 1, 2, 3, 4);
    m.set_c(6, 5, 6, 7, 8);
    const VertexOut out = m.execute({mac_out(MacOp::Mov, Output::Pos, kXYZW, c(5)),
                                     mac_out(MacOp::Mov, Output::T0, kXYZW, r(12)), mac(MacOp::Mov, 12, kW, c(6))});
    check4(out.t[0], 1, 2, 3, 4);   // reading r12 reads oPos
    check4(out.pos, 1, 2, 3, 8);    // writing r12.w writes oPos.w
}

TEST_CASE("an output write changes only the components in its mask") {
    Machine m;
    m.set_c(5, 1, 2, 3, 4);
    check4(m.execute({mac_out(MacOp::Mov, Output::T0, kX | kZ, c(5))}).t[0], 1, 0, 3, 1);
}

TEST_CASE("the output mux picks which unit's result reaches the output") {
    Machine m;
    m.set_c(5, 2, 3, 4, 5);
    Instruction both = mac_out(MacOp::Mov, Output::T0, kXYZW, c(5));
    both.ilu = IluOp::Rcc;
    both.c = c(5, "xxxx");
    check4(m.execute({both}).t[0], 2, 3, 4, 5);              // mux 0: the MAC's mov
    both.output_from_ilu = true;
    check4(m.execute({both}).t[0], 0.5f, 0.5f, 0.5f, 0.5f);  // mux 1: the ILU's rcc
}

TEST_CASE("oD0 and oD1 are clamped to [0, 1] with NaN as 1; other outputs are not") {
    Machine m;
    m.set_c(5, -1, 2, kNaN, 0.5f);
    const VertexOut out = m.execute({mac_out(MacOp::Mov, Output::D0, kXYZW, c(5)), mac_out(MacOp::Mov, Output::D1, kXYZW, c(5)),
                                     mac_out(MacOp::Mov, Output::T0, kXYZW, c(5))});
    check4(out.d0, 0, 1, 1, 0.5f);
    check4(out.d1, 0, 1, 1, 0.5f);
    CHECK(out.t[0][0] == -1.0f);
    CHECK(out.t[0][1] == 2.0f);
    CHECK(std::isnan(out.t[0][2]));
}

TEST_CASE("oFog takes the written value's x") {
    Machine m;
    m.set_c(5, 1, 2, 3, 4);
    CHECK(m.execute({ilu_out(IluOp::Mov, Output::Fog, kX, c(5, "zzzz"))}).fog == 3.0f);
}

TEST_CASE("run refuses the opcodes it does not implement, naming them") {
    Machine m;
    CHECK(m.refused(mac_out(MacOp::Dph, Output::T0, kXYZW, v(0), c(5))) == "dph");
    CHECK(m.refused(mac_out(MacOp::Dst, Output::T0, kXYZW, v(0), c(5))) == "dst");
    CHECK(m.refused(ilu_out(IluOp::Rcp, Output::T0, kXYZW, c(5))) == "rcp");
    CHECK(m.refused(ilu_out(IluOp::Exp, Output::T0, kXYZW, c(5))) == "exp");
    CHECK(m.refused(ilu_out(IluOp::Log, Output::T0, kXYZW, c(5))) == "log");
    CHECK(m.refused(ilu_out(IluOp::Lit, Output::T0, kXYZW, c(5))) == "lit");
}

TEST_CASE("run stops at the END instruction") {
    Machine m;
    m.set_c(5, 1, 2, 3, 4);
    m.set_c(6, 5, 6, 7, 8);
    Program p;
    p.code = {mac_out(MacOp::Mov, Output::T0, kXYZW, c(5)), mac_out(MacOp::Mov, Output::T0, kXYZW, c(6))};
    p.code[0].final = true;
    VertexOut out;
    REQUIRE(run(p, m.constants, m.in, out, nullptr));
    check4(out.t[0], 1, 2, 3, 4);
}

TEST_CASE("clamp_away_zero_inf keeps the magnitude in [2^-64, 2^64] and the sign") {
    const float big = std::ldexp(1.0f, 64), small = std::ldexp(1.0f, -64);
    CHECK(clamp_away_zero_inf(8.0f) == 8.0f);
    CHECK(clamp_away_zero_inf(-8.0f) == -8.0f);
    CHECK(clamp_away_zero_inf(0.0f) == small);
    CHECK(clamp_away_zero_inf(-0.0f) == -small);
    CHECK(clamp_away_zero_inf(1e30f) == big);
    CHECK(clamp_away_zero_inf(-kInf) == -big);
    CHECK(std::isnan(clamp_away_zero_inf(kNaN)));
}

// ---- A whole program ----

TEST_CASE("a program shaped like vs144 puts oPos at the hand-computed window position") {
    const std::vector<uint32_t> words = xshader_test::vs144_like_program();
    Program p;
    std::string err;
    REQUIRE_MESSAGE(decode(words.data(), words.size(), p, err), err);
    REQUIRE(p.code.size() == 12);
    Machine m;
    for (const xshader_test::ConstantValue& k : xshader_test::vs144_like_constants()) m.set_c(k.reg, k.x, k.y, k.z, k.w);
    // What xd3d8 writes for the 640x480 viewport {0, 0, 640, 480, 0, 1} with D24S8 (facts §2 worked values).
    m.set_c(-38, 320.0f, -240.0f, 16777215.0f, 0.0f);
    m.set_c(-37, 320.53125f, 240.53125f, 0.0f, 0.0f);
    m.set_v(0, 1, 2, 3, 1);           // FLOAT3 (1, 2, 3), padded with w = 1
    m.set_v(2, 0.25f, 0.75f, 0, 1);   // FLOAT2 (0.25, 0.75)
    VertexOut out;
    const char* unsupported = nullptr;
    REQUIRE(run(p, m.constants, m.in, out, &unsupported));
    // r0 = (1, 2, 3 + 5, 1) = (1, 2, 8, 1); clip = (2*1, 2*2, 0.5*8, 8) = (2, 4, 4, 8): NDC (0.25, 0.5, 0.5).
    // Fix-up mul: oPos.xyz = (2*320, 4*-240, 4*16777215) = (640, -960, 67108860); r1.x = rcc(8) = 0.125, from the
    //   old r12.w (the mul writes only xyz).
    // Fix-up mad: oPos.xyz = (640*0.125 + 320.53125, -960*0.125 + 240.53125, 67108860*0.125 + 0)
    //                      = (400.53125, 120.53125, 8388607.5).
    // Cross-check with the viewport: x = (0.25 + 1) * 320 + 0.53125, y = (1 - 0.5) * 240 + 0.53125,
    // z = 0.5 * 16777215. Every step is exact in float32 (67108860 = 2^26 - 4 is a multiple of the spacing 4).
    check4(out.pos, 400.53125f, 120.53125f, 8388607.5f, 8.0f);   // the tail never writes oPos.w: it stays clip w
    check4(out.d0, 0.5f, 0.25f, 1.0f, 0.75f);                    // c1
    check4(out.t[0], 0.25f, 0.75f, 0.0f, 1.0f);                  // .xy from v2; z, w keep the output default
    CHECK(out.fog == 8.0f);                                      // r0.z
    check4(out.d1, 0, 0, 0, 1);                                  // never written
}
```

In `tests/CMakeLists.txt`, extend the xshader line from Task 8:

```cmake
target_sources(jsrf_tests PRIVATE xshader/test_decode.cpp xshader/test_interpreter.cpp)
```

- [ ] **Step 2: Run it and see it fail**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```

Expected: compile errors in `test_interpreter.cpp`: `'VertexIn': undeclared identifier`, `'run': identifier not found`,
`'clamp_away_zero_inf': identifier not found`.

- [ ] **Step 3: Implement**

Add to `libs/xshader/include/xshader/xshader.h`, after `decode`:

```cpp
// One vertex's inputs v0-v15, already expanded to four floats from the vertex declaration (xd3d8 does that: FLOAT1-3
// padded with (0, 0, 1), PBYTE4 bytes / 255; facts §4).
struct VertexIn {
    float v[16][4] = {};
};

// One vertex's outputs. pos is oPos as the program left it: after the XDK fix-up, (x, y, z) are NV2A window
// coordinates and w the clip-space w (facts §2). d0 and d1 are clamped to [0, 1] with NaN as 1; t are oT0-oT3 and fog
// is oFog.x, unclamped. Outputs a program never writes come back as the NV2A's (0, 0, 0, 1).
struct VertexOut {
    float pos[4] = {0, 0, 0, 1};
    float d0[4] = {0, 0, 0, 1};
    float d1[4] = {0, 0, 0, 0};
    float t[4][4] = {};
    float fog = 0;
};

// Runs `program` (from decode()) for one vertex in float32 under the NV2A rules of the facts note §4. constants: c[-96..95]
// at index register + 96. False, with *unsupported set to the op's name ("dph", "dst", "rcp", "exp", "log", "lit"),
// for an op outside the implemented set (MAC mov mul add mad dp3 dp4 min max slt sge arl; ILU mov rcc rsq); `out` is
// then unspecified. `unsupported` may be null.
bool run(const Program& program, const float (&constants)[192][4], const VertexIn& in, VertexOut& out,
         const char** unsupported);

// t clamped away from 0 and infinity: to [2^-64, 2^64] when t > 0 or t is +0, otherwise to [-2^64, -2^-64]; NaN stays
// NaN (facts §4; xemu vsh.c clampAwayZeroInf). rcc uses it, and so does xd3d8 for oPos.w, as xemu's tail does.
float clamp_away_zero_inf(float t);
```

Create `libs/xshader/src/interpreter.cpp`:

```cpp
// The NV2A vertex-program interpreter (spec M3b §4.5 "Interpreter"): one vertex at a time, in float32, with the NV2A
// rules of docs/superpowers/notes/2026-10-04-m3b-facts.md §4. Programs come from decode(), which has already refused
// anything the NV2A cannot execute, so every register index here is in range. This file is compiled optimised in every
// configuration (spec M3b-R1; libs/xshader/CMakeLists.txt): it runs for every vertex of every programmable draw.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

#include "xshader/xshader.h"

namespace xshader {
namespace {

constexpr size_t kTempCount = 13;     // r0-r11, and r12, which is oPos (xemu vsh-prog.c: "#define R12 oPos")
constexpr size_t kOPos = 12;
constexpr size_t kOutputCount = 11;   // Output::Pos .. Output::T3; oPos itself is stored as r12
constexpr int kConstantSlots = 192;   // c[-96..95]
constexpr int kConstantBias = 96;
const float kZeroVector[4] = {0.0f, 0.0f, 0.0f, 0.0f};

// 2^-64 and 2^64, bit patterns 0x1F800000 and 0x5F800000 (facts §4 "rcc"; xemu vsh.c clampAwayZeroInf).
constexpr float kSmallest = 5.42101086242752217e-20f;
constexpr float kLargest = 18446744073709551616.0f;

struct Registers {
    float r[kTempCount][4];
    float o[kOutputCount][4];   // indexed by Output; the Output::Pos row is unused because oPos is r[12]
    int a0;
};

// Facts §4 "Register file at entry": temps (0, 0, 0, 0), every output (0, 0, 0, 1), a0 = 0. r12 is oPos, so it
// starts at (0, 0, 0, 1) too.
void reset(Registers& regs) {
    std::memset(regs.r, 0, sizeof regs.r);
    for (float(&o)[4] : regs.o) {
        o[0] = o[1] = o[2] = 0.0f;
        o[3] = 1.0f;
    }
    regs.r[kOPos][3] = 1.0f;
    regs.a0 = 0;
}

float* output_register(Registers& regs, Output o) {
    return o == Output::Pos ? regs.r[kOPos] : regs.o[size_t(o)];
}

// Write masks in the NV2A bit order: x = 8, y = 4, z = 2, w = 1 (facts §3).
bool in_mask(uint8_t mask, int component) {
    return (mask & (8 >> component)) != 0;
}

void write_masked(float* dst, const float (&value)[4], uint8_t mask) {
    for (int k = 0; k < 4; ++k)
        if (in_mask(mask, k)) dst[k] = value[k];
}

void copy4(const float (&from)[4], float (&to)[4]) {
    for (int k = 0; k < 4; ++k) to[k] = from[k];
}

void replicate(float value, float (&to)[4]) {
    to[0] = to[1] = to[2] = to[3] = value;
}

void report(const char** unsupported, const char* name) {
    if (unsupported) *unsupported = name;
}

// A source after its register read, swizzle and negation. Input and constant sources read the instruction's shared
// slots. A relative constant read outside c[-96..95] reads (0, 0, 0, 0) (facts §4: NV_vertex_program's rule for its
// 0-95 range, applied to the NV2A's 192 slots).
void fetch(const Source& s, const Instruction& ins, const Registers& regs, const VertexIn& in,
           const float (&constants)[192][4], float (&out)[4]) {
    const float* reg = kZeroVector;
    switch (s.type) {
    case RegType::Temp:
        reg = regs.r[s.index];
        break;
    case RegType::Input:
        reg = in.v[ins.input_index];
        break;
    case RegType::Constant: {
        const int slot = ins.constant_index + kConstantBias + (ins.relative ? regs.a0 : 0);
        if (slot >= 0 && slot < kConstantSlots) reg = constants[slot];
        break;
    }
    }
    for (int k = 0; k < 4; ++k) out[k] = s.negate ? -reg[s.swizzle[k]] : reg[s.swizzle[k]];
}

// x * y, except that a zero factor gives +0 whatever the other one is, inf and NaN included (NV_vertex_program
// 2.14.1.11; xemu _MUL tests each component). Facts §4: this holds in MUL, MAD, DP3 and DP4.
float mul0(float x, float y) {
    return (x == 0.0f || y == 0.0f) ? 0.0f : x * y;
}

// The MAC's vector result from the sources as they were before the instruction. ARL has none (the caller writes a0).
bool run_mac(MacOp op, const float (&a)[4], const float (&b)[4], const float (&c)[4], float (&result)[4],
             const char** unsupported) {
    switch (op) {
    case MacOp::Mov:
        copy4(a, result);
        return true;
    case MacOp::Mul:
        for (int k = 0; k < 4; ++k) result[k] = mul0(a[k], b[k]);
        return true;
    case MacOp::Add:   // ADD reads A and C, not B (facts §3 "Opcode operands")
        for (int k = 0; k < 4; ++k) result[k] = a[k] + c[k];
        return true;
    case MacOp::Mad:
        for (int k = 0; k < 4; ++k) result[k] = mul0(a[k], b[k]) + c[k];
        return true;
    case MacOp::Dp3:
        replicate(mul0(a[0], b[0]) + mul0(a[1], b[1]) + mul0(a[2], b[2]), result);
        return true;
    case MacOp::Dp4:
        replicate(mul0(a[0], b[0]) + mul0(a[1], b[1]) + mul0(a[2], b[2]) + mul0(a[3], b[3]), result);
        return true;
    case MacOp::Min:
        for (int k = 0; k < 4; ++k) result[k] = std::min(a[k], b[k]);
        return true;
    case MacOp::Max:
        for (int k = 0; k < 4; ++k) result[k] = std::max(a[k], b[k]);
        return true;
    case MacOp::Slt:
        for (int k = 0; k < 4; ++k) result[k] = a[k] < b[k] ? 1.0f : 0.0f;
        return true;
    case MacOp::Sge:
        for (int k = 0; k < 4; ++k) result[k] = a[k] >= b[k] ? 1.0f : 0.0f;
        return true;
    case MacOp::Dph:   // unused by the game's programs (facts §3 "What the 19 used shaders contain")
        report(unsupported, "dph");
        return false;
    case MacOp::Dst:
        report(unsupported, "dst");
        return false;
    case MacOp::Nop:
    case MacOp::Arl:
        return true;
    }
    return true;
}

// RSQ: 1/sqrt(|x|), with rsq(±0) = +inf and rsq(±inf) = 0 (NV_vertex_program 2.14.1.10.7; xemu _RSQ).
float reciprocal_square_root(float x) {
    if (x == 0.0f) return std::numeric_limits<float>::infinity();
    if (std::isinf(x)) return 0.0f;
    return 1.0f / std::sqrt(std::fabs(x));
}

// The ILU's result. RCP, RCC, RSQ, EXP and LOG are scalar: they read C's x-swizzle component and replicate the
// result (xemu ilu_force_scalar, field FLD_C_SWZ_X; facts §3). MOV and LIT read all of C.
bool run_ilu(IluOp op, const float (&c)[4], float (&result)[4], const char** unsupported) {
    switch (op) {
    case IluOp::Mov:
        copy4(c, result);
        return true;
    case IluOp::Rcc:
        replicate(clamp_away_zero_inf(1.0f / c[0]), result);
        return true;
    case IluOp::Rsq:
        replicate(reciprocal_square_root(c[0]), result);
        return true;
    case IluOp::Rcp:   // only the XDK's XYZRHW pass-through uses it, and xd3d8 does that conversion itself
        report(unsupported, "rcp");
        return false;
    case IluOp::Exp:
        report(unsupported, "exp");
        return false;
    case IluOp::Log:
        report(unsupported, "log");
        return false;
    case IluOp::Lit:
        report(unsupported, "lit");
        return false;
    case IluOp::Nop:
        return true;
    }
    return true;
}

// ARL: a0.x = floor(x) (NV_vertex_program 2.14.1.10.1; facts §4: float32 needs none of xemu's +0.001 bias). Clamped
// to ±1000 first, far beyond any slot a relative read can reach (0-191), so the int conversion is defined for huge
// values; NaN fails both tests and becomes -1000, an out-of-range address.
int address_register(float x) {
    const float f = std::floor(x);
    if (!(f >= -1000.0f)) return -1000;
    if (f > 1000.0f) return 1000;
    return int(f);
}

void write_output(Registers& regs, Output o, const float (&value)[4], uint8_t mask) {
    if (o == Output::Fog) {
        // Only oFog.x reaches the fog unit, and a masked write to oFog lands in x (xemu fog_mask_str; vtxFog = oFog.x).
        regs.o[size_t(Output::Fog)][0] = value[0];
        return;
    }
    write_masked(output_register(regs, o), value, mask);
}

// Colour outputs reach the rasterizer clamped to [0, 1], NaN as 1 (facts §4 "Output clamps"; xemu vsh.c
// clamp(NaNToOne(oD0), 0.0, 1.0)). oPos leaves raw: its w clamp belongs to the caller's conversion to clip space.
float colour_channel(float value) {
    if (value != value) return 1.0f;
    return std::min(std::max(value, 0.0f), 1.0f);
}

void copy_out(const Registers& regs, VertexOut& out) {
    std::memcpy(out.pos, regs.r[kOPos], sizeof out.pos);
    for (int k = 0; k < 4; ++k) {
        out.d0[k] = colour_channel(regs.o[size_t(Output::D0)][k]);
        out.d1[k] = colour_channel(regs.o[size_t(Output::D1)][k]);
    }
    for (size_t t = 0; t < 4; ++t) std::memcpy(out.t[t], regs.o[size_t(Output::T0) + t], sizeof out.t[t]);
    out.fog = regs.o[size_t(Output::Fog)][0];
}

}  // namespace

float clamp_away_zero_inf(float t) {
    if (t > 0.0f || (t == 0.0f && !std::signbit(t))) return std::min(std::max(t, kSmallest), kLargest);
    return std::min(std::max(t, -kLargest), -kSmallest);
}

bool run(const Program& program, const float (&constants)[192][4], const VertexIn& in, VertexOut& out,
         const char** unsupported) {
    Registers regs;
    reset(regs);
    const Instruction* code = program.code.data();   // a plain pointer walk: no checked-iterator cost in Debug builds
    const size_t count = program.code.size();
    for (size_t i = 0; i < count; ++i) {
        const Instruction& ins = code[i];
        const bool has_mac = ins.mac != MacOp::Nop;
        const bool has_ilu = ins.ilu != IluOp::Nop;

        // Dual issue (facts §4): both units read the registers as they were before the instruction, so every source is
        // read and both results are computed before anything is written (xemu computes the MAC into _temp_vec and
        // commits it after the ILU).
        float a[4], b[4], c[4];
        fetch(ins.a, ins, regs, in, constants, a);
        fetch(ins.b, ins, regs, in, constants, b);
        fetch(ins.c, ins, regs, in, constants, c);
        float mac[4] = {0, 0, 0, 0};
        float ilu[4] = {0, 0, 0, 0};
        if (has_mac && !run_mac(ins.mac, a, b, c, mac, unsupported)) return false;
        if (has_ilu && !run_ilu(ins.ilu, c, ilu, unsupported)) return false;

        // Temp writes (facts §3 "Destinations per instruction"): an ILU paired with a MAC writes r1, a lone ILU writes
        // r[OUT_R]; the MAC writes r[OUT_R], except that a paired MAC write to r1 is dropped (xemu: "Ignore paired MAC
        // opcodes that write to R1"). ARL writes a0.x instead.
        if (has_ilu && ins.ilu_temp_mask != 0) write_masked(regs.r[has_mac ? 1 : ins.mac_temp], ilu, ins.ilu_temp_mask);
        if (ins.mac == MacOp::Arl)
            regs.a0 = address_register(a[0]);
        else if (has_mac && ins.mac_temp_mask != 0 && !(has_ilu && ins.mac_temp == 1))
            write_masked(regs.r[ins.mac_temp], mac, ins.mac_temp_mask);
        // The output takes the result of the unit the output mux selects, independently of the temp writes.
        if (ins.output != Output::None) write_output(regs, ins.output, ins.output_from_ilu ? ilu : mac, ins.output_mask);
        if (ins.final) break;
    }
    copy_out(regs, out);
    return true;
}

}  // namespace xshader
```

Replace `libs/xshader/CMakeLists.txt` with:

```cmake
# NV2A vertex programs (spec M3b §4.5; umbrella spec §9.3): the microcode decoder and the CPU interpreter. Portable
# C++17 with no dependencies; built by every preset (x86 and x64).
#
# Spec M3b-R1 and §4.5 "Cost": the interpreter runs every vertex of the title's programmable draws (about 25k a frame),
# so this library is optimised in every configuration, Debug included. MSVC's Debug flags are "/Ob0 /Od /RTC1"
# (CMAKE_CXX_FLAGS_DEBUG): /O2 cannot be combined with /RTC1 (error D8016), and /O2 after /Od or /Ob0 draws D9025
# "overriding" command-line warnings, which would break the warning-free build. CMAKE_CXX_FLAGS_DEBUG is a
# per-directory variable (each target uses the value its directory holds), so removing the three flags here changes
# only this directory's target; every other target keeps its Debug flags. RelWithDebInfo already has /O2.
string(REGEX REPLACE "/RTC[1csu]*" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
string(REPLACE "/Od" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
string(REPLACE "/Ob0" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")

add_library(xshader STATIC
  src/decode.cpp
  src/interpreter.cpp)
target_include_directories(xshader PUBLIC include PRIVATE src)
target_compile_features(xshader PUBLIC cxx_std_17)
# /O2 implies /Ob2 (inlining), which the interpreter's small helpers need.
target_compile_options(xshader PRIVATE $<$<CONFIG:Debug>:/O2>)
```

- [ ] **Step 4: Run the tests and see them pass**

Each preset in its own PowerShell process, with the output kept for the warning check:

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe" *>&1 | Tee-Object -FilePath "$env:TEMP\jsrf_t9_x86.log"
Select-String -Path "$env:TEMP\jsrf_t9_x86.log" -Pattern "warning"
```

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug *>&1 | Tee-Object -FilePath "$env:TEMP\jsrf_t9_x64.log"
Select-String -Path "$env:TEMP\jsrf_t9_x64.log" -Pattern "warning"
```

Expected: every test passes (`ctest` 100%); both `Select-String` calls print nothing (no `warning`, in particular no
`D9025` or `D8016`).

Focused run while iterating:

```powershell
& "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_tests.exe" --test-case="*mov*,*mul*,*add adds*,*mad*,*dp3*,*min and max*,*slt*,*arl*,*rcc*,*rsq*,*scalar ILU*,*zero factor*,*dual issue*,*paired*,*registers start*,*relative constant*,*r12*,*output write*,*output mux*,*clamped*,*oFog*,*refuses*,*END instruction*,*clamp_away*,*vs144*"
```

- [ ] **Step 5: Check that `xshader` is optimised in Debug and nothing else is**

```powershell
Select-String -Path "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\build.ninja" -Pattern "xshader\.dir\\src\\interpreter\.cpp\.obj:" -Context 0,2
Select-String -Path "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\build.ninja" -Pattern "rhi\.dir\\src\\frame_list\.cpp\.obj:" -Context 0,2
```

Expected: the `interpreter.cpp.obj` block's `FLAGS =` line contains `/O2` and none of `/Od`, `/Ob0`, `/RTC1`, for example
`FLAGS = /DWIN32 /D_WINDOWS /EHsc    -std:c++17 -MTd -Zi /W4 /permissive- /utf-8 /Zc:__cplusplus /external:W0 /O2`;
the `frame_list.cpp.obj` block still has `/Ob0 /Od /RTC1`. Repeat with `build\win-x64-debug\build.ninja` (same
result). If a target other than `xshader` lost its Debug flags, the directory-scope override leaked: stop and fix the
CMake before committing.

- [ ] **Step 6: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xshader tests/xshader tests/CMakeLists.txt
git -c user.email="jaylon@kobo.io" commit -m "xshader: NV2A vertex-program interpreter, optimised in every configuration" -m "run() executes one vertex in float32 with the rules of the facts note §4: dual issue (reads before writes), a paired ILU writes r1 and a paired MAC write to r1 is dropped, rcc clamps |1/x| to [2^-64, 2^64] keeping the sign, rsq = 1/sqrt(|x|) with rsq(0) = +inf and rsq(inf) = 0, a zero factor gives +0 in mul/mad/dp3/dp4, arl floors into a0.x, relative reads outside c[-96..95] give 0, temps start at 0 and outputs at (0,0,0,1), r12 is oPos, oD0/oD1 clamp to [0,1] with NaN as 1, oFog takes x. dph, dst, rcp, exp, log and lit are refused by name. clamp_away_zero_inf is exported for xd3d8's oPos.w. A vs144-shaped program, hand-encoded, lands oPos at the hand-computed (400.53125, 120.53125, 8388607.5, 8). Spec M3b-R1: libs/xshader drops /Od /Ob0 /RTC1 from its directory's Debug flags and builds with /O2." -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

---

### Task 10: `xd3d8` vertex-program draws and the fixed-function vertex state — the title becomes visible

Spec §4.3 "Vertex path" (vertex-program draws), §4.4 "Vertex shader, fixed-function mode", §4.5 "Inputs",
"Constants", "Back to clip space", "Cost", §5.1 (`xd3d8`: the `c[-38]`/`c[-37]` values for 640×480), §1 criteria 2
and 3. Facts note §2 (c[-38]/c[-37] formulas and the 640×480 values; r12 = oPos; the 0.53125 screen-space offset),
§1 (zscale by depth format), §3 (declaration types; vs144), §4 ("Inputs missing components", PBYTE4 / 255), §5
(LIGHTING 92, AMBIENT 105), §6 (FVF bits), §7 (TEXCOORDINDEX 28, TEXTURETRANSFORMFLAGS 21, TCI high word, D3DTTFF),
§8 (one directional light, material, AMBIENT 0xFFFFFF; texgen with COUNT2). Plan rulings R5 (one pre-transformed
vertex format), R6 (uniforms by value), R7 (pre-transformed mapping and the full-surface viewport), R8 (stage
numbers), and facts §4 and §8 for xshader inputs and lighting. Spec §4.5 "Cost": if the debug build fails pacing, criterion
3 is measured on `win-x86-release` (Step 12).

**Files:**
- Create: `libs/xd3d8/src/declaration.h`, `libs/xd3d8/src/declaration.cpp`, `libs/xd3d8/src/vertex_program.h`,
  `libs/xd3d8/src/vertex_program.cpp`, `tests/xd3d8/test_declaration.cpp`, `tests/xd3d8/test_vertex_program.cpp`,
  `tests/xd3d8/test_fixed_function.cpp`
- Modify: `libs/xd3d8/src/shaders.h`, `libs/xd3d8/src/shaders.cpp` (`CreateVertexShader`),
  `libs/xd3d8/src/draw_recorder.cpp` (Task 7's draw assembly: the vertex-program branch),
  `libs/xd3d8/src/fixed_function.h` and `libs/xd3d8/src/fixed_function.cpp` (Task 7's `fixed_function_program`,
  rewritten with the same signature), `libs/xd3d8/CMakeLists.txt`, `tests/CMakeLists.txt`,
  `docs/superpowers/notes/2026-10-04-m3b-facts.md` (Step 12's measurements)

**Interfaces:**
- Consumes:
  - Task 9: `xshader::decode`, `xshader::run`, `xshader::VertexIn`, `xshader::VertexOut`, `xshader::Program`,
    `xshader::clamp_away_zero_inf`; test helpers `xshader_test::vs144_like_program()`, `vs144_like_constants()`,
    `ConstantValue`, `Fields`, `encode`, `program`, `output_address`, `kMuxInput`, `kMuxConstant`, `kMacDph`.
  - Task 7 (`vertex_path.h`): `ClipVertex`, `clip_vertex_layout()`,
    `void hw_to_clip(const float hw[4], float width, float height, float zscale, float clip[4])` (ruling R7, with the
    1/16-pixel snap), `float depth_scale(const Device&)`; (`draw_stats.h`) `SkipReason`, `DrawStats`
    (`Device::stats`); (`draw_recorder.cpp`) `DrawSetup`, `prepare`, `begin_call`, `submit`, `skip`, `record_draw`,
    `record_immediate`; (`fixed_function.h`) `multiply`, `fixed_function_program(const Device&, DWORD fvf,
    rhi::ProgramKey&, rhi::VertexUniforms&)`, whose body this task rewrites.
  - Task 5: `frame()`, `pixel_key(const Device&, rhi::ProgramKey&)` (Task 7's `begin_call` runs it before the vertex
    half, so `fixed_function_program` reads the stages it left active), `kScreenSpaceOffset` (`default_state.h`),
    `render_state`, `stage_state`, `kRsLighting`, `kRsAmbient`, `kTssTexCoordIndex`, `kTssTextureTransformFlags`
    (`render_states.h`).
  - Task 2: `rhi::DrawCall`, `rhi::ProgramKey`, `rhi::VertexUniforms` (with `material_emissive[4]` and `ambient[4]`),
    `rhi::Viewport`, `rhi::FrameList::append`, `arena()`, `draws()`; the fixed vertex program's uniform meanings
    (`fixed.vs.hlsl`).
  - M3a: `StateBlock` (`vs_constants`, `viewport`, `transforms`, `material`, `lights`), `shadows()`,
    `kRenderStateBase`, `kTextureStateBase`, `kTextureStageStride`, `vertex_shader()`, `guest_address`,
    `new_in_pool`, `declaration_dwords`, `program_dwords`.
- Produces:
  ```cpp
  namespace xd3d8::detail {
  // shaders.h: VertexShaderRecord gains
  //   xshader::Program program; bool decoded = false; ShaderInputs inputs; bool inputs_ok = false;
  // declaration.h
  struct InputRegister { uint8_t reg = 0; uint8_t type = 0; uint16_t offset = 0; };
  struct ShaderInputs { InputRegister registers[16]; uint8_t count = 0; uint16_t size = 0; };
  bool parse_declaration(const std::vector<DWORD>& tokens, ShaderInputs& inputs, DWORD& bad_token);
  void fetch_inputs(const ShaderInputs& inputs, const uint8_t* vertex, xshader::VertexIn& in);
  // vertex_program.h
  void write_viewport_constants(Device& d);
  bool record_program_vertices(Device& d, const VertexShaderRecord& shader, const uint8_t* vertices, uint32_t stride,
                               uint32_t count, rhi::FrameList& frame, rhi::DrawCall& call, SkipReason& reason);
  // fixed_function.h: fixed_function_program keeps Task 7's signature and now also fills key.lighting,
  // CameraSpaceNormal texture sources, key.tex_matrix and every lighting and texture-matrix uniform.
  }
  ```

- [ ] **Step 1: Write the failing tests (declarations and vertex programs)**

Create `tests/xd3d8/test_declaration.cpp`:

```cpp
// Vertex-shader declarations: which stream bytes feed which input register (spec M3b §4.5 "Inputs"; facts §3, §4).
// Token layout: XDK 4134 D3DVSD (Cxbx XbD3D8Types.h X_D3DVSD_*): STREAM(s) = 0x20000000 | s,
// REG(r, type) = 0x40000000 | type << 16 | r, SKIP(n dwords) = 0x50000000 | n << 16,
// SKIPBYTES(n) = 0x58000000 | n << 16, END = 0xFFFFFFFF.
#include <doctest/doctest.h>

#include <cstring>
#include <vector>

#include "declaration.h"

using namespace xd3d8;
using xd3d8::detail::ShaderInputs;

namespace {

void check_register(const ShaderInputs& in, int i, int reg, int type, int offset) {
    CAPTURE(i);
    CHECK(int(in.registers[i].reg) == reg);
    CHECK(int(in.registers[i].type) == type);
    CHECK(int(in.registers[i].offset) == offset);
}

}  // namespace

TEST_CASE("parse_declaration lays out vs144's declaration") {
    // Survey §3: v0 = FLOAT3, v1 = FLOAT3, v2 = FLOAT2, 32 bytes.
    const std::vector<DWORD> tokens = {0x20000000, 0x40320000, 0x40320001, 0x40220002, 0xFFFFFFFF};
    ShaderInputs in;
    DWORD bad = 0;
    REQUIRE(detail::parse_declaration(tokens, in, bad));
    CHECK(in.count == 3);
    check_register(in, 0, 0, 0x32, 0);
    check_register(in, 1, 1, 0x32, 12);
    check_register(in, 2, 2, 0x22, 24);
    CHECK(in.size == 32);
}

TEST_CASE("parse_declaration lays out the 48-byte skinned declaration") {
    // Survey §3: v0 FLOAT3, v1 FLOAT1, v2 PBYTE4, v3 FLOAT3, v4 FLOAT2, v5 FLOAT2.
    const std::vector<DWORD> tokens = {0x20000000, 0x40320000, 0x40120001, 0x40440002,
                                       0x40320003, 0x40220004, 0x40220005, 0xFFFFFFFF};
    ShaderInputs in;
    DWORD bad = 0;
    REQUIRE(detail::parse_declaration(tokens, in, bad));
    CHECK(in.count == 6);
    check_register(in, 2, 2, 0x44, 16);   // 12 (FLOAT3) + 4 (FLOAT1)
    check_register(in, 5, 5, 0x22, 40);
    CHECK(in.size == 48);
}

TEST_CASE("parse_declaration honours SKIP and SKIPBYTES") {
    // FLOAT2 at 0, SKIP(2): +8 -> FLOAT1 at 16, SKIPBYTES(3): +3 -> PBYTE4 at 23.
    const std::vector<DWORD> tokens = {0x20000000, 0x40220000, 0x50020000, 0x40120001, 0x58030000, 0x40440002, 0xFFFFFFFF};
    ShaderInputs in;
    DWORD bad = 0;
    REQUIRE(detail::parse_declaration(tokens, in, bad));
    check_register(in, 1, 1, 0x12, 16);
    check_register(in, 2, 2, 0x44, 23);
    CHECK(in.size == 27);
}

TEST_CASE("parse_declaration refuses what xd3d8 cannot read, naming the token") {
    const struct {
        DWORD token;
        const char* what;
    } cases[] = {{0x40400000, "D3DCOLOR (0x40) data type"},
                 {0x40160000, "NORMPACKED3 (0x16) data type"},
                 {0x20000001, "stream 1"},
                 {0x82000000, "D3DVSD_CONST"},
                 {0x60000000, "tessellator token"},
                 {0x40320010, "register v16"}};
    for (const auto& k : cases) {
        CAPTURE(k.what);
        ShaderInputs in;
        DWORD bad = 0;
        CHECK_FALSE(detail::parse_declaration({0x20000000, k.token, 0xFFFFFFFF}, in, bad));
        CHECK(bad == k.token);
    }
}

TEST_CASE("fetch_inputs expands FLOAT1-4 with (0, 0, 1) and PBYTE4 as bytes / 255") {
    // Facts §4 "Inputs missing components"; PBYTE4 is normalised (facts §4, the arl proof).
    const std::vector<DWORD> tokens = {0x20000000, 0x40120000, 0x40220001, 0x40320002, 0x40420003, 0x40440004, 0xFFFFFFFF};
    ShaderInputs in;
    DWORD bad = 0;
    REQUIRE(detail::parse_declaration(tokens, in, bad));
    REQUIRE(in.size == 44);   // 4 + 8 + 12 + 16 + 4
    uint8_t vertex[44];
    const float floats[10] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    std::memcpy(vertex, floats, sizeof floats);
    const uint8_t bytes[4] = {0, 51, 255, 5};
    std::memcpy(vertex + 40, bytes, 4);
    xshader::VertexIn v;
    detail::fetch_inputs(in, vertex, v);
    CHECK(v.v[0][0] == 1.0f); CHECK(v.v[0][1] == 0.0f); CHECK(v.v[0][2] == 0.0f); CHECK(v.v[0][3] == 1.0f);
    CHECK(v.v[1][0] == 2.0f); CHECK(v.v[1][1] == 3.0f); CHECK(v.v[1][2] == 0.0f); CHECK(v.v[1][3] == 1.0f);
    CHECK(v.v[2][0] == 4.0f); CHECK(v.v[2][2] == 6.0f); CHECK(v.v[2][3] == 1.0f);
    CHECK(v.v[3][0] == 7.0f); CHECK(v.v[3][3] == 10.0f);
    CHECK(v.v[4][0] == 0.0f);
    CHECK(v.v[4][1] == 51.0f / 255.0f);
    CHECK(v.v[4][2] == 1.0f);
    CHECK(v.v[4][3] == 5.0f / 255.0f);
    CHECK(v.v[5][3] == 0.0f);   // undeclared registers are left alone
}
```

Create `tests/xd3d8/test_vertex_program.cpp`:

```cpp
// Draws with NV2A vertex programs (spec M3b §4.5): c[-38]/c[-37] from the viewport, decoding at CreateVertexShader,
// and the interpreted, pre-transformed vertices a draw records (rulings R5, R7).
#include <doctest/doctest.h>

#include <cstring>
#include <vector>

#include "../xshader/microcode_builder.h"
#include "d3d_fixture.h"
#include "frame_builder.h"
#include "shaders.h"
#include "vertex_program.h"

using namespace xd3d8;

namespace {

// vs144's declaration layout (survey §3): STREAM(0), v0 = FLOAT3, v1 = FLOAT3, v2 = FLOAT2, END; 32 bytes.
const DWORD kVs144Declaration[] = {0x20000000, 0x40320000, 0x40320001, 0x40220002, 0xFFFFFFFF};
// v0 = D3DCOLOR (0x40), a type xd3d8 does not read (facts §3: never used by the game).
const DWORD kColourDeclaration[] = {0x20000000, 0x40400000, 0xFFFFFFFF};
// A vertex state shader header (type 0x7378; facts §3), which decode() refuses.
const DWORD kStateShader[] = {0x00017378, 0, 0, 0, 1};

struct Vertex {
    float position[3];
    float normal[3];
    float uv[2];
};
static_assert(sizeof(Vertex) == 32, "the declaration's 32 bytes");

// Three vertices at object position (1, 2, 3) with different UVs; the vs144-like program puts (1, 2, 3) at window
// (400.53125, 120.53125), depth 8388607.5, clip w 8 (worked out in tests/xshader/test_interpreter.cpp).
const Vertex kVertices[3] = {{{1, 2, 3}, {0, 0, 1}, {0.25f, 0.75f}},
                             {{1, 2, 3}, {0, 0, 1}, {0.5f, 0.125f}},
                             {{1, 2, 3}, {0, 0, 1}, {1.0f, 1.0f}}};
const float kWindowPosition[4] = {400.53125f, 120.53125f, 8388607.5f, 8.0f};

void set_full_viewport() {
    const D3DVIEWPORT8 vp{0, 0, 640, 480, 0.0f, 1.0f};
    D3DDevice_SetViewport(&vp);
}

DWORD create_shader(const DWORD* declaration, const uint32_t* program) {
    DWORD handle = 0;
    REQUIRE(D3DDevice_CreateVertexShader(declaration, program, &handle, 0) == kS_OK);
    return handle;
}

DWORD create_vs144_like_shader() {
    const std::vector<uint32_t> program = xshader_test::vs144_like_program();
    const DWORD handle = create_shader(kVs144Declaration, program.data());
    for (const xshader_test::ConstantValue& k : xshader_test::vs144_like_constants()) {
        const float value[4] = {k.x, k.y, k.z, k.w};
        D3DDevice_SetVertexShaderConstant(k.reg, value, 1);
    }
    return handle;
}

const uint8_t* bytes(const Vertex* v) {
    return reinterpret_cast<const uint8_t*>(v);
}

}  // namespace

TEST_CASE("write_viewport_constants writes c[-38] and c[-37] for the 640x480 viewport") {
    D3dFixture f;
    create_jsrf_device();
    set_full_viewport();
    detail::Device& d = detail::device();
    detail::write_viewport_constants(d);
    // Facts §2 worked values (D24S8, no multisampling, screen-space offset 0.53125). Slots: register + 96.
    const float* scale = d.state.vs_constants[-38 + 96];
    const float* offset = d.state.vs_constants[-37 + 96];
    CHECK(scale[0] == 320.0f);
    CHECK(scale[1] == -240.0f);
    CHECK(scale[2] == 16777215.0f);
    CHECK(scale[3] == 0.0f);
    CHECK(offset[0] == 320.53125f);
    CHECK(offset[1] == 240.53125f);
    CHECK(offset[2] == 0.0f);
    CHECK(offset[3] == 0.0f);
}

TEST_CASE("write_viewport_constants follows the viewport's position, size and depth range") {
    D3dFixture f;
    create_jsrf_device();
    const D3DVIEWPORT8 vp{10, 20, 100, 50, 0.25f, 0.75f};
    D3DDevice_SetViewport(&vp);
    detail::Device& d = detail::device();
    detail::write_viewport_constants(d);
    const float* scale = d.state.vs_constants[-38 + 96];
    const float* offset = d.state.vs_constants[-37 + 96];
    CHECK(scale[0] == 50.0f);            // W/2
    CHECK(scale[1] == -25.0f);           // -H/2
    CHECK(scale[2] == 8388607.5f);       // (0.75 - 0.25) * 16777215
    CHECK(offset[0] == 60.53125f);       // 50 + 10 + 0.53125
    CHECK(offset[1] == 45.53125f);       // 25 + 20 + 0.53125
    CHECK(offset[2] == 4194303.75f);     // 0.25 * 16777215
}

TEST_CASE("CreateVertexShader decodes the program and reads the declaration") {
    D3dFixture f;
    create_jsrf_device();
    const DWORD handle = create_vs144_like_shader();
    const detail::VertexShaderRecord* rec = detail::vertex_shader(handle);
    REQUIRE(rec);
    CHECK(rec->decoded);
    CHECK(rec->program.code.size() == 12);
    CHECK(rec->inputs_ok);
    CHECK(rec->inputs.count == 3);
    CHECK(rec->inputs.size == 32);
}

TEST_CASE("CreateVertexShader records a program or declaration xd3d8 cannot use, with a warning") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    const DWORD state_shader = create_shader(kVs144Declaration, kStateShader);
    CHECK_FALSE(detail::vertex_shader(state_shader)->decoded);
    CHECK(count_log_lines_starting_with(
              "D3DDevice_CreateVertexShader: vertex program not decoded (program type 0x7378 is not supported") == 1);
    const std::vector<uint32_t> program = xshader_test::vs144_like_program();
    const DWORD colour = create_shader(kColourDeclaration, program.data());
    CHECK(detail::vertex_shader(colour)->decoded);
    CHECK_FALSE(detail::vertex_shader(colour)->inputs_ok);
    CHECK(count_log_lines_starting_with("D3DDevice_CreateVertexShader: a declaration token xd3d8 cannot read") == 1);
}

TEST_CASE("record_program_vertices interprets every vertex into pre-transformed ClipVertex values") {
    D3dFixture f;
    create_jsrf_device();
    set_full_viewport();
    const DWORD handle = create_vs144_like_shader();
    rhi::FrameList frame;
    rhi::DrawCall call;
    detail::SkipReason reason = detail::SkipReason::Vsh;
    REQUIRE(detail::record_program_vertices(detail::device(), *detail::vertex_shader(handle), bytes(kVertices), 32, 3,
                                            frame, call, reason));
    CHECK(call.program.vertex == rhi::VertexMode::PreTransformed);
    CHECK_FALSE(call.program.lighting);
    CHECK(call.program.tex_source[0] == rhi::TexSource::UV0);
    CHECK(call.program.tex_source[1] == rhi::TexSource::UV1);
    CHECK(call.layout == detail::clip_vertex_layout());
    CHECK(call.viewport.x == 0.0f);   // ruling R7: the full surface, depth 0..1
    CHECK(call.viewport.y == 0.0f);
    CHECK(call.viewport.width == 640.0f);
    CHECK(call.viewport.height == 480.0f);
    CHECK(call.viewport.min_z == 0.0f);
    CHECK(call.viewport.max_z == 1.0f);
    REQUIRE(call.vertices.size == 3 * sizeof(detail::ClipVertex));

    detail::ClipVertex out[3];
    std::memcpy(out, frame.arena().data() + call.vertices.offset, sizeof out);
    // Ruling R7 takes the program's window position to clip space; hw_to_clip itself is Task 7's (and tested there).
    float expected[4];
    detail::hw_to_clip(kWindowPosition, 640.0f, 480.0f, 16777215.0f, expected);
    for (int k = 0; k < 4; ++k) CHECK(out[0].position[k] == expected[k]);
    CHECK(out[0].diffuse[0] == 0.5f);   // oD0 = c1 = (0.5, 0.25, 1, 0.75)
    CHECK(out[0].diffuse[3] == 0.75f);
    CHECK(out[0].specular[0] == 0.0f);  // oD1 never written: the NV2A's (0, 0, 0, 1)
    CHECK(out[0].specular[3] == 1.0f);
    CHECK(out[0].uv0[0] == 0.25f);      // oT0.xy = v2
    CHECK(out[0].uv0[1] == 0.75f);
    CHECK(out[1].uv0[0] == 0.5f);       // each vertex is its own run
    CHECK(out[1].uv0[1] == 0.125f);
    CHECK(out[0].uv1[0] == 0.0f);       // oT1 never written
    // The call wrote the viewport constants it used.
    CHECK(detail::device().state.vs_constants[-38 + 96][0] == 320.0f);
}

TEST_CASE("record_program_vertices skips what it cannot run, with the reason") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    set_full_viewport();
    const std::vector<uint32_t> vs144 = xshader_test::vs144_like_program();
    rhi::FrameList frame;
    rhi::DrawCall call;
    detail::SkipReason reason = detail::SkipReason::State;

    const DWORD undecoded = create_shader(kVs144Declaration, kStateShader);
    CHECK_FALSE(detail::record_program_vertices(detail::device(), *detail::vertex_shader(undecoded), bytes(kVertices),
                                                32, 3, frame, call, reason));
    CHECK(reason == detail::SkipReason::Vsh);

    const DWORD colour = create_shader(kColourDeclaration, vs144.data());
    CHECK_FALSE(detail::record_program_vertices(detail::device(), *detail::vertex_shader(colour), bytes(kVertices), 32,
                                                3, frame, call, reason));
    CHECK(reason == detail::SkipReason::Decl);

    const DWORD good = create_shader(kVs144Declaration, vs144.data());
    CHECK_FALSE(detail::record_program_vertices(detail::device(), *detail::vertex_shader(good), bytes(kVertices), 16,
                                                3, frame, call, reason));   // stride 16 < the declaration's 32 bytes
    CHECK(reason == detail::SkipReason::Decl);
    CHECK(count_log_lines_starting_with("D3DDevice_SetStreamSource: stream stride shorter than") == 1);

    // dph decodes but the interpreter refuses it (facts amendment 5).
    xshader_test::Fields dph;
    dph.mac = xshader_test::kMacDph;
    dph.a_mux = xshader_test::kMuxInput;
    dph.b_mux = xshader_test::kMuxConstant;
    dph.out_mask = 0xF;
    dph.out_address = xshader_test::output_address(0);
    dph.final = 1;
    const std::vector<uint32_t> dph_program = xshader_test::program({xshader_test::encode(dph)});
    const DWORD refused = create_shader(kVs144Declaration, dph_program.data());
    CHECK(detail::vertex_shader(refused)->decoded);
    CHECK_FALSE(detail::record_program_vertices(detail::device(), *detail::vertex_shader(refused), bytes(kVertices), 32,
                                                3, frame, call, reason));
    CHECK(reason == detail::SkipReason::Vsh);
    CHECK(count_log_lines_starting_with("xshader::run: the vertex program uses dph") == 1);
    CHECK(frame.arena().empty());   // nothing was recorded by a skipped draw
}

TEST_CASE("DrawVertices with a vertex shader records one pre-transformed draw and no skip") {
    D3dFixture f;
    create_jsrf_device();
    set_full_viewport();
    const DWORD handle = create_vs144_like_shader();
    D3DVertexBuffer* vb = nullptr;
    REQUIRE(D3DDevice_CreateVertexBuffer(UINT(sizeof kVertices), 0, 0, 0, &vb) == kS_OK);
    BYTE* data = nullptr;
    REQUIRE(D3DVertexBuffer_Lock(vb, 0, 0, &data, 0) == kS_OK);
    std::memcpy(data, kVertices, sizeof kVertices);
    D3DDevice_SetStreamSource(0, vb, UINT(sizeof(Vertex)));
    D3DDevice_SetVertexShader(handle);
    D3DDevice_DrawVertices(5 /*TRIANGLELIST*/, 0, 3);

    const detail::Device& d = detail::device();
    CHECK(d.stats.executed == 1);
    for (size_t reason = 0; reason < size_t(detail::SkipReason::kCount); ++reason) CHECK(d.stats.skipped[reason] == 0);
    const rhi::FrameList& frame = detail::frame();
    REQUIRE(frame.draws().size() == 1);
    const rhi::DrawCall& call = frame.draws()[0];
    CHECK(call.program.vertex == rhi::VertexMode::PreTransformed);
    CHECK(call.count == 3);
    detail::ClipVertex first;
    std::memcpy(&first, frame.arena().data() + call.vertices.offset, sizeof first);
    float expected[4];
    detail::hw_to_clip(kWindowPosition, 640.0f, 480.0f, 16777215.0f, expected);
    for (int k = 0; k < 4; ++k) CHECK(first.position[k] == expected[k]);
}
```

In `tests/CMakeLists.txt`, the xd3d8 `target_sources` list (as Task 7 left it) gains a line at its end:

```cmake
target_sources(jsrf_tests PRIVATE xd3d8/test_types.cpp xd3d8/test_vblank.cpp xd3d8/test_device.cpp
  xd3d8/test_present.cpp xd3d8/test_replacements.cpp xd3d8/test_resources.cpp xd3d8/test_targets.cpp
  xd3d8/test_state.cpp xd3d8/test_shaders.cpp xd3d8/test_draws.cpp
  xd3d8/test_default_state.cpp xd3d8/test_draw_state.cpp xd3d8/test_frame_builder.cpp xd3d8/test_texture_cache.cpp
  xd3d8/test_vertex_path.cpp xd3d8/test_draw_recording.cpp
  xd3d8/test_declaration.cpp xd3d8/test_vertex_program.cpp)
```

- [ ] **Step 2: Run them and see them fail**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```

Expected: `Cannot open include file: 'declaration.h'` and `'vertex_program.h'`.

- [ ] **Step 3: Implement declarations, decoding at CreateVertexShader, and `record_program_vertices`**

Create `libs/xd3d8/src/declaration.h`:

```cpp
#pragma once
// Vertex-shader declarations (spec M3b §4.5 "Inputs"): which bytes of a stream-0 vertex feed which input register
// v0-v15, and how they expand to four floats.
#include <xshader/xshader.h>

#include <cstdint>
#include <vector>

#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

struct InputRegister {
    uint8_t reg = 0;       // v0-v15
    uint8_t type = 0;      // D3DVSDT: 0x12, 0x22, 0x32, 0x42 = FLOAT1-4, 0x44 = PBYTE4 (facts §3)
    uint16_t offset = 0;   // bytes from the start of the vertex
};

struct ShaderInputs {
    InputRegister registers[16];
    uint8_t count = 0;
    uint16_t size = 0;     // bytes the declaration spans; a stream stride shorter than this cannot feed it
};

// Reads a D3DVSD token list (up to D3DVSD_END). False, with `bad_token` set to the first token xd3d8 cannot read: a
// stream other than 0 or a tessellator stream, a tessellator, constant or extension token, a register past v15, or a
// data type other than FLOAT1-4 and PBYTE4 (the only ones the game's 154 declarations use; facts §3).
bool parse_declaration(const std::vector<DWORD>& tokens, ShaderInputs& inputs, DWORD& bad_token);

// Fills the declared registers of `in` from one vertex's bytes: FLOATn padded with (0, 0, 1) to (x, 0, 0, 1),
// (x, y, 0, 1), (x, y, z, 1); PBYTE4 as the four bytes / 255 in memory order (facts §4). Other registers are left as
// they are.
void fetch_inputs(const ShaderInputs& inputs, const uint8_t* vertex, xshader::VertexIn& in);

}  // namespace xd3d8::detail
```

Create `libs/xd3d8/src/declaration.cpp`:

```cpp
// D3DVSD declarations. Token layout (XDK 4134; Cxbx XbD3D8Types.h X_D3DVSD_*, and the walk of 0x0018FCF0):
//  * bits 29-31 are the token type: 0 NOP, 1 STREAM, 2 STREAMDATA, 3 TESSELLATOR, 4 CONSTMEM, 5 EXT, 7 END (all ones);
//  * STREAM: the stream number in bits 0-3; bit 28 marks a tessellator stream;
//  * STREAMDATA: a register (data type in bits 16-23, register in bits 0-4), or with bit 28 set a skip of bits 16-19
//    dwords, or bytes when bit 27 is set too (D3DVSD_SKIPBYTES). Offsets accumulate in token order.
#include "declaration.h"

#include <cstring>

namespace xd3d8::detail {
namespace {

constexpr DWORD kTokenTypeShift = 29;
constexpr DWORD kTokenNop = 0, kTokenStream = 1, kTokenStreamData = 2;
constexpr DWORD kEnd = 0xFFFFFFFF;
constexpr DWORD kSkipFlag = 0x10000000;        // STREAMDATA: a skip; STREAM: a tessellator stream
constexpr DWORD kSkipBytesFlag = 0x08000000;   // with kSkipFlag: the count is bytes, not dwords
constexpr DWORD kStreamNumberMask = 0xF;
constexpr DWORD kRegisterMask = 0x1F;
constexpr DWORD kInputRegisters = 16;          // v0-v15
// D3DVSDT data types (facts §3; Cxbx X_D3DVSDT_*). For FLOATn the float count is the high nibble.
constexpr DWORD kFloat1 = 0x12, kFloat2 = 0x22, kFloat3 = 0x32, kFloat4 = 0x42, kPByte4 = 0x44;

uint16_t type_size(DWORD type) {
    switch (type) {
    case kFloat1: return 4;
    case kFloat2: return 8;
    case kFloat3: return 12;
    case kFloat4: return 16;
    case kPByte4: return 4;
    default: return 0;   // not readable by xd3d8
    }
}

}  // namespace

bool parse_declaration(const std::vector<DWORD>& tokens, ShaderInputs& inputs, DWORD& bad_token) {
    inputs = ShaderInputs{};
    uint32_t offset = 0;
    for (const DWORD token : tokens) {
        if (token == kEnd) break;
        const DWORD type = token >> kTokenTypeShift;
        if (type == kTokenNop && token == 0) continue;
        if (type == kTokenStream && (token & kStreamNumberMask) == 0 && (token & kSkipFlag) == 0) continue;
        if (type == kTokenStreamData && (token & kSkipFlag) != 0) {
            const DWORD count = (token >> 16) & 0xF;
            offset += (token & kSkipBytesFlag) != 0 ? count : count * 4;
            continue;
        }
        if (type == kTokenStreamData) {
            const DWORD reg = token & kRegisterMask;
            const uint16_t size = type_size((token >> 16) & 0xFF);
            if (size != 0 && reg < kInputRegisters && inputs.count < kInputRegisters) {
                inputs.registers[inputs.count++] = {uint8_t(reg), uint8_t((token >> 16) & 0xFF), uint16_t(offset)};
                offset += size;
                continue;
            }
        }
        bad_token = token;   // anything else: another stream, tessellator, constants, extensions, an unread type
        return false;
    }
    inputs.size = uint16_t(offset);
    return true;
}

void fetch_inputs(const ShaderInputs& inputs, const uint8_t* vertex, xshader::VertexIn& in) {
    for (uint8_t i = 0; i < inputs.count; ++i) {
        const InputRegister& r = inputs.registers[i];
        const uint8_t* src = vertex + r.offset;
        float* dst = in.v[r.reg];
        if (r.type == kPByte4) {
            for (int k = 0; k < 4; ++k) dst[k] = float(src[k]) / 255.0f;
            continue;
        }
        dst[0] = 0.0f;
        dst[1] = 0.0f;
        dst[2] = 0.0f;
        dst[3] = 1.0f;
        std::memcpy(dst, src, size_t(r.type >> 4) * sizeof(float));   // FLOATn: n floats over the (0, 0, 0, 1) pad
    }
}

}  // namespace xd3d8::detail
```

In `libs/xd3d8/src/shaders.h`, add the includes and the record fields:

```cpp
#include <xshader/xshader.h>

#include "declaration.h"
```

```cpp
struct VertexShaderRecord {
    std::vector<DWORD> declaration;   // D3DVSD tokens up to and including D3DVSD_END (0xFFFFFFFF)
    std::vector<DWORD> microcode;     // the XVS program, header included
    DWORD usage = 0;
    // Decoded once, at CreateVertexShader (spec M3b §4.5 "Decoder"). decoded = false: draws skip with "vsh".
    xshader::Program program;
    bool decoded = false;
    // The declaration's stream-0 registers. inputs_ok = false: draws skip with "decl".
    ShaderInputs inputs;
    bool inputs_ok = false;
};
```

In `libs/xd3d8/src/shaders.cpp` (its header-type comment was already corrected by Task 1), add `#include <string>`
and `#include <xshader/xshader.h>` to the includes, and replace the body of `D3DDevice_CreateVertexShader` up to
`rec->usage = Usage;` with:

```cpp
    auto* rec = detail::new_in_pool<detail::VertexShaderRecord>();
    if (!rec) return kOutOfMemory;
    if (pDeclaration) {
        rec->declaration.assign(pDeclaration, pDeclaration + detail::declaration_dwords(pDeclaration));
        DWORD bad_token = 0;
        rec->inputs_ok = detail::parse_declaration(rec->declaration, rec->inputs, bad_token);
        if (!rec->inputs_ok)
            xkrnl::warn_once("D3DDevice_CreateVertexShader", bad_token,
                             "a declaration token xd3d8 cannot read (it reads stream 0 with FLOAT1-4 and PBYTE4); draws "
                             "with this shader are skipped (decl)");
    }
    if (pFunction) {
        rec->microcode.assign(pFunction, pFunction + detail::program_dwords(pFunction));
        // Spec M3b §4.5: decoded once here, kept in the record, interpreted at each draw.
        std::string err;
        rec->decoded = xshader::decode(rec->microcode.data(), rec->microcode.size(), rec->program, err);
        if (!rec->decoded) {
            const std::string what = "vertex program not decoded (" + err + "); draws with this shader are skipped (vsh)";
            xkrnl::warn_once("D3DDevice_CreateVertexShader", rec->microcode[0], what.c_str());
        }
    }
    rec->usage = Usage;
```

Create `libs/xd3d8/src/vertex_program.h`:

```cpp
#pragma once
// Draws with an NV2A vertex program (spec M3b §4.5, M3b-D2): the program runs on the CPU (xshader) once per vertex of
// the draw's used range, and the results go to the GPU as pre-transformed ClipVertex values (rulings R5, R7).
#include <rhi/rhi.h>

#include <cstdint>

#include "device.h"
#include "draw_stats.h"
#include "shaders.h"
#include "vertex_path.h"

namespace xd3d8::detail {

// c[-38] and c[-37], the NV2A viewport scale and offset registers (XFCTX_VPSCL 0x3A, XFCTX_VPOFF 0x3B; facts §2), into
// d.state.vs_constants[58] and [59], as FUN_0018F3B0 computes them for a program from the viewport SetViewport stored:
//   c[-38] = (W/2, -H/2, (MaxZ - MinZ) * zscale, 0)
//   c[-37] = (X + W/2 + 0.53125, Y + H/2 + 0.53125, MinZ * zscale, 0)
// with zscale = depth_scale(d) (vertex_path.h) and 0.53125 = kScreenSpaceOffset (default_state.h); anti-aliasing
// scales 1 and no -0.5: D3DMULTISAMPLE_NONE and MULTISAMPLEMODE never set (facts §2 "Inputs for this game"). The game
// never writes negative constants itself (facts §8 item 10), so overwriting them at each draw is safe.
void write_viewport_constants(Device& d);

// The vertex half of a draw that uses vertex shader `shader`: writes c[-38]/c[-37], runs the program once per vertex
// of the draw's used range (`count` vertices from `vertices`, `stride` bytes apart; the caller has bounds-checked the
// range), appends the ClipVertex results to `frame`'s arena, and sets call.vertices, call.layout, call.viewport (the
// full surface, ruling R7) and the vertex fields of call.program (PreTransformed; stage n samples oTn). Nothing else of
// `call` is touched. False with `reason` set when the draw must be skipped: Vsh (program not decoded, or an opcode the
// interpreter lacks) or Decl (declaration not readable, or longer than the stride); each cause is warned once.
bool record_program_vertices(Device& d, const VertexShaderRecord& shader, const uint8_t* vertices, uint32_t stride,
                             uint32_t count, rhi::FrameList& frame, rhi::DrawCall& call, SkipReason& reason);

}  // namespace xd3d8::detail
```

Create `libs/xd3d8/src/vertex_program.cpp`:

```cpp
// Draws with NV2A vertex programs (spec M3b §4.5): constants, interpretation, back to clip space.
#include "vertex_program.h"

#include <xkrnl/log.h>
#include <xshader/xshader.h>

#include <cstring>
#include <string>
#include <vector>

#include "declaration.h"
#include "default_state.h"
#include "guest_ptr.h"

namespace xd3d8::detail {
namespace {

constexpr int kConstantBias = 96;                          // c[-96..95] at index register + 96 (shaders.cpp)
constexpr int kViewportScaleSlot = -38 + kConstantBias;    // 58 = XFCTX_VPSCL (xemu nv2a_regs.h; facts §2)
constexpr int kViewportOffsetSlot = -37 + kConstantBias;   // 59 = XFCTX_VPOFF

// One interpreted vertex in the GPU's pre-transformed format. After the XDK fix-up, oPos.xyz are NV2A window
// coordinates and oPos.w the clip-space w (facts §2: the tail never writes w); xemu clamps w away from 0 and infinity
// before using it (vsh-prog.c tail, clampAwayZeroInf), then ruling R7's hw_to_clip maps the window coordinates on the
// full 640x480 surface. The NV2A samples texture stage n from oTn, so oT0/oT1 become uv0/uv1; .xy only (the game's
// programs write w = 1 or leave it at 1; projected texture coordinates are not modelled).
void to_clip_vertex(const xshader::VertexOut& o, float width, float height, float zscale, ClipVertex& v) {
    const float hw[4] = {o.pos[0], o.pos[1], o.pos[2], xshader::clamp_away_zero_inf(o.pos[3])};
    hw_to_clip(hw, width, height, zscale, v.position);
    std::memcpy(v.diffuse, o.d0, sizeof v.diffuse);     // already clamped to [0, 1] by the interpreter
    std::memcpy(v.specular, o.d1, sizeof v.specular);
    v.uv0[0] = o.t[0][0];
    v.uv0[1] = o.t[0][1];
    v.uv1[0] = o.t[1][0];
    v.uv1[1] = o.t[1][1];
}

}  // namespace

void write_viewport_constants(Device& d) {
    if (d.params.MultiSampleType != kMultisampleNone)
        xkrnl::warn_once("write_viewport_constants", d.params.MultiSampleType,
                         "multisampling: c[-38]/c[-37] assume anti-aliasing scales of 1");
    const D3DVIEWPORT8& vp = d.state.viewport;
    const float zscale = depth_scale(d);   // vertex_path.h
    // FUN_0018F3B0, program branch (facts §2): sx = W * 0.5, sy = H * -0.5, offset = (X, Y) + screen-space offset.
    const float sx = float(vp.Width) * 0.5f;
    const float sy = float(vp.Height) * -0.5f;
    const float ox = float(vp.X) + kScreenSpaceOffset;
    const float oy = float(vp.Y) + kScreenSpaceOffset;
    float* scale = d.state.vs_constants[kViewportScaleSlot];
    scale[0] = sx;
    scale[1] = sy;
    scale[2] = (vp.MaxZ - vp.MinZ) * zscale;
    scale[3] = 0.0f;
    float* offset = d.state.vs_constants[kViewportOffsetSlot];
    offset[0] = sx + ox;
    offset[1] = -sy + oy;
    offset[2] = vp.MinZ * zscale;
    offset[3] = 0.0f;
}

bool record_program_vertices(Device& d, const VertexShaderRecord& shader, const uint8_t* vertices, uint32_t stride,
                             uint32_t count, rhi::FrameList& frame, rhi::DrawCall& call, SkipReason& reason) {
    if (!shader.decoded) {   // CreateVertexShader warned once with the decoder's reason
        reason = SkipReason::Vsh;
        return false;
    }
    if (!shader.inputs_ok) {   // likewise for the declaration
        reason = SkipReason::Decl;
        return false;
    }
    if (shader.inputs.size > stride) {
        xkrnl::warn_once("D3DDevice_SetStreamSource", stride,
                         "stream stride shorter than the vertex shader's declaration; draws with it are skipped (decl)");
        reason = SkipReason::Decl;
        return false;
    }
    write_viewport_constants(d);
    const float width = float(d.params.BackBufferWidth);
    const float height = float(d.params.BackBufferHeight);
    const float zscale = depth_scale(d);

    std::vector<ClipVertex> clip(count);
    xshader::VertexIn in;
    xshader::VertexOut out;
    for (uint32_t i = 0; i < count; ++i) {
        fetch_inputs(shader.inputs, vertices + size_t(i) * stride, in);
        const char* unsupported = "";
        if (!xshader::run(shader.program, d.state.vs_constants, in, out, &unsupported)) {
            const std::string what = std::string("the vertex program uses ") + unsupported +
                                     ", which the interpreter does not implement; draws with it are skipped (vsh)";
            xkrnl::warn_once("xshader::run", guest_address(&shader), what.c_str());
            reason = SkipReason::Vsh;
            return false;
        }
        to_clip_vertex(out, width, height, zscale, clip[i]);
    }

    call.vertices = frame.append(clip.data(), clip.size() * sizeof(ClipVertex));
    call.layout = clip_vertex_layout();
    call.viewport = rhi::Viewport{0.0f, 0.0f, width, height, 0.0f, 1.0f};
    call.program.vertex = rhi::VertexMode::PreTransformed;
    call.program.lighting = false;
    call.program.tex_source[0] = rhi::TexSource::UV0;   // oT0
    call.program.tex_source[1] = rhi::TexSource::UV1;   // oT1
    call.program.tex_matrix[0] = false;
    call.program.tex_matrix[1] = false;
    return true;
}

}  // namespace xd3d8::detail
```

In `libs/xd3d8/CMakeLists.txt`, add `src/declaration.cpp` and `src/vertex_program.cpp` to `add_library(xd3d8 ...)`, and
add `xshader` to its `target_link_libraries(xd3d8 PUBLIC ...)` line (PUBLIC: `shaders.h` holds an `xshader::Program`).

- [ ] **Step 4: Route programmable draws through it (`draw_recorder.cpp`)**

Task 7's `prepare` skips every draw whose `SetVertexShader` value is a handle (bit 0) with reason "vsh". A handle now
leads to its record and the program path; only a handle xd3d8 never issued is still skipped with "vsh". Everything
else of Task 7's assembly stays: `begin_call` (pipeline state, and `pixel_key`, which keeps the approximated key for
pixel-shader handles), the "range" check, the rebased indices and the primitive, and `submit` (texture bindings).
Edit `libs/xd3d8/src/draw_recorder.cpp` as follows.

Add `#include "shaders.h"` after `#include "render_states.h"`, and `#include "vertex_program.h"` after
`#include "vertex_path.h"`.

In `struct DrawSetup`, add a member after `FvfInfo fvf;`:

```cpp
    const VertexShaderRecord* program = nullptr;   // a vertex-program draw (spec M3b §4.5); null for an FVF draw
```

In `prepare`, replace:

```cpp
    if (d.state.vertex_shader & kVertexShaderHandleBit) {
        xkrnl::warn_once("draw", 0, "a vertex-program draw; skipped until the vertex-program path (reason vsh)");
        skip(d, SkipReason::Vsh);
        return false;
    }
    if (!fvf_info(d.state.vertex_shader, s.fvf)) {
        skip(d, SkipReason::Fvf);
        return false;
    }
```

with:

```cpp
    if (d.state.vertex_shader & kVertexShaderHandleBit) {
        // A vertex program (spec M3b §4.5). vertex_shader() warns once itself about a handle xd3d8 never issued. The
        // FvfInfo stays empty (stride 0), so record_draw's range check uses the stream stride alone.
        s.program = vertex_shader(d.state.vertex_shader);
        if (!s.program) {
            xkrnl::warn_once("draw", 0, "a vertex-program draw whose handle xd3d8 did not issue; skipped (reason vsh)");
            skip(d, SkipReason::Vsh);
            return false;
        }
    } else if (!fvf_info(d.state.vertex_shader, s.fvf)) {
        skip(d, SkipReason::Fvf);
        return false;
    }
```

In `record_draw`, replace:

```cpp
    const uint8_t* first = r.source.base + size_t(lo) * stride;
    if (s.fvf.xyzrhw) {
```

with:

```cpp
    const uint8_t* first = r.source.base + size_t(lo) * stride;
    if (s.program) {
        // Spec M3b §4.5: the program runs on the CPU over the used range, already bounds-checked above; the result is
        // pre-transformed (rulings R5, R7). Nothing is recorded before it succeeds, so a skip leaves the frame as it was.
        SkipReason reason = SkipReason::Vsh;
        if (!record_program_vertices(d, *s.program, first, stride, uint32_t(vertex_count), frame(), call, reason)) {
            skip(d, reason);
            return;
        }
    } else if (s.fvf.xyzrhw) {
```

In `record_immediate`, insert after `if (!prepare(d, d.immediate.primitive, s)) return;`:

```cpp
    if (s.program) {
        xkrnl::warn_once("D3DDevice_End", d.state.vertex_shader,
                         "Begin/End with a vertex program is not drawn (the game uses FVF 0x1C4 only); skipped (reason vsh)");
        skip(d, SkipReason::Vsh);
        return;
    }
```

Task 7's tests keep passing: "draws the design cannot render ..." and "Swap logs the d3d: draws line ..." use a handle
xd3d8 never issued, which is still skipped with "vsh" and a `draw: a vertex-program draw ...` warning.

- [ ] **Step 5: Run the tests and see them pass**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug
```

Focused run while iterating:

```powershell
& "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_tests.exe" --test-case="*parse_declaration*,*fetch_inputs*,*write_viewport_constants*,*depth_scale*,*CreateVertexShader*,*record_program_vertices*,*DrawVertices with a vertex shader*"
```

Expected: everything passes on both presets (including M3a's `test_shaders.cpp`, whose junk program now also logs a
decode warning but is still stored), warning-free.

- [ ] **Step 6: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xd3d8/src/declaration.h libs/xd3d8/src/declaration.cpp libs/xd3d8/src/vertex_program.h libs/xd3d8/src/vertex_program.cpp libs/xd3d8/src/shaders.h libs/xd3d8/src/shaders.cpp libs/xd3d8/src/draw_recorder.cpp libs/xd3d8/CMakeLists.txt tests/xd3d8/test_declaration.cpp tests/xd3d8/test_vertex_program.cpp tests/CMakeLists.txt
git -c user.email="jaylon@kobo.io" commit -m "xd3d8: vertex-program draws through the xshader interpreter" -m "CreateVertexShader decodes the program and reads the declaration (stream 0; FLOAT1-4 padded with (0,0,1), PBYTE4 as bytes/255) into the record; either failure warns once and the shader's draws skip with vsh or decl. At each draw, c[-38]/c[-37] are written from the viewport (640x480: (320,-240,16777215,0), (320.53125,240.53125,0,0); facts §2), the program runs once per vertex of the used range, and oPos (window coordinates, clip w clamped as xemu does) goes through ruling R7's hw_to_clip into ClipVertex values drawn pre-transformed on the full surface; oD0/oD1/oT0/oT1 become diffuse/specular/uv0/uv1. Task 7's vsh skip now applies only to a handle xd3d8 never issued (and to Begin/End with a program, which the game never uses)." -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

- [ ] **Step 7: Write the failing test (fixed-function vertex state)**

Create `tests/xd3d8/test_fixed_function.cpp`:

```cpp
// The vertex half of fixed-function draws (spec M3b §4.4): transforms, texture-coordinate sources and matrices, and
// lighting. Each test sets every state it reads, so it does not depend on the default-state task's values.
#include <doctest/doctest.h>

#include <initializer_list>

#include "d3d_fixture.h"
#include "fixed_function.h"
#include "frame_builder.h"
#include "shadows.h"

using namespace xd3d8;

namespace {

// FVFs (facts §6; survey §2.2).
constexpr DWORD kFvfXyzNormalTex1 = 0x112;
constexpr DWORD kFvfXyzTex2 = 0x202;            // the city: two UV sets
constexpr DWORD kFvfXyzTex1 = 0x102;            // no normal
constexpr DWORD kFvfXyzDiffuseSpecTex1 = 0x1C2; // the sky: one UV set
constexpr DWORD kFvfXyzRhwDiffuseSpecTex1 = 0x1C4;
// State numbers (facts §5, §7).
constexpr DWORD kLighting = 92, kAmbient = 105, kTextureTransformFlags = 21;

void set_render_state(DWORD state, DWORD value) {
    detail::shadows().write(detail::kRenderStateBase + state * 4, value);
}
void set_stage_state(DWORD stage, DWORD state, DWORD value) {
    detail::shadows().write(detail::kTextureStateBase + stage * detail::kTextureStageStride + state * 4, value);
}
D3DMATRIX matrix(std::initializer_list<float> rows) {
    D3DMATRIX m{};
    int i = 0;
    for (float value : rows) {
        m.m[i / 4][i % 4] = value;
        ++i;
    }
    return m;
}
const D3DMATRIX kIdentity = matrix({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});

// Lighting off, stages 0 and 1 on their own UV set with no texture transform, identity transforms: then each test
// changes only what it checks.
void baseline() {
    set_render_state(kLighting, 0);
    set_render_state(kAmbient, 0);
    for (DWORD stage = 0; stage < 2; ++stage) {
        D3DDevice_SetTextureState_TexCoordIndex(stage, stage);
        set_stage_state(stage, kTextureTransformFlags, 0);
    }
    for (DWORD t : {0u, 1u, 2u, 3u, 6u}) D3DDevice_SetTransform(t, &kIdentity);
}

// A key whose pixel stages 0 and 1 are active, as pixel_key() leaves it for a two-texture draw.
rhi::ProgramKey two_active_stages() {
    rhi::ProgramKey key;
    key.stages[0].color_op = rhi::StageOp::Modulate;
    key.stages[1].color_op = rhi::StageOp::Modulate;
    return key;
}

void check_row(const float* m, int row, float a, float b, float c, float d) {
    CAPTURE(row);
    CHECK(m[row * 4 + 0] == a);
    CHECK(m[row * 4 + 1] == b);
    CHECK(m[row * 4 + 2] == c);
    CHECK(m[row * 4 + 3] == d);
}

}  // namespace

TEST_CASE("world_view_proj is WORLD0 x VIEW x PROJECTION and world_view is WORLD0 x VIEW") {
    D3dFixture f;
    create_jsrf_device();
    baseline();
    const D3DMATRIX world = matrix({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 2, 3, 1});      // translate (1, 2, 3)
    const D3DMATRIX view = matrix({2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1});       // scale 2
    const D3DMATRIX projection = matrix({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0.5f, 1, 0, 0, -0.5f, 0});
    D3DDevice_SetTransform(6, &world);
    D3DDevice_SetTransform(0, &view);
    D3DDevice_SetTransform(1, &projection);
    rhi::ProgramKey key = two_active_stages();
    rhi::VertexUniforms u{};
    detail::fixed_function_program(detail::device(), kFvfXyzNormalTex1, key, u);
    CHECK(key.vertex == rhi::VertexMode::FixedFunction);
    // WV = W x V (row vectors: world first): diag 2, translation (1, 2, 3) * 2 = (2, 4, 6).
    check_row(u.world_view, 0, 2, 0, 0, 0);
    check_row(u.world_view, 3, 2, 4, 6, 1);
    // WVP = WV x P: row 2 = 2 * P row 2 = (0, 0, 1, 2); row 3 = 2 P0 + 4 P1 + 6 P2 + P3 = (2, 4, 3 - 0.5, 6 + 0).
    check_row(u.world_view_proj, 0, 2, 0, 0, 0);
    check_row(u.world_view_proj, 1, 0, 2, 0, 0);
    check_row(u.world_view_proj, 2, 0, 0, 1, 2);
    check_row(u.world_view_proj, 3, 2, 4, 2.5f, 6);
}

TEST_CASE("lighting takes the material, AMBIENT and the first enabled directional light in camera space") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    baseline();
    set_render_state(kLighting, 1);
    set_render_state(kAmbient, 0x00FF8000);   // D3DCOLOR: R 1, G 128/255, B 0
    D3DMATERIAL8 material{};
    material.Diffuse = {0.5f, 0.5f, 0.5f, 0.8f};
    material.Ambient = {1.0f, 0.5f, 0.25f, 1.0f};
    material.Emissive = {0.1f, 0.2f, 0.3f, 0.0f};
    D3DDevice_SetMaterial(&material);
    // VIEW = a 90-degree turn about y (row vectors): rows (0, 0, -1), (0, 1, 0), (1, 0, 0).
    const D3DMATRIX view = matrix({0, 0, -1, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1});
    D3DDevice_SetTransform(0, &view);
    D3DLIGHT8 sun{};
    sun.Type = 3;   // D3DLIGHT_DIRECTIONAL
    sun.Diffuse = {1.0f, 0.5f, 0.25f, 1.0f};
    sun.Ambient = {0.2f, 0.2f, 0.2f, 1.0f};
    sun.Direction = {0.0f, 0.0f, 2.0f};
    D3DDevice_SetLight(0, &sun);
    D3DDevice_LightEnable(0, 1);
    D3DLIGHT8 point{};
    point.Type = 1;   // D3DLIGHT_POINT: not drawn
    D3DDevice_SetLight(1, &point);
    D3DDevice_LightEnable(1, 1);
    D3DDevice_SetLight(2, &sun);   // a second directional light: not drawn
    D3DDevice_LightEnable(2, 1);

    rhi::ProgramKey key = two_active_stages();
    rhi::VertexUniforms u{};
    detail::fixed_function_program(detail::device(), kFvfXyzNormalTex1, key, u);
    CHECK(key.lighting);
    // (0, 0, 2) x VIEW = 2 * row 2 = (2, 0, 0), normalised.
    CHECK(u.light_direction[0] == 1.0f);
    CHECK(u.light_direction[1] == 0.0f);
    CHECK(u.light_direction[2] == 0.0f);
    CHECK(u.light_direction[3] == 0.0f);
    CHECK(u.light_diffuse[1] == 0.5f);
    CHECK(u.light_ambient[0] == doctest::Approx(0.2f));    // La x Ma = (0.2, 0.1, 0.05)
    CHECK(u.light_ambient[1] == doctest::Approx(0.1f));
    CHECK(u.light_ambient[2] == doctest::Approx(0.05f));
    CHECK(u.ambient[0] == 1.0f);                           // AMBIENT x Ma = (1, 128/255 * 0.5, 0)
    CHECK(u.ambient[1] == doctest::Approx(128.0f / 255.0f * 0.5f));
    CHECK(u.ambient[2] == 0.0f);
    CHECK(u.material_diffuse[3] == 0.8f);                  // the lit alpha
    CHECK(u.material_emissive[2] == 0.3f);
    CHECK(count_log_lines_starting_with("fixed-function lighting: only directional lights are drawn") == 1);
    CHECK(count_log_lines_starting_with("fixed-function lighting: more than one enabled directional light") == 1);
}

TEST_CASE("no lighting with LIGHTING 0, for XYZRHW, or without normals") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    baseline();
    rhi::ProgramKey key = two_active_stages();
    rhi::VertexUniforms u{};
    detail::fixed_function_program(detail::device(), kFvfXyzNormalTex1, key, u);
    CHECK_FALSE(key.lighting);
    set_render_state(kLighting, 1);   // the XDK default (facts §5), on with XYZRHW draws too (facts §8)
    detail::fixed_function_program(detail::device(), kFvfXyzRhwDiffuseSpecTex1, key, u);
    CHECK_FALSE(key.lighting);        // D3D never lights pre-transformed vertices: no warning either
    CHECK(count_log_lines_starting_with("fixed-function lighting") == 0);
    detail::fixed_function_program(detail::device(), kFvfXyzTex1, key, u);
    CHECK_FALSE(key.lighting);
    CHECK(count_log_lines_starting_with("fixed-function lighting: LIGHTING without vertex normals") == 1);
}

TEST_CASE("TEXCOORDINDEX picks the UV set; CAMERASPACENORMAL picks the normal") {
    D3dFixture f;
    create_jsrf_device();
    baseline();
    rhi::ProgramKey key = two_active_stages();
    rhi::VertexUniforms u{};
    detail::fixed_function_program(detail::device(), kFvfXyzTex2, key, u);   // TCI = stage (the defaults)
    CHECK(key.tex_source[0] == rhi::TexSource::UV0);
    CHECK(key.tex_source[1] == rhi::TexSource::UV1);
    CHECK_FALSE(key.tex_matrix[0]);
    CHECK_FALSE(key.tex_matrix[1]);
    D3DDevice_SetTextureState_TexCoordIndex(1, 0x10001);   // CAMERASPACENORMAL (the high word; facts §7)
    detail::fixed_function_program(detail::device(), kFvfXyzNormalTex1, key, u);
    CHECK(key.tex_source[1] == rhi::TexSource::CameraSpaceNormal);
}

TEST_CASE("COUNT2 texture matrices go up as the game set them, for UV sets and generated coordinates alike") {
    D3dFixture f;
    create_jsrf_device();
    baseline();
    const D3DMATRIX scroll = matrix({1, 0, 0, 0, 0, 1, 0, 0, 0.25f, 0.5f, 1, 0, 0, 0, 0, 1});   // 2D translate in row 2
    const D3DMATRIX sphere = matrix({0.5f, 0, 0, 0, 0, -0.5f, 0, 0, 0, 0, 1, 0, 0.5f, 0.5f, 0, 1});
    D3DDevice_SetTransform(2, &scroll);   // TEXTURE0
    D3DDevice_SetTransform(3, &sphere);   // TEXTURE1
    set_stage_state(0, kTextureTransformFlags, 2);   // COUNT2
    set_stage_state(1, kTextureTransformFlags, 2);
    D3DDevice_SetTextureState_TexCoordIndex(1, 0x10000);
    rhi::ProgramKey key = two_active_stages();
    rhi::VertexUniforms u{};
    detail::fixed_function_program(detail::device(), kFvfXyzNormalTex1, key, u);
    CHECK(key.tex_matrix[0]);
    CHECK(key.tex_matrix[1]);
    // D3D feeds a UV set to the matrix as (u, v, 1, 0), and so does the fixed vertex program (fixed.vs.hlsl), so the
    // matrix goes up unchanged: (u, v, 1, 0) x M = u M[0] + v M[1] + M[2] = (u + 0.25, v + 0.5, 1, 0).
    check_row(u.tex_matrix[0], 0, 1, 0, 0, 0);
    check_row(u.tex_matrix[0], 1, 0, 1, 0, 0);
    check_row(u.tex_matrix[0], 2, 0.25f, 0.5f, 1, 0);
    check_row(u.tex_matrix[0], 3, 0, 0, 0, 1);
    // The camera-space normal is fed as (nx, ny, nz, 1) by both: the matrix as set too.
    check_row(u.tex_matrix[1], 1, 0, -0.5f, 0, 0);
    check_row(u.tex_matrix[1], 3, 0.5f, 0.5f, 0, 1);
}

TEST_CASE("texture-coordinate problems warn only for stages the pixel key uses") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    baseline();
    rhi::ProgramKey key;   // stage 1 inactive (Disable): its TCI of 1 with a one-set FVF is harmless
    key.stages[0].color_op = rhi::StageOp::Modulate;
    rhi::VertexUniforms u{};
    detail::fixed_function_program(detail::device(), kFvfXyzDiffuseSpecTex1, key, u);
    CHECK(key.tex_source[1] == rhi::TexSource::UV0);
    CHECK(count_log_lines_starting_with("fixed-function texgen") == 0);
    key = two_active_stages();   // now stage 1 is used and names a UV set the vertices do not have
    detail::fixed_function_program(detail::device(), kFvfXyzDiffuseSpecTex1, key, u);
    CHECK(key.tex_source[1] == rhi::TexSource::UV0);
    CHECK(count_log_lines_starting_with("fixed-function texgen: TEXCOORDINDEX names a UV set") == 1);
    D3DDevice_SetTextureState_TexCoordIndex(0, 0x10000);   // CAMERASPACENORMAL on vertices without normals
    detail::fixed_function_program(detail::device(), kFvfXyzTex1, key, u);
    CHECK(key.tex_source[0] == rhi::TexSource::UV0);
    CHECK(count_log_lines_starting_with("fixed-function texgen: CAMERASPACENORMAL without vertex normals") == 1);
}
```

In `tests/CMakeLists.txt`, extend the last line of the `xd3d8` `target_sources` list to
`  xd3d8/test_declaration.cpp xd3d8/test_vertex_program.cpp xd3d8/test_fixed_function.cpp)`.

- [ ] **Step 8: Run it and see it fail**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest
```

```powershell
& "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_tests.exe" --test-case="*world_view_proj*,*lighting*,*TEXCOORDINDEX*,*COUNT2*,*texture-coordinate problems*"
```

Expected: the build succeeds (Task 7's `fixed_function_program` has this signature already), and the run fails:
`world_view` is all zero, `key.lighting` stays false, stage 1 with TCI 0x10001 reads UV0 instead of the camera-space
normal, `key.tex_matrix` stays false, and the "CAMERASPACENORMAL without vertex normals" warning is missing.

- [ ] **Step 9: Rewrite `fixed_function_program` with lighting, texgen and texture matrices**

Task 7's draw assembly already calls `fixed_function_program(d, d.state.vertex_shader, call.program,
call.vertex_uniforms)` after `begin_call` has run `pixel_key`, so only the two files change.

Replace the whole of `libs/xd3d8/src/fixed_function.h` with:

```cpp
#pragma once
// The vertex half of a fixed-function draw (spec M3b §4.4 "Vertex shader, fixed-function mode"; ruling R6): what the
// fixed GPU program needs besides the vertices.
#include <rhi/rhi.h>

#include "device.h"
#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

// out = a x b for D3D's row-vector convention (v x M): applying a, then b. out may alias a or b.
void multiply(const D3DMATRIX& a, const D3DMATRIX& b, D3DMATRIX& out);

// For a draw with FVF `fvf`: sets key.vertex = FixedFunction, key.lighting, key.tex_source[0..1] and
// key.tex_matrix[0..1], and every field of `uniforms`. Call it after pixel_key(): a stage the key leaves inactive
// (colour and alpha op Disable) gets UV0 and no texture matrix, without warnings. Reads the transforms, material and
// lights (StateBlock), LIGHTING and AMBIENT (D3D_g_RenderState), and stages 0-1's TEXCOORDINDEX and
// TEXTURETRANSFORMFLAGS. tex_source[n] and tex_matrix[n] describe D3D stage n (ruling R8).
//
// What the fixed vertex program does with them (libs/rhi/src/sdlgpu/shaders/fixed.vs.hlsl, spec §4.4):
//  * position x world_view_proj (WORLD0 x VIEW x PROJECTION, row vectors);
//  * a normal reaches camera space through world_view's upper 3x3 (WORLD0 x VIEW; D3D uses its inverse transpose,
//    the same for rotations and uniform scales: approximate shading, spec §1);
//  * stage n's coordinates: UV set 0 or 1 as (u, v, 1, 0), or the camera-space normal as (nx, ny, nz, 1); times
//    tex_matrix[n] when key.tex_matrix[n] (the matrix as the game set it, D3D's convention); x and y are used;
//  * when key.lighting: diffuse = saturate(material_emissive + ambient + light_ambient
//                                          + max(0, dot(N, -light_direction)) x light_diffuse x material_diffuse),
//    alpha = material_diffuse.a; light_direction is camera space, normalised, the direction the light travels.
void fixed_function_program(const Device& d, DWORD fvf, rhi::ProgramKey& key, rhi::VertexUniforms& uniforms);

}  // namespace xd3d8::detail
```

Replace the whole of `libs/xd3d8/src/fixed_function.cpp` with:

```cpp
// The vertex half of fixed-function draws (spec M3b §4.4): transforms, texture-coordinate sources and matrices, and
// lighting. Shading here is approximate by design (spec §1: exact shading is M5); each approximation is named below.
#include "fixed_function.h"

#include <xkrnl/log.h>

#include <cmath>
#include <cstring>

#include "render_states.h"

namespace xd3d8::detail {
namespace {

// StateBlock::transforms slots: D3DTS_VIEW 0, PROJECTION 1, TEXTURE0-3 2-5, WORLD0-3 6-9 (state.h).
constexpr size_t kView = 0, kProjection = 1, kTexture0 = 2, kWorld0 = 6;
// TEXCOORDINDEX: the UV set in the low word, the generation mode in the high word (facts §7 "TCI high word").
constexpr DWORD kTexgenMask = 0xFFFF0000;
constexpr DWORD kTexgenCameraSpaceNormal = 0x00010000;
constexpr DWORD kUvSetMask = 0x0000FFFF;
// TEXTURETRANSFORMFLAGS: 0 DISABLE, 2 COUNT2, the only value the game sets (facts §7 "D3DTTFF", §8).
constexpr DWORD kTextureTransformDisable = 0;
constexpr DWORD kTextureTransformCount2 = 2;
// FVF bits (facts §6).
constexpr DWORD kFvfPositionMask = 0x00E;
constexpr DWORD kFvfXyzRhw = 0x004;
constexpr DWORD kFvfNormal = 0x010;
constexpr DWORD kFvfDiffuse = 0x040;
constexpr DWORD kFvfTexCountShift = 8;
constexpr DWORD kFvfTexCountMask = 0xF;
constexpr DWORD kLightDirectional = 3;   // D3DLIGHT_DIRECTIONAL (facts §8 item 11: "type 3 (DIRECTIONAL)")

void store(const D3DMATRIX& m, float (&out)[16]) {
    std::memcpy(out, m.m, sizeof out);   // D3DMATRIX is row-major, as VertexUniforms is
}

void store(float x, float y, float z, float w, float (&out)[4]) {
    out[0] = x;
    out[1] = y;
    out[2] = z;
    out[3] = w;
}

// One channel of a D3DCOLOR (0xAARRGGBB) as 0..1.
float channel(D3DCOLOR color, int shift) {
    return float((color >> shift) & 0xFF) / 255.0f;
}

// Whether pixel_key left stage `stage` active (ruling R8: rhi stage n is D3D stage n).
bool stage_used(const rhi::ProgramKey& key, DWORD stage) {
    return key.stages[stage].color_op != rhi::StageOp::Disable || key.stages[stage].alpha_op != rhi::StageOp::Disable;
}

// Where stage `stage` takes its texture coordinates from, for the FVF's vertices.
rhi::TexSource texture_source(DWORD stage, DWORD fvf) {
    const DWORD index = stage_state(stage, kTssTexCoordIndex);
    const DWORD texgen = index & kTexgenMask;
    if (texgen == kTexgenCameraSpaceNormal) {
        if ((fvf & kFvfNormal) != 0) return rhi::TexSource::CameraSpaceNormal;
        xkrnl::warn_once("fixed-function texgen", fvf, "CAMERASPACENORMAL without vertex normals; UV set 0 is used");
        return rhi::TexSource::UV0;
    }
    if (texgen != 0) {
        xkrnl::warn_once("fixed-function texgen", index,
                         "a texture-coordinate generation mode other than CAMERASPACENORMAL; UV set 0 is used");
        return rhi::TexSource::UV0;
    }
    const DWORD set = index & kUvSetMask;
    const DWORD sets = (fvf >> kFvfTexCountShift) & kFvfTexCountMask;
    if (set == 1 && sets >= 2) return rhi::TexSource::UV1;
    if (set != 0 && sets != 0)
        xkrnl::warn_once("fixed-function texgen", index,
                         "TEXCOORDINDEX names a UV set the vertices do not have (or one past set 1); UV set 0 is used");
    return rhi::TexSource::UV0;   // also when the vertices have no UV set at all: the stage reads nothing useful
}

bool texture_transform_enabled(DWORD stage) {
    const DWORD flags = stage_state(stage, kTssTextureTransformFlags);
    if (flags == kTextureTransformDisable) return false;
    if (flags != kTextureTransformCount2)
        xkrnl::warn_once("fixed-function texture transform", flags,
                         "TEXTURETRANSFORMFLAGS other than COUNT2; applied as COUNT2 (x and y, no projection)");
    return true;
}

// The one light M3b draws: the lowest-indexed enabled directional light (facts §8 item 11: the game enables only light
// 0, a directional light). Other enabled lights warn once and are ignored.
const D3DLIGHT8* directional_light(const StateBlock& s) {
    const D3DLIGHT8* chosen = nullptr;
    for (const auto& [index, slot] : s.lights) {
        if (!slot.enabled) continue;
        if (slot.light.Type != kLightDirectional) {
            xkrnl::warn_once("fixed-function lighting", slot.light.Type,
                             "only directional lights are drawn; this light is ignored");
            continue;
        }
        if (chosen) {
            xkrnl::warn_once("fixed-function lighting", index,
                             "more than one enabled directional light; only the first is drawn");
            continue;
        }
        chosen = &slot.light;
    }
    return chosen;
}

// D3D8's lit diffuse colour (DirectX 8 SDK, "Mathematics of Lighting"), reduced to what M3b draws (spec §4.4):
// emissive + ambient (AMBIENT x material ambient) + the light's ambient x material ambient + one directional light's
// diffuse term; specular is off on every lit draw of the game (facts §8). Material colour sources are not modelled:
// the lit draws have no vertex colour, so D3D uses the material too (facts §8).
void lighting(const Device& d, DWORD fvf, rhi::ProgramKey& key, rhi::VertexUniforms& u) {
    store(0, 0, 0, 0, u.light_direction);
    store(0, 0, 0, 0, u.light_diffuse);
    store(0, 0, 0, 0, u.light_ambient);
    store(0, 0, 0, 0, u.ambient);
    store(0, 0, 0, 0, u.material_emissive);
    store(0, 0, 0, 0, u.material_diffuse);
    key.lighting = false;
    if (render_state(kRsLighting) == 0) return;
    if ((fvf & kFvfPositionMask) == kFvfXyzRhw) return;   // D3D never lights pre-transformed vertices (facts amendment 13)
    if ((fvf & kFvfNormal) == 0) {
        xkrnl::warn_once("fixed-function lighting", fvf, "LIGHTING without vertex normals; drawn unlit");
        return;
    }
    if ((fvf & kFvfDiffuse) != 0)
        xkrnl::warn_once("fixed-function lighting", fvf,
                         "vertex colours with LIGHTING: material colour sources are not modelled; the material is used");
    key.lighting = true;

    const StateBlock& s = d.state;
    const D3DMATERIAL8& m = s.material;
    store(m.Emissive.r, m.Emissive.g, m.Emissive.b, 0, u.material_emissive);
    store(m.Diffuse.r, m.Diffuse.g, m.Diffuse.b, m.Diffuse.a, u.material_diffuse);
    const D3DCOLOR ambient = render_state(kRsAmbient);
    store(channel(ambient, 16) * m.Ambient.r, channel(ambient, 8) * m.Ambient.g, channel(ambient, 0) * m.Ambient.b, 0,
          u.ambient);

    const D3DLIGHT8* light = directional_light(s);
    if (!light) return;
    store(light->Diffuse.r, light->Diffuse.g, light->Diffuse.b, light->Diffuse.a, u.light_diffuse);
    store(light->Ambient.r * m.Ambient.r, light->Ambient.g * m.Ambient.g, light->Ambient.b * m.Ambient.b, 0,
          u.light_ambient);
    // D3D gives the direction in world space; VIEW takes it to camera space (a direction: w = 0, no translation).
    const D3DMATRIX& view = s.transforms[kView];
    const D3DVECTOR& dir = light->Direction;
    float x = dir.x * view.m[0][0] + dir.y * view.m[1][0] + dir.z * view.m[2][0];
    float y = dir.x * view.m[0][1] + dir.y * view.m[1][1] + dir.z * view.m[2][1];
    float z = dir.x * view.m[0][2] + dir.y * view.m[1][2] + dir.z * view.m[2][2];
    const float length = std::sqrt(x * x + y * y + z * z);
    if (length > 0.0f) {
        x /= length;
        y /= length;
        z /= length;
    }
    store(x, y, z, 0, u.light_direction);
}

}  // namespace

void multiply(const D3DMATRIX& a, const D3DMATRIX& b, D3DMATRIX& out) {
    D3DMATRIX r{};
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) sum += a.m[i][k] * b.m[k][j];
            r.m[i][j] = sum;
        }
    }
    out = r;   // through a temporary, so out may alias a or b
}

void fixed_function_program(const Device& d, DWORD fvf, rhi::ProgramKey& key, rhi::VertexUniforms& uniforms) {
    const StateBlock& s = d.state;
    key.vertex = rhi::VertexMode::FixedFunction;
    std::memset(&uniforms, 0, sizeof uniforms);

    // The game keeps VIEW at identity and puts view x world into WORLD0 (survey §2.2); the product covers both.
    D3DMATRIX world_view, world_view_proj;
    multiply(s.transforms[kWorld0], s.transforms[kView], world_view);
    multiply(world_view, s.transforms[kProjection], world_view_proj);
    store(world_view, uniforms.world_view);
    store(world_view_proj, uniforms.world_view_proj);

    for (DWORD stage = 0; stage < 2; ++stage) {
        const bool used = stage_used(key, stage);
        key.tex_source[stage] = used ? texture_source(stage, fvf) : rhi::TexSource::UV0;
        key.tex_matrix[stage] = used && texture_transform_enabled(stage);
        // The matrix as the game set it: the program feeds it D3D's (u, v, 1, 0) or (nx, ny, nz, 1) (spec §4.4).
        store(s.transforms[kTexture0 + stage], uniforms.tex_matrix[stage]);
    }

    lighting(d, fvf, key, uniforms);
}

}  // namespace xd3d8::detail
```

Add one end-to-end check to `tests/xd3d8/test_fixed_function.cpp` that a real draw carries the new uniforms through
Task 7's assembly:

```cpp
TEST_CASE("a fixed-function DrawVertices carries the vertex state") {
    D3dFixture f;
    create_jsrf_device();
    baseline();
    const D3DMATRIX world = matrix({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 2, 3, 1});
    D3DDevice_SetTransform(6, &world);
    D3DVertexBuffer* vb = nullptr;
    REQUIRE(D3DDevice_CreateVertexBuffer(3 * 32, 0, 0, 0, &vb) == kS_OK);   // FVF 0x112: 12 + 12 + 8 = 32 bytes
    BYTE* data = nullptr;
    REQUIRE(D3DVertexBuffer_Lock(vb, 0, 0, &data, 0) == kS_OK);
    for (int i = 0; i < 3 * 32; ++i) data[i] = 0;
    D3DDevice_SetStreamSource(0, vb, 32);
    D3DDevice_SetVertexShader(kFvfXyzNormalTex1);
    D3DDevice_DrawVertices(5 /*TRIANGLELIST*/, 0, 3);
    const rhi::FrameList& frame = detail::frame();
    REQUIRE(frame.draws().size() == 1);
    const rhi::DrawCall& call = frame.draws()[0];
    CHECK(call.program.vertex == rhi::VertexMode::FixedFunction);
    check_row(call.vertex_uniforms.world_view_proj, 3, 1, 2, 3, 1);   // identity VIEW and PROJECTION
    check_row(call.vertex_uniforms.world_view, 3, 1, 2, 3, 1);        // the normal matrix, new in this task
}
```

- [ ] **Step 10: Run the tests and see them pass**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug
```

Focused run:

```powershell
& "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_tests.exe" --test-case="*world_view_proj*,*lighting*,*TEXCOORDINDEX*,*COUNT2*,*texture-coordinate problems*,*fixed-function DrawVertices*"
```

Expected: everything passes on both presets, warning-free.

- [ ] **Step 11: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xd3d8/src/fixed_function.h libs/xd3d8/src/fixed_function.cpp tests/xd3d8/test_fixed_function.cpp tests/CMakeLists.txt
git -c user.email="jaylon@kobo.io" commit -m "xd3d8: fixed-function transforms, texture coordinates and lighting" -m "fixed_function_program now fills the whole vertex half of fixed-function draws: world_view_proj = WORLD0 x VIEW x PROJECTION and world_view = WORLD0 x VIEW (the normal matrix); per used stage the coordinate source (UV set by TEXCOORDINDEX, or the camera-space normal for TCI 0x10000) and the COUNT2 texture matrix, passed as the game set it because the fixed program feeds it D3D's (u, v, 1, 0) and (nx, ny, nz, 1); lighting from the material, AMBIENT and the first enabled directional light in camera space (others warn once), never for XYZRHW. Same signature as before, called after pixel_key by the draw assembly." -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

- [ ] **Step 12: Boot to the title: probes, skip counters, pacing**

Five runs with a fresh `--userdata` each, `--run-for 60` as in Task 12 (to about frame 3500: the title starts at frame
2462, about 42 s in; frame 2850 comes at about 48.5 s, and frame 3000, whose `d3d: draws` line is the first that covers
title frames, at about 51 s, or 53.7 s at the slowest pacing criterion 3 allows), probing the three title frames
2650, 2750 and 2850:

```powershell
$exe = "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\host\jsrf.exe"
$xbe = "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
foreach ($i in 1..5) {
    $u = Join-Path $env:TEMP ("jsrf_ud_" + [guid]::NewGuid())
    & $exe --xbe $xbe --userdata $u --hidden-window --run-for 60 --probe-frames 2650,2750,2850 --log "$env:TEMP\jsrf_t10_$i.log"
    "run $i exit=$LASTEXITCODE"
    Remove-Item -Recurse -Force $u
}
Select-String -Path "$env:TEMP\jsrf_t10_*.log" -Pattern "probe frame|d3d: draws|TRAP|CRASH|D3DDevice_CreateVertexShader:|xshader::run:|fixed-function"
Select-String -Path "$env:TEMP\jsrf_t10_*.log" -Pattern "frame \d+: [\d.]+ fps"
```

Expected, on every run:
- `exit=0`, and the log ends with `run-for elapsed`; no `TRAP`, no `CRASH`.
- Three `probe frame <n>: <p>% differs from clear <rrggbb>, <k> colours` lines (2650, 2750, 2850), each with p ≥ 30.0
  (spec §1 criterion 2). Before this task the city and the 3D title logo were missing; now the title's programmable
  draws (vs144 logo, characters) and the transformed city draw.
- No `D3DDevice_CreateVertexShader:` warning (all 154 programs decode and every declaration reads; facts §3) and no
  `xshader::run:` warning (the 19 used shaders use only implemented ops).
- Every `d3d: draws` line logged after frame 2462 lists no skip reason other than `range` (spec §4.3 "Allowed skips").
  `fixed-function` warnings, if any, are approximations, not skips: record them in the commit message.
- Pacing (M3a criterion, spec §1 criterion 3): every `frame <n>: <fps> fps, game QPC drift <d>%` line after the
  title-file open reads 56.94–62.94 fps (59.94 ± 5%) with |drift| ≤ 1%.

If, and only if, the debug build fails the pacing check (risk M3b-R1: the interpreter, about 25k vertices a frame), apply
the plan's ruling (spec §4.5 "Cost"): measure criterion 3 on `win-x86-release`. Build it in its own PowerShell process
and repeat the five runs with the release executable:

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-release -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```

```powershell
$exe = "C:\Users\jaylo\JSRF Decompilation\build\win-x86-release\host\jsrf.exe"
$xbe = "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
foreach ($i in 1..5) {
    $u = Join-Path $env:TEMP ("jsrf_ud_" + [guid]::NewGuid())
    & $exe --xbe $xbe --userdata $u --hidden-window --run-for 60 --probe-frames 2650,2750,2850 --log "$env:TEMP\jsrf_t10r_$i.log"
    "run $i exit=$LASTEXITCODE"
    Remove-Item -Recurse -Force $u
}
Select-String -Path "$env:TEMP\jsrf_t10r_*.log" -Pattern "probe frame|d3d: draws|TRAP|CRASH"
Select-String -Path "$env:TEMP\jsrf_t10r_*.log" -Pattern "frame \d+: [\d.]+ fps"
```

Expected: the same probe and skip results, and every pacing line after the title-file open within 56.94–62.94 fps. If
the release build also fails pacing, stop and report the task as blocked: this is risk M3b-R1 beyond the plan's
ruling, and its remedy (for example interpreting each distinct vertex once per frame, or a worker thread) needs a spec
amendment before Task 12.

Record the outcome in `docs/superpowers/notes/2026-10-04-m3b-facts.md` as a new section §10, inserted after §9 (before
the `---` line that precedes `## Spec amendments`):

```markdown
## 10. Title boot after the vertex-program path (plan Task 10)

- Runs: 5 × `--run-for 60 --probe-frames 2650,2750,2850`, fresh `--userdata`, <preset(s)>.
- Probes: <min>–<max>% differ at frames 2650/2750/2850 (criterion 2 needs ≥ 30%).
- `d3d: draws` after frame 2462: <executed> executed, skips: <range: n, or none>.
- Pacing on win-x86-debug: <min>–<max> fps after the title-file open (<passes | fails>).
- <Only if the debug build failed:> Pacing on win-x86-release: <min>–<max> fps. Ruling applied (spec §4.5 "Cost"):
  criterion 3 is measured on win-x86-release; the integration test (plan Task 12) runs it there.
- Warnings seen: <fixed-function warn_once lines, or none>.
```

- [ ] **Step 13: Commit the measurements**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add docs/superpowers/notes/2026-10-04-m3b-facts.md
git -c user.email="jaylon@kobo.io" commit -m "Notes: title boot after the vertex-program path (probes, skips, pacing)" -m "<the numbers from Step 12, and which preset criterion 3 is measured on>. README is unchanged here: the M3b user-facing description (probe lines, d3d: draws, what the window shows) is plan Task 13." -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

---


### Task 11: Stencil shadows and mid-frame clears, end to end

Spec §1 criterion 5, §3 (title, fixed function), §4.2 (stencil in `PipelineState`, `clear` inside a pass), §4.3
(Clears, pipeline state); survey §2.2 (frame order: shadow volumes, the darkening quad, `Clear 0x03` before the
title-logo overlay) and §8 item 9; facts note §5 (render-state numbers and NV2A methods), §7 (STENCILOP, CMPFUNC,
BLEND and CULL values), §8 (the state values seen to frame 12300) and the new §11 this task adds (the game's shadow
code, read in Ghidra while this plan was written). The M3b-R2 debug check is not built (spec §6 as Task 1 amends
it: the risk is retired to frame 12300), so Task 11 is verification: Tasks 3 (sdlgpu stencil, clears, probe),
5 (pipeline state, `Clear` inside the pass) and 7/10 (FVF, XYZRHW and immediate-mode draws) already implement every
piece, and this task proves them end to end with its own tests, fixes whatever those tests expose, and records the
facts it found. Plan rulings R1 (self-contained `DrawCall`), R2 (offscreen back buffer) and R5 (`ClipVertex`) apply. The
"state" skip of an unmapped render-state value is already tested by Task 5 ("a render-state value with no rhi
equivalent is reported and warned once") and Task 7 ("draws the design cannot render ...", SRCBLEND 0x8001); this
task's sequences use only mapped values and check that nothing is skipped.

**Files:**
- Create: `tests/xd3d8/test_shadow_volumes.cpp`
- Modify: `tests/CMakeLists.txt` (register the new file), `tests/rhi/test_sdlgpu.cpp` (one new test case),
  `docs/superpowers/notes/2026-10-04-m3b-facts.md` (new §11, amendment 14),
  `docs/superpowers/specs/2026-10-03-m3b-first-pixels-design.md` (§3, §5.1)
- Modify only if a test in Step 2 fails: the owning file named in Step 3's table (`libs/xd3d8/src/draw_state.cpp`,
  `libs/xd3d8/src/frame_builder.cpp`, `libs/rhi/src/sdlgpu/*.cpp`)

**Interfaces:**
- Consumes:
  - `rhi::{FrameList, ClearOp, Command, DrawCall, PipelineState, StencilState, StencilOp, CompareFunc, BlendFactor,
    CullMode, FrontFace, ProgramKey, VertexMode, StageOp, StageArg, VertexLayout, VertexAttribute, AttribSlot,
    AttribType, Prim, Target, create_null_backend, NullBackendStats::{draws, last_draws}, SdlGpuOptions,
    create_sdlgpu_backend(xplat_window*, const SdlGpuOptions&, std::string&)}` (Tasks 2, 3);
  - `FrameList::append`, `FrameList::clear`, `FrameList::draw`, `FrameList::clears()`, `FrameList::commands()`;
  - the probe line `probe frame <n>: <p>% differs from clear <rrggbb>, <k> colours`, delivered through
    `SdlGpuOptions::log` (Task 3);
  - `xd3d8::detail::{pipeline_state, device, shadows, kRenderStateBase, DrawStats, SkipReason}`, `Device::stats`
    (Tasks 5, 7);
  - the replacements `D3DDevice_{Clear, Swap, SetRenderState_Simple, SetRenderState_StencilEnable,
    SetRenderState_StencilFail, SetRenderState_CullMode, SetVertexShader, SetStreamSource, DrawVertices, Begin, End,
    SetVertexData2f, SetVertexData4f, CreateVertexBuffer}`, `D3DVertexBuffer_Lock`, `D3DResource_Release` (M3a);
  - `D3dFixture`, `create_jsrf_device()` (`tests/xd3d8/d3d_fixture.h`).
- Produces: no new interface. Tests `the title's shadow-volume sequence ...`, `pipeline_state maps every Xbox stencil
  op ...` and `the SDL GPU backend applies stencil masks ...`; facts note §11.

- [ ] **Step 1: Write the tests**

Create `tests/xd3d8/test_shadow_volumes.cpp`:

```cpp
// The title's stencil shadow volumes and its mid-frame depth/stencil clear, issued the way the game issues them and
// checked where they leave xd3d8: the frame the null backend executes (spec M3b §4.3, survey §2.2, facts note §5, §7,
// §11).
#include <doctest/doctest.h>

#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

#include "d3d_fixture.h"
#include "draw_state.h"
#include "shadows.h"

using namespace xd3d8;

namespace {

// D3D_g_RenderState indices (facts note §5).
constexpr DWORD kZFunc = 57, kAlphaBlendEnable = 59, kSrcBlend = 62, kDestBlend = 63, kZWriteEnable = 64,
                kStencilZFail = 68, kStencilPass = 69, kStencilFunc = 70, kStencilRef = 71, kStencilMask = 72,
                kStencilWriteMask = 73, kLighting = 92;

// The NV2A method each of those simple states pushes (facts note §5, the table's "NV2A / setter" column): the game
// passes it to SetRenderState_Simple.
constexpr DWORD kMethodZFunc = 0x354, kMethodAlphaBlendEnable = 0x304, kMethodSrcBlend = 0x344,
                kMethodDestBlend = 0x348, kMethodZWriteEnable = 0x35C, kMethodStencilZFail = 0x374,
                kMethodStencilPass = 0x378, kMethodStencilFunc = 0x364, kMethodStencilRef = 0x368,
                kMethodStencilMask = 0x36C, kMethodStencilWriteMask = 0x360;

// Xbox state values are GL enums (facts note §7).
constexpr DWORD kCmpLessEqual = 0x203, kCmpGreaterEqual = 0x206, kCmpAlways = 0x207;
constexpr DWORD kBlendZero = 0, kBlendOne = 1, kBlendSrcAlpha = 0x302, kBlendInvSrcAlpha = 0x303;
constexpr DWORD kStencilKeep = 0x1E00, kStencilIncrSat = 0x1E02, kStencilDecrSat = 0x1E03;
constexpr DWORD kCullCw = 0x900, kCullCcw = 0x901;
constexpr DWORD kFvfShadowVolume = 0x042;   // XYZ | DIFFUSE, 16 bytes (survey §2.2)
constexpr DWORD kFvfXyzrhwQuad = 0x1C4;     // XYZRHW | DIFFUSE | SPECULAR | TEX1 (survey §2.2, facts note §11)

// A render state below 82 set the way the game's inlined SetRenderState does it (for example 0x00151236-0x001512C7):
// SetRenderState_Simple with ECX = 0x40000 | method (a push-buffer header for one dword of that method), then the
// game's own write of the D3D_g_RenderState slot, which is what xd3d8's draw snapshot reads.
void set_simple_state(DWORD state, DWORD method, DWORD value) {
    D3DDevice_SetRenderState_Simple(0x40000 | method, value);
    detail::shadows().write(detail::kRenderStateBase + state * 4, value);
}

// A deferred render state (82-116): the game writes the slot itself (facts note §5, SetRenderStateNotInline).
void set_deferred_state(DWORD state, DWORD value) {
    detail::shadows().write(detail::kRenderStateBase + state * 4, value);
}

// 0x00151200 with [0x00264D64] == 1 (facts note §11): the first shadow-volume pass. Stencil +1 (saturating) where a
// volume face passes Z GEQUAL, with the colour kept by ZERO/ONE blending and no Z writes.
void shadow_pass_1() {
    set_simple_state(kZFunc, kMethodZFunc, kCmpGreaterEqual);
    D3DDevice_SetRenderState_CullMode(kCullCw);
    set_simple_state(kAlphaBlendEnable, kMethodAlphaBlendEnable, 1);
    set_simple_state(kSrcBlend, kMethodSrcBlend, kBlendZero);
    set_simple_state(kDestBlend, kMethodDestBlend, kBlendOne);
    set_simple_state(kZWriteEnable, kMethodZWriteEnable, 0);
    set_simple_state(kStencilFunc, kMethodStencilFunc, kCmpAlways);
    set_simple_state(kStencilPass, kMethodStencilPass, kStencilIncrSat);
    set_simple_state(kStencilRef, kMethodStencilRef, 1);
}

// 0x001512E0 with [0x00264D64] == 1: the second pass, -1 (saturating) through the other winding.
void shadow_pass_2() {
    set_simple_state(kStencilPass, kMethodStencilPass, kStencilDecrSat);
    set_simple_state(kStencilRef, kMethodStencilRef, 1);
    D3DDevice_SetRenderState_CullMode(kCullCcw);
}

// 0x00151330: the darkening quad's state, the Begin/End quad over the whole screen, then 0x001514EA-0x00151505
// (Z writes back on, stencil off). The colour is the default at 0x00151130, (0, 0, 0, 0.5); diffuse and specular are
// set once before the four vertices (0x001513F8-0x00151409), so they stay current for every vertex.
void darkening_quad() {
    set_simple_state(kSrcBlend, kMethodSrcBlend, kBlendSrcAlpha);
    set_simple_state(kDestBlend, kMethodDestBlend, kBlendInvSrcAlpha);
    set_simple_state(kStencilPass, kMethodStencilPass, kStencilKeep);
    set_simple_state(kStencilFunc, kMethodStencilFunc, kCmpLessEqual);
    set_simple_state(kStencilRef, kMethodStencilRef, 1);
    set_simple_state(kZFunc, kMethodZFunc, kCmpLessEqual);
    D3DDevice_SetRenderState_CullMode(kCullCcw);
    D3DDevice_SetVertexShader(kFvfXyzrhwQuad);
    D3DDevice_Begin(6);                                      // D3DPT_TRIANGLESTRIP
    D3DDevice_SetVertexData4f(3, 0.0f, 0.0f, 0.0f, 0.5f);    // D3DVSDE_DIFFUSE
    D3DDevice_SetVertexData4f(4, 0.0f, 0.0f, 0.0f, 0.0f);    // D3DVSDE_SPECULAR
    const float corners[4][2] = {{0, 0}, {640, 0}, {0, 480}, {640, 480}};
    for (const auto& corner : corners) {
        D3DDevice_SetVertexData2f(9, 0.0f, 0.0f);                          // D3DVSDE_TEXCOORD0
        D3DDevice_SetVertexData4f(-1, corner[0], corner[1], 0.5f, 0.5f);   // D3DVSDE_VERTEX: x, y, z, rhw
    }
    D3DDevice_End();
    set_simple_state(kZWriteEnable, kMethodZWriteEnable, 1);
    D3DDevice_SetRenderState_StencilEnable(0);
}

// One shadow-volume triangle in a vertex buffer: FVF 0x042, a 16-byte vertex {x, y, z, D3DCOLOR}.
D3DVertexBuffer* make_volume_buffer() {
    struct Vertex {
        float x, y, z;
        DWORD diffuse;
    };
    const Vertex vertices[3] = {{0, 0, 0.5f, 0xFF000000}, {1, 0, 0.5f, 0xFF000000}, {0, 1, 0.5f, 0xFF000000}};
    D3DVertexBuffer* vb = nullptr;
    REQUIRE(D3DDevice_CreateVertexBuffer(sizeof vertices, 0, kFvfShadowVolume, 0, &vb) == kS_OK);
    BYTE* data = nullptr;
    REQUIRE(D3DVertexBuffer_Lock(vb, 0, 0, &data, 0) == kS_OK);
    std::memcpy(data, vertices, sizeof vertices);
    return vb;
}

void draw_volume(D3DVertexBuffer* vb) {
    D3DDevice_SetVertexShader(kFvfShadowVolume);
    D3DDevice_SetStreamSource(0, vb, 16);
    D3DDevice_DrawVertices(5, 0, 3);   // D3DPT_TRIANGLELIST, one triangle
}

// Which screen-space winding a pipeline culls. rhi names the culled face (Front/Back) relative to front_face; the
// Xbox names the culled winding directly (facts note §5, "Cull and front face"), so compare windings.
enum class Winding { None, Clockwise, CounterClockwise };
Winding culled_winding(const rhi::PipelineState& p) {
    if (p.cull == rhi::CullMode::None) return Winding::None;
    const bool front_is_clockwise = p.front_face == rhi::FrontFace::Clockwise;
    const bool culls_front = p.cull == rhi::CullMode::Front;
    return front_is_clockwise == culls_front ? Winding::Clockwise : Winding::CounterClockwise;
}

// The state both shadow-volume passes share (0x00151200), with the stencil op and culled winding of one pass.
void check_volume_pass(const rhi::PipelineState& p, rhi::StencilOp op, Winding culled) {
    CHECK(p.blend_enable);
    CHECK(p.src == rhi::BlendFactor::Zero);
    CHECK(p.dst == rhi::BlendFactor::One);
    CHECK(p.blend_op == rhi::BlendOp::Add);              // BLENDOP default 0x8006 (facts note §5)
    CHECK(p.color_write_mask == 0xF);                    // COLORWRITEENABLE default 0x01010101
    CHECK(p.depth_enable);                               // ZENABLE 1 with the auto depth buffer
    CHECK(p.depth_func == rhi::CompareFunc::GreaterEqual);
    CHECK_FALSE(p.depth_write);
    CHECK(p.stencil.enable);
    CHECK(p.stencil.func == rhi::CompareFunc::Always);
    CHECK(p.stencil.ref == 1);
    CHECK(p.stencil.read_mask == 0xFF);                  // STENCILMASK default 0xFFFFFFFF, low 8 bits
    CHECK(p.stencil.write_mask == 0xFF);
    CHECK(p.stencil.fail == rhi::StencilOp::Keep);       // STENCILFAIL default KEEP
    CHECK(p.stencil.depth_fail == rhi::StencilOp::Keep); // STENCILZFAIL default KEEP
    CHECK(p.stencil.pass == op);
    CHECK(culled_winding(p) == culled);
}

// The Clear and Draw commands of a frame, in order (the other commands are frame and pass structure).
std::vector<rhi::Command> clears_and_draws(const rhi::FrameList& frame) {
    std::vector<rhi::Command> out;
    for (rhi::Command c : frame.commands())
        if (c == rhi::Command::Clear || c == rhi::Command::Draw) out.push_back(c);
    return out;
}

}  // namespace

TEST_CASE("the title's shadow-volume sequence and its mid-frame Z+stencil clear reach the backend as the game set them") {
    D3dFixture f;
    create_jsrf_device();
    D3DVertexBuffer* vb = make_volume_buffer();
    set_deferred_state(kLighting, 0);   // the title's shadow state sets have LIGHTING 0 (facts note §8)

    // One title frame, in the order of survey §2.2.
    D3DDevice_Clear(0, nullptr, 0xF3, 0, 1.0f, 0);   // every frame starts with this clear (survey §1)
    D3DDevice_SetRenderState_StencilEnable(1);       // 0x00151180
    shadow_pass_1();
    draw_volume(vb);
    shadow_pass_2();
    draw_volume(vb);
    darkening_quad();
    D3DDevice_Clear(0, nullptr, 0x03, 0, 1.0f, 0);   // Z + stencil only, before the title-logo overlay
    draw_volume(vb);                                 // stands in for the overlay's first draw
    D3DDevice_Swap(0);

    // Nothing was skipped (spec M3b-D9): four draws executed.
    const detail::DrawStats& stats = detail::device().stats;
    CHECK(stats.executed == 4);
    for (uint64_t skipped : stats.skipped) CHECK(skipped == 0);

    rhi::FrameList frame;
    REQUIRE(f.frames.pop_wait(frame, 0));
    auto backend = rhi::create_null_backend();
    std::string err;
    REQUIRE_MESSAGE(backend->execute(frame, err), err);
    const std::vector<rhi::DrawCall>& draws = backend->stats().last_draws;
    REQUIRE(draws.size() == 4);

    SUBCASE("pass 1: INCRSAT, ZERO/ONE, Z GEQUAL without writes, clockwise culled") {
        check_volume_pass(draws[0].pipeline, rhi::StencilOp::IncrementClamp, Winding::Clockwise);
        CHECK(draws[0].program.vertex == rhi::VertexMode::FixedFunction);
    }
    SUBCASE("pass 2: DECRSAT, counter-clockwise culled") {
        check_volume_pass(draws[1].pipeline, rhi::StencilOp::DecrementClamp, Winding::CounterClockwise);
    }
    SUBCASE("the darkening quad: alpha blend where the stencil is at least 1") {
        const rhi::PipelineState& p = draws[2].pipeline;
        CHECK(p.blend_enable);
        CHECK(p.src == rhi::BlendFactor::SrcAlpha);
        CHECK(p.dst == rhi::BlendFactor::OneMinusSrcAlpha);
        CHECK(p.depth_func == rhi::CompareFunc::LessEqual);
        CHECK_FALSE(p.depth_write);
        CHECK(p.stencil.enable);
        // D3D compares ref FUNC stencil: LEQUAL with ref 1 passes where 1 <= stencil, the pixels inside a volume.
        CHECK(p.stencil.func == rhi::CompareFunc::LessEqual);
        CHECK(p.stencil.ref == 1);
        CHECK(p.stencil.pass == rhi::StencilOp::Keep);
        CHECK(culled_winding(p) == Winding::CounterClockwise);
        CHECK(draws[2].program.vertex == rhi::VertexMode::PreTransformed);   // XYZRHW, never lit
        CHECK(draws[2].prim == rhi::Prim::TriangleStrip);
        CHECK(draws[2].count == 4);
        CHECK(draws[2].indices.size == 0);
    }
    SUBCASE("after the quad the game turns stencil off and Z writes back on") {
        CHECK_FALSE(draws[3].pipeline.stencil.enable);
        CHECK(draws[3].pipeline.depth_write);
    }
    SUBCASE("Clear 0x03 is a depth+stencil clear without colour, between the quad and the next draw") {
        // xd3d8 may also record CreateDevice's own Z+stencil clear (0x00192090 step 4, facts note §5) at the start of
        // the first frame, so only the end of the sequence is fixed.
        const std::vector<rhi::Command> order = clears_and_draws(frame);
        const std::vector<rhi::Command> expected_tail = {rhi::Command::Clear, rhi::Command::Draw, rhi::Command::Draw,
                                                         rhi::Command::Draw,  rhi::Command::Clear, rhi::Command::Draw};
        REQUIRE(order.size() >= expected_tail.size());
        const auto tail_start = order.end() - std::ptrdiff_t(expected_tail.size());
        CHECK(std::vector<rhi::Command>(tail_start, order.end()) == expected_tail);
        REQUIRE(frame.clears().size() >= 2);
        const rhi::ClearOp& start = frame.clears()[frame.clears().size() - 2];
        CHECK(start.color);   // 0xF3: colour 0 ...
        CHECK(start.rgba[0] == 0.0f);
        CHECK(start.rgba[3] == 0.0f);
        CHECK(start.depth);   // ... and Z and stencil
        CHECK(start.stencil);
        const rhi::ClearOp& mid = frame.clears().back();
        CHECK_FALSE(mid.color);   // the colour drawn so far must survive
        CHECK(mid.depth);
        CHECK(mid.z == 1.0f);
        CHECK(mid.stencil);
        CHECK(mid.s == 0);
    }
    D3DResource_Release(vb);
}

TEST_CASE("pipeline_state maps every Xbox stencil op and stencil compare function") {
    D3dFixture f;
    create_jsrf_device();
    // Defaults first (facts note §5): stencil off, ALWAYS, ref 0, masks 0xFFFFFFFF -> 0xFF, every op KEEP.
    {
        const rhi::PipelineState p = detail::pipeline_state(detail::device());
        CHECK_FALSE(p.stencil.enable);
        CHECK(p.stencil.func == rhi::CompareFunc::Always);
        CHECK(p.stencil.ref == 0);
        CHECK(p.stencil.read_mask == 0xFF);
        CHECK(p.stencil.write_mask == 0xFF);
        CHECK(p.stencil.pass == rhi::StencilOp::Keep);
    }
    D3DDevice_SetRenderState_StencilEnable(1);
    // STENCILOP (facts note §7): the game uses KEEP, ZERO, REPLACE, INCRSAT and DECRSAT; INVERT, INCR and DECR complete
    // the enum. STENCILFAIL (126) is a complex state with its own setter; STENCILZFAIL and STENCILPASS are simple.
    const struct {
        DWORD xbox;
        rhi::StencilOp op;
    } ops[] = {{0x1E00, rhi::StencilOp::Keep},           {0x0000, rhi::StencilOp::Zero},
               {0x1E01, rhi::StencilOp::Replace},        {0x1E02, rhi::StencilOp::IncrementClamp},
               {0x1E03, rhi::StencilOp::DecrementClamp}, {0x150A, rhi::StencilOp::Invert},
               {0x8507, rhi::StencilOp::IncrementWrap},  {0x8508, rhi::StencilOp::DecrementWrap}};
    for (const auto& o : ops) {
        INFO("Xbox stencil op ", o.xbox);
        set_simple_state(kStencilPass, kMethodStencilPass, o.xbox);
        set_simple_state(kStencilZFail, kMethodStencilZFail, o.xbox);
        D3DDevice_SetRenderState_StencilFail(o.xbox);
        const rhi::PipelineState p = detail::pipeline_state(detail::device());
        CHECK(p.stencil.enable);
        CHECK(p.stencil.pass == o.op);
        CHECK(p.stencil.depth_fail == o.op);
        CHECK(p.stencil.fail == o.op);
    }
    // CMPFUNC (facts note §7): 0x200 NEVER ... 0x207 ALWAYS, in rhi::CompareFunc's order.
    const struct {
        DWORD xbox;
        rhi::CompareFunc func;
    } funcs[] = {{0x200, rhi::CompareFunc::Never},    {0x201, rhi::CompareFunc::Less},
                 {0x202, rhi::CompareFunc::Equal},    {0x203, rhi::CompareFunc::LessEqual},
                 {0x204, rhi::CompareFunc::Greater},  {0x205, rhi::CompareFunc::NotEqual},
                 {0x206, rhi::CompareFunc::GreaterEqual}, {0x207, rhi::CompareFunc::Always}};
    for (const auto& c : funcs) {
        INFO("Xbox compare function ", c.xbox);
        set_simple_state(kStencilFunc, kMethodStencilFunc, c.xbox);
        CHECK(detail::pipeline_state(detail::device()).stencil.func == c.func);
    }
    // The D24S8 buffer has an 8-bit stencil, so ref and masks keep their low 8 bits.
    set_simple_state(kStencilRef, kMethodStencilRef, 1);
    set_simple_state(kStencilMask, kMethodStencilMask, 0xFFFFFF0F);
    set_simple_state(kStencilWriteMask, kMethodStencilWriteMask, 0x000000F0);
    const rhi::PipelineState p = detail::pipeline_state(detail::device());
    CHECK(p.stencil.ref == 1);
    CHECK(p.stencil.read_mask == 0x0F);
    CHECK(p.stencil.write_mask == 0xF0);
}
```

Register it in `tests/CMakeLists.txt`: the xd3d8 `target_sources` block, as Tasks 5, 6, 7 and 10 left it, becomes

```cmake
target_sources(jsrf_tests PRIVATE xd3d8/test_types.cpp xd3d8/test_vblank.cpp xd3d8/test_device.cpp
  xd3d8/test_present.cpp xd3d8/test_replacements.cpp xd3d8/test_resources.cpp xd3d8/test_targets.cpp
  xd3d8/test_state.cpp xd3d8/test_shaders.cpp xd3d8/test_draws.cpp
  xd3d8/test_default_state.cpp xd3d8/test_draw_state.cpp xd3d8/test_frame_builder.cpp xd3d8/test_texture_cache.cpp
  xd3d8/test_vertex_path.cpp xd3d8/test_draw_recording.cpp
  xd3d8/test_declaration.cpp xd3d8/test_vertex_program.cpp xd3d8/test_fixed_function.cpp
  xd3d8/test_shadow_volumes.cpp)
```

(only `xd3d8/test_shadow_volumes.cpp` is new here).

Append to `tests/rhi/test_sdlgpu.cpp` (after Task 3's test cases), and add `#include <mutex>` to its includes
(`<algorithm>`, `<string>` and `<vector>` are there from Task 3):

```cpp
namespace {

// The vertex every pre-transformed draw hands the backend: xd3d8's ClipVertex (plan ruling R5), 64 bytes. The
// backend sees no other pre-transformed layout in practice, so the test uses the same one.
struct TestClipVertex {
    float position[4];   // clip space
    float diffuse[4];
    float specular[4];
    float uv0[2];
    float uv1[2];
};
static_assert(sizeof(TestClipVertex) == 64, "the layout below assumes 64-byte vertices");

rhi::VertexLayout clip_vertex_layout() {
    rhi::VertexLayout l;
    l.stride = sizeof(TestClipVertex);
    l.count = 5;
    l.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
    l.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::Float4, 16};
    l.attributes[2] = {rhi::AttribSlot::Specular, rhi::AttribType::Float4, 32};
    l.attributes[3] = {rhi::AttribSlot::Tex0, rhi::AttribType::Float2, 48};
    l.attributes[4] = {rhi::AttribSlot::Tex1, rhi::AttribType::Float2, 56};
    return l;
}

// Untextured: the pixel is the vertex diffuse colour (stage 0 SELECTARG1(DIFFUSE) for colour and alpha).
rhi::ProgramKey diffuse_only_program() {
    rhi::ProgramKey k;
    k.vertex = rhi::VertexMode::PreTransformed;
    k.stages[0].color_op = rhi::StageOp::SelectArg1;
    k.stages[0].color_arg1 = rhi::StageArg::Diffuse;
    k.stages[0].alpha_op = rhi::StageOp::SelectArg1;
    k.stages[0].alpha_arg1 = rhi::StageArg::Diffuse;
    return k;
}

// A full-height quad from clip x0 to x1 as a 4-vertex strip, in the default 640x480 viewport. x = -1 is the target's
// left edge, -0.5 column 160, 0 column 320 and 1 its right edge, so every edge falls between pixel centres and the
// covered area is exact: 320 * (x1 - x0) whole columns of 480 pixels.
void draw_quad(rhi::FrameList& f, float x0, float x1, const float rgba[4], const rhi::PipelineState& pipeline) {
    TestClipVertex v[4] = {};
    const float xs[4] = {x0, x1, x0, x1};
    const float ys[4] = {1.0f, 1.0f, -1.0f, -1.0f};
    for (int i = 0; i < 4; ++i) {
        v[i].position[0] = xs[i];
        v[i].position[1] = ys[i];
        v[i].position[2] = 0.5f;
        v[i].position[3] = 1.0f;
        for (int c = 0; c < 4; ++c) v[i].diffuse[c] = rgba[c];
    }
    rhi::DrawCall call;
    call.pipeline = pipeline;
    call.program = diffuse_only_program();
    call.layout = clip_vertex_layout();
    call.vertices = f.append(v, sizeof v);
    call.prim = rhi::Prim::TriangleStrip;
    call.first = 0;
    call.count = 4;
    f.draw(call);
}

constexpr float kWhite[4] = {1.0f, 1.0f, 1.0f, 1.0f};

// No depth test, no blending: draws everywhere it covers.
rhi::PipelineState plain_pipeline() {
    rhi::PipelineState p;
    p.depth_enable = false;
    p.depth_write = false;
    return p;
}

// Writes only stencil, the way the game's shadow passes do (facts note §11): ZERO/ONE blending keeps the colour
// (src * 0 + dst * 1), and `op` runs on every covered pixel (func ALWAYS, ref 1 for REPLACE).
rhi::PipelineState stencil_write(rhi::StencilOp op) {
    rhi::PipelineState p = plain_pipeline();
    p.blend_enable = true;
    p.src = rhi::BlendFactor::Zero;
    p.dst = rhi::BlendFactor::One;
    p.stencil.enable = true;
    p.stencil.func = rhi::CompareFunc::Always;
    p.stencil.ref = 1;
    p.stencil.pass = op;
    return p;
}

// Draws only where `ref func stencil` holds, and leaves the stencil alone.
rhi::PipelineState stencil_test(rhi::CompareFunc func, uint8_t ref) {
    rhi::PipelineState p = plain_pipeline();
    p.stencil.enable = true;
    p.stencil.func = func;
    p.stencil.ref = ref;
    return p;
}

// What xd3d8 records: the pass begins without a clear, then the game's Clear(0xF3, colour 0 opaque, Z 1, stencil 0)
// is a clear command inside it.
void begin_test_frame(rhi::FrameList& f, uint64_t number) {
    f.begin_frame(number);
    f.begin_pass(rhi::Target::Backbuffer, rhi::ClearOp{});
    rhi::ClearOp all;
    all.color = true;   // rgba defaults to opaque black
    all.depth = true;
    all.z = 1.0f;
    all.stencil = true;
    all.s = 0;
    f.clear(all);
}

// The game's mid-frame Clear(0x03): depth and stencil, no colour (survey §2.2).
void clear_depth_stencil(rhi::FrameList& f) {
    rhi::ClearOp ds;
    ds.depth = true;
    ds.z = 1.0f;
    ds.stencil = true;
    ds.s = 0;
    f.clear(ds);
}

void end_test_frame(rhi::FrameList& f) {
    f.end_pass();
    f.present();
}

}  // namespace

TEST_CASE("the SDL GPU backend applies stencil masks and keeps colour across a mid-frame depth-stencil clear") {
    xplat_window* window = xplat_window_create("jsrf stencil test", 64, 64, 1);
    REQUIRE_MESSAGE(window, xplat_last_error());
    std::mutex lines_lock;
    std::vector<std::string> lines;
    rhi::SdlGpuOptions options;
    options.probe_frames = {1, 2, 3};
    options.log = [&](const std::string& line) {
        std::lock_guard<std::mutex> guard(lines_lock);
        lines.push_back(line);
    };
    std::string err;
    std::unique_ptr<rhi::Backend> backend = rhi::create_sdlgpu_backend(window, options, err);
    if (!backend) {
        MESSAGE("SDL GPU unavailable, skipping: " << err);
        xplat_window_destroy(window);
        return;
    }

    // Frame 1, the shadow-volume technique on a black screen. Stencil after the three stencil-only quads:
    //   columns   0-159: +1 then -1 = 0;  columns 160-319: +1 = 1;  columns 320-639: -1 clamped at 0 = 0.
    // The white quad with LEQUAL ref 1 passes where 1 <= stencil: columns 160-319 only, 160 * 480 = 76,800 of 307,200
    // pixels = 25.0%, 2 colours. A wrapping decrement would leave 255 on the right half (75.0%); colour written by the
    // ZERO/ONE quads would show white everywhere (100.0%).
    rhi::FrameList shadow;
    begin_test_frame(shadow, 1);
    draw_quad(shadow, 0.0f, 1.0f, kWhite, stencil_write(rhi::StencilOp::DecrementClamp));
    draw_quad(shadow, -1.0f, 0.0f, kWhite, stencil_write(rhi::StencilOp::IncrementClamp));
    draw_quad(shadow, -1.0f, -0.5f, kWhite, stencil_write(rhi::StencilOp::DecrementClamp));
    draw_quad(shadow, -1.0f, 1.0f, kWhite, stencil_test(rhi::CompareFunc::LessEqual, 1));
    end_test_frame(shadow);
    CHECK_MESSAGE(backend->execute(shadow, err), err);

    // Frame 2: the left half white, then a depth+stencil clear. The colour must survive: 50.0%, 2 colours (a clear
    // that also cleared colour would give 0.0%, 1 colour). The probe's reference stays the frame's last *colour*
    // clear, the black at the start.
    rhi::FrameList keep_colour;
    begin_test_frame(keep_colour, 2);
    draw_quad(keep_colour, -1.0f, 0.0f, kWhite, plain_pipeline());
    clear_depth_stencil(keep_colour);
    end_test_frame(keep_colour);
    CHECK_MESSAGE(backend->execute(keep_colour, err), err);

    // Frame 3: stencil 1 on the left half (invisible), a depth+stencil clear to 0, then a white quad over everything
    // that passes where the stencil equals 0. With the clear applied that is every pixel: 100.0%, 1 colour. Without it
    // only the right half: 50.0%, 2 colours.
    rhi::FrameList reset_stencil;
    begin_test_frame(reset_stencil, 3);
    draw_quad(reset_stencil, -1.0f, 0.0f, kWhite, stencil_write(rhi::StencilOp::Replace));
    clear_depth_stencil(reset_stencil);
    draw_quad(reset_stencil, -1.0f, 1.0f, kWhite, stencil_test(rhi::CompareFunc::Equal, 0));
    end_test_frame(reset_stencil);
    CHECK_MESSAGE(backend->execute(reset_stencil, err), err);

    // One frame that is not probed, then the backend goes: whether a probe is reported in its own execute() or later,
    // every line has arrived by now.
    rhi::FrameList idle;
    begin_test_frame(idle, 4);
    end_test_frame(idle);
    CHECK_MESSAGE(backend->execute(idle, err), err);
    backend.reset();
    xplat_window_destroy(window);

    std::string all;
    for (const std::string& line : lines) all += line + "\n";
    INFO("lines the backend logged:\n", all);
    const auto logged = [&](const char* line) { return std::find(lines.begin(), lines.end(), line) != lines.end(); };
    CHECK(logged("probe frame 1: 25.0% differs from clear 000000, 2 colours"));
    CHECK(logged("probe frame 2: 50.0% differs from clear 000000, 2 colours"));
    CHECK(logged("probe frame 3: 100.0% differs from clear 000000, 1 colours"));
    CHECK(std::count_if(lines.begin(), lines.end(),
                        [](const std::string& l) { return l.rfind("probe frame ", 0) == 0; }) == 3);   // not frame 4
}
```

- [ ] **Step 2: Run them**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
& "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_tests.exe" --test-case="the title's shadow-volume sequence*,pipeline_state maps every Xbox stencil op*,the SDL GPU backend applies stencil masks*"
```

These tests check behaviour Tasks 3, 5, 7 and 10 implement, so they are expected to build and pass. The GPU test must
report its three checks (on a machine without Direct3D 12 it prints `SDL GPU unavailable, skipping: ...`; this
machine has Direct3D 12, so a skip here is itself a failure to investigate). A failing check is a bug in one of those
tasks: fix it in Step 3. If everything passes, go to Step 4.

- [ ] **Step 3: Fix what the tests expose** (only if Step 2 failed; one fix per cause, each with the failing check as
  its regression test, debugged with superpowers:systematic-debugging)

| Failing check | Where | What is right |
|---|---|---|
| a stencil op or compare function in `pipeline_state maps ...` | `libs/xd3d8/src/draw_state.cpp` | The values are GL enums (facts note §7). The op mapping must be exactly the table below. Compare functions are `0x200 + n` for `rhi::CompareFunc` value `n` (Never 0 ... Always 7). Ref and masks are the low 8 bits. |
| `culled_winding(...)` in the shadow test | `libs/xd3d8/src/draw_state.cpp` | CULLMODE names the culled winding (facts note §5): 0 → `CullMode::None`; with `front_face = FrontFace::Clockwise`, 0x900 → `CullMode::Front`, 0x901 → `CullMode::Back`. FRONTFACE is ignored. |
| `stats.executed == 4` or a skip counter | `libs/xd3d8/src/draw_recorder.cpp` / `vertex_path.cpp` / `draws.cpp` | Read the `warn_once` line the skip produced (the fixture can capture the log with `HostHooks{nullptr, &capture_log}`); the reason names the gap. The immediate-mode quad needs diffuse and specular to stay current across vertices (the game sets them once, 0x001513F8-0x00151409). |
| the command order or the mid clear | `libs/xd3d8/src/present.cpp` / `frame_builder.cpp` | `D3DDevice_Clear` records `frame().clear(op)` at the point of the call, with `color` only for flags 0xF0, `depth` for 0x01 and `stencil` for 0x02 (M3a `kClearTarget`, `kClearZBuffer`, `kClearStencil`). |
| frame 1 shows 100.0% | `libs/rhi/src/sdlgpu/` (pipeline cache) | Either the ZERO/ONE quads wrote colour, or the stencil test passed everywhere. Blending: `SDL_GPUColorTargetBlendState` must carry `enable_blend` with `src/dst_color_blendfactor` and `src/dst_alpha_blendfactor` = ZERO/ONE when `blend_enable`, and the write mask from `color_write_mask`. Stencil: the reference is dynamic in SDL GPU, so call `SDL_SetGPUStencilReference(pass, call.pipeline.stencil.ref)` before each draw whose ref differs (with ref left at 0, LEQUAL passes everywhere). |
| frame 1 shows 75.0% | `libs/rhi/src/sdlgpu/` | `DecrementClamp` must map to `SDL_GPU_STENCILOP_DECREMENT_AND_CLAMP` (and `IncrementClamp` to `..._INCREMENT_AND_CLAMP`; the `_WRAP` ops are only for the `*Wrap` values). |
| frame 1 shows 0.0%, or frame 3 shows 50.0% with frame 2 right | `libs/rhi/src/sdlgpu/` | The stencil ops did not apply to the quads' faces: set both `front_stencil_state` and `back_stencil_state` of `SDL_GPUDepthStencilState` (a quad's winding makes it one or the other), plus `compare_mask` = `read_mask`, `write_mask` and `enable_stencil_test`. If both faces are set, see the next two rows. |
| frame 2 shows 0.0% | `libs/rhi/src/sdlgpu/` | A clear without `color` must not touch the colour target: end the render pass and begin a new one whose colour target uses `SDL_GPU_LOADOP_LOAD` and whose depth-stencil target uses `SDL_GPU_LOADOP_CLEAR` for depth and/or stencil (`clear_depth = z`, `clear_stencil = s`), `LOAD` for whichever is not cleared. |
| frame 3 shows 50.0% | `libs/rhi/src/sdlgpu/` | The same: the mid-frame clear's `stencil_load_op` must be `SDL_GPU_LOADOP_CLEAR` with `clear_stencil = s`. |
| a probe line is missing | `libs/rhi/src/sdlgpu/` | Every frame in `SdlGpuOptions::probe_frames` is read back and reported through `options.log` in `format_probe_line`'s text, no later than the backend's destruction. |

The Xbox → rhi stencil-op mapping (facts note §7), as `draw_state.cpp` must have it:

```cpp
// Xbox D3DSTENCILOP values are the NV2A's GL enums (facts note §7, xemu nv2a_regs.h NV097_SET_STENCIL_OP_V_*).
// False for anything else: the draw is skipped with reason "state" (spec M3b §4.3).
bool map_stencil_op(DWORD xbox, rhi::StencilOp& out) {
    switch (xbox) {
    case 0x1E00: out = rhi::StencilOp::Keep; return true;
    case 0x0000: out = rhi::StencilOp::Zero; return true;
    case 0x1E01: out = rhi::StencilOp::Replace; return true;
    case 0x1E02: out = rhi::StencilOp::IncrementClamp; return true;   // INCRSAT: the shadow passes
    case 0x1E03: out = rhi::StencilOp::DecrementClamp; return true;   // DECRSAT
    case 0x150A: out = rhi::StencilOp::Invert; return true;
    case 0x8507: out = rhi::StencilOp::IncrementWrap; return true;    // INCR
    case 0x8508: out = rhi::StencilOp::DecrementWrap; return true;    // DECR
    default: return false;
    }
}
```

Task 5 names this function `map_stencil_op`; keep that name and make its body match this table.

- [ ] **Step 4: Record the shadow-code facts**

In `docs/superpowers/notes/2026-10-04-m3b-facts.md`, insert this section after §10 (Task 10's title-boot record),
before the `---` line that precedes `## Spec amendments`:

```markdown
## 11. The stencil shadow sequence (plan Task 11, Ghidra)

Game code at 0x00151180-0x001516C4 (no symbols; found from the xrefs to `D3DDevice_SetRenderState_StencilEnable`
0x0018F760). Every simple state is set the XDK-inline way: `SetRenderState_Simple` (ECX = `0x40000 | method`, EDX =
value), then the game writes `D3D_g_RenderState[state]` itself (0x0019E0E0 + 4·state). That is why the draw snapshot
reads `D3D_g_RenderState` and needs no method → state table (M3a carry-over "SetRenderState_Simple mapping").

| Address | What it sets |
|---|---|
| 0x00151180 (RET 8) | stores its argument at 0x00264D64 (which winding pass 1 culls), then `StencilEnable(1)` |
| 0x00151200 (pass 1) | ZFUNC GEQUAL 0x206; `CullMode(0x900)` when [0x00264D64] == 1, else 0x901; ALPHABLENDENABLE 1; SRCBLEND ZERO; DESTBLEND ONE; ZWRITEENABLE 0; STENCILFUNC ALWAYS; STENCILPASS **INCRSAT 0x1E02**; STENCILREF 1 |
| 0x001512E0 (pass 2) | STENCILPASS **DECRSAT 0x1E03**; STENCILREF 1; `CullMode(0x901)` when [0x00264D64] == 1, else 0x900 (the other winding) |
| 0x00151330 (darkening) | SRCBLEND SRCALPHA; DESTBLEND INVSRCALPHA; STENCILPASS KEEP; STENCILFUNC **LEQUAL**; STENCILREF 1; ZFUNC LEQUAL; `CullMode(0x901)`; `SetVertexShader(0x1C4)`; `Begin(6)`; `SetVertexData4f(3, colour)` with the colour at 0x00264D54 (default (0, 0, 0, 0.5), 0x00151130), `SetVertexData4f(4, 0, 0, 0, 0)`; then four vertices over its RECT argument or the whole screen; `End`; then ZWRITEENABLE 1 and `StencilEnable(0)` (0x001514EA-0x00151505) |
| 0x00151520 (RET 4) | a stencil-mark setup: ALPHABLENDENABLE 1; SRCBLEND ZERO; DESTBLEND ONE; ZWRITEENABLE 0; STENCILPASS REPLACE 0x1E01; STENCILREF 1; STENCILFUNC ALWAYS |
| 0x001515D0 (RET 8) | a stencil-test setup: argument 1 → STENCILFUNC LEQUAL, 2 → GREATER, else returns E_INVALIDARG 0x80070057; SRCBLEND SRCALPHA; DESTBLEND INVSRCALPHA; ZWRITEENABLE 1; STENCILPASS KEEP |
| 0x00151670 | restore: SRCBLEND SRCALPHA; DESTBLEND INVSRCALPHA; ZWRITEENABLE 1; `StencilEnable(0)` |

- D3D compares `ref FUNC stencil`, so LEQUAL with ref 1 darkens the pixels whose count is at least 1: inside a volume.
- The survey's "INCR/DECR" passes are the saturating ops (amendment 9). The STENCILPASS ZERO value of §8 is not set
  by these functions; its writer was not located.
- Tests: `tests/xd3d8/test_shadow_volumes.cpp` replays passes 1, 2 and the darkening quad through xd3d8;
  `tests/rhi/test_sdlgpu.cpp` checks the same technique (INCRSAT, DECRSAT, ZERO/ONE, LEQUAL ref 1) and the mid-frame
  depth-stencil clear on the GPU through the frame probe.
```

Add to the `## Spec amendments` list:

```markdown
14. **§3 Title, fixed function:** add the stencil shadow sequence of §11 (two saturating passes with ZERO/ONE
    blending, Z GEQUAL and no Z writes, one per cull winding; then a full-screen 50%-black XYZRHW quad with stencil
    LEQUAL ref 1). (Plan Task 11.)
```

- [ ] **Step 5: Spec amendments**

In `docs/superpowers/specs/2026-10-03-m3b-first-pixels-design.md`:

1. §3, under "**Title, fixed function** (survey §2.2)", after the FVF bullet, add:
   ```markdown
   - stencil shadow volumes (FVF `0x042`): two passes with ZERO/ONE blending, Z GEQUAL and no Z writes, INCRSAT
     through one cull winding and DECRSAT through the other, then a full-screen 50%-black XYZRHW quad with stencil
     LEQUAL ref 1, and a Z+stencil `Clear 0x03` before the title-logo overlay (facts note §11);
   ```
2. §5.1, in the `rhi` bullet, append: `; on a real device (skipped without Direct3D 12): stencil masking with
   ZERO/ONE blending and a mid-frame depth-stencil clear, read back through the frame probe`. In the `xd3d8` list,
   after "unsupported cases → skip counters;", add `- the stencil shadow-volume sequence and the mid-frame Z+stencil
   clear, through the null backend;`.

The lighting rule, the normal matrix (WORLD·VIEW's upper 3×3 instead of its inverse transpose) and the
texture-coordinate convention are already in §4.4 from Task 1 (edit E14); this task adds nothing there.

- [ ] **Step 6: Run both presets**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```
```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug
```

Each in its own PowerShell process. Expected: warning-free, every test passes. Both new test files build in both
presets: `tests/rhi/*` and `tests/xd3d8/*` are in `jsrf_tests` on every preset (only `tests/host/*` is x86-only,
`JSRF_BUILD_HOST`), and `rhi` builds its SDL GPU backend and the `fxc` step on every preset (Task 2's
`libs/rhi/CMakeLists.txt`); the GPU test, like Task 3's, has no build-time guard and skips at run time with a message
where no Direct3D 12 device can be created.

- [ ] **Step 7: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add tests/xd3d8/test_shadow_volumes.cpp tests/CMakeLists.txt tests/rhi/test_sdlgpu.cpp docs/superpowers/notes/2026-10-04-m3b-facts.md docs/superpowers/specs/2026-10-03-m3b-first-pixels-design.md
# plus each file Step 3 changed, by name
git -c user.email="jaylon@kobo.io" commit -m "Stencil shadows and mid-frame clears end to end: xd3d8 sequence tests, GPU stencil and clear readback" -m "The game's shadow code (0x00151180-0x001516C4, facts note §11) replayed through xd3d8 and the null backend: INCRSAT/DECRSAT passes with ZERO/ONE blending and Z GEQUAL, the LEQUAL-ref-1 darkening quad, Clear 0x03 as a colourless depth+stencil clear. Every Xbox stencil op and compare function mapped. On the GPU: a stencil mask covers exactly 25% of the frame, and a mid-frame depth-stencil clear keeps colour and resets stencil (probe lines). <one line per Step 3 fix, or: no fixes needed>" -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

---

### Task 12: Integration test with probes

Spec §1 criteria 1–3, §5.2, §5.3 (log lines), M3b-D9 ("Allowed skips"), M3b-D10, risk M3b-R1; survey §1 (timeline,
clear colours); M3a trap-loop note §2–§3 (time of each frame, pacing per window) and "A real window" (clear colour
per frame range); plan ruling R1–R7 are not touched. The M3a test (`tests/integration/test_boot.cpp`, as built after
the M3a final review: `CHECK_RUN`, one log per run kept on failure, the `rhi: SDL GPU device` and link checks) is
extended in place: the same five boots run longer, with `--probe-frames`, and their logs are also checked for the
probe and `d3d: draws` lines.

**Files:**
- Modify: `tests/integration/test_boot.cpp`, `tests/CMakeLists.txt` (integration `TIMEOUT`), `README.md` (the
  `integration` row of the Tests table)

**Interfaces:**
- Consumes:
  - `--probe-frames <n>[,<n>...]` (Task 3, `host/cli.cpp`);
  - the probe line `probe frame <n>: <p>% differs from clear <rrggbb>, <k> colours` (`rhi::format_probe_line`,
    logged through the host's log callback, Task 3);
  - the `d3d: draws <e> executed, <s> skipped (<reason>: <n>, ...)` line, `(none)` when nothing was skipped, reasons
    named after `SkipReason` in lower case (`range`, ...), logged by `D3DDevice_Swap` at every 600th presented frame
    (Task 7);
  - `rhi: SDL GPU device direct3d12` (Task 3: DXBC only);
  - M3a's lines: `frame <n>: <fps> fps, game QPC drift <x>%`, `run-for elapsed`, `NtCreateFile "<path>" -> "<host>":
    <status>`, `IoCreateSymbolicLink ...`.
- Produces: the test the M3b exit criteria 1–3 are measured by.

- [ ] **Step 1: Extend the title test**

In `tests/integration/test_boot.cpp`:

1. Replace the `kRunForSeconds` comment and constant (lines 18–22) with:

```cpp
// How long each title-path boot runs (--run-for), in seconds, counted from the start of the game's entry thread, which
// begins after the log does (README, "Running"). Spec M3b §5.2 sizes the run to reach presented frame 3000, the first
// `d3d: draws` line that counts title draws:
// - xd3d8 logs `d3d: draws` at every 600th presented frame (600, 1200, ..., 3000). The title starts at frame 2462
//   (survey §1), so frame 3000's line is the first that covers title frames;
// - frame n is presented about 0.97 + n / 59.94 s after the log starts (M3a trap-loop note §3: the frame 601 pacing
//   line at about 11 s, frame 3001's at about 51 s). Frame 3000 comes at about 51.0 s; at the slowest pacing that
//   criterion 3 allows (59.94 - 5% = 56.94 fps) at 0.97 + 3000 / 56.94 = 53.7 s;
// - 60 s leaves at least 6 s after frame 3000, and covers the last probe (frame 2850, about 48.5 s).
// tests/CMakeLists.txt derives the ctest TIMEOUT from this number; change both together.
constexpr unsigned kRunForSeconds = 60;

// The frames read back with --probe-frames, and what each must show (spec M3b §1 criteria 1 and 2). The first five are
// the midpoints of the boot phases (survey §1: logos 9-370, 371-733, 734-1096, 1097-1459, warning 1460-2422), the last
// three title frames after 2600. `clear` is the phase's clear colour as the probe line prints it (survey §1, confirmed
// frame range by frame range in the M3a trap-loop note, "A real window").
struct ProbeExpectation {
    uint64_t frame;
    double min_differs_percent;
    const char* clear;
    const char* phase;
};
constexpr ProbeExpectation kProbes[] = {
    {190, 2.0, "000000", "logo 1"},   {550, 2.0, "ffffff", "logo 2"},    {915, 2.0, "000000", "logo 3"},
    {1280, 2.0, "231f20", "logo 4"},  {1940, 2.0, "000000", "warning"},  {2650, 30.0, "000000", "title"},
    {2750, 30.0, "000000", "title"},  {2850, 30.0, "000000", "title"},
};
constexpr uint64_t kFirstTitleProbe = 2650;
// A probe line may name a slightly later frame than requested when the frame queue dropped the requested one (plan
// Task 3 probes the next executed frame then). 30 frames (half a second) keeps every probe inside its phase: the
// nearest phase end after a probe is 179 frames away (1459 - 1280).
constexpr uint64_t kProbeSlackFrames = 30;
```

2. In the second anonymous namespace (after `is_title_file`), add the two line parsers:

```cpp
// One `probe frame` line (spec M3b §4.7).
struct ProbeLine {
    uint64_t frame = 0;
    double differs_percent = 0;
    std::string clear;   // rrggbb, lower case
    unsigned colours = 0;
    std::string text;    // the whole line, for failure messages
};

// Parses rhi::format_probe_line's text: "probe frame <n>: <p>% differs from clear <rrggbb>, <k> colours". The line is
// searched for rather than required at the start, so a prefix the host's log callback adds does not matter.
bool parse_probe(const std::string& text, ProbeLine& out) {
    const size_t at = text.find("probe frame ");
    if (at == std::string::npos) return false;
    unsigned long long frame = 0;
    double percent = 0;
    char clear[7] = {};
    unsigned colours = 0;
    // sscanf_s wants the buffer size after a %[ argument; %6[0-9a-f] reads the six hex digits.
    if (sscanf_s(text.c_str() + at, "probe frame %llu: %lf%% differs from clear %6[0-9a-f], %u colours", &frame,
                 &percent, clear, unsigned(sizeof clear), &colours) != 4)
        return false;
    out.frame = frame;
    out.differs_percent = percent;
    out.clear = clear;
    out.colours = colours;
    out.text = text;
    return true;
}

// One `d3d: draws` line (spec M3b §4.3 "Counters"): executed and skipped draws, and how many of the skips had reason
// "range", the only reason criterion 2 allows at the title.
struct DrawStatsLine {
    uint64_t executed = 0;
    uint64_t skipped = 0;
    uint64_t range = 0;
};

bool parse_draw_stats(const std::string& text, DrawStatsLine& out) {
    if (text.rfind("d3d: draws ", 0) != 0) return false;
    unsigned long long executed = 0, skipped = 0;
    if (sscanf_s(text.c_str(), "d3d: draws %llu executed, %llu skipped", &executed, &skipped) != 2) return false;
    out.executed = executed;
    out.skipped = skipped;
    // Reasons are listed as "<reason>: <n>" only when nonzero, so a missing "range: " means 0 (xd3d8 format_draw_stats).
    const size_t range = text.find("range: ");
    out.range = range == std::string::npos ? 0 : std::strtoull(text.c_str() + range + 7, nullptr, 10);
    return true;
}
```

3. Replace the comment above the title test and its `TEST_CASE` line with:

```cpp
// Spec M3b §1 criteria 1-3 (and through criterion 3, spec M3a §1 criteria 1-3): five boots, each with a fresh
// --userdata, reach the title on the same path; the probed frames of every boot phase and of the title are drawn, not
// just cleared; the title's `d3d: draws` lines skip nothing but "range"; and nothing traps or crashes, presentation
// keeps 59.94 Hz and the game's clock keeps host time.
TEST_CASE("boot: jsrf.exe draws the logos, the warning and the title the same way on 5 runs and keeps pace") {
```

4. Build the probe list once, before the run loop (after `REQUIRE_MESSAGE(!expected_path.empty(), ...)`):

```cpp
    std::wstring probe_list;   // "190,550,...,2850"
    for (const ProbeExpectation& e : kProbes) probe_list += (probe_list.empty() ? L"" : L",") + std::to_wstring(e.frame);
```

and add it to the command line, so the `cmd` initialiser reads:

```cpp
        const std::wstring cmd = L"\"" + fs::path(JSRF_HOST_EXE).wstring() + L"\" --xbe \"" + fs::path(xbe).wstring() +
                                 L"\" --userdata \"" + userdata.wstring() + L"\" --hidden-window --run-for " +
                                 std::to_wstring(kRunForSeconds) + L" --probe-frames " + probe_list + L" --log \"" +
                                 log.wstring() + L"\"";
```

5. Replace the GPU device check

```cpp
        CHECK_RUN(log_text.find("rhi: SDL GPU device ") != std::string::npos, "no `rhi: SDL GPU device` line in the log");
```

with (spec M3b-D3: the device is created for DXBC only, which selects Direct3D 12):

```cpp
        CHECK_RUN(log_text.find("rhi: SDL GPU device direct3d12") != std::string::npos,
                  "no `rhi: SDL GPU device direct3d12` line in the log");
```

6. After the criterion 3 block (the pacing `{ ... }` block, before `#undef CHECK_RUN`), add:

```cpp
        // Spec M3b criteria 1 and 2: each probe reports enough pixels that differ from its frame's clear colour, and
        // compares with the clear colour of the phase it should fall in (a check that the boot timeline is where the
        // probes expect it).
        std::vector<ProbeLine> probes;
        size_t first_title_probe_line = lines.size();   // index in `lines` of the first probe at or after frame 2650
        for (size_t i = 0; i < lines.size(); ++i) {
            ProbeLine p;
            if (!parse_probe(lines[i].text, p)) continue;
            probes.push_back(p);
            if (p.frame >= kFirstTitleProbe && first_title_probe_line == lines.size()) first_title_probe_line = i;
        }
        std::string probe_summary;
        for (const ProbeExpectation& e : kProbes) {
            const ProbeLine* found = nullptr;
            for (const ProbeLine& p : probes) {
                if (p.frame >= e.frame && p.frame < e.frame + kProbeSlackFrames) {
                    found = &p;
                    break;
                }
            }
            CHECK_RUN(found != nullptr, "no `probe frame` line for frame ", e.frame, " (", e.phase, ")");
            if (!found) continue;
            probe_summary += "\n  " + found->text;
            CHECK_RUN(found->differs_percent >= e.min_differs_percent, e.phase, ": less than ", e.min_differs_percent,
                      "% of pixels differ from the clear colour: ", found->text);
            CHECK_RUN(found->clear == e.clear, e.phase, ": the probe compared with clear ", found->clear, ", expected ",
                      e.clear, ": ", found->text);
        }
        MESSAGE("run ", run_index, " probes:", probe_summary);

        // Spec M3b criterion 2: the `d3d: draws` lines logged after the first title probe count title frames (frame
        // 3000's line covers frames up to 3000), and every skip they report must have reason "range" (spec M3b §4.3,
        // "Allowed skips").
        int title_draw_lines = 0;
        for (size_t i = first_title_probe_line; i < lines.size(); ++i) {
            DrawStatsLine d;
            if (!parse_draw_stats(lines[i].text, d)) continue;
            ++title_draw_lines;
            MESSAGE("run ", run_index, ": ", lines[i].text);
            CHECK_RUN(d.executed > 0, "a `d3d: draws` line with no executed draws: ", lines[i].text);
            CHECK_RUN(d.skipped == d.range, "draws skipped for a reason other than \"range\": ", lines[i].text);
        }
        CHECK_RUN(title_draw_lines > 0, "no `d3d: draws` line after the first title probe (frame ", kFirstTitleProbe,
                  "): the run did not reach frame 3000");
```

Everything else in the test case stays: the title path against `tests/golden/title_path.txt`, the D:/T:/U:/Z: link
checks, no `TRAP`/`CRASH`, `run-for elapsed` at least 20 s after the `Title*.dat` open, frame 1000 within 20 s of
it, 59.94 Hz ±5% and drift ≤ 1% on every pacing line after it, one log per run kept when the run fails. With 60 s
runs those pacing checks cover the lines at frames 601 to 3001, so criterion 3 ("every 10 s window after the
title-file open", spec M3b §1) is measured over a run that reaches the title screen.

- [ ] **Step 2: The ctest timeout**

In `tests/CMakeLists.txt`, replace the integration timeout comment and value:

```cmake
  # A stalled boot fails instead of hanging the run. The title-path test makes 5 boots of kRunForSeconds (60, in
  # integration/test_boot.cpp) plus up to 60 s of slack each: 5 * (60 + 60) = 600 s. The other cases need under 120 s
  # together (a boot that is refused, two probes), so 600 + 120 = 720 s, rounded up to 750.
  set_tests_properties(integration PROPERTIES TIMEOUT 750)
```

- [ ] **Step 3: README**

Replace the `integration` row of the Tests table in `README.md` with:

```markdown
| `integration` | Needs `-Xbe`. Boots the real XBE five times, each with a fresh `--userdata`, `--hidden-window`, `--run-for 60` and `--probe-frames 190,550,915,1280,1940,2650,2750,2850`, and checks the M3b exit criteria on each run: the ordered `\Media\Title\` opens up to the first `Title*.dat` match `tests/golden/title_path.txt` (the `NtCreateFile` lines for `\??\D:\Media\Title\LogoE.dat` and `TitleE.dat`); XAPI's startup links `D:`, `T:`, `U:` and `Z:`; the GPU device is `direct3d12`; the probe of each logo screen and of the warning (frames 190 to 1940) has at least 2% of its pixels different from that screen's clear colour, and the three title probes (2650, 2750, 2850) at least 30%; the `d3d: draws` lines from the title on report no skipped draws except for reason `range`; no `TRAP` and no `CRASH`, and the process ends by `--run-for` with exit code 0 at least 20 s after the `Title*.dat` open; frame 1000 is presented within 20 s of it; and every `frame <n>` line after it reads 59.94 fps ±5% with a game QPC drift within 1%. A failing run keeps its log in the temp folder and names it. It also checks that the host refuses a corrupted patch table; that it refuses a `--data` folder that doesn't exist (no game files needed); that a crash on a guest thread reaches the crash filter; and that a guest request to return to the firmware ends the process with exit code 0 while another guest thread is still logging (the last two also need no game files) |
```

(This also settles the M3a carry-over "README's integration row omits the restored D:/T:/U:/Z: link checks".)

- [ ] **Step 4: See the new checks bite, then run the test**

The test measures what Tasks 1–11 built, so there is no failing implementation to start from. Check instead that
the new checks can fail: temporarily change the logo 1 entry of `kProbes` to `{190, 101.0, "000000", "logo 1"}`,
build, run the case, and confirm a failure that quotes run 0's `probe frame 190: ...` line and names the kept log.
Then restore `2.0` (do not commit the change).

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -NoTest -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
$env:JSRF_XBE = "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"; & "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_integration_tests.exe" --test-case="boot: jsrf.exe draws the logos*"
```

With the threshold restored, the same two commands must pass (about 5.5 minutes). Expected output per run: a
`run <i>: title at ... ms, frame 1000 at about ... ms, 6 pacing lines` message, a `run <i> probes:` message with
eight lines, five at ≥ 2% and three at ≥ 30%, and one or more `run <i>: d3d: draws ... skipped (none)` (or
`(range: <n>)`) messages.

If it fails:
- **A probe below its threshold, or a wrong clear colour:** rerun one boot by hand with
  `--probe-dir` pointing at a new folder under `$env:TEMP` (never inside the repository) and look at the
  `frame_<n>.bmp` of that probe. Debug with superpowers:systematic-debugging in the task that owns the gap (textures:
  Task 6; FVF/XYZRHW draws: Task 7; vertex programs: Task 10). Delete the folder afterwards.
- **A skip reason other than `range`:** the `warn_once` line of that reason names the cause; fix it in the owning
  task's file with a unit test first. Do not widen the allowed reasons: spec §4.3 lists only `range`.
- **Pacing outside ±5% at the title, in the debug build only, and caused by the vertex-program interpreter** (risk
  M3b-R1): first confirm the cause (the `frame <n>` lines after 2462 drop while the logo windows hold 59.94). Then
  run the same test on `win-x86-release`:
  ```powershell
  & "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-release -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
  ```
  If it passes there, criterion 3 is measured on `win-x86-release` (spec §4.5 "Cost"): add the line "criterion 3 is
  measured on win-x86-release: the debug build's interpreter holds N fps at the title" to the facts note's §10 (Task
  10's pacing bullet, which may already say so) and to the commit message. Do not loosen the ±5%.
- **A missing probe line** for a frame the run reached: the frame queue dropped it and Task 3's backend did not probe
  the next one (Task 3's `take_due_probes` rule); fix that in `libs/rhi/src/sdlgpu/frame_probe.cpp`.

- [ ] **Step 5: Run both presets**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```
```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug
```

Each in its own PowerShell process; both warning-free, everything passes (the integration test exists only in the
x86 presets: `JSRF_BUILD_HOST`).

- [ ] **Step 6: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add tests/integration/test_boot.cpp tests/CMakeLists.txt README.md
git -c user.email="jaylon@kobo.io" commit -m "Integration test for M3b exit criteria 1-3: probes of every boot phase and the title, title draw skips, M3a checks over 60 s runs" -m "Five fresh-userdata boots of 60 s with --probe-frames 190,550,915,1280,1940 (logo and warning midpoints, >= 2% not the clear colour) and 2650,2750,2850 (title, >= 30%); every d3d: draws line from the title on skips only for reason range; the GPU device is direct3d12. The M3a title path, link, TRAP/CRASH, pacing and drift checks run over the same logs. 60 s reaches frame 3000, the first d3d: draws line covering title frames. ctest TIMEOUT 750 s. <one run's probe and d3d: draws lines>" -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

---

### Task 13: Documentation and the hand check

Spec §1 criteria 4 and 6 (and the walk through all six), §5.3 (log lines), M3b-D3 (Direct3D 12), M3b-D10 (probe
options, images never committed; AGENTS rule 3), AGENTS rule 6 (README current). The umbrella spec gets "Amended by
M3b" notes where M3b built something different from its §7.4/§9 text (plan ruling R1 and spec M3b-D2–D9). The M3a
carry-over note records which items M3b settled.

**Files:**
- Create: `docs/superpowers/notes/2026-10-04-m3b-hand-check.md`
- Modify: `README.md`, `AGENTS.md`, `docs/superpowers/specs/2026-10-03-m3b-first-pixels-design.md` (status),
  `docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md` (§7.4, §9.1, §9.2, §9.3, §11),
  `docs/superpowers/notes/2026-10-03-m3a-carry-overs.md`

**Interfaces:**
- Consumes: the finished build after Task 12; the options and log lines of Tasks 3, 7 and 12; the plan's rulings
  table.
- Produces: documentation and the criterion-4 record. No code.

- [ ] **Step 1: The hand check (criterion 4)**

Build `win-x86-debug` (Task 12 left it built). Make a probe folder **outside the repository** and run with the window
shown:

```powershell
$u = Join-Path $env:TEMP ("jsrf_ud_" + [guid]::NewGuid()); $p = Join-Path $env:TEMP "jsrf_m3b_probes"; New-Item -ItemType Directory -Force $p | Out-Null; & "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\host\jsrf.exe" --xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe" --userdata $u --run-for 60 --probe-frames 190,550,915,1280,1940,2650,2750,2850 --probe-dir $p --log "$env:TEMP\jsrf_m3b_hand.log"; "exit=$LASTEXITCODE"; Remove-Item -Recurse -Force $u; Select-String -Path "$env:TEMP\jsrf_m3b_hand.log" -Pattern 'rhi: SDL GPU device|probe frame|d3d: draws|TRAP|CRASH|WARN|0xC0000017'
```

While it runs, watch the window. Afterwards open the eight `frame_<n>.bmp` files in `$p` in an image viewer. Check
and note, in words:
1. each of the four logo screens is readable (which logo, legible text, correct colours against its background);
2. the anti-graffiti warning's text is readable;
3. the title: the city, the characters and the 3D title logo with the copyright line are recognisable; note what is
   visibly approximate (for example the characters' shading, which uses texture × diffuse, M3b-D8);
4. the window title advances (`JSRF - frame <n>`), the run ends with `exit=0` and `run-for elapsed`, and the log has
   no `TRAP`, `CRASH` or `0xC0000017` (out of memory; carry-over "GPU address-space use").

Then delete the images: `Remove-Item -Recurse -Force $p`. The images show game art: they are never copied into the
repository (spec M3b-D10, AGENTS rule 3).

- [ ] **Step 2: Record the hand check**

Create `docs/superpowers/notes/2026-10-04-m3b-hand-check.md` (the name keeps the milestone's notes date):

```markdown
# M3b hand check (spec M3b §1 criterion 4)

Run by hand: win-x86-debug at commit <short hash>, Windows 11, a fresh `--userdata`, no `--hidden-window`,
`--run-for 60 --probe-frames 190,550,915,1280,1940,2650,2750,2850`, `--probe-dir` in a folder under `%TEMP%` that was
deleted afterwards. **No image of the game is committed** (AGENTS rule 3): what the window and the probe images
showed is described in words only.

| Frame | Phase | Probe line | What it showed |
|---|---|---|---|
| 190 | logo 1 | `<the probe line>` | <words> |
| 550 | logo 2 | ... | ... |
| 915 | logo 3 | ... | ... |
| 1280 | logo 4 | ... | ... |
| 1940 | warning | ... | ... |
| 2650 | title | ... | ... |
| 2750 | title | ... | ... |
| 2850 | title | ... | ... |

The window: <what was seen live, the title bar's frame count, how the run ended>.

Known approximations visible: <list, or "none noticed">.

Log: `rhi: SDL GPU device direct3d12`; `d3d: draws` lines <quote them>; no TRAP, CRASH or allocation failure.
```

Fill every `<...>` and `...` with what Step 1 showed: the probe lines are copied from the log, the descriptions are
the executor's own observations. A phase that is not recognisable fails criterion 4: stop and report it with the
probe line, instead of writing the note.

- [ ] **Step 3: README**

Earlier tasks already changed `README.md` where they changed what it describes:
- Task 3: the Direct3D 12 and Windows SDK requirements, the `--probe-frames` and `--probe-dir` rows of the options
  table, the exit-code rows `1` and `2`, the GPU-device bullet (always `direct3d12`) and the `rhi` part of the `unit`
  row;
- Task 7: the paragraph after the exit-code table (logos and warning drawn, the title's vertex-program draws skipped),
  the "once the game draws" bullet and a new `d3d: draws` bullet;
- Task 12: the `integration` row.

The `d3d: first ...` lines stay (Task 7 keeps M3a's `DrawCounters` and its first-use log line). This step brings the
rest to the finished milestone. Make these replacements in `README.md`:

1. **Status paragraph** (`**Status: milestone M3a.** ...` up to "... and the [M3a spec](...)."):
   ```markdown
   **Status: milestone M3b.** The host runs the game from its original startup code through the boot logos and the anti-graffiti warning to the title screen, in a 640×480 window, on our own Xbox kernel, Direct3D 8 (`xd3d8`) and DirectSound (`xdsound`) replacements, and the game's draws are real: the four logo screens, the warning and the title screen (the attract demo of the city and the characters under the 3D title logo) appear in the window, drawn through SDL's GPU API on Direct3D 12. Fixed-function vertex processing runs on the GPU; the game's NV2A vertex programs run in a CPU interpreter (`xshader`). Shading is approximate: the characters' pixel shaders are drawn as texture × vertex colour, and the game uses no fog or point sprites before the title, so neither is drawn. Audio is silent (milestone M6). The roadmap is in the [architecture spec](docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md) (§11, milestones), the [M2 spec](docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md), the [M3a spec](docs/superpowers/specs/2026-10-02-m3a-frames-on-screen-design.md) and the [M3b spec](docs/superpowers/specs/2026-10-03-m3b-first-pixels-design.md).
   ```
2. **The paragraph after the exit-code table:** replace the text Task 7 wrote, from "Each of the game's `Swap` calls
   presents what the game cleared and drew in that frame." through "... until the vertex-program path arrives later in
   milestone M3b.", with:
   ```markdown
   Each of the game's `Swap` calls presents the frame it drew. On the way to the title screen that is: four logo screens, each fading in and out over its own clear colour (black, white, black, dark grey), from about frame 9 to 1459; the anti-graffiti warning, from about frame 1460 to 2422; the 3D title logo flying in; and from about frame 2462 (42 s into the run) the title screen. Frames are drawn by the game's own draw calls: textures are uploaded as the game binds them, and the game's vertex programs run on the CPU.
   ```
   The sentence after it, about `docs/superpowers/notes/2026-10-02-m3a-window.png`, stays as Task 7 left it.
3. **"What you'll see"** bullets, from a real log (the Step 1 log, `$env:TEMP\jsrf_m3b_hand.log`):
   - the patch counts line: compare it with the log and update the numbers in the README's example line if they
     differ;
   - in the `d3d: draws` bullet Task 7 added, replace "`vsh` (vertex-program draws, until the vertex-program path)"
     with "`vsh` (a vertex program `xd3d8` cannot run)", and replace its last sentence, "During the logos and the
     warning the line reads `0 skipped (none)`;", with "During the logos and the warning the line reads
     `0 skipped (none)`; from the title on, only `range` may appear (spec M3b §4.3), for example
     `<the d3d: draws line at frame 3000 of the Step 1 log>`;" with that line copied from the log;
   - after that bullet, add:
     ```markdown
     - with `--probe-frames`, one line per probed frame, from the render thread (see the options above), for example:

           <the probe frame 2650 line of the Step 1 log>
     ```
     with the real line copied from the log in place of the template;
   - in the last bullet ("the game's first reads of the title screen's files ..."), replace "and the last of the
     `d3d: first ...` lines (`Begin/End`) appears" with "the last of the `d3d: first ...` lines (`Begin/End`, the
     shadow-darkening quad) appears, and the title screen is drawn".
4. **Tests table, `unit` row:** replace the passage that begins "`rhi` (frame list validation and the M3b commands" and
   ends "an exact table of its 50 replacements)" with:
   ```markdown
   `rhi` (frame list validation including the M3b commands and the arena, the frame queue, the null backend's recorded draws and textures, the probe statistics, the fixed GPU programs, and the SDL GPU backend on a hidden window: clears, draws, stencil masking, mid-frame depth-stencil clears and probe readback, skipped on a machine without Direct3D 12), `xgraphics` (Morton unswizzle, pixel expansion), `xshader` (the vertex-program decoder, each interpreter opcode and NV2A rule, and one whole program end to end), `xd3d8` (the device, Clear/Swap, the vblank source, resources, render targets, the default state, state → pipeline mapping, the pixel key, samplers, textures, the vertex path, vertex programs, fixed-function lighting and texture coordinates, the shadow-volume sequence, and an exact table of its replacements) and `xdsound` (buffers, play cursors, worker threads and an exact table of its 50 replacements)
   ```
5. **Repository layout, `libs/` row:**
   ```markdown
   | `libs/` | Platform-agnostic libraries: `xplat` (platform layer over SDL3), `xkrnl` (the Xbox kernel), `xapi` (XAPI replacements: stubs for input and memory units, and `QueryPerformanceCounter`, which reports host time in the Xbox's 733.33 MHz units), `rhi` (the render interface: frame lists with textures, clears and self-contained draw records, the frame queue, the null backend and the SDL GPU backend with its fixed HLSL programs and the frame probe), `xgraphics` (texture swizzling and pixel formats), `xshader` (NV2A vertex programs: decoder and CPU interpreter), `xd3d8` (Xbox Direct3D 8 replacements: the device, default state, draw state, textures, the vertex path, Clear/Swap into rhi frames, the 59.94 Hz vblank source), `xdsound` (silent DirectSound that keeps time: buffers, play cursors, the effects image) |
   ```

- [ ] **Step 4: AGENTS.md**

1. Layout block, the `libs/` line:
   ```
   libs/        platform-agnostic libraries (C++17): xplat (platform layer, SDL3 + per-OS files), xkrnl (kernel), xapi (XPP stubs, QueryPerformanceCounter), rhi (render interface: frame lists, SDL GPU + null backends, fixed HLSL programs), xgraphics (swizzle, pixel formats), xshader (NV2A vertex programs: decoder, CPU interpreter), xd3d8 (Direct3D 8), xdsound (DirectSound)
   ```
2. Dependency line:
   ```markdown
   Dependency direction: `game → xd3d8/xdsound/xapi → rhi/xshader/xgraphics/xkrnl → xplat`. Nothing in `libs/` may depend on `host/`; `rhi` does not depend on `xkrnl`, and `xshader` and `xgraphics` depend on nothing (pure C++, unit-tested on both presets).
   ```
3. Toolchain facts, add a bullet:
   ```markdown
   - `fxc` from the Windows SDK the developer shell selects (`WindowsSdkVerBinPath`) compiles `libs/rhi/src/sdlgpu/shaders/*.hlsl` to DXBC SM 5.1 at build time into the generated header `fixed_shaders.h` (spec M3b-D3). No compiled shader is committed. The SDL GPU device accepts DXBC only, which makes Direct3D 12 a run-time requirement.
   ```
4. After the "Kernel rules that are easy to break" list, add:
   ```markdown
   Rendering rules (M3b; spec `docs/superpowers/specs/2026-10-03-m3b-first-pixels-design.md`):
   - A draw xd3d8 cannot render is skipped with a `SkipReason` counter and a `warn_once` naming the cause, never silently (spec M3b-D9). The integration test allows only `range` skips at the title; a new reason there is a bug to fix, not a reason to add.
   - Xbox render-state and texture-stage values are NV2A GL enums, numbered as this binary indexes `D3D_g_RenderState` (`docs/superpowers/notes/2026-10-04-m3b-facts.md` §5, §7). Do not take numbers from Cxbx's `X_D3DRS_*`, which is a different numbering.
   - The game writes the `D3D_g_RenderState` slot of every simple state itself after `SetRenderState_Simple`, so the draw snapshot reads the slots (facts note §11); never derive state from the recorded (method, value) pairs.
   - Every NV2A rule the `xshader` interpreter follows (dual issue, `rcc`/`rsq` clamps, `0 × anything`, relative-address bounds, `r12` = `oPos`) is cited from the facts note §4 in the source and has a unit test.
   - Frame-probe images (`--probe-dir`) show game art: write them only to a folder outside the repository and never commit them (AGENTS rule 3). Notes describe what a frame shows in words.
   ```
5. Verified binary facts table, add rows:
   ```markdown
   | D3D default state | `0x001919C0` (called by CreateDevice's init `0x00192090`): identity transforms from `0x0019A170`, render states 57–145 from the dword table `0x0019A5C0` (skipping 116 and 135), texture-stage states from the byte table `0x0019A5A0`; facts note §5 |
   | NV2A viewport constants | `c[-38]` / `c[-37]` are the viewport scale/offset registers (`XFCTX_VPSCL` 0x3A, `XFCTX_VPOFF` 0x3B), written by `0x0018F3B0`; for 640×480 (320, −240, 16777215, 0) and (320.53125, 240.53125, 0, 0); facts note §2 |
   | Screen-space offset | `SetScreenSpaceOffset(0, 0)` stores 0.53125 (`0x0019A040`); facts note §2 |
   ```

- [ ] **Step 5: Specs**

1. `docs/superpowers/specs/2026-10-03-m3b-first-pixels-design.md`, the header's status line becomes:
   ```markdown
   - **Status:** Implemented (plan `docs/superpowers/plans/2026-10-04-m3b-first-pixels.md`; facts `docs/superpowers/notes/2026-10-04-m3b-facts.md`; hand check `docs/superpowers/notes/2026-10-04-m3b-hand-check.md`).
   ```
2. Umbrella spec `docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md`:
   - **§7.4**, after its bullets, add:
     ```markdown
     > **Amended by M3b** (spec `2026-10-03-m3b-first-pixels-design.md` §4.1). As built, `libs/xgraphics` holds what the texture upload needs: the NV2A Morton swizzle offset, rectangle unswizzle, and expansion of the swizzled formats to RGBA8 (`xgraphics::swizzle_offset`, `unswizzle_rect`, `a8r8g8b8_to_rgba8`, ...). The game's own `XG*` entry points still run natively in the XBE (M3a plan ruling P3).
     ```
   - **§9.1**, after the existing "Amended by M3a" block, add:
     ```markdown
     > **Amended by M3b** (§4.2; plan rulings R1–R6). The recorder gains textures (`create_texture`, `update_texture`, `destroy_texture`: RGBA8, BC1 and BC2 with mips, ids allocated by the recorder and stable across frames), `clear` inside a pass, and `draw`. A draw is recorded as **one self-contained `rhi::DrawCall` value**: pipeline state, `ProgramKey`, vertex layout, viewport, two texture bindings with samplers, vertex and pixel uniforms by value, and arena ranges for its vertices and 16-bit indices. That replaces the stateful `set_*` calls listed below: there are no ordering rules between set-commands to validate, and every draw in a recorded frame describes itself (§10's trace). Vertex, index and texture bytes live in a per-frame arena owned by the `FrameList`; there are no `Buffer`, `Target` or `Program` objects yet, and a dropped frame hands its texture commands to the next one. The `sdlgpu` backend renders into an offscreen 640×480 RGBA8 colour texture with a D24S8 depth-stencil texture (D32F-S8 where the device lacks D24S8), blits it to the swapchain, and can read frames back (the frame probe). Its programs are one fixed, uniform-driven HLSL family compiled to DXBC by `fxc` at build time, so the device takes DXBC only and runs on Direct3D 12; there is no shader pack and no runtime compiler. `Caps`, scissor, separate alpha blending, depth bias and markers are not built yet.
     ```
   - **§9.2**, before "**Resolution and aspect**", add:
     ```markdown
     > **Amended by M3b** (§4.3, M3b-D5–D9). Textures: a side table keyed by the resource header (`xd3d8::detail::TextureCache`) creates the backend texture on first bind and uploads again after `LockRect`/`LockBox`; DXT1 and DXT2/3 go up unchanged as BC1/BC2, swizzled A8R8G8B8 and X1R5G5B5 are unswizzled and expanded by `xgraphics`, and any other format binds opaque magenta. No write-watch or hash fallback is built: no texture is written without a Lock up to frame 12300 (facts note §8). Vertex and index data are copied per draw into the frame arena, with base vertex applied during the copy, instead of cached per buffer; `Begin`/`End` collects its vertices on the device. XYZRHW vertices and vertex-program outputs are converted to clip space on the CPU. The default render and texture state are loaded at `CreateDevice` and `Reset` from the XDK's own tables in the mapped XBE. Framebuffer aliasing, P8, linear formats and resolution scaling are not built: nothing before the title uses them.
     ```
   - **§9.3**, after "**Uniform limits:** ...", add:
     ```markdown
     > **Amended by M3b** (§4.4, §4.5, M3b-D2, M3b-D8). The first `xshader` piece is the NV2A vertex-program decoder and **CPU interpreter** (`xshader::decode`, `xshader::run`), built before any translator. It is the reference interpreter §10 asks for, and xd3d8 runs it for every vertex-program draw (about 25k vertices a frame at the title). Fixed-function vertex processing runs on the GPU through `rhi`'s fixed programs, and fixed-function texture stages map to a two-stage pixel key rather than to combiner definitions; pixel shaders are approximated as texture × diffuse. The SDL GPU device takes **DXBC only**. The translator front ends, the combiner front end, `shaders.pak` and SPIR-V (Vulkan) arrive with M5.
     ```
   - **§11**, the M3 row's exit-criteria cell becomes:
     ```markdown
     Boot logos and title screen render (shading may be wrong). Split in two (M3a-D1): **M3a** (done) runs the game to its title screen with the draws accepted as logged no-ops and the window showing the game's clear colour; **M3b** (done) makes the draws real, so the logos, the warning and the title are visible.
     ```
     and the bullet "M3a is implemented (...). M3b is the next milestone; it needs its own spec." becomes:
     ```markdown
     - M3a and M3b are implemented (specs `2026-10-02-m3a-frames-on-screen-design.md` and `2026-10-03-m3b-first-pixels-design.md`; records in `docs/superpowers/notes/`). M4 is the next milestone; it needs its own spec.
     ```

- [ ] **Step 6: The M3a carry-over note**

In `docs/superpowers/notes/2026-10-03-m3a-carry-overs.md`:

1. Replace the heading `## Must be handled in M3b (they matter once draws and render-to-texture are real)` and its
   first three bullets (AddRef, Initial viewport, SetRenderState_Simple mapping) with:
   ```markdown
   ## Raised for M3b (status after M3b)

   - **AddRef with parent recursion. Still open.** M3b did not need it: up to frame 12300 the game only ever binds the back buffer and the auto depth surface (facts note `2026-10-04-m3b-facts.md` §8, item 2), so no texture level is bound as depth. `D3DDevice_GetDepthStencilSurface` (libs/xd3d8/src/device.cpp, `Common += 1`) still differs from 0x0018DA70, which calls `D3DResource_AddRef` 0x00192950 and AddRefs the Parent when a surface's refcount is 0; the same applies to `GetBackBuffer` and a future `GetRenderTarget`. Fix it with render-to-texture.
   - **Initial viewport. Resolved in M3b** (plan Task 5): the default state loaded at `Direct3D_CreateDevice` and `D3DDevice_Reset` includes the whole-target viewport {0, 0, 640, 480, 0, 1}, as SetRenderTarget 0x0018D0F0 leaves it in the original; tested by `tests/xd3d8/test_default_state.cpp` ("CreateDevice sets all ten transforms from the table's identity and a whole-target viewport").
   - **SetRenderState_Simple mapping. Not needed.** The game writes the `D3D_g_RenderState` slot of each simple state itself right after `SetRenderState_Simple` (facts note §11 shows the pattern), and M3b's draw snapshot reads those slots. The recorded (method, value) pairs stay for diagnostics only.
   ```
2. The **Draw counting** bullet: append ` Still open after M3b: \`DrawCounters\` and its \`d3d: first ...\` lines
   are kept as they were; the new \`DrawStats\` (spec M3b-D9) counts executed and skipped draws by reason, not
   primitive types.`
3. The **GPU address-space use** bullet: append ` Rechecked in M3b: the five 60 s integration runs and the hand
   check (to frame ~3500, every title texture uploaded, with the GPU driver loaded) logged no allocation failure
   (\`0xC0000017\`). Recheck again when stages load (M4).`
4. In "Smaller items", in the "Docs:" bullet, delete "README's integration row omits the restored D:/T:/U:/Z: link
   checks;" (Task 12 rewrote that row).
5. Add at the end of the note:
   ```markdown
   ## From M3b (known approximations, for M5 and later)

   - Pixel shaders PS 1 and PS 4 (the characters) are drawn as texture × diffuse (spec M3b-D8); register combiners are M5.
   - Fixed-function lighting covers emissive, ambient and one directional light; other lights `warn_once` and are ignored. Every lit draw before the title saturates to white, so this is exact there (facts note §8).
   - Fixed-function draws get the NV2A's 0.53125-pixel screen-space offset through a shifted viewport, but not its 1/16-pixel snap of each vertex; pre-transformed draws get both (plan ruling R7).
   - Normals reach camera space through WORLD·VIEW's upper 3×3, not its inverse transpose, which differs only under a non-uniform scale (spec M3b §4.4).
   - Fog, point sprites and vertex blending are not drawn (never enabled before the title). The three single-pixel point draws per title frame draw as size-1 points.
   - A texture updated in the middle of a frame after an earlier draw of that frame used it is not modelled (plan ruling R3).
   - The writer of STENCILPASS ZERO (seen in the census, facts note §8) was not located (facts note §11).
   ```
   If the facts note's §10 records that criterion 3 is measured on `win-x86-release` (Task 10 Step 12 or Task 12,
   risk M3b-R1), add a bullet: "The vertex-program interpreter does not hold 59.94 Hz at the title in the debug build;
   criterion 3 was measured on win-x86-release (facts note `2026-10-04-m3b-facts.md` §10)."

- [ ] **Step 7: Build, and check that no image is staged**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```
```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug
```
```powershell
git -C "C:\Users\jaylo\JSRF Decompilation" status --porcelain
```

Each build in its own PowerShell process: warning-free, everything passes (the `validate_symbols` ctest also reads
nothing this task touches). `git status --porcelain` must list only the files of this task: no `.bmp`, `.png` or
other image.

- [ ] **Step 8: Walk the exit criteria, then commit**

Go through spec M3b §1 one by one; put the evidence in the commit message:
1. **Logos and warning visible:** Task 12's integration test passes, 5 runs, fresh `--userdata` each; quote run 0's
   five `probe frame` lines (190–1940) from its `run 0 probes:` message.
2. **Title visible:** the same test; quote run 0's three title probe lines and one `d3d: draws` line after frame
   2650 (no skips except `range`).
3. **M3a's criteria:** the same test's title path, link, TRAP/CRASH, pacing and drift checks; quote one pacing line
   after frame 2462 (`frame 3001: ...`). If the facts note's §10 records the release ruling (risk M3b-R1), say so.
4. **Hand check:** `docs/superpowers/notes/2026-10-04-m3b-hand-check.md`.
5. **Unit tests:** list the test cases and match each area of criterion 5:
   ```powershell
   & "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\tests\jsrf_tests.exe" --list-test-cases | Select-String -Pattern 'swizzl|BC|DXT|pipeline|state|pixel key|primitive|quad|fan|XYZRHW|decod|opcode|dual|rcc|rsq|arl|relative|clamp|vs144'
   ```
   Every area must have at least one case: unswizzle, the BC block layout, state mapping, the pixel key, primitive
   conversion, the XYZRHW conversion, the microcode decoder, each interpreter opcode and NV2A rule, vs144 end to end;
   and `rhi` through its null backend. If an area has none, stop and report it as a gap in the task that owns it,
   rather than committing.
6. **Builds and docs:** Step 7's builds; README (status, options, log lines, Direct3D 12, Windows SDK) and AGENTS.md
   (layout, dependency rule, fxc, rendering rules) updated.

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add README.md AGENTS.md docs/superpowers/specs/2026-10-03-m3b-first-pixels-design.md docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md docs/superpowers/notes/2026-10-04-m3b-hand-check.md docs/superpowers/notes/2026-10-03-m3a-carry-overs.md
git -c user.email="jaylon@kobo.io" commit -m "Document M3b: README status, probe options and log lines, Direct3D 12; AGENTS rendering rules; spec status and umbrella amendments; hand check" -m "Exit criteria (spec M3b §1): 1. <five logo/warning probe lines> 2. <three title probe lines; a d3d: draws line> 3. <a pacing line after frame 2462; release ruling if any> 4. docs/superpowers/notes/2026-10-04-m3b-hand-check.md 5. <the test cases per area> 6. win-x86-debug and win-x64-debug warning-free, all tests pass; README and AGENTS.md updated. Umbrella spec: §7.4, §9.1 (self-contained DrawCall records, arena, offscreen back buffer, DXBC fixed programs), §9.2 (texture side table, per-draw copies), §9.3 (CPU interpreter as the reference, DXBC only), §11 (M3b done). Carry-overs: initial viewport resolved, SetRenderState_Simple mapping not needed, draw counting still per kind, M3b approximations listed." -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

---

