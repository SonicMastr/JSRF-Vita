# M3b render survey: what JSRF draws in its first ~70 s

Research for the M3b ("first pixels") design (spec `docs/superpowers/specs/2026-10-03-m3b-first-pixels-design.md`), at `main` f0e8e4b. Evidence is (a) a runtime census from temporary logging in every libs/xd3d8 entry point, one 70 s run
(`--hidden-window --run-for 70`, fresh `--userdata`), and (b) read-only Ghidra checks (addresses are Ghidra VAs).

Census caveat: the census wrote 131 MB (1.8 M lines). Up to the title the game kept 60 fps (frame 2401 at 41.2 s,
as in M3a). In the 3D title scene the logging cost about 70 ms per frame, so only frames 2462-2827 (366 title frames)
were recorded. Per-frame figures below are averages over those 366 frames; the game's own work per frame is the same.

The census instrumentation (temporary hooks in every xd3d8 entry point), the log aggregators, an NV2A vertex
microcode disassembler and a DXT decoder were throwaway research scripts and are not committed. The texture and
microcode dumps were deleted after inspection; no game data is kept.

---

## 1. Boot timeline (frames are Swap counts, 59.94 Hz)

| Frames | Time | Clear colour | What is drawn (per frame) | Texture |
|---|---|---|---|---|
| 0-8 | 1.0-1.1 s | 0 | nothing | - |
| 9-370 | 1.3-7 s | FF000000 | logo 1: 2 x DrawIndexedVertices (tri list, 6 idx); fade quad (DrawVertices strip, 4 v) in the in/out ramps only | tex 11 |
| 371-733 | 7-13 s | FFFFFFFF | logo 2, same draws | tex 11 |
| 734-1096 | 13-19 s | FF000000 | logo 3, same | tex 11 |
| 1097-1459 | 19-25 s | 00231F20 | logo 4, same | tex 11 |
| 1460-2422 | 25-41.5 s | FF000000 | anti-graffiti warning screen: 2 DIV + fade quad | tex 12 |
| 2423-2461 | 41.5-42.2 s | 0 | transition: 15 DIV/frame with vs144, no texture (title logo animating in) | - |
| 2462 on | 42.2 s on | 0 | **title screen**: 3D attract demo (city + characters) + 3D title logo + copyright line, ~563 draws/frame | ~115 textures |

* The "fade quad" is an untextured XYZRHW strip whose diffuse alpha ramps (first vertex 0,0, diffuse `FC000000` ... `FF000000`).
* Each frame: `Clear(0, NULL, 0xF3, 0, 1.0, 0)` then `Clear(..., 0x03, ...)` and `Clear(..., 0xF0, colour)`; title frames do
  `0xF3` at the start and `0x03` (Z + stencil only) again before the title-logo overlay.
* `title.adx` opens at 41.8 s, the first Begin/End at 42.4 s. The Title loader (0x00039410) loads `Title*.dat/.bin`
  and `playdemo00.dat` at 1.3 s, so the title screen is the play-demo replay behind the logo. The M3a trap-loop note
  calls this the "attract demo"; it is what the player sees as the title screen.
* Logos and warning come from `LogoE.dat` (262,256 B = two 512x512 DXT1 images, tex 11 and 12). Tex 11 is an atlas:
  "Presented by SEGA" (on white and on black), "Created by Smilebit", Dolby Digital, three ADX logos. Each logo phase
  picks different UVs.

## 2. Draw calls

### 2.1 Logos and warning (frames 9-2422): trivial
* All draws: FVF `0x1C4` = XYZRHW | DIFFUSE | SPECULAR | TEX1, stride 32, stream 0 only, pixel shader 0 (fixed function).
* `DrawIndexedVertices(D3DPT_TRIANGLELIST=5, 6, idx)` x2 per frame from VB #38 (re-locked twice a frame, Lock caller
  0x00155E4B), and `DrawVertices(D3DPT_TRIANGLESTRIP=6, 0, 4)` (fade) from VB #1.
