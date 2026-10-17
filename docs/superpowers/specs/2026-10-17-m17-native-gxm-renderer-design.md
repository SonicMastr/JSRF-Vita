# M17: a native libgxm renderer that beats vitaGL

Status: design, 2026-10-17. Builds on M16 (`2026-10-10-m16-cortex-a9-design.md`), whose GPU-only vertex
contract, offline shader seed, clocks and pacing it keeps.

## Mandate

On 2026-10-17 the user lifted the 2026-10-13 deferral of native GXM work (spec M16, "GPU timing and effective
draw state"; `notes/2026-10-13-m16-vitagl-only.md`): "Let's go ahead and try to do a hyper-optimized gxm backend
again, but do it right, and with our sdk knowledge of gxm via our skills." Asked what went wrong before: "it was
too slow and never beat vitaGL". The same day the user approved logic catch-up ticks and added "60fps is a
priority even after" (spec M16-D12).

So this milestone has one acceptance test, stated before any code: **the GXM renderer replaces vitaGL as the
Vita's default only when it is at least as fast as the production GLES2 renderer on every measured scene, on the
same devkit, in the same session (M17-D17).** Correctness gates come first (M17-D15, D16); a GXM build that is
correct but slower stays behind its option, and its measurements say why.

## Where the frame goes today (the evidence this design answers)

Production: `--renderer gles2` over vitaGL ed51b21 with the O3 fragment seed, clocks 444/222/222/166 MHz,
swap waiting for flip n-2 (M16-D10, D11, D15). Device medians of fast-route213, 2026-10-17, three interleaved
control runs and two fast-vertex-lowering (FVL) runs each:

| Window (frames) | GLES2 control | GLES2 + FVL | What it shows |
|---|---:|---:|---|
| intro, 121-1111 | 59.4-59.9 | 59.7 | full speed already |
| heavy scene, 1171-1441 (about 294 draws a frame) | 9.82-9.85 | 7.93-7.94 | FVL's per-draw CPU attribute scan costs more than its GPU saving: the scene is CPU-bound |
| 1531-1621 | 25.7-25.8 | 28.1-28.5 | GPU-sensitive |
| gameplay, 1681-2941 (about 72-103 draws a frame) | 34.98-35.00 | 38.23-38.32 | GPU-sensitive: a vertex-only change gains 9.2% |

The memory mode of these runs is DevKit Size (449,839,104 free user bytes at boot,
`Desktop/jsrf-razor/JSRF-gpuopt-control-a-20261017/game-final.log:3`); a retail Vita is Console Size.

Instrumented costs (recon of 2026-10-17, from the M16 notes; markers inflate them by an estimated 2-4 ms):

- **Render thread** after the clock change: 20.9 ms a frame, of which vitaGL-facing work (two `glBufferData`
  per draw because vitaGL patches a vertex program per buffer offset, the patcher lookup on every draw, uniforms
  copied twice and the whole default buffer re-sent, 3 KiB of NV2A constants per NV2A draw) is about 8.3 ms, and
  the RHI's opaque-alpha vertex scan 7.6 ms. In the marker-free capture the render thread is busy 55.4% of wall
  time.
- **Game thread**: 35.8 ms scheduled with markers (about 27 ms without them, by the marker estimate), busy 72.8%
  of wall time in the marker-free capture. It is a co-limiter today.
- **GPU**: no trace at the 222 MHz clock. At 111 MHz the vertex job was 48.6-49.8 ms and the fragment job
  52.4-55.0 ms a frame, the fragment pipe 97% busy (`notes/2026-10-16-m16-gpu-vertex-cost.md`). FVL's gain says
  the GPU still limits gameplay.

Consequences for this design:

1. Native GXM removes the vitaGL-facing render-thread work (3-6 ms a frame, estimate), runtime GLSL-to-Cg
   compilation (the 300 s cold compile and 35 s gameplay stall of `notes/2026-10-16-m16-offline-shader-seed.md`),
   and the upload barriers. That alone moves FPS little while the game thread and GPU limit the frame.
2. It wins FPS only if it also takes the GPU levers that vitaGL hides (M17-D9 to D12) and keeps the render thread
   cheap per draw, so that the heavy scene's 294 draws cost little.
3. 60 fps also needs the game thread under 16.7 ms a frame. That is separate work (MH3's pipelined draw is the
   model; M17-D19 records it) and is not this milestone's acceptance test.

## Why the 2026-10-10/11 diagnostic backend never beat vitaGL

`libs/rhi/src/gxm/` (about 30 commits, last code commit `848be5e`) reached guest-hash parity over 2,998 frames
and is otherwise a list of what not to repeat (`notes/2026-10-11-m16-gxm-game-parity.md`,
`2026-10-11-m16-gxm-admission-performance.md`, `2026-10-10-m16-gxm.md`):

- it filtered textures in the shader (4-8 point taps) to reach 2/255 of the CPU reference, where production GLES2
  uses the SGX's hardware filters on the same GPU;
- it ran host numeric admission per draw and sent about 42% of NV2A draws to a CPU fallback; its top CPU hot spots
  were admission functions;
- fixed-stage draws ran the generic combiner interpreter (231,309 draws over the route; 1.4 s per full-screen
  stage at 111 MHz in a fixture);
- strict NV2A vertex programs at O1 only;
- a 768 KiB geometry pool (14,069 mid-scene flushes over the route);
- it never fit Console Size memory with the native host's 64 MiB heap, was never selectable, had no probes, and
  was measured only at the stock 111 MHz GPU clock with hashing on, so it never had an FPS figure;
- every SGX capture of it failed to export.

Reusable: the portable planners and their tests (`texture_heap`, `stream_slots`, `blend_keys`,
`raster_state`), the offline bank tools (`tools/gxm/`), the Cg emitters (`xshader::build_cg_vertex`,
`CombinerDialect::NativeCg`), `apps/gxm_smoke` and the census (`--rhi-census`). The Vita-only sources
(`*_vita.cpp`) have not compiled since `848be5e`.

## Decisions

### M17-D0: scope and naming

A new backend, `rhi::gxm::Renderer`, selected with `--renderer gxm` on the Vita (CLI, README, tests in the same
change, AGENTS rule 6). Built when the CMake option `JSRF_RHI_GXM` is ON (default OFF until M17-D17 passes, then
ON for the Vita). GLES2 stays linked and selectable; one process initializes only the renderer it selects (vitaGL
touches libgxm only in `vglInit*`, so linking it costs nothing when unused; `notes` toolchain recon §7.3). The
diagnostic's admission and CPU-fallback paths are not used by `gxm`; the diagnostic itself stays buildable until
M17 ships, then its unused parts are removed.

### M17-D1: correctness contract

The GLES2 contract, not the diagnostic's:

- combiner and stage math within 2/255 of `xshader::combiner` (spec M5 §2.1), checked on device fixtures sampled
  at texel centres or with point filtering so filtering is not under test;
- NV2A vertices GPU-only (spec M16-D3, the 2026-10-14 GPU-only ruling): strict lowering, or the bounded lowering
  exactly where `VertexDrawData::lowering()` selects it; no host numeric admission, no CPU fallback;
- texture filtering, rasterization and depth comparison by the SGX hardware, as production does;
- game level: the same deterministic input gives byte-identical guest hash logs under `gxm` and `gles2`, and probe
  frames within the tolerance of M17-D16;
- every remaining difference from GLES2 is listed in the spec with its reason (M17-D7's partial mip chains, D8's
  LOD bias).

### M17-D2: one owner, one immediate context, a synchronous execute

The render (main) thread owns libgxm: one immediate context (a process may have only one; a context cannot be
used by several threads at once, libgxm Overview), created at renderer start and used only inside `execute()`.
No deferred contexts and no precomputed draws in this milestone: they only parallelize or cache command building,
which is not where the time goes (`notes/2026-10-14-m16-gxm-threading-reference.md`; MH3 measured 15.30 to 14.51
ms a packet with an unchanged displayed rate). Nothing on the frame path calls `sceGxmFinish`; it is for
teardown and allocation-failure recovery only (the SDK calls it "quite expensive").

### M17-D3: memory placement for Console Size

Every GPU allocation lives in CDRAM (112 MiB) or physically contiguous main memory (26 MiB in Console Size), never
in the user RAM the guest block and heap leave (about 6 MiB in Console Size,
`notes/2026-10-09-m15-memory.md:249-256`):

| Allocation | Where | Size (initial; census-sized) |
|---|---|---|
| parameter buffer | CDRAM (required) | 16 MiB |
| VDM / vertex / fragment rings, fragment USSE ring | CDRAM | libgxm defaults (128 KiB / 2 MiB / 512 KiB / 16 KiB) |
| patcher buffer, vertex USSE, fragment USSE | CDRAM | 1 MiB, 2 MiB, 4 MiB (the diagnostic ran out at 64 KiB vertex and fragment USSE) |
| display buffers | CDRAM | 3 × 960×544×4, 256-byte aligned |
| 640×480 back buffer colour + depth/stencil | CDRAM | about 2.5 MiB |
| texture arena (best fit, 64-byte granules) | CDRAM | at least 24 MiB (route peak 19,882,272 B / 230 images) |
| frame-slot rings (M17-D5) | uncached contiguous main (`USER_MAIN_PHYCONT_NC_RW`, whole MiB) | 3 slots, census-sized (largest frame geometry 5,590,848 B) |

Host bookkeeping stays in the heap. The whole budget is allocated before the guest block's threads start and is
checked with every reserve *held* (never allocate-then-free), in Console Size, by a boot log line naming each
pool and the free bytes left (M17-D15 gate). Memblock granularity (CDRAM 256 KiB, contiguous 1 MiB) and the
2,048-memblock limit mean pools are a few large blocks sub-allocated by the renderer.

### M17-D4: frame walk and state shadowing

`execute(frame)` keeps the RHI's order (validate, apply texture commands, walk `commands()` with one counter per
kind) and adds nothing per draw that GLES2 does not need. Each draw compares its state against a shadow of what is
bound on the context and emits only the changed calls: vertex program, fragment program, vertex stream base,
textures per unit, user uniform buffer bases, depth func/write, stencil, cull, polygon mode, fragment-program
enable, viewport. libgxm state is sticky across draws and scenes except the default uniform buffer reservation
(libgxm Overview; SDK guide §4.7-4.10), so the shadow survives scenes and is reset only where libgxm resets state
(`sceGxmBeginScene` resets viewport and region clip). Polygon mode persisting across scenes, the W clamp default
(1e-5, disabled once at start), POINT/LINE polygon modes and the zero-colour-mask trap are in the shadow's tests
(the diagnostic's device findings, recon §3 item 22).

Budget: the render thread spends at most 1.5 ms per 100 draws in `execute()` on the devkit (release libgxm
behaviour differs from the devkit's debug libgxm; both are reported). Measured by M17-D17's render-thread scope.

### M17-D5: frame slots instead of per-draw buffers

Three frame slots, each a contiguous region in uncached main memory holding that frame's vertex runs, index
runs and uniform blocks, filled with sequential (NEON) copies of only the runs a draw references. A slot is reused
after the fragment notification of the last scene that used it has passed: notifications are compared with
wrap-safe serials (`uint32_t(*notification - submitted) >= 0x80000000u` means pending, MH3's rule). When a slot
cannot hold a frame, the renderer flushes the scene mid-way (`sceGxmMidSceneFlush` with
`PRESERVE_DEFAULT_UNIFORM_BUFFERS`) and waits for the oldest slot, and counts it; a frame that cannot fit at all
fails with an explicit error naming the bytes. Non-indexed draws use one static sequential `uint16_t` index buffer
(the GPU draws only indexed primitives). Data is written before the draw call that reads it (libgxm requires
it). This replaces vitaGL's two `glBufferData` per draw.

### M17-D6: uniforms by change frequency

- **NV2A constants**: a user uniform buffer (`BUFFER0`) holding exactly `VertexDrawData::constants()` (the static
  bindings in order, or all 192 for relative addressing). It is written into the frame slot once per *distinct*
  constant set: consecutive draws whose `VertexDrawData` shares the same constant storage (shared_ptr identity) or
  equal bytes reuse the previous block and skip the `sceGxmSetVertexUniformBuffer` call. This removes the 3,072
  bytes a draw GLES2 sends today.
- **Combiner and stage numeric uniforms** (`CombinerUniforms`, stage colours, alpha reference): a fragment user
  buffer per distinct value set, built on the stack and copied once (MH3: 13.3% to 11.0% of render time).
- **Per-draw scalars** (`nv_target`, texture scales, viewport terms): the default uniform buffer, reserved per draw
  only when the bound program has one (`sceGxmProgramGetDefaultUniformBufferSize` > 0).
- Buffers are 64-byte aligned (SLC flush behaviour, SDK guide §4.10).

### M17-D7: textures

- A CDRAM texture arena with copy-on-write for textures updated while the GPU may still read them, retired by
  fragment notification (the diagnostic's `texture_heap` planner, kept with its tests).
- BC1/BC2 as swizzled UBC1/UBC2 (block-compressed formats require a swizzled layout); BC2 colour endpoints
  normalized to the order the SGX decodes as four colours (the diagnostic's device finding). RGBA8 swizzled, so
  MIRROR (swizzled-only on the SGX) and cache-friendly minification work. Uploads write CDRAM directly or by
  `sceGxmTransferCopy` with a notification; there is no `glFinish`/readback barrier.
- Samplers are per binding: the texture control words are copied by value at `sceGxmSetFragmentTexture`, so each
  binding gets the filter and address modes of its own stage, removing GLES2's one-sampler-per-texture deviation
  (`libs/rhi/src/gles2/texture_store.h:10-12`). A memo maps (texture, sampler key) to prepared control words.
- **Partial mip chains** (common in this game: 512² with 8 levels and similar): GXM samples the levels the game
  supplied, as the NV2A does. GLES2 samples only level 0 of an incomplete chain (`gl_formats.h:159-161`), which is
  GLES2's deviation, not the reference. For the GLES2 pixel comparison (M17-D16) a qualification switch makes GXM
  sample level 0 only; production samples the chain (correct and cheaper to minify).
- Unbound stages sample a 1×1 opaque white texture (the RHI rule).

### M17-D8: LOD bias

The SGX takes LOD bias in the texture control word in eighths (`sceGxmTextureSetLodBias(texture, (bias×8)+31)`,
−3.875 to +4). A bias that is an exact eighth goes into the control word and the shader reads non-dependently. A
bias that is not stays exact through `tex2Dbias` in the shader, as GLES2 does. Quantizing a non-eighth bias is a
later, separately measured option (pixel difference against GPU time) and is off by default.

### M17-D9: shaders from our own emitters, compiled offline

- Cg is generated by the repository's emitters, not by vitaGL's GLSL translator (which forces `tex2Dbias`
  dependent reads and strips precision): `xshader::build_cg_vertex` (strict and bounded), `CombinerDialect::NativeCg`
  for combiners, a new Cg dialect of `stage_source` for fixed stages (none exists today), and the fixed-function
  vertex program. The GLSL path stays as a test oracle.
- Every draw class has a specialized program: there is no generic interpreter on the frame path (the diagnostic's
  fixed-stage draws ran one).
- Programs are compiled offline by the PSP2 SDK's `psp2cgc` (profiles `sce_vp_psp2`, `sce_fp_psp2`), registered
  directly with the shader patcher after `sceGxmProgramCheck`. Optimization level and precision per family are
  the highest that pass the device fixtures: fragment at `-O3` (the O3 seed drew 280 of 280 frames identical to
  O1), strict vertex programs at the highest level whose device fixtures stay exact, bounded vertex programs at
  `-O3`, with fast math off for strict NV2A vertex stages. Vertex programs stay in parallel mode (selects, no
  data-dependent branches; checked with `psp2shaderperf`).
- Half-precision combiner chains are a measured option (M17-D12), not the default.

### M17-D10: the offline bank

- **Identity.** A program's key is its complete structural identity: the family, every input that changes its
  source (all XVS words and the lowering mode for NV2A vertex programs; the 42-word combiner key; the stage key;
  the fixed-function vertex key), the compile options and the bank format version. Lookup hashes the key; a match
  is confirmed by full-key equality (spec M16's rule).
- **Patched objects.** The patcher creates a vertex program per (bank program, vertex layout) and a fragment
  program per (bank program, blend info, output format); both are cached for the run with full-key equality and
  released only after the GPU is done and they are unbound.
- **Collection on the PC.** The key derivation is portable code shared by the Vita renderer and a PC collector:
  `--gxm-identities <folder>` with `--renderer null` (or any renderer) writes each key the GXM renderer would ask
  for, so a PC run of an input route gives the device's keys, as `--shader-identities` does for GLES2 today.
- **Build.** A tool compiles the collected keys with `psp2cgc`, verifies each GXP (`sceGxmProgramCheck`-equivalent
  checks on the PC, sizes, SDB options) and packs one bank file: a sorted key table and 16-byte-aligned GXPs. The
  bank holds programs derived from the game's shaders, so it is never committed and the tool refuses an output
  folder inside the repository (AGENTS rule 3; the three existing PowerShell bank drivers get the same refusal).
- **Delivery.** The bank is a file on `ux0:` (next to the shader cache), loaded once at renderer start and kept for
  the run. Rebuilding it needs no relink.

### M17-D11: misses never stall the frame

A key missing from the bank is never compiled on the render thread. The renderer counts it, logs it once with its
key, appends the key to a miss file on `ux0:` for the next bank build, and skips the draw (counted, as the RHI's
skip rule demands). `--gxm-strict-bank` (used by every qualification run) makes the first miss fatal. A complete
bank for the routes the game ships with is part of M17-D15's gate.

### M17-D12: GPU levers vitaGL hides

Each is a separate, measured change after the backend works (M17-D17's method), kept only if it gains GPU time
and passes the device fixtures:

1. **Depth/stencil load and store from the whole frame.** The FrameList is complete before `execute`, so the
   renderer knows, per target, whether a pass's depth is read later in the frame. A pass loads depth only when an
   earlier scene of the frame stored it and this pass does not clear it first; it stores depth only when a later
   pass reads it. A leading depth clear becomes the background depth, not a drawn clear. Depth carried across
   frames (a first pass with no depth clear) is detected, logged once and that target always stores from then on
   (MH3's fallback; MH3 measured 19.7 to 17.5 ms of 3D work from load/store elimination). vitaGL purges depth on
   every attach instead (`gl_driver.h:97-100`).
2. **Non-dependent texture reads** (M17-D8) and specialized fixed-stage programs (M17-D9).
3. **Higher optimization levels** per family (M17-D9).
4. **Half-precision colour chains** where the combiner fixtures stay within 2/255 (MH3: 19.06 to 16.53 ms GPU), with
   RGBA math split into two two-component chains (MH3's device bug with four-component half MODULATE).
5. **Full-mask variants for opaque-alpha targets** (MH3's `_a1`: a draw that writes RGB only to a target whose
   stored alpha is known to be 1 uses a full colour mask and A=1, keeping hidden-surface removal; MH3 20.89 to
   18.53 ms GPU).
6. **Draw order inside a scene is the game's.** The SGX flushes on a discard-to-opaque transition; reordering is
   out of scope because the RHI's command order is binding.

### M17-D13: display and present

Three CDRAM display buffers (960×544, A8B8G8R8, 256-byte aligned), one sync object each. The present scene samples
the 640×480 back buffer with the hardware bilinear filter into the centred 725×544 rectangle (the RHI's present
rule; black bars). The display-queue callback calls only `sceDisplaySetFrameBuf(..., SCE_DISPLAY_SETBUF_NEXTFRAME)`
and `sceDisplayWaitSetFrameBuf` (no libgxm call is allowed there: `SCE_GXM_ERROR_INVALID_THREAD`).
`displayQueueMaxPendingCount` starts at 3 and a device run decides between 3 and 4 (MH3 uses buffers + 1 because
the callback publishes completion just before libgxm retires its entry; 2 to 3 pending flips took MH3's displayed
rate from 30.5 to 42.0 fps). The render thread adds no vblank wait; M16-D11's swap pacing in xd3d8 is unchanged.
`sceGxmPadHeartbeat` runs once per frame for Razor.

### M17-D14: threads and cores

The display-queue thread's core is chosen with the init affinity flag, away from the game thread. Pinning the
game, render, audio and worker threads to the three application cores (created on their final core: MH3 found
changing a started thread's affinity had no effect) is measured once on GLES2 first and kept only if it gains;
today no thread is pinned (`libs/xplat`, `host_native`: no affinity call).

### M17-D15: correctness gates (in order, each on the devkit)

1. The Vita GXM sources build at HEAD, `apps/gxm_smoke` passes, and `sceGxmInitialize` succeeds in a process that
   links vitaGL without initializing it.
2. The M17-D3 budget allocates and holds in Console Size with the guest block, 64 MiB heap and 8 MiB reserve held,
   and the boot logs every pool.
3. Device fixtures: every stage and combiner program family within 2/255 of the CPU reference at texel centres;
   NV2A vertex programs (strict and bounded) exact against `xshader::run` through readback, including the RCC
   signed-zero, `0 × anything` and relative-address cases (the gpu-vertex-cost note's step 1).
4. The fast-route213 and attract (`none.txt`) routes run to the end under `--renderer gxm --gxm-strict-bank`
   with zero misses, zero skipped draws other than the RHI's allowed `range` skips, and guest hash logs
   byte-identical to `--renderer gles2` from the same deterministic input.
5. Probes (M17-D16) within tolerance of GLES2.

### M17-D16: probes and image comparison

`take_due_probes` / `report_probe` are implemented (the diagnostic never had them): the back buffer is read with
a `sceGxmTransferCopy` into a probe buffer after the frame's fragment notification, written top row first, on
`host0:` only (a `ux0:` probe costs about 9 s and trips the 10 s token watchdog). GXM probes are compared with
GLES2 probes of the same deterministic run (with M17-D7's level-0 switch on): the per-pixel maximum channel
difference and the count of pixels beyond 2/255 are reported per frame. The tolerance for passing is set from a
GLES2-against-GLES2 control (two runs of the same build) plus the documented deviations; a difference beyond it
is investigated draw by draw with the FrameList record/replay tool (rebuilt in the repository: record on the PC,
replay on the Vita, byte-identical frame lists).

### M17-D17: performance gate (the acceptance test)

- Method: `notes/vita-devkit-measurement` hygiene. Reboot the devkit, then interleave GLES2 production and GXM
  builds A-B-A-B in one session, catch-up off, no hashing, no probes, production clocks, the same memory mode
  (Console Size for the decision runs; DevKit Size results are reported but do not decide).
- Windows: intro (121-1111), heavy scene (1171-1441), 1531-1621 and gameplay (1681-2941) of fast-route213, plus the
  attract demo. Medians of the 30-frame FPS lines.
- Pass: GXM's median is at least GLES2's in every window, and no window is more than one run-to-run spread
  below. Also reported: the render thread's `execute()` ms per frame and per draw, GPU job times from correlated
  PMON traces (the method that works on this devkit; SGX capture export does not), slot flushes and misses.
- Only then does `JSRF_RHI_GXM` default ON and `--renderer gxm` become the Vita's default. GLES2 stays as a
  selectable fallback for at least one milestone.

### M17-D18: PC testability

- Everything that decides (frame walk, shadow-state deltas, slot and serial accounting, retirement order, depth
  load/store planning, blend and sampler key canonicalization, BC block reorder and UBC2 normalization, budgets,
  bank keys and lookup) is portable code with doctests on both presets and the portable check.
- The Vita execution core is compiled on the desktop against a narrow libgxm recording shim
  (`tests/cmake/vita_gxm/`, like `tests/cmake/vita_*`), and its call sequences are asserted: scene pairing,
  reservation before draw, data written before draw, nothing from the display callback, retirement only after
  notification, no `sceGxmFinish` on the frame path.
- Bank programs are reflected on Windows through the SDK's `gxm_tool.dll` (it implements the `sceGxmProgram*`
  functions) when the SDK is installed; the test skips without it.

### M17-D19: what this milestone does not do

- The game thread (about 27 ms a frame uninstrumented) is the other 60 fps limiter. Overlapping the game's draw
  with the next update on another core (MH3's pipelined draw: 36.2 to 42.9 fps) and further native hot paths are
  a separate milestone; M17 only reports the game thread's time next to the renderer's.
- The RHI's opaque-alpha vertex scan (7.6 ms a frame on the render thread) and frame validation (1.1 ms) are RHI
  work, not backend work; caching the scan's result by vertex-buffer identity is a separate change measured on
  both renderers.
- No precomputed draws, deferred contexts, MSAA, widescreen or upscaling.

## Order of work

1. Spikes on the devkit (each decides a design value; results go into `notes/2026-10-17-m17-gxm-spikes.md`):
   build and run `gxm_smoke` at HEAD (D15.1); hold the D3 budget in Console Size (D15.2); one correlated PMON
   trace of GLES2 gameplay and the heavy scene at 222 MHz (where the GPU time goes); a profile of the heavy scene
   (why FVL loses 19% there); display queue depth 3 against 4 (D13).
2. Portable core with tests (D4, D5, D6, D10 keys, D12.1 planning, D18).
3. Emitters: the Cg stage dialect, the fixed-function vertex program in Cg, bank collection and build tool.
4. The Vita execution core on the recording shim, then on the device: init and budget, display and present,
   textures, scenes and targets, draws, probes.
5. Correctness gates D15, then the performance gate D17, then the GPU levers of D12 one at a time, each measured.
6. Default switch, README, spec status.

## Risks

- **Not faster.** If the render thread is not on the critical path in a window, GXM cannot gain there; D12's GPU
  levers are where the frame time is. The gate stops a slower default either way.
- **Bank completeness.** A route the PC collector never ran has misses on the device; the strict-bank runs and
  the miss file make them visible, and a miss skips a draw rather than stalling.
- **Hardware filtering against the CPU reference.** The diagnostic saw 3/255 in one bilinear fixture; fixtures
  therefore test at texel centres, and the game-level comparison is against GLES2 on the same GPU.
- **Console Size memory.** The diagnostic failed it in user RAM; D3 keeps the renderer out of user RAM, and gate
  D15.2 checks it before anything else is built on it.