* Sample vertex: x=160 y=165 z=0.50001 rhw=0.6529 diffuse FFFFFFFF specular 0 uv=(4/512, 3/512). UVs are normalised.
* One render-state set (RS 1) and one texture-stage set (TS 1) for every draw (sections 4 and 5).
* Viewport {0,0,640,480,0,1} always. No transforms matter (XYZRHW).

### 2.2 Title (frames 2462+), per frame
* ~563 draws/frame: 155,797 DIV tri-list + 47,251 DIV tri-strip over 366 frames (425 + 129 per frame);
  DrawVertices point list (1 vertex, 3/frame), **quad list (D3DPT_QUADLIST=8, 4 v, 2/frame)**, strip (1/frame);
  1 Begin/End strip pair per frame (immediate mode, 2 x 4 vertices). No *UP draws at all.
* ~277k indices/frame (about 92k triangles); 187k of them are the city (FVF 0x202).
* Streams: always exactly 1 (stream 0). All index buffers 16-bit, via `SetIndices` (base vertex used).
* Order in a frame (frame 2700): Clear F3 -> city (FVF 0x1C2 sky, then runs of 0x202/0x112/0x142) -> characters and
  props (programmable VS, some with PS) -> stencil shadow volumes (FVF 0x42, 16 + 16 draws, RS 11/12) -> Begin/End
  full-screen 50%-black quad masked by stencil (RS 13) -> sparkles (vs57, quad list) -> **Clear 0x03** -> title
  logo + copyright (vs144, 51 draws: 46 with tex 13, 1 with tex 14, 4 untextured).

| Vertex path | Draws/frame | Indices/frame | Notes |
|---|---|---|---|
| FVF 0x202 XYZ\|TEX2, stride 28 | 231 | 187k | city; 2 textures (stage 1 = tex 146 shading atlas, CLAMP, uses UV set 1) |
| FVF 0x112 XYZ\|NORMAL\|TEX1, 32 | 51 | 3.5k | some with camera-space-normal texgen + texture transform |
| FVF 0x042 XYZ\|DIFFUSE, 16 | 32 | 13.5k | stencil shadow volumes |
| FVF 0x142 XYZ\|DIFFUSE\|TEX1, 24 | 10 | 0.4k | incl. the quad-list sparkles |
| FVF 0x1C2 XYZ\|DIFFUSE\|SPECULAR\|TEX1, 28 | 4 | 0.6k | sky |
| FVF 0x1118 XYZB2\|NORMAL\|TEX1 (+0x1000), 40 | 1 | <10 | the only draws with LIGHTING=1 (VERTEXBLEND stays 0) |
| FVF 0x1C4 XYZRHW..., 16/32 | 2 | - | Begin/End quads |
| Programmable VS (18 distinct) | 230 | 73k | section 3 |

* Transforms: VIEW (0) is set once to identity at frame 0; the game puts view x world into **WORLD (6), set before
  nearly every draw (562/frame)**; PROJECTION (1) 18/frame; TEXTURE0 (2) 15/frame, TEXTURE1 (3) 32/frame. Sample
  projection: rows (1,0,0,0) (0,1.333,0,0) (0,0,0.00767,0.00767) (0,0,-0.00767,0) — standard D3D z/w in [0,1].
* Fixed-function lighting: `LightEnable(0, TRUE)` once a frame, LIGHTING=1 only in RS 14/18/20 (~1-2 draws/frame
  with normals). Fog is never enabled (FOGENABLE 0 in every state set) although shaders write oFog.
* Texgen: TCI = 0x10000 (D3DTSS_TCI_CAMERASPACENORMAL) with TEXTURETRANSFORMFLAGS = COUNT2 on stage 0 (TS 3, ~10
  draws/frame) or stage 1 (TS 10, ~32 draws/frame): environment/sphere mapping through TEXTURE0/1 matrices.
* Immediate mode (Begin(6)/End, FVF 0x1C4): `SetVertexData4f(3 = DIFFUSE, 0,0,0,0.498)`, `(4 = SPECULAR, 0)`,
  `SetVertexData2f(9 = TEXCOORD0, u, v)`, `SetVertexData4f(-1 = D3DVSDE_VERTEX, x, y, 0.5, 0.5)`. One quad is all
  (-1,-1) (degenerate), the other covers 0..640 x 0..480: the stencil-shadow darkening pass.
* DrawVertices point list (1 vertex, FVF 0x112, POINTSPRITEENABLE 0, point size 1): 3 single-pixel points per
  frame (likely flare/occlusion probes); harmless if dropped.

## 3. Vertex shaders

* 154 programmable vertex shaders are created at boot (frame 0, wrapper 0x0014E28A; the survey said 153 + 1). Every
  header is type **0x2078** ("xvs", none of type 0x7378 screen-space). 10-73 instructions each.
* Only **18 distinct** shaders (the list names 17; the M3b facts note found 19 used to frame 12300, adding vs45 and vs91) are used up to frame 2827, all in the title scene (vs88, vs67, vs76, vs144, vs57, vs15,
  vs30, vs14, vs2, vs21, vs64, vs130, vs32, vs132, vs6, vs127, vs148; ids are creation order). Logos use none.
* Declarations: one stream, five layouts only:
  `v0=FLOAT3 v1=FLOAT3 v2=FLOAT2` (32 B: vs144, vs148);
  `v0=FLOAT3 v1=PBYTE4 v2=FLOAT3 v3=FLOAT2` (36 B: vs88/67/76/64/32);
  `v0=FLOAT3 v1=FLOAT1 v2=PBYTE4 v3=FLOAT3 v4=FLOAT2` (40 B: vs57/14/2);
  `v0=FLOAT3 v1=FLOAT1 v2=PBYTE4 v3=FLOAT3 v4=FLOAT2 v5=FLOAT2` (48 B: vs15/30/21/130/132/6/127).
  PBYTE4 (D3DVSDT 0x44) is the bone-index vector (used through `arl a0`); FLOAT1 is a blend weight. **No
  NORMPACKED3, FLOAT2H, SHORT* or D3DCOLOR types** in any used declaration.
* Microcode (a throwaway disassembler, NV2A field layout as in xemu's vsh.c): opcodes over all 154 shaders
  are dp4, mul, dp3, mov, mad, add, arl, rcc, rsq, min, max, sge, slt — **no lit/exp/log/dst/dph/rcp**. All 154 use
  MAC+ILU dual issue; 143 use `c[a0+n]` relative addressing (bone palettes).
* **Every one of the 154 ends with the XDK viewport fix-up**: `mul oPos.xyz, r12, c[-38]` + `rcc r1.x, r12.w` +
  `mad oPos.xyz, r12, r1.x, c[-37]` (exactly one c[-38] use each; in 51 shaders other instructions are scheduled after
  it). c[-38]/c[-37] are D3D's viewport scale/offset constants, which xd3d8 never writes (in the original, D3D
  computes them itself; D3D_UpdateProjectionViewportTransform 0x0018E9C0 is in the same family). M3b must either
  supply them and undo the screen-space mapping in the translated shader, or rewrite those three instructions.
* Constants: `SetVertexShaderConstant` ~1,460 calls/frame, registers c0-c14 plus 4-register bone matrices at c11..c94 (starting
  from c11 up, callers 0x0014DBFB, 0x0014DC28, 0x0014DDFB, 0x0014E130). c7-c10 hold the world-view-projection
  matrix (used by `dp4 oPos`). Nothing uses negative registers except the c[-38]/c[-37] pair. `SetShaderConstantMode`
  is never called at run time (default 96-constant mode). Highest register written: c94 (`SetVertexShaderConstant(91, ..., 4)`).
* vs144 (title logo, 12 instructions): `r0 = v0 * c11..c14` then `oPos = r0 * c7..c10`, `oD0 = c1` (constant colour),
  `oT0 = v2.xy`, `oFog = r0.z`, then the fix-up.

## 4. Render state (D3D_g_RenderState read at each draw, plus the SetRenderState_Simple map)

22 distinct state sets in the whole run; 1 (RS 1) for all logos and the warning. RS 1 (values are Xbox = GL enums):

| State | RS 1 | Title variations |
|---|---|---|
| ALPHABLENDENABLE / SRC / DST / BLENDOP | 1 / SRCALPHA 0x302 / INVSRCALPHA 0x303 / ADD 0x8006 | blend off (RS 3/16); ONE/ONE-ish additive DEST=ONE (RS 19-21); ZERO/ONE (shadow volumes); SRC=DSTCOLOR 0x306, DST=ZERO (RS 22) |
| ALPHATESTENABLE / FUNC / REF | 1 / GREATER 0x204 / 0 | same everywhere |
| ZENABLE / ZFUNC / ZWRITE | 1 / LEQUAL 0x203 / 1 | ZWRITE 0 and ZFUNC GEQUAL 0x206 in shadow passes |
| CULLMODE | CCW 0x901 | CW 0x900 (shadow pass 1), NONE 0 (RS 18-20) |
| STENCILENABLE / FUNC / REF / PASS | 0 / ALWAYS / 0 / REPLACE 0x1E01 | **stencil shadow volumes**: INCR 0x1E02 / DECR 0x1E03 passes, then LEQUAL ref 1 test |
| SHADEMODE / DITHER / FILLMODE | SMOOTH / 1 / SOLID | - |
| FOGENABLE / LIGHTING / SPECULARENABLE | 0 / 0 / 0 | LIGHTING 1 in RS 14/18/20, SPECULARENABLE 1 in some |
| PSTEXTUREMODES | 0 | 0x8421 (all four stages PROJECT2D) in title sets |
| COLORWRITEENABLE / FRONTFACE | **0 / 0 (never set; see below)** | same |

**State defaults are missing in xd3d8.** The original CreateDevice (0x0018E460 -> 0x00192090) calls 0x001919C0,
which sets identity transforms (0x0019A170), render states 57..145 from the dword table at 0x0019A5C0 (skipping
MULTISAMPLEMODE and SWAPFILTER), ZENABLE from the auto depth buffer, all four stages' texture states from the byte
table 0x0019A5A0 (COLOROP DISABLE except stage 0 MODULATE, ALPHAOP SELECTARG1, TCI = stage) and
SetScreenSpaceOffset(0,0). xd3d8 skips this, so every state the game never sets reads 0 — notably
**COLORWRITEENABLE = 0** (the default is 0x01010101; the game never sends NV2A 0x358) and FRONTFACE 0. M3b must load
these defaults at CreateDevice (or treat them as defaults when it builds rhi state), or every draw would be masked.

## 5. Pixel pipeline

* Fixed function (pixel shader 0) for ~96% of draws: 10 texture-stage sets. Logos (TS 1): stage 0 COLOROP MODULATE
  (TEXTURE, DIFFUSE), ALPHAOP MODULATE (TEXTURE, DIFFUSE), filters LINEAR/LINEAR/mip LINEAR, WRAP, LODBIAS -0.8.
  Stages 1-3 hold MODULATE(TEXTURE, CURRENT) with no texture bound.
  * Ghidra: the XDK fixed-function combiner builder **0x00197F90** loops over stages until COLOROP == DISABLE
    (0x001983E9-0x001983F5, no texture check). Its argument helper **0x00197EF0** returns 0xFFFFFFFF for
    D3DTA_TEXTURE when `device->Textures[stage]` (0x0019BC78 + 4*stage) is NULL, and 0x0019835E-0x00198388 then turn
    that stage into a pass-through. So **a stage whose args name TEXTURE but has no texture passes CURRENT through**;
    without that rule the logos would come out black.
  * Title ops used: MODULATE, SELECTARG1, SELECTARG2, BLENDTEXTUREALPHA (0x0E, TS 9); args TEXTURE, CURRENT,
    DIFFUSE; address WRAP or CLAMP (3); filters always LINEAR.
  * FVFs without DIFFUSE (0x202, 0x112) need the D3D default diffuse (opaque white).
* Pixel shaders: 11 `D3DPIXELSHADERDEF`s created at boot (frame 0). Only **PS 1 and PS 4** are used (with vs15/vs6
  and vs21: 3 textures, 21 draws/frame, characters), plus `SetPixelShaderConstant(0, ..., 2)` (21/frame) and
  `SetPixelShader(0)` 21/frame. PS 1/4: 6 general combiner stages, texture modes PROJECT2D x4, stage 0 `r0 = v0 * t0`,
  later stages blend t2/t3 by alpha (lerps) and multiply by c0. A generic "t0 x diffuse" gets those draws roughly
  right.
* The 9 unused definitions include two with bump-env-map texture modes (PS 10/11: stage 1 mode 6) and one with 8
  stages (PS 9). M3b can ignore them.

## 6. Textures

* Created 236, bound 117 by frame 2827 (stage 0: 113 distinct; stage 1: only 145, 146, 27; stage 2: only 221).
* **All created with D3DDevice_CreateTexture from the upload helper (return 0x0014F7C1); every texture lock is
  `D3DTexture_LockRect` from 0x0014EF5C** (1,162 locks, all before or during loading); no Register'd textures, no
  surface locks, no volume or cube textures, no palettes (P8 never created).
* Bound formats: **DXT1 (0x0C) 85, DXT2/3 (0x0E) 29, A8R8G8B8 swizzled (0x06) 2, X1R5G5B5 swizzled (0x03) 1**. No
  linear (LIN_) format is ever bound, so no unnormalised-UV handling is needed yet. Sizes 32-1024 square
  (1024x1024: one DXT3 graffiti atlas). Mip levels 1-8 (38 with 7, 36 with 8, 21 with 6, 17 with 1).
* Also created but never bound: L8 128x128 (0x00), LIN_R5G6B5 512x512 and 128x128 (0x11), X8R8G8B8 (0x07),
  DXT3 512x512 x4 / 256 x2 (made at frame 2, probably font pages).
* Format check (decoded offline, then deleted): DXT data is stored block-linear (not swizzled) and decodes correctly
  (tex 11 shows the SEGA/Smilebit/Dolby/ADX atlas, tex 12 the anti-graffiti warning, tex 14 a white-on-alpha DXT3
  copyright line, tex 13 a 32x32 grey ramp in 4x4 cells that colours the 3D title logo). A8R8G8B8 / X1R5G5B5 decode
  correctly with the Morton swizzle (x bit first, interleaved): tex 146 is a lighting/blob atlas, 145 similar.
* Dirty tracking: a hash of level 0 at each bind (re-hashed every 30 frames) never changed after the first bind
  (0 changes), so in this window **textures are written once, through Lock, before first use**.

## 7. Render targets, copies, buffers

* `SetRenderTarget` once per frame (0x0014D361), **always the back buffer** (Format 0x11120, Size 0x131DF27F,
  depth `0x03950250`). No render-to-texture, no CopyRects, no GetSurfaceLevel, no offscreen Clear, no texture whose
  Data points into a render target. A 512x512 LIN_R5G6B5 texture + a registered 512x512 LIN_D24S8 surface (tex 2/3,
  frame 0, Register return 0x0014F458) and tile slot 2 (SetTile twice at frame 0) are set up but unused before 70 s.
* Swap: always `Swap(0)`.
* Buffers: 797 vertex buffers (CreateVertexBuffer, return 0x0014D53E) and 781 index buffers (0x0014D575), all D3D
  created (no XGSetVertexBufferHeader + Register at run time). Mesh buffers are locked once at load; dynamic ones are
  re-locked every frame (logo VB #38 2x/frame, fade VB #1, title VB #11 and two more, ~3 locks/frame). There is no
  Unlock, so M3b must treat a Lock as "may change until the next draw that uses it".
* Hazard: in frame 2423 (logo fade-out) a DIV reads VB #38 whose first vertex is garbage (`001CCFB8 00000009 ...`):
  the memory looks reused. Uploads must tolerate nonsense vertices (no asserts on vertex values).

## 8. What M3b minimally needs

Logos and warning (frames 9-2422) need only:
1. Default render/texture state at CreateDevice (section 4) — at least COLORWRITEENABLE = 0x01010101.
2. XYZRHW vertex path (FVF 0x1C4: position.xy in pixels, z, rhw; D3DCOLOR diffuse as BGRA; UV) for indexed tri lists
   and tri strips from locked vertex/index buffers.
3. DXT1 upload (pass-through; SDL GPU BC1), alpha blend SRCALPHA/INVSRCALPHA, alpha test GREATER 0, depth LEQUAL,
   cull CCW, linear filtering, wrap.
4. Fixed-function stage 0 MODULATE(TEXTURE, DIFFUSE) for colour and alpha, with the "TEXTURE without a texture =
   pass-through" rule (section 5), so untextured fade quads read diffuse.
   A generic "texture x diffuse, or diffuse alone when no texture" shader **shows the logos and warning exactly**.

Title screen (frames 2462+) additionally needs:
5. Fixed-function T&L for FVF 0x202, 0x112, 0x142, 0x1C2, 0x042, 0x1118: WORLD(=view x world) x VIEW(identity) x
   PROJECTION, missing diffuse = white, two UV sets (TCI), camera-space-normal texgen with a texture matrix (can be
   skipped at first), one directional light for a couple of draws (can be skipped).
6. An NV2A vertex-program translator for 18 shaders (13 opcodes, MAC+ILU pairs, a0 relative addressing, c0-c91, and
   the c[-38]/c[-37] viewport fix-up). Without it, 41% of the title's draws (characters, title logo vs144, sparkles)
   are missing. A stop-gap (one generic shader with c7-c10 as WVP and no skinning) would draw the logo and static
   props but not skinned characters correctly.
7. DXT3 (BC2) and swizzled A8R8G8B8 / X1R5G5B5 textures with mips (Morton unswizzle, BGRA -> RGBA, 1555 -> 8888).
8. Quad lists (DrawVertices prim 8) converted to indexed lists; Begin/End immediate quads through a ring buffer.
9. Stencil (D24S8): INCR/DECR passes with colour writes off (ZERO/ONE blend), then the LEQUAL-ref-1 darkening quad.
   Without stencil the darkening quad halves the brightness of the whole scene; skipping RS 11/12/13 draws is an
   acceptable stop-gap.
10. Pixel shaders: a register-combiner translator is not needed for a recognisable title; mapping PS 1/4 to
    "t0 x v0" draws the characters with base texture only. Fixed-function sets cover 96% of draws.
11. Depth/stencil clears mid-frame (Clear 0x03 before the overlay) and Clear rectangles count 0 only.

So: a fixed-function-only M3b shows the logos, the warning screen and the city background of the title, but not
the title logo itself (vs144, 51 draws/frame) or the characters. Translating only vs144 (12 instructions, no a0,
no skinning) would add the title logo; the other 17 shaders are the characters and props.

## 9. Open questions

* XYZRHW z range: the logos pass z = 0.5, rhw = 0.65, and the shadow quad z = 0.5, rhw = 0.5. Whether the NV2A
  expects z in [0,1] or in depth-buffer units ([0, 2^24-1] for D24S8) for pre-transformed vertices was not checked;
  with ZFUNC LEQUAL against a cleared 1.0 both readings pass, so it does not block the logos.
* The values of c[-38]/c[-37] (scale (320, -240, zscale), offset (320 + 0.5?, 240, ...), screen-space offset) were
  not read out of D3D (0x0018E9C0 and its callers); the translator design needs them, or must replace the tail.
* What NV2A does with a combiner input whose texture stage is PROGRAM_NONE outside the fixed-function path (PS 1/4
  bind 3 of 4 stages). Not needed while PS are approximated.
* What the title draws after 2827 frames (the play demo may change scenes; textures 5-10, 15/16 and the render-to-
  texture setup at frame 0 are still unused). A longer census without per-draw logging (aggregate counters only)
  would cover 60-120 s at full speed.
* The two DIV draws per logo frame were not taken apart vertex by vertex (likely one quad per atlas part, e.g.
  "Presented by" + "SEGA").
* The single-point draws (prim 1) and the 0x1000 bit of FVF 0x1118 (D3DFVF_LASTBETA_* on Xbox?) were not looked up.
