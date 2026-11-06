# M17: a native libgxm renderer that beats vitaGL

Status: design, 2026-10-17, revised after a five-lens adversarial review; M17-D5a (zero-copy frame arenas) added after
spike S6 the same day. Builds on M16 (`2026-10-10-m16-cortex-a9-design.md`): its GPU-only vertex contract
(`2026-10-14-m16-gpu-only-vertices.md`), offline shader seed, clocks, pacing and logic catch-up stay.

## Mandate

On 2026-10-17 the user lifted the 2026-10-13 deferral of native GXM work (spec M16, "GPU timing and effective draw
state"; `notes/2026-10-13-m16-vitagl-only.md`): "Let's go ahead and try to do a hyper-optimized gxm backend again,
but do it right, and with our sdk knowledge of gxm via our skills." Asked what went wrong before: "it was too slow
and never beat vitaGL". The same day the user approved logic catch-up and added "60fps is a priority even after"
(spec M16-D12).

So this milestone has one acceptance test, fixed before any code: **the GXM renderer becomes the Vita's default only
when it is at least as fast as the production GLES2 renderer, within the measured run-to-run spread, in every
measured scene, and at least as fast in the GPU-sensitive scenes, on the same devkit in one session (M17-D17).**
Correctness gates come first (M17-D15, D16). A GXM build that is correct but not faster stays behind
`--renderer gxm`, and its measurements say why.

## What the evidence says (and what it does not)

The measured GLES2 configuration (the Vita's default is `--renderer gles2` without `--gpu-vertices`; GPU NV2A
vertices are the M16 qualification option every measurement below uses, and the D17 GLES2 arm and the renderer a
refused bank falls back to are this configuration): `--renderer gles2 --gpu-vertices` over vitaGL ed51b21 with the O3 fragment seed, clocks
444/222/222/166 MHz, swap waiting for flip n-2 (M16-D10, D11, D15). Device medians of
`tests/integration/inputs/fast_route213.txt`, 2026-10-17, DevKit Size, three interleaved control runs and two
fast-vertex-lowering (FVL) runs; the runs also wrote a probe of frame 1329 to `ux0:` (about 9 s), so the heavy-scene
window will be re-measured without it:

| Window (frames) | GLES2 control | GLES2 + FVL | Reading |
|---|---:|---:|---|
| intro, 121-1111 | 59.4-59.9 | 59.7 | vblank-capped |
| heavy scene, 1171-1441 (576.5 draws a frame in the census, spikes note S9; this table first said about 294, corrected by M18) | 9.82-9.85 | 7.93-7.94 | FVL is slower here; the leading hypothesis is FVL's per-draw attribute scan on the game thread (`libs/xd3d8/src/vertex_program.cpp:241`). The limiter is unmeasured until step 1's profile |
| garage, 1531-1621 | 25.7-25.8 | 28.1-28.5 | GPU-sensitive |
| gameplay, 1681-2941 (about 72-103 draws a frame) | 34.98-35.00 | 38.23-38.32 | GPU-sensitive: a vertex-only change gains 9.2% |

No GLES2 baseline exists in Console Size, the memory mode of a retail Vita; step 1 measures one. In one device
probe run FVL lost a fixed-function draw at attract frame 8500; repeat runs of both builds were byte-identical to
control there, the PC never reproduces it, and the draw is one FVL's arithmetic cannot touch, so it is an open one-off of
the device path, not an FVL property (recorded in `notes/2026-10-16-m16-gpu-vertex-cost.md`). FVL's compacted-draw scan
read the wrong vertices; that was fixed (`notes/2026-10-16-m16-gpu-vertex-cost.md`).

Instrumented costs (markers inflate them by an estimated 2-4 ms a frame; the M16 notes give the sources):

- **Render thread**: 20.9 ms a frame after the clock change. vitaGL-facing work is about 8.3 ms: two `glBufferData`
  per draw (vitaGL patches a vertex program per buffer offset), a patcher lookup per draw, uniforms copied twice and
  the whole default buffer re-sent, and the NV2A constants of each draw (3,072 bytes for a relative-addressed program,
  113 of the 124 programs in the XBE; one vec4 per binding otherwise). The opaque-alpha vertex scan is another 7.6 ms
  and frame validation 1.768 ms (`notes/2026-10-16-m16-whole-frame-costs.md`). Marker-free, the render thread is busy 55.4% of wall time.
- **Game thread**: 35.8 ms scheduled with Razor scopes at 444 MHz, on a build before the dispatch page index and the
  M16-D11 Swap fix; busy 72.8% of wall time marker-free. A co-limiter. This bullet first estimated "roughly 29 ms
  without" the scopes, by subtracting a scaled guess of their cost. M18 corrects it to about 20-21 ms: a marker-free
  capture measured 21.5 ms, and zero-copy gameplay ran at 47.76 fps while the game thread limited the frame
  (`notes/2026-10-18-m18-game-thread-facts.md` §5).
- **GPU**: no trace at the 222 MHz clock. At 111 MHz the vertex job was 48.6-49.8 ms and the fragment job 52.4-55.0
  ms a frame (`notes/2026-10-16-m16-gpu-vertex-cost.md`).

What native GXM can and cannot win:

1. It removes the vitaGL-facing render-thread work (3-6 ms a frame, estimate), runtime GLSL-to-Cg compilation (a
   300 s cold compile and 35 s gameplay stalls, `notes/2026-10-16-m16-offline-shader-seed.md`) and the upload
   barriers. That moves FPS little while the game thread and GPU limit the frame, but it is required for 60 fps: the
   render thread alone is close to the 16.7 ms budget.
2. Several GPU levers usually credited to native GXM are already available or already taken under vitaGL: production
   vitaGL never forces depth load or store (`scripts/build_vitagl.sh:49`; vitaGL `gxm.c:517-520`), the O3 fragment
   seed ships, non-dependent reads were measured under GLES2 with no gain (34.68 against 35.00), and MH3's full-mask
   `_a1` variants are driver-independent. **GXM-only levers** are: clears turned into background depth/stencil
   (vitaGL draws a clear quad), half-precision colour chains (vitaGL's translator strips precision), LOD bias in the
   texture control word where the shader would read dependently, per-binding samplers, partial mip chains, and
   uniform placement in secondary-attribute registers chosen per program.
3. 60 fps also needs the game thread under 16.7 ms a frame. That is separate work (MH3's pipelined draw is the model,
   M17-D19), not this milestone's acceptance test.

## Why the 2026-10-10/11 diagnostic backend never beat vitaGL

`libs/rhi/src/gxm/` (about 30 commits, last code commit `848be5e`) reached guest-hash parity over 2,998 frames
(`notes/2026-10-11-m16-gxm-game-parity.md`) and is otherwise a list of what not to repeat
(`notes/2026-10-11-m16-gxm-admission-performance.md`, `notes/2026-10-10-m16-gxm.md`):

- it filtered textures in the shader (4-8 point taps, every one a dependent read) where production GLES2 uses the
  SGX's hardware filters;
- it ran host numeric admission per draw and sent about 42% of NV2A draws to a CPU fallback; its top CPU hot spots
  were admission functions;
- fixed-stage draws ran the generic combiner interpreter (231,309 draws over the route; 1.4 s per full-screen stage
  at 111 MHz in a fixture);
- strict NV2A vertex programs at O1 only, and a 768 KiB geometry pool (14,069 mid-scene flushes over the route);
- it never fit Console Size memory with the native host's 64 MiB heap, was never selectable, had no probes, and was
  measured only at the stock 111 MHz GPU clock with hashing on, so it never had an FPS figure;
- every SGX capture of it failed to export.

What carries over (M17-D21 lists the split exactly): its BC1/BC2 block reorder and UBC2 endpoint normalization, UBC
mip-layout math, copy-on-write revision and fragment-epoch retirement rules, line-strip expansion
(`diagnostic_support`), blend-key canonicalization, the psp2cgc invocations and digest checks of `tools/gxm/`, the
combiner *math* of `CombinerDialect::NativeCg` (its sampling is replaced, M17-D9), `xshader::build_cg_vertex`
(changed, M17-D9), the fixed-function Cg (`libs/rhi/src/gxm/shaders/fixed_function.vert.cg`, `fixed_vertices.cpp`) as
a starting point, `apps/gxm_smoke`'s check files (retargeted, M17-D15) and the census (`--rhi-census`, extended,
M17-D10). Its device findings are binding (the "GXM traps" list in M17-D4).

## Decisions

### M17-D0: scope, options and selection

- A new backend, `rhi::gxm::Renderer`, selected with `--renderer gxm` on the Vita (CLI, README and CLI tests in the
  same change; AGENTS rule 6). Its sources are compiled into every Vita build (`scripts/vita_build.sh` always builds
  them), so they never rot; the CMake option `JSRF_RHI_GXM_DEFAULT` (OFF until M17-D17 passes) chooses only the Vita's
  default renderer.
- `supports_nv2a_vertices()` returns true unconditionally: GXM is GPU-only and has no CPU-vertex mode. `--renderer
  gxm` takes no `--gpu-vertices`; the CLI keeps refusing `--gpu-vertices` without `--renderer gles2`, with the message
  "--gpu-vertices requires --renderer gles2 (gxm always runs NV2A vertices on the GPU)". `defer_vertex_compilation`
  does not apply: gxm compiles nothing at run time.
- One process initializes only the renderer it selects. vitaGL touches libgxm only from `vglInit*` (vitaGL ed51b21
  `gxm.c:370-387`, reached from `vgl.c:226` and `:549`), so linking it costs nothing when gxm runs; gate D15.1 checks
  it on the device.
- The diagnostic's Vita-only sources (`*_vita.cpp`, the `JSRF_GXM_SHADER_DIR` bank and its verifier, `sampling.cginc`)
  are not maintained during M17 and are removed when gxm lands. The portable planners and their doctests, the bank
  tools, the emitters and the census stay in every build until M17-D21's split replaces them.
- The bounded NV2A lowering is today `JSRF_GLES2_FAST_VERTEX_LOWERING`. It becomes renderer-neutral as
  `JSRF_FAST_VERTEX_LOWERING` (the old name stays an alias for one milestone). GXM builds and the PC key collector use
  the same value, recorded in the bank header (M17-D10). FVL no longer loses (spec M16-D3a, 2026-10-17: with the proof on
  the render thread and the recordings reserved once it is at or above the strict build in the heavy scene, the garage
  and gameplay on the devkit, and has no heap failure), so it is the Vita's default (ON) and GXM builds follow the same
  default as the GLES2 build: a GXM build has the lowering unless `-DJSRF_FAST_VERTEX_LOWERING=OFF`, and its bank must
  be built with it (the bank header's value and the build's must agree, M17-D10). The desktop presets and the PC key
  collector default to OFF; collecting keys for a production bank or shader seed takes `-DJSRF_FAST_VERTEX_LOWERING=ON`.

### M17-D1: correctness contract

The GLES2 contract, not the diagnostic's:

- combiner and stage colour math within 2/255 of `xshader::combiner` (spec M5 §2.1), checked by device fixtures that
  sample at texel centres or with point filtering, so filtering is not under test (on the device "at a texel centre" means
  1/256 of a texel past it, with every LOD at least 0.2 from a mip-level boundary: the SGX truncates the bilinear
  fraction to 64ths and selects levels by its own LOD, `notes/2026-10-17-m17-gxm-spikes.md`, "Device bring-up");
- **discrete decisions exact**: alpha-test kill/keep (byte-rounded `floor(x*255+0.5)` against ALPHAREF) and the
  combiner LSB mux select the same pixels as the CPU reference, checked at ALPHAREF-1/ALPHAREF/ALPHAREF+1, the mux
  thresholds 0, 1/255, 2/255, 0.499, 0.5, 0.501, 1, and byte products within 0.01 of a half-byte point
  (`tests/rhi/test_combiner_source_gpu.cpp:111-171`);
- NV2A vertices GPU-only: the strict lowering, or the bounded lowering exactly where `VertexDrawData::lowering()`
  selects it; no host numeric admission and no CPU fallback;
- texture filtering, rasterization and depth comparison by the SGX hardware, as production does;
- game level: the same deterministic input gives byte-identical guest hash logs under gxm and gles2, and probe frames
  within M17-D16's tolerance;
- points: a `Prim::PointList` draw uses `SCE_GXM_PRIMITIVE_POINTS` with POINT polygon mode, and its vertex program
  exports PSIZE (libgxm requires it). Fixed-function and pre-transformed points without a PointSize attribute have
  size 1; with one (a ninth Float1 attribute, on PointList only) the size is `max(1, s)`. NV2A points use the
  auxiliary-output lowering with the draw's bindings and size `max(1, oPts.x)` (`libs/rhi/src/gles2/programs.cpp:403-468,
  542-559`). Before any resource changes, `execute()` rejects a PointSize attribute that is not Float1, not on a
  PointList, or non-finite or negative (-0 allowed), as GLES2 does (`gles2_backend.cpp:172-192`);
- lines: `Prim::LineList` and `Prim::LineStrip` draw as `SCE_GXM_PRIMITIVE_LINES` with LINE polygon mode (GXM has no
  line strip; M17-D5 expands strips).

**Documented differences from GLES2 on vitaGL**, and how the M17-D16 comparison removes each. `--gxm-gles2-compat`
(a developer option, M17-D22) turns on every switch in the last column; a row with no switch is checked by device
fixtures against the reference instead, and a kept D12 lever that changes pixels is turned off by compat:

| Difference | GXM | GLES2 on vitaGL | Switch |
|---|---|---|---|
| partial mip chains (common: 512² with 8 levels) | samples the supplied levels, as the NV2A does | level 0 only for an incomplete chain (`gl_formats.h:32-34`, `gl_formats.cpp:93-95`) | GXM samples level 0 only |
| samplers | per binding (control words are copied by value at `sceGxmSetFragmentTexture`) | one per texture (`texture_store.h:10-12`) | the later stage's filters and addressing on both bindings; each stage keeps its own LOD bias (a per-stage uniform on GLES2) |
| depth across passes | kept where a later pass reads it (M17-D4a) | lost: vitaGL never stores depth and drops a re-attached depth buffer; moved depth counts as unwritten (`texture_store.cpp:212-219`) | every scene starts at background depth with no load |
| mirror on a sampled colour target | folded in the shader (M17-D7) | vitaGL's sampler on the linear target | none: fixtures check it against the reference |
| LOD bias not an exact eighth | quantized only if D12 lever 1 is kept (`--gxm-quantize-lod-bias`) | exact `tex2Dbias` | the lever is off |
| depth store across frames | always stored at a frame's last scene (M17-D4a) | lost (row above) | covered by the depth row |
| viewport origin (amended 2026-10-18, D15.5) | float: a fixed-function draw's viewport starts at the NV2A screen-space offset 0.53125 (`xd3d8` `draw_state.cpp` `viewport`), as on the NV2A and SDL GPU | `glViewport` takes integers: `GLint(0.53125)` is 0, so every fixed-function draw lands 0.53 px up and left of GXM's (`gles2_backend.cpp`) | GXM truncates the origin toward zero (`state_shadow.h` `draw_viewport`) |
| vertex arithmetic (amended 2026-10-18, D15.5) | the bank's fixed-function programs (psp2cgc `-O3`, fast math) sum `v × M` as `r3 + z·r2 + y·r1 + x·r0` in three MADs | vitaGL compiles `fixed.vert.glsl` at `-O1` (the seed's records): `((x·r0 + y·r1) + z·r2) + r3`, each product and sum rounded, so 87% of a garage frame's fixed-function vertices land in other last bits; x and y move by about 1e-4 px, too little to flip coverage, but depth does too, and a shadow volume's GreaterEqual test against a nearly equal scene depth flips pixels along the volume's intersections with the walls (spikes note, "D15.5 drop-free") | GXM draws every fixed-function draw with its key's GLES2-arithmetic twin (`FixedVertexKey::gles2_arithmetic`: `mul(v, float4x4(rows))` for the position, normal and texture matrices, as vitaGL's translation writes `m * v`), which the bank compiles at vitaGL's `-O1 -bestprecision -fastmath`: the same instructions as GLES2's program; and every NV2A draw with its key's twin (`VertexProgramKey::gles2_arithmetic`), the same Cg compiled at GLES2's NV2A settings (`-O1 -bestprecision -nofastmath`): the bank's `-O3` compile computes the window tail's depth as `p.z × (rcp(t.z) × w)`, GLES2's as `(p.z × rcp(t.z)) × w`. The collector records the twins of the keys a run draws (the XBE scan adds none), and the bank's cost rules do not apply to them (bank formats 3 and 4) |
| W clamp (amended 2026-10-18 twice: D15.5, then the vanishing ground) | on every scene at libgxm's 1e-5 default, in both modes (M17-D4): the GPU divides by w before its back-face and off-screen culls, so with the clamp off a vertex behind the camera landed mirrored and near-camera ground and walls were culled or misplaced (`notes/2026-10-17-m17-gxm-spikes.md`, "The W clamp and the vanishing ground") | the same: the production archive is built without `DISABLE_W_CLAMPING` (`scripts/build_vitagl.sh`; vitaGL `gxm.c`) | none: no difference remains |

### M17-D2: one owner, one immediate context, a synchronous execute

The render (main) thread owns libgxm: one immediate context (one per process; a context cannot be used by several
threads, libgxm Overview), created at renderer start and used only inside `execute()`. No deferred contexts and no
precomputed draws in this milestone: they only parallelize or cache command building (MH3 measured 15.30 to 14.51 ms
a packet with an unchanged displayed rate; `notes/2026-10-14-m16-gxm-threading-reference.md`). `sceGxmFinish` is for
teardown only, never inside `execute()`: `finish_device` runs it (with the display queue drained and scan-out stopped)
before the program cache unbinds, releases and unregisters the patched programs, and `destroy_device` then skips it
(SDK graphics guide §4.6, §11.3). An allocation that fails inside `execute()` (texture arena, a late render
target, frame slots) first waits for pending retirements with `sceGxmNotificationWait` and retries once; if it still
fails, `execute()` fails with an error naming the pool and the bytes. `sceGxmNotificationWait` completes only when
`*address == value` (`gxm/init.h`), so a wait on a serial the GPU has already passed never returns: every wait names
the newest submitted serial, which the word cannot pass while the render thread (the only thread that submits scenes)
is waiting, and an older serial is only ever compared with the wrap-safe test of M17-D5, never waited on.

Under `JSRF_VITA_RAZOR` the renderer owns the Razor contract that vitaGL's HAVE_RAZOR path used to cover: load
`SCE_SYSMODULE_RAZOR_HUD` and `SCE_SYSMODULE_RAZOR_CAPTURE` (keeping a module already loaded) and start libperf
(`xplat::profile_initialize`) before `sceGxmInitialize`; call `sceGxmPadHeartbeat(&display[back], sync[back])` after
the frame's last scene and before `sceGxmDisplayQueueAddEntry`; unload the modules this process loaded only after
`sceGxmTerminate`, and on an init failure too (SDK tools guide §ST:183, :300-303, :364).

### M17-D3: memory placement and budgets

Every GPU allocation lives in CDRAM (112 MiB) or physically contiguous main memory (26 MiB), never in the user RAM the
guest block and heap leave. Allocations are a few large memblocks (CDRAM granularity 256 KiB, contiguous 1 MiB, at
most 2,048 memblocks) sub-allocated by the renderer. A range is mapped once (`sceGxmMapMemory`, 4 KiB aligned). Sizes
marked *census* come from M17-D10's census over fast_route213, attract (`none.txt`), `new_game.txt` and
`save_game.txt` plus a stated headroom; sizes marked *measured* from the device at the end of the D15.4 routes plus a
margin. Until measured, figures are provisional.

| Allocation | Memory | Mapping | Size |
|---|---|---|---|
| parameter buffer | CDRAM (required) | by libgxm | 16 MiB |
| VDM, vertex, fragment rings | CDRAM | READ (by libgxm) | census; the fragment ring "typically a few MB" (SDK), not the 512 KiB default |
| fragment USSE ring | CDRAM | fragment USSE | libgxm default 16 KiB, measured |
| patcher buffer | CDRAM | READ\|WRITE | measured (`sceGxmShaderPatcherGetBufferMemAllocated`), provisional 1 MiB |
| vertex USSE / fragment USSE | CDRAM | vertex / fragment USSE | measured, provisional 2 / 4 MiB |
| display buffers | CDRAM | READ\|WRITE | 3 × 960×544×4 (pitch 960, 256-byte aligned), zeroed once at allocation |
| back buffer colour + DF32_S8 depth/stencil | CDRAM | READ\|WRITE | 1,228,800 + 1,536,000 B, rounded to 256 KiB |
| colour and depth surfaces of RHI targets (M8-D3), scratch depth per size (M17-D4a) | CDRAM pool | READ\|WRITE | census of target sizes |
| texture arena (best fit, 64-byte granules) | CDRAM | READ | census (swizzled layout, M17-D7) |
| frame-slot rings (M17-D5) | uncached contiguous main (`USER_MAIN_PHYCONT_NC_RW`) | READ | 3 slots of 2 MiB (amended by M17-D5a, which moves the vertex and index runs to the frame arenas): uniform blocks, generated line indices and the overfetch guard, a census peak of 0.8 MiB a frame; a larger frame continues into the next slot. Before M17-D5a they were 7 MiB, for a census peak frame of 5.96 MiB with the runs (S1 found three 8 MiB slots leave room for only two 1 MiB render-target driver blocks, 7 MiB slots five, 2 MiB slots twenty) |
| frame arenas (M17-D5a): the recordings' vertex and index runs, drawn in place | uncached main (`USER_RW_UNCACHE`), one memblock per recording, allocated by the host at boot | READ, by the renderer | 3 × 8 MiB, the last 4 KiB page of each the overfetch guard; outside the newlib heap, which shrinks by the same 24 MiB |
| constant block (M17-D9a, D13): the zero input (offset 0), the fixed-function defaults (64), the white texel (256), the present quad (512) and its indices (768) | CDRAM | READ | 1 KiB, the texture arena's first block, written by `create_device` alone (`static_data.h`) |
| static sequential `uint16_t` index buffer (M17-D5) | CDRAM | READ | 65,536 × 2 = 128 KiB |
| probe buffer (`--probe-frames` only) | CDRAM | READ\|WRITE | 1,228,800 B |
| render-target driver memory | `USER_MAIN_PHYCONT_NC_RW`, one memblock per target | **unmapped** (libgxm refuses a mapped one) | `sceGxmGetRenderTargetMemSize`, rounded to 1 MiB |
| shader bank (resident for the run: registered GXPs must persist until unregistered) | CDRAM | READ | bank file size |
| patcher host memory, program caches | heap | — | `sceGxmShaderPatcherGetHostMemAllocated`, reported |

Render targets: one `SceGxmRenderTarget` per (width, height, no MSAA), shared by every RHI target, the back buffer
and the present of that size. The 640×480 back buffer, the 960×544 present and every target size the census records
are created before the guest block's threads start; a size first seen later is created once outside the per-draw
path, after checking the memory budget and the 48-target limit, and logged; if it cannot fit, `execute()` fails with
an error naming the size. `scenesPerFrame` is the census maximum of scenes per target per frame plus headroom, capped
at 8. The count is per `SceGxmRenderTarget`, that is per size: every scene on any RHI target, the back buffer or the
present of that size counts against the one object (the SDK bounds the scenes queued against the object). A frame that
needs more is counted and logged once (the CPU would wait in `sceGxmBeginScene`).

User RAM: a GXM process never initializes vitaGL, so vitaGL's 8 MiB free-RAM floor (`host_native/vita/budget.h`,
`kRendererFreeRamBytes`) does not apply to it. Holding a real 8 MiB block next to the 64 MiB heap has already made
guest threads fail (`notes/2026-10-11-m16-gxm-game-parity.md:66-79`), so M17 holds no such reserve. Instead gate D15.2
checks headroom: with `--gxm-headroom-bytes <n>` (M17-D22) the host allocates an ordinary cached block of n bytes after
the GPU budget is held and before the guest starts, touches every 4 KiB page and holds it until exit, so every thread
the game later creates must fit beside it. The gate's n is M15's initial thread-stack budget (2.5 MiB,
`notes/2026-10-09-m15-memory.md:107-110`; a budget, not a measurement) plus 1 MiB; S1 measures the stacks the game
actually commits and n is revised from it. At render-loop exit the native host logs
`memory: heap arena <n>, in use <n>, free user <n>, cdram <n>, contiguous <n>` (newlib `mallinfo` and the free bytes);
the in-use peak with the bank loaded stays within the heap and its margin is reported against the 14,864,804-byte PC
margin. The guest block does not change; `kHeapBytes` drops from 64 to 40 MiB because M17-D5a moves the three 8 MiB
frame arenas out of the heap into memblocks of their own, so user RAM is unchanged. The free user RAM in Console Size
at HEAD (the `-Os` translation, M16-D13) is measured in step 1 (an `-Os` probe saw 11,534,336 bytes before context
creation, `notes/2026-10-11-m16-gxm-depth-memory.md:50`).

The boot logs `gxm memory: <pool> <kind> <mapping> <bytes>` per pool, then `gxm memory: free user <n>, cdram <n>,
contiguous <n>` after the budget is held; when gxm is the selected renderer these lines take the place of the vitaGL
free-RAM line (which is logged only when gles2 is selected). The patcher pools are reported at boot and at render-loop
exit as `gxm patcher (boot|exit): buffer <a>/<size>, vertex usse <a>/<size>, fragment usse <a>/<size>, host <a>`
(`sceGxmShaderPatcherGet{Buffer,VertexUsse,FragmentUsse,HostMem}MemAllocated`).

### M17-D4: frame walk, shadow state and the render-thread budget

`execute(frame)` keeps the RHI's order: `rhi::validate`, the point-size check (M17-D1), `detail::apply_texture_commands`,
then `commands()` in order with one counter per kind. A frame's texture creates and uploads run before its first draw and
its destroys after its last, as in the GLES2 backend, and every draw's keys are derived from that state
(`KeyDeriver::apply_uploads` and `apply_destroys`; `KeyDeriver::walk`, which keys a draw by its command position, differs
only for a frame that updates a texture after a draw that samples it). Each draw compares its state with a shadow of what is bound and
emits only the changed calls: vertex and fragment program, vertex stream bases, textures per unit, user uniform buffer
bases, depth func and write, stencil, cull, polygon mode (from the primitive: LINE for line lists and strips, POINT for
point lists, FILL otherwise), fragment-program enable, viewport. libgxm state is sticky across draws and scenes except
the default uniform buffer reservation (SDK guide §4.7-4.10), and `sceGxmBeginScene` resets viewport and region clip.

Viewport and orientation: fixed-function and pre-transformed draws use `DrawCall::viewport` with its depth range;
NV2A draws use the full target `(0, 0, w, h, 0, 1)` (`gles2_backend.cpp:446-447`). D3D pixel row r is surface memory
row r for the back buffer and every target, so a texture coordinate v means the same row in an uploaded texture and a
target; the viewport's y scale is negative, front faces follow D3D's clockwise rule under that y sign. Depth: the
vertex programs carry D3D's depth as GL clip z (`2·z − w`, as M16's device-checked entries did,
`notes/2026-10-10-m16-gxm-raster.md`), so the viewport is `(x + w/2, w/2, y + h/2, −h/2, (max_z + min_z)/2,
(max_z − min_z)/2)` (`raster_vita.cpp`); a clear (M17-D4a) draws instead with z offset 0, z scale 1, vertex z = `op.z`
and w = 1, so the stored depth equals `op.z` exactly (`0.5 + 0.5·(2z − 1)` rounds for z < 0.25). Device fixtures check
winding, depth range and orientation.

The **GXM traps** found on the device are part of the shadow's tests: polygon mode survives scenes
(`notes/2026-10-11-m16-gxm-resources.md`); lines without LINE mode draw black (`2026-10-11-m16-gxm-lines.md`);
points need PSIZE (`2026-10-11-m16-gxm-points.md`); scalar and float2 attributes reflect as four components; a zero
colour mask disables the fragment program, which loses the alpha discard and the depth/stencil effects of a program
that discards or replaces depth, so a draw with a zero mask keeps its program and is drawn with ZERO/ONE ADD blending
(`2026-10-10-m16-gxm-raster.md`; a program without discard, such as the clear program of M17-D4a, loses nothing); libgxm's
W clamp is enabled at its 1e-5 default (and two-sided rendering disabled) after every `sceGxmBeginScene`, in every mode,
by `DrawEmitter::scene_began` alone (two void calls a scene), and nothing turns it off or changes its value; and
`sceGxmProgramGetSize` excludes 4-byte padding (`2026-10-10-m16-gxm-vertices.md`); viewport admission is not tied to
attachment size (`2026-10-11-m16-gxm-viewport.md`). The W clamp was amended 2026-10-18: M16 turned it off as a second
copy of the NV2A tail's w clamp, but the GPU divides by the (clamped) w before its back-face and off-screen culls and
before clipping (GPU User's Guide, MTE; `context.h`, `sceGxmSetViewport`), and every vertex family hands it a negative w
for a vertex behind the camera (the fixed-function and pre-transformed programs pass the D3D clip w on, the NV2A tail keeps
w's sign). With the clamp off such a vertex lands mirrored through the screen centre, so a large near-camera triangle of
the ground or a wall was culled for the wrong winding or drawn above the horizon: the user saw ground and walls vanish at
some camera angles. The evidence (a PC model of the cull over recorded frames, the device fixtures' camera-plane family,
probes before and after) is in `notes/2026-10-17-m17-gxm-spikes.md`, "The W clamp and the vanishing ground".

**Render-thread budget**: the backend's own work in `execute()` (the walk, state deltas, slot copies, uniform blocks,
libgxm calls) stays under 1.0 ms per 100 draws plus 2.0 ms per MiB copied into the frame slot, measured on the devkit
with the release libgxm and reported with the debug one. It excludes `rhi::validate`, `apply_texture_commands`,
texture uploads and the opaque-alpha certificate (M17-D20), which are reported on their own scopes for both renderers.
Step 1's spike S8 checks this budget before the large emitter and bank work begins.

### M17-D4a: passes, clears, depth and stencil

- **First use.** Every pass begin applies `rhi::detail::first_use_clear` (`pass_clear.h`) with one written flag per
  colour and depth attachment and one for the back buffer; CDRAM contents are never relied on.
- **Depth/stencil format.** RHI D24S8 and the back buffer use `SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8`. Depth tests run
  at F32 inside a tile whatever the stored format (SDK guide §3.5), so a lossless F32 store makes a reloaded depth equal
  the in-scene value. A colour target with no depth texture draws with a scratch DF32_S8 surface per size, shared by
  the depth-less targets of that size, with its own written flag, as GLES2 does (`texture_store.h:59-62`,
  `texture_store.cpp:187-209`); a store surface with depth and stencil is always passed to `sceGxmBeginScene`
  (`context.h:1663-1675`).
- **Load and store, per surface, both planes.** Force load and force store act on the whole surface. A pass needs
  history when it has a depth attachment, it has depth or stencil work (a draw with depth test or write or stencil
  enabled, or a Clear of either plane), and it does not begin by clearing both planes before any draw. It force-loads
  exactly when it needs history and an earlier scene stored the surface. A leading clear of both planes becomes the
  background (`SetBackgroundDepth(z)`, `SetBackgroundStencil(s)`, force-load off); a clear of one plane is drawn in
  command order and never removes the load. Only a scene with depth or stencil work stores, and it stores when a later scene of the frame on
  that surface needs history or when it is the frame's last scene with such work on that surface, so the next frame
  can load it; a scene without depth or stencil work neither loads nor stores, so its background tiles never overwrite
  stored depth. A storing scene that did not clear both planes first has loaded (it needs history, and an earlier store
  exists unless this is the surface's first written frame, whose first-use clear is a leading clear). No frame ever
  loads depth that was not stored. Dropping that last store for surfaces whose next use always clears both
  planes first is M17-D12 lever 3, measured on its own.
- **Clears that are not leading** are geometry in the current scene, in RHI command order: one oversized triangle with
  FILL mode, culling off, the full-target viewport and region clip; depth func ALWAYS with write equal to `op.depth`
  and z equal to `op.z`; stencil ALWAYS/REPLACE with ref `op.s` and mask 0xFF only when `op.stencil`; a no-blend
  fragment program writing all four channels when `op.color` (colour supplied as exact byte/255 values so the stored
  bytes equal `to_byte(rgba)`), and the fragment program disabled when only depth or stencil is cleared. Every binding
  the clear touched is marked unknown in the shadow. Colour has no background in libgxm, so colour clears are always
  geometry.

### M17-D5: frame slots instead of per-draw buffers

Amended by M17-D5a: the vertex and index runs are drawn where the recordings' arenas hold them, and the slots keep
the uniform blocks, the generated line indices and the runs of a frame that outgrew its arena.

- Three frame slots in uncached contiguous main memory, each holding a frame's vertex runs, index runs, generated
  indices and uniform blocks, filled with sequential NEON copies of only the runs a draw references. A slot is reused
  after the fragment notification of the last scene that used it, compared with wrap-safe serials
  (`uint32_t(*notification - submitted) >= 0x80000000u` means pending). A frame larger than one slot continues into
  the next free slot after waiting for its notification (a frame may span two slots; both retire with its last scene),
  and the overflow is counted; a frame larger than two slots fails `execute()` with the bytes named. There is no
  mid-scene flush: it would retire only vertex data while the slot also holds fragment uniforms.
- Every slot ends in a 16-byte overfetch guard (the SGX may read up to 3 bytes past an attribute,
  `include_common/gxm/defs.h:41-49`).
- Non-indexed draws set the stream base to `vertices + first × stride` and read one static sequential `uint16_t`
  index buffer from 0 (the GPU draws only indexed primitives). A non-indexed draw of more than 64,000 vertices is
  split at a primitive boundary (strips restart at an even vertex, overlapping by 2; a triangle list at 63,999) and
  counted. Indices stay 16-bit and **must be lower than 64,000**: VitaSDK's `psp2/gxm.h:931` says so of
  `SCE_GXM_INDEX_SOURCE_INDEX_16BIT` (Sony's headers state no limit, so the lower bound is taken), hence the 64,000
  split and a check that no indexed draw names an index above 63,999 (a draw whose vertex run is at most 64,000
  vertices cannot, because `rhi::validate` keeps every index below the vertex count; a longer run is scanned, and the
  draw fails `execute()` naming the index). No measured route splits a draw (spikes note), so the lower limit costs
  nothing.
- Line strips become line lists: 2·(count−1) `uint16_t` indices written into the slot (from the draw's index run, read
  with `memcpy` because arena offsets may be unaligned, or 0,1,1,2,... for a non-indexed strip), keeping the source
  order, repeated vertices and the closing segment of a converted loop (`vertex_path.cpp:233-236`); the bytes are
  reserved before the draw.
- Data is written before the draw call that reads it (libgxm requires it).

### M17-D5a: zero-copy frame arenas (amends M17-D5 and M17-D3)

Spike S6 (2026-10-17, `notes/2026-10-17-m17-gxm-spikes.md`, "S6") replaced the render thread's copy of every vertex
and index run into the frame slots, which cost about 23 ms a heavy frame in the bring-up, with arenas the GPU reads in
place. Its measurements decide where the arenas live:

| A heavy frame's runs (584 draws, 4.96 MiB) | cached `USER_RW` | uncached `USER_RW_UNCACHE` | uncached contiguous (the slots today) | CDRAM |
|---|---:|---:|---:|---:|
| CPU: run-by-run `memcpy` into it from cached memory | 24.6 ms | 16.0 ms | 16.9 ms | 15.2-16.3 ms |
| CPU: the same, each range zeroed first (`FrameList::allocate`) | 26.3 ms | 22.8 ms | 23.9 ms | 28.1 ms |
| CPU: NEON read of every word, no prefetch (as the FVL and certificate scans read) | 40.1 ms | 37.6 ms | 37.7 ms | 47.8 ms |
| CPU: the same with a PLD 256 bytes ahead | 11.1 ms | 37.6 ms | 37.6 ms | 47.8 ms |
| GPU: vertex job of the frame, all triangles culled | 22.07 ms | 4.03 ms | 4.03 ms | 3.35 ms |
| GPU: frames back to back, three in flight, visible | 23.27 ms | 6.15 ms | 6.13 ms | 6.01 ms |
| CPU0 pointer chase while CPU1 copies a frame into it, flat out (idle 5.46 ms) | +48% | +44% | +85% | +34% |
| CPU0 pointer chase while the GPU reads it, flat out | +12% | +13% | +17% | +3% |

The CPU0 pointer chase while CPU1 copies into the contiguous slots *and* the GPU reads them (today's renderer, flat
out) is +103%. Reading any kind with the CPU barely loads the bus (+0-1%). The GPU read cached `USER_RW` and uncached
contiguous memory correctly with no cache maintenance, whether the drawing core or another core wrote it (0 of 500
moved quads wrong in each case).

**Not worth it, and rejected: zero-copy from cached memory.** Mapping the newlib heap and drawing the arenas where
they are today (vitaGL maps the heap the same way) costs no copy, but the GPU reads cached memory through the CPU's
snooped port ("cached memory has a narrow access port — slow for GPU", SDK Tutorials, "Memory Management"): the vertex
job is 5.5 times longer, 3.64 ms more per MiB, so gameplay (0.97 MiB, GPU-sensitive) would lose about 3.5 ms of GPU
time a frame. The same holds for `USER_MAIN_PHYCONT_RW`.

**Worth it: zero-copy from uncached main memory.** The GPU reads `USER_RW_UNCACHE` exactly as fast as today's
contiguous slots, the CPU writes it a third faster than cached memory (no line fills), and the render thread's copy
and its bus traffic disappear.

1. **Where the arenas live.** On the Vita every recording's arena is one 8 MiB memblock outside the newlib heap: three
   blocks, one per recording (`rhi::FrameReservation`, `vita::kRecordingArenaMib`), allocated by the host at boot
   before the queue exists and before any guest thread starts, and never freed. With `--renderer gxm` the blocks are
   `SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE` (0x0C208060) and the renderer maps each once, READ, when it creates the
   device; they are pools of the M17-D3 budget and logged as such (`gxm memory: frame-arena-<i> uncached-main read
   8388608`). The last 4 KiB page of each block is the overfetch guard of M17-D5 (zeroed once, never part of an
   arena), so an arena holds 8,384,512 bytes; every measured GPU-vertex frame fits with a third to spare (5,260 KiB
   in fast_route213, 64% of the arena; the census peak is 5.17 MiB of runs on all four routes). With `--renderer
   gles2` the blocks are cached `USER_RW` and never mapped (vitaGL copies from them, and a prefetching reader reads
   cached memory at 2.2 ms/MiB against 7.6 uncached). Desktop hosts, tests and the census keep growable heap arenas.
2. **How xd3d8 appends.** Unchanged: `FrameList::append`, `allocate` and `arena_bytes` keep their contracts (4-byte
   aligned ranges, offsets from the arena's start). Only the storage behind them changes: a recording acquired from a
   queue with blocks is bound to its block (`FrameList` holds a data pointer, size and capacity instead of a
   `std::vector`; `FrameList::arena()` returns a view with the members its readers use, `data()`, `size()`,
   `capacity()`, `empty()` and `max_size()`, and the three readers that bind it as `const std::vector<uint8_t>&`,
   `opaque_stage_vertices`, GLES2's `TextureStore::upload` and SDL GPU's `frame_upload`, take the view). `reserve()`
   inside the block does nothing, so xd3d8's size hint (`frame_builder.cpp`) never reallocates a bound recording. On
   a block, `allocate` leaves the range unwritten (its documented contract: "contents are unspecified until written";
   every caller fills it) and alignment padding is not zeroed: zeroing uncached memory first costs 6.8 ms a heavy
   frame. Texture updates keep their owned storage (`update_texture(bytes, size)`), so an
   arena holds vertex and index runs only. A frame that would outgrow its block continues in a heap vector holding a
   copy of what it recorded, as a frame over its reservation grows today, and is counted as "over their
   reservation"; GLES2 draws it as before. Under gxm its runs are not in a mapped block, so they take M17-D5's slot
   path; a frame whose runs do not fit two slots fails `execute()` with the bytes named, as M17-D5 already rules.
3. **Cache maintenance: none.** Uncached stores leave the game thread's core through its write buffer; the frame
   reaches the render thread through the queue's lock and the GPU through the render thread's scene submission, and
   S6 drew 500 quads written on another core with only a release/acquire hand-off without a stale read. A user process
   has no data-cache writeback call in SDK 3.570 (cache maintenance by address is PL1-only on ARMv7); the only cache
   call it may make, `sceKernelSyncVMDomain`, accepts a `USER_RW` block but costs 51 ms per heavy frame, more than the
   copy it would replace, and nothing needs it: the GPU snoops the CPU's caches for cached memory (SDK Graphics §3.2,
   §11.1), and the gxm arenas are uncached.
4. **Recycling after the GPU's last read.** The arena holds data only the vertex pipeline reads, which may be
   overwritten once the vertex notification of the scene that read it has fired (SDK Graphics §11.2). Every
   `sceGxmEndScene` therefore also passes a vertex notification, `{vertex word, serial}`, beside M17-D5's fragment
   one; a second notification word carries the same serials. `rhi::Backend` gains `arena_fence()` (the serial of the
   frame's last scene, its present, or 0 when the renderer does not read the arena after `execute()`: GLES2, null,
   SDL GPU), `arena_fence_passed(fence)` (the wrap-safe compare of M17-D5 on the vertex word, never a wait) and
   `wait_arena_fence(fence)`. The render loop (`host_common/render_loop.cpp`) recycles a frame at once when its fence
   is 0, as today; otherwise it parks the recording, oldest first, recycles every parked recording whose fence has
   passed at the top of each turn, and, when the queue has no frame to pop and a recording is parked, waits for the
   newest parked fence and recycles. That fence is the newest submitted serial, because only `execute()` submits
   scenes (M17-D2: a wait names nothing older). No wait happens under the queue's lock, `FrameQueue::recycle_frame`
   takes it only to return the recording, and the queue's other rules stay (AGENTS.md: the lock is a leaf, recordings
   are acquired only by the producer, never from a DPC). A frame the queue drops was never executed, so the GPU never
   read it and `FrameQueue::push` recycles it at once, as today. The S6 heavy frame's vertex job ended 4.1 ms after
   submission and its fragment job 9.8 ms after, so the vertex rule returns a recording about 5.7 ms sooner than the
   fragment rule would, and in the game the fragment rule cost 16% of gameplay's frame rate (below). The budget stays
   three recordings, the game thread's, one queued or executing and one parked; a fourth gained nothing.
5. **What stays in the frame slots.** Uniform blocks (M17-D6) and generated line indices, with M17-D5's rules (written
   before the draw, fragment-notification retirement, a frame spanning at most two slots, the 16-byte guard). The census
   peak of everything but the runs is 0.8 MiB a frame (6,264,592 bytes less 5.17 MiB of runs) with every uniform
   block counted as a miss, and the game run below peaked at 672,576 bytes, so the slots shrink from 7 MiB to 2 MiB
   each; contiguous memory then holds 6 MiB of slots, the render-target driver blocks and 18 MiB for more targets
   (S1: each target size needs a whole 1 MiB block, and 7 MiB slots left room for five).
6. **Memory budget.** `vita::kHeapBytes` drops from 64 MiB to 40 MiB for both renderers (the heap size is fixed when
   the process starts, before the renderer is chosen), and the three 8 MiB blocks take the 24 MiB the heap gave up: user
   RAM is unchanged, and so is Console Size's 10 MiB of free user RAM after the GXM pools (S1). The guest block does not
   change. The heap's peaks without the arenas (3 × 8,388,608 = 25,165,824 bytes) leave the margins it has today: the
   bring-up's gxm peak of 59.9 MB with the 3.5 MiB headroom block becomes 34.7 MB (7.2 MB under 40 MiB, as 59.9 MB is
   under 64 MiB), 56.25 MB without it becomes 31.1 MB (10.9 MB), and GLES2's 56.91 MB becomes 31.7 MB (10.2 MB).
   The heap no longer holds any 8 MiB block, which ends the fragmentation that needed an 8 MiB hole
   (`notes/2026-10-17-arena-fragmentation.md`). `rhi::FrameReservation`'s draw records (1,024 per recording, about
   3.4 MiB) stay in the heap and are in those peaks.
7. **GLES2.** It must keep working and gains nothing: vitaGL copies every buffer it is given. Its arenas move to the
   cached blocks of item 1, its recycling is immediate (fence 0), and its frames, including CPU-vertex frames up to
   the 7.9 MiB new_game peak, fit the same 8 MiB blocks as before. Whether GLES2 would gain from uncached arenas (the
   game thread's appends are a third faster; vitaGL's copies would read uncached memory at 7.6 ms/MiB instead of the
   prefetched 2.2 ms/MiB) is a separate measurement, not part of M17.
8. **Rejected alternatives, with their numbers.** CDRAM arenas are the GPU's fastest source (3.35 against 4.03 ms) and
   barely load the CPU's bus (+3%), and they would free the heap's 24 MiB of user RAM; but they take 24 of the 33 MiB
   (34,603,008 bytes) of CDRAM the bring-up left free after the M17 pools, the CPU reads them 27% slower (the render
   thread's scans), and GLES2 cannot use them (vitaGL takes all CDRAM). Contiguous uncached arenas cost the CPU and
   GPU what `USER_RW_UNCACHE` does but need 24 of the 26 MiB of contiguous memory, which leaves no room for the slots
   and the render-target driver blocks. Either is the fallback if Console Size's user RAM becomes the binding limit.

**Expected savings**, estimated from S6's per-MiB costs and the bring-up's frames (heavy 5.1 MiB of runs, gameplay
0.97 MiB, garage up to 2.27 MiB):

| Where | Heavy | Gameplay | Garage |
|---|---:|---:|---:|
| render thread: the slot copy goes (3.41 ms/MiB; the bring-up's scope said 23.0 ms in heavy) | -17.4 to -23.0 ms | -3.3 ms (bring-up 4.1) | about -7.7 ms |
| game thread: appends into uncached instead of cached memory (1.74 ms/MiB) | -8.9 ms | -1.7 ms | about -3.9 ms |
| game thread: the copy's bus traffic goes (+85-103% on a latency-bound loop while it ran) | not separable | | |
| GPU | no change (4.03 ms per 4.96 MiB, as from the slots) | | |
| render thread: the arena's readers (validation, FVL proof, certificate) read uncached memory | about equal by S6's unprefetched reads, worse in the game (below) | | |

**Measured in the game.** S6 built the renderer with this design in scratch (never merged: the three arenas as
`USER_RW_UNCACHE` blocks, every run drawn in place, recordings parked by the render loop; `allocate` still zeroed its
ranges) and timed it against the same build copying into the slots, on fast_route213 in DevKit Size, the device in
its fast state (GLES2 gameplay 39.94-39.99), three interleaved 180 s runs an arm, `--catch-up 1`, zero bank misses.
Window medians in fps, the spread in brackets:

| Arm | intro | heavy | garage | gameplay |
|---|---:|---:|---:|---:|
| GLES2 (series 1) | 59.55 [0.22] | 10.04 [0.07] | 32.62 [0.47] | 39.97 [0.05] |
| gxm, slot copy (series 1) | 59.37 [0.69] | 9.54 [0.02] | 31.70 [0.04] | 43.75 [0.07] |
| gxm, zero-copy, recycled at the *fragment* notification (series 1) | 59.68 [0.23] | 10.27 [0.06] | 32.27 [0.05] | 36.56 [0.16] |
| gxm, slot copy (series 2) | 59.73 [0.60] | 9.54 [0.02] | 31.66 [0.21] | 43.70 [0.23] |
| **gxm, zero-copy, recycled at the vertex notification: this design** (series 2) | 59.42 [0.72] | **10.34** [0.04] | **32.24** [0.25] | **47.76** [0.13] |
| the same with four recordings (`--recording-budget 4`, series 2) | 59.39 [0.56] | 10.35 [0.07] | 32.00 [0.20] | 47.68 [0.40] |

Zero-copy gains 8.4% in the heavy scene (now 3.0% over GLES2), 1.8% in the garage (0.38 fps under GLES2, inside its
0.47 spread) and 9.3% in gameplay (19.5% over GLES2). Recycling at the fragment notification instead starves the game
thread of recordings whenever the GPU is the limiter (gameplay -16%), so item 4's vertex rule is what makes zero-copy
pay; a fourth recording adds nothing. On the render thread (the renderer's scopes, ms a frame in 600-frame chunks) the
copies go (scenes and draws 32.3 to 19.1 in frames 1200-1800, 9.3 to 5.0 in gameplay), but the readers of the arena
now miss to uncached memory where they used to find the game thread's freshly written lines in the L2 cache (keys and
plans 13.8 to 17.9 and 6.3 to 10.8, validation 4.0 to 4.2 and 1.5 to 1.8), so execute is 51.3 to 42.3 in frames
1200-1800 and 17.5 to 17.8 in gameplay. The runs were drawn in place: the slots peaked at 672,576 bytes, uniform
blocks only (6,054,244 with the copies), with no libgxm error from the arena's 4-byte-aligned streams and 2-byte-
aligned index pointers, and two `--deterministic` runs, copy and zero-copy, wrote byte-identical probes at frames 400,
1300, 1600 and 2000. Reading the vertex bytes where they are still cached (on the game thread
while it appends them, or once per vertex buffer, M17-D12 lever 5) is the next render-thread lever. The heap's high
water with the arenas out was 31,358,976 bytes obtained and 31,085,864 in use (the copy build: 56,524,800 and
56,252,696), as item 6 predicts.

Where the pieces live (plan Phase 5a, Tasks 36-41): `rhi::ArenaBlock` and the `FrameList` binding
(`FrameList::bind_block`, `outgrew_block`, the `ArenaView` its `arena()` returns); `FrameReservation::blocks`, which the
queue lends in order; `rhi::Backend::arena_fence`, `arena_fence_passed` and `wait_arena_fence`; `GpuOptions::frame_arenas`,
which the gxm device maps READ as budget pools `frame-arena-<i>` of kind `uncached-main` (`PoolMemory::UncachedMain`,
outside the CDRAM and contiguous totals, counted as memblocks); the notification region's entry 2 as the vertex word
(entry 0 stays the fragment word, entry 1 the probe copies'); and the line `GXM frame arenas: runs drawn in place <n>,
runs copied <n>, resident runs <n>` among the M17-D22 statistics. The render loop logs nothing per frame; jsrf-native logs at exit
`render: recordings parked <n> (at most <m> at once), arena fence waits <k> (<ms> ms); the game thread waited <j> times
(<ms> ms) for a recording`.

Tests (M17-D18): doctests for `FrameList` on a block (append, allocate without zeroing, the spill to a heap vector,
reset keeping the block), for `FrameQueue` lending each block to exactly one recording, and for the render loop's
parking with a fake backend (fence 0 recycles at once; a parked recording returns only after its fence passed; with an
empty queue the loop waits for the newest fence, never an older one); the recording shim asserts that every vertex
stream and index pointer lies in a mapped range, that `sceGxmEndScene` passes both notifications, and that no recording
is recycled before the vertex word reached its fence.

### M17-D6: uniforms by change frequency and placement

Placement decides GPU cost: a user `BUFFER` lives in memory and is read with USSE loads unless the program declares
`#pragma register_buffer`, in which case the PDS preloads it into secondary-attribute (SA) registers; explicit
buffers are not dead-stripped; at most 128 SA registers (128 × 32-bit) exist, shared with texture control words,
literals and default uniforms, and register buffers are placed first (SDK tutorials, USSE performance).

- **NV2A static bindings**: `uniform float4 nv_constant_<slot> : BUFFER[0]` in `VertexDrawData::constants()` order
  (ascending slot), declared `#pragma register_buffer`. The compiler demotes what exceeds the SA limit to memory.
- **NV2A relative addressing**: `uniform float4 nv_constants[192] : BUFFER[0]`, `#pragma memory_buffer` (it cannot fit
  in SA; vitaGL's default-buffer array is demoted to memory today as well). The bounded program's buffer is padded
  (amended 2026-10-17, cycle tuning): `nv_constants[194]`, a zero row, c[-96..95], a zero row, so register K is row
  K + 1 and a relative read is `nv_constants[int(clamp(a0 + K + 1, 0, 193))]`: every index outside c[-96..95] lands on
  a zero row, which is what the NV2A reads there (facts section 4), with no validity select (about 15 instructions a
  distinct read before). The ARL of an operand that cannot be NaN is then a plain `floor`: the ±1000 clamp changes no
  read. The CPU writes the two zero rows around the 3,072 bytes (3,104 bytes, reserved as 3,136). The strict program,
  which a bounded key's miss falls back to (M17-D11), keeps the 192-entry array, and the planner writes the layout of
  the program the draw binds.
- **Combiner and stage values**: a key-specialized block holding only the numeric fields that program reads (its
  c0/c1 entries, final c0/c1, bump, alpha threshold, and the LOD bias of each stage that M17-D8 rule 3 reads in the
  shader), `#pragma register_buffer`; the CPU writes it with a layout
  derived from the same key.
- **Fixed-function `VertexUniforms`** (352 bytes): a vertex user buffer, `#pragma register_buffer`.
- **Per-draw scalars** (`nv_target`, texture scales): the default uniform buffer. A reservation lasts until the scene
  ends or another program is set (`context.h`, the default-buffer rules), so it is made again after every
  `sceGxmBeginScene` and every program change, and otherwise only when the values change (a shadow of the last values
  written decides).
- **Reuse**: xd3d8 keeps a constant generation that `SetVertexShaderConstant` (and `write_viewport_constants`,
  `vertex_program.cpp:166-167`) bump only when the bytes written differ; `VertexDrawData` records it. A draw whose
  generation, shader snapshot and selected lowering match the previous NV2A draw of the same frame reuses its block
  (blocks are never reused across frames, so slot retirement stays per frame) and skips
  `sceGxmSetVertexUniformBuffer`. Fragment and fixed-function blocks are reused when byte-equal to the previous block
  of the same layout, compared against a host-side copy of that block (never the uncached slot) with word loads (Vita
  newlib's `memcmp` is a byte loop). A miss writes the block once, where vitaGL copies it twice and re-sends its default
  buffer; the census sizes slots as if every draw missed (3,072 bytes for a relative-addressed program, 16 bytes per
  static binding, each rounded up to 64) and reports the hit rate separately.
- The bank build records each program's SA count and primary-program `lda` count from `psp2shaderperf`, with a
  timeout (`--perf-timeout`, 60 s). It does not finish on strict NV2A vertex programs (246 of 248 in the spikes): for
  those the manifest records `source: timeout` with no SA, `lda` or mode, and a count of branching constructs in the
  emitted Cg instead; the `lda` rule below is therefore applied to the programs `psp2shaderperf` finishes, and a strict
  program's placement is qualified by the device fixtures. A disassembly scan that would record them is not
  implemented. A program whose register buffers fit in 128 SA must show no primary-program `lda` reading a register buffer (reads of
  a declared `memory_buffer`, such as the 192-entry relative-addressed constant file, are `lda` by design and are only
  counted); one that
  does not fit is reported with its demoted count (the compiler loads demoted data in the primary program). The bank
  build also reflects each GXP (`gxm_tool.dll` or `psp2cgnm`) and checks that the BUFFER offsets equal the CPU's
  layout (ascending slots for NV2A constants, the key's field order for combiner blocks). Spike S7 measures register,
  memory and default placement of the same programs on the device and fixes this decision.

### M17-D7: textures

- **Sampled textures** are power-of-two (xd3d8 creates no other Sampled texture; `texture_cache.cpp:103-110`): RGBA8
  as `SCE_GXM_TEXTURE_SWIZZLED`, BC1/BC2 as swizzled UBC1/UBC2 (block formats require a swizzled layout) with BC2
  colour endpoints normalized to the SGX's four-colour order. A non-power-of-two Sampled texture is refused when
  created, with an error naming its size. All three address modes are native on swizzled textures.
- **Uploads** are CPU writes straight into the CDRAM arena (Morton order for RGBA8, block reorder for BC), with no
  transfer and no `glFinish`/readback barrier; uploads total about 21.7 MB over the route. A texture updated while the
  GPU may still read it gets a new revision (copy-on-write) and the old one retires by fragment notification. Only
  scenes of earlier frames can be reading it: a frame's uploads all run before its first draw (D4), so a draw recorded
  before an update in the same frame samples the update's texels, as on the GLES2 backend. The
  render-thread cost per uploaded byte is measured.
- **Mip levels**: `Sampler::mipmaps == false` binds a control word with mip count 1 (`MIP_FILTER_DISABLED` still
  selects levels); mip Point is `MIP_FILTER_DISABLED` with the supplied count; mip Linear is `MIP_FILTER_ENABLED`.
  Partial chains are sampled as supplied (M17-D1's table).
- **Colour targets** (RGBA8, one level, any size, M8-D3): the colour surface is also the sampling storage, a LINEAR
  surface with a stride that is a multiple of 8 pixels, sampled through `sceGxmTextureInitLinear` over the same memory
  with no copy. Clamp maps to CLAMP and Wrap to REPEAT; Mirror is a key bit that folds that coordinate in the shader
  (`u' = 1 - |2·frac(u/2) - 1|`) and samples with CLAMP and the hardware filter, which for a one-level image gives the
  same taps and weights as MIRROR. A device fixture covers each mode on a non-power-of-two target.
- **Samplers** are per binding. A memo maps (texture revision, sampler key) to prepared control words.
- Unbound stages sample a 1×1 opaque white texture. Each texture keeps a `TextureAlphaLevels` for the opaque-alpha
  certificate (M17-D20), updated by every accepted level upload; targets and unknown ids are never opaque.

### M17-D8: LOD bias and direct reads

Per sampled stage, in this order:

1. **Bias dropped** when it is 0 (or -0), the stage samples the 1×1 white texture, or the bound control word has mip
   count 1 and min filter equals mag filter (M16-D2b's `lod_free`, restated on the *bound* mip count because GXM
   samples partial chains).
2. **Bias in the control word** (`sceGxmTextureSetLodBias(bias × 8 + 31)`) when bias × 8 is an integer and the bias
   lies in [-3.875, +4].
3. Otherwise **exact `tex2Dbias`**, with the bias as a uniform, as GLES2 does.

A read is non-dependent only when the bias is handled by 1 or 2 *and* the projection divide is removed: an NV2A
combiner stage whose vertex program never writes `oTn.w` reads `.xy` directly (M16-D2b's `unit_q`); fixed-function
coordinates keep the divide (a texture matrix can yield w = 0), and `tex2Dproj` is not used because it does not map
w = 0 to 1 (spec M5 §2.1). BUMPENVMAP stages after stage 0 stay dependent. The choice per stage is a structural key
bit (M17-D10). The game's stage 0 and 1 samplers use LODBIAS -0.8, which is not an eighth, so its mip-mapped stage
reads stay dependent under rule 3; quantizing -0.8 to -0.75 or -0.875 is the first measured lever of M17-D12.

### M17-D9: shaders from our own emitters, compiled offline

M17 is an explicit exception to spec M5-D1 (and the architecture spec's §9.3 `xshader` text, amended by M5) for the gxm renderer: every program comes from the
offline bank, and gxm has no generic combiner or stage interpreter and no CPU fallback. For `--renderer gxm` this
supersedes M16-D2's GXM paragraph ("missing or saturated entries use the counted generic GPU combiner") and M16-D8's
retained CPU fallback. SDL GPU keeps its HLSL interpreter and GLES2 its generic fallback (M16-D2, D2a).

- **GLSL stays byte-identical.** The GLSL path is production and the D17 fallback, and its sources are the identities
  of the device's O3 seed. A GXM-motivated change to a shared emitter (`glsl_vertex.cpp` templates and declarations,
  `combiner_source.cpp`, `stage_source.cpp`, the fixed programs) is confined to the Cg dialect. Before the first
  emitter change, a committed test pins an FNV-1a 64 digest of the GLSL each emitter writes for synthetic inputs
  covering every template (strict, bounded, relative, bounded relative, EXP/LOG/LIT, auxiliary outputs, bump and
  alpha-compare combiners, direct-read bits on and off) and of the fixed GLSL programs; and a PC run of fast_route213
  and attract with `--renderer gles2 --gpu-vertices --shader-identities` before and after each emitter change gives
  equal identity sets. A change meant to alter GLSL re-baselines the digest on purpose and says so.
- **Combiners**: `CombinerDialect::NativeCg` keeps its combiner math; its sampling is replaced. `gxm_sample`, the
  `native_sampling_N`/`native_filters_N`/`native_addressing_N` uniforms and their branches go: filtering, mip
  selection and addressing come from the control words. Every read is unconditional (an unbound stage binds the white
  texture), in the form M17-D8 chooses. `lod_free`, `unit_q`, the control-word-bias bit and the mirror-fold bit (M17-D7) enter the key and the
  emitter (the test at `tests/rhi/test_combiner_source.cpp:161-168` that pins their absence is replaced).
  Amended 2026-10-17 (cycle tuning): NativeCg follows each register's value range through the stages and leaves out
  a clamp or max that its input range makes the identity (the GLSL keeps every one). Every starting register is in
  [0, 1] (unorm texels, COLOR0/COLOR1 stored as unsigned char4, constants from `from_d3dcolor`) except a texture
  coordinate of mode 4, which may carry a NaN past its clamp and so keeps every clamp downstream; ranges are rounded
  outward to float after each operation, and the sum of the lerp idiom X*Y + Z*(1-X) (X, Y, Z in [0, 1]) is in [0, 1]
  (the exact sum is at most 1 + 2^-25, separately rounded or fused). A unit test runs both dialects' text on random
  keys and inputs and requires the same colour bits (a +0 where a dropped max left -0 counts as equal).
- **Stages**: a new Cg dialect of `stage_source`, with the same arithmetic and alpha test as the GLSL. Amended
  2026-10-17 (cycle tuning): lane for lane the same operations, but a stage whose colour and alpha halves are the same
  operation is one float4 expression, MODULATE with CURRENT under a passed-through alpha is `current *
  float4(x.rgb, 1.0)`, and the final clamp is left out: every input is in [0, 1] (unorm texels, a COLOR0 the parameter
  buffer stores as unsigned char4) and MODULATE, SELECT and the BLENDTEXTUREALPHA lerp keep it there, so the clamp was
  the identity; an alpha a few ulps outside [0, 1] is decided as the clamped one would be (the thresholds are -1, values
  in (0, 1] and 2). A unit test evaluates both dialects' text for every stage configuration on random inputs in [0, 1]
  and requires the same bits.
- **Alpha test (combiner and stage Cg)** (amended 2026-10-17, cycle tuning): the program does not round its alpha to a
  byte. The CPU writes the exact float threshold the byte compare stands for (`uniform_plan.h`
  `alpha_byte_threshold`: t[k] is the smallest float whose byte `floor(f32(f32(a*255)+0.5))` is at least k, t[0] = -1,
  t[256] = 2), a float, or a float2 (low, high) for Equal and NotEqual, and the program keeps a pixel when `a >= t`
  (Never, Greater R with t[R+1], GreaterEqual R with t[R]), `a < t` (Less R with t[R], LessEqual R with t[R+1]),
  `t[R] <= a < t[R+1]` (Equal) or its complement (NotEqual), written `if (keep) {} else discard;`, which compiles to
  the compares and one predicated kill (psp2shaderperf: 5 cycles less in every alpha-tested program). The byte rises
  with alpha, so `a >= t[k]` is `byte >= k` for every float; the unit tests check each threshold's edge and every
  compare against the byte compare at every ALPHAREF. The GLSL keeps its byte compare.
- **NV2A vertices**: `build_cg_vertex` declares constants per M17-D6, emits the lowering `VertexDrawData::lowering()`
  selected, turns on auxiliary outputs (b0, b1, PSIZE) only for point draws, and is wrapped by a new
  `rhi::gxm` vertex wrapper with the window-to-clip tail of `programs.cpp:429-468`.
- **Fixed-function and pre-transformed vertices**: M17-D9a.
- **Interpolants**: every vertex program (NV2A, fixed-function, synthetic) writes its TEXCOORD outputs as one
  contiguous range from TEXCOORD0, so fragment programs are patched without a vertex program (the patcher needs it only
  for a gap or a range not starting at 0, `shader_patcher.h:470-476`); the bank build checks it by reflection.
- **Compile**: `psp2cgc` (profiles `sce_vp_psp2`, `sce_fp_psp2`), registered directly after `sceGxmProgramCheck`.
  Fragment programs at `-O3` with fast math off and fast precision off (amended 2026-10-17: it pins the order of the
  multiplies their alpha test compares; it costs a stage program nothing and saves a combiner a cycle once its
  range-proven clamps are gone); strict NV2A vertex programs
  with fast math off at the highest level whose device fixtures stay exact; bounded vertex programs at `-O3` with fast
  math off as well (amended 2026-10-17: psp2cgc's default fast math reassociates the NV2A's left-to-right sums, a DP4's
  p0+p1+p2+p3 compiled to p0+(p1+(p3+p2)), which M16-D3a's bounded exactness does not allow; the GLES2 path has always
  compiled bounded pairs with fast math off). A program that fails at a level is built at the next lower one, recorded
  in the bank manifest.
- **Parallel mode**: bounded vertex programs and all fragment programs contain no data-dependent branches, checked
  with `psp2shaderperf` at bank build time. Strict programs keep their data-dependent helpers (`nv_add`,
  `nv_colour4`); `psp2shaderperf` does not finish on them, so the build records a count of the branching constructs in
  their emitted Cg source (a disassembly branch scan is not implemented). A branch-free strict helper set is a separate, fixture-qualified change.
  The bounded Cg (`VertexArithmetic::Bounded` in the Cg dialect only) is branch-free for every input, not only for the
  values a bounded program usually produces: its window tail's `nv_window_w` (`nv2a_vertex_cg.cpp`), the helpers
  `nv_add`, `nv_mul`, `nv_rcp`, `nv_rcc`, `nv_rsq`, `nv_colour` and the EXP, LOG and LIT helpers (`glsl_vertex.cpp`,
  `kBranchFree*`), and the ARL clamp are written with selects over locals, in the order the strict function tests its
  cases, and return what the strict function returns for every float (signed zeros, denormals, the clamp edges,
  infinities, NaNs), checked bit for bit in `tests/rhi/test_gxm_nv2a_branch_free.cpp`. Two helpers are written for
  the USSE instead (amended 2026-10-17, cycle tuning): `nv_mul` tests each factor in its own select and keeps the
  strict bits; `nv_add` selects the uploaded NaN only when both operands are infinite (the smaller magnitude exceeds
  FLT_MAX) with opposite signs (their product is negative), and otherwise returns the IEEE sum, so it equals the strict
  helper bit for bit except that a NaN result carries no particular payload: the NaN-class exactness M16-D3a's native
  sums already have, checked by NaN class under every reading of `min()` with a NaN operand. Native products are
  vectors where the USSE can take them: two or more native lanes of a MUL or MAD, and the products of a DP3, DP4 or
  DPH whose products are all native, are one `nv_mulf4` (lane for lane `nv_mulf`), with the sums still scalar and
  left to right. Where the bounds prove an RCC operand or the final oPos.w is not a NaN, `nv_rcc_not_nan` and the
  window tail leave out the NaN pass-through, whose condition cannot hold there. psp2cgc turns an early return,
  a select whose arm is an expression and a nested select into `br`; each arm is a local first. Every NaN test of the
  native Cg, strict and bounded, helpers and window tails, is `nv_isnan(x)`, `(floatToRawIntBits(x) & 0x7fffffff) >
  0x7f800000`, which psp2cgc compiles to `and.u32` and `cmp.gt.i32` (amended 2026-10-18 after the D15.3 device
  fixtures): the SGX takes an infinity for a NaN whenever a float is compared with itself. psp2cgc writes `x != x` as
  `x - x != 0` in a select and as `cmp.ne.f32 x, x` in a branch, and `x == x` as `cmp.eq.f32 x, x`; on the devkit all
  three treated +-inf as a NaN (an infinity minus itself is a NaN), so RCC of +-0 kept the infinity instead of +-2^64
  and a colour of -inf became 1 instead of 0, in both lowerings (`apps/gxm_smoke/nv2a_vertex_checks.cpp`; spikes note,
  "Device gates and baseline"). The GLSL dialects keep their text byte for byte (`test_glsl_digests.cpp`); the strict
  Cg is that text with `nv_isnan(x)` for each `x != x` (`tests/rhi/test_gxm_nv2a_vertex_cg.cpp` pins it and requires
  that no Cg compares a float with itself).
  `tests/rhi/test_gxm_nv2a_vertex_cg.cpp` compiles the bounded fixture programs and requires parallel mode and no `br`
  in the `psp2shaderperf` listing.
- **Rules**: AGENTS.md's shader rules gain the gxm route in the change that lands it: the specialized emitters'
  GLSL ES and Cg dialects share arithmetic; the GLSL dialect is checked by the desktop GPU test, the Cg dialect by
  emission tests on the PC, the recording shim and the device fixtures. Spec M5 lines 65-69 point to M17-D9/D11.

### M17-D9a: fixed-function and pre-transformed vertex programs

- **Source**: Cg emitted from one portable description that matches `fixed.vert.glsl` and `fixed.vs.hlsl` (spec M3b
  §4.4) line for line; the GLSL is the oracle.
- **Key**: vertex mode (FixedFunction or PreTransformed), `lighting`, `tex_source[0..1]` (UV0, UV1,
  CameraSpaceNormal), `tex_matrix[0..1]`, diffuse and specular as D3DCOLOR (UByte4Norm), point-size input present,
  primitive class (point or not), and (amended 2026-10-17, cycle tuning; bank format 2) whether the draw's fragment
  program is a stage one, and (amended 2026-10-18, D15.5; bank format 3) under `--gxm-gles2-compat` the GLES2
  arithmetic of M17-D1 (a fixed-function key only). Each is a compile-time branch, not a uniform.
- **Outputs for a stage fragment program**: a stage program reads COLOR0 and the .xy of TEXCOORD0 and TEXCOORD1 only,
  so with that key bit the program writes POSITION, COLOR0 and float2 TEXCOORD0/1 (still one range from 0, M17-D9
  "Interpolants"), each the value the full program writes, and reads no specular, UV2 or UV3 attribute
  (psp2shaderperf: 5d1ee66e34429d67 20 -> 12 cycles; the census routes pair every fixed-function draw with a stage
  program). A device fixture (M17-D15 item 3, fixed-function semantics) checks a stage program patched without a
  vertex program against such a vertex program.
- **Attributes**: one slot per `AttribSlot`; a present attribute is fetched from the frame slot (Float1-4 as F32 with
  1-4 components, UByte4Norm as U8N with 4); a missing attribute reads one read-only constant stream (stride 0) holding
  D3D's defaults: position (0,0,0,1), normal 0, diffuse (1,1,1,1), specular 0, UV0-3 (0,0,0,1), point size 1. Narrow
  float formats arrive as (x,0,0,1), (x,y,0,1), (x,y,z,1) (a device fixture checks it). A D3DCOLOR is stored B,G,R,A
  and swizzled `.zyxw` when its key bit is set.
- **FixedFunction**: position `(xyz,1) × world_view_proj` even for Float4; camera-space normal `(n,0) × world_view`;
  stages 0 and 1 take UV0, UV1 or CameraSpaceNormal `(n,1)`, and with a texture matrix a UV becomes
  `(u,v,1,0) × tex_matrix[n]`; stages 2 and 3 pass UV2 and UV3 through (M5-D5); lit diffuse is
  `saturate(emissive + ambient + light_ambient + max(0, N·-L) × light_diffuse × material_diffuse)` with alpha
  `saturate(material_diffuse.a)`, lit specular 0. The GXM block holds world_view_proj with its z column doubled
  (amended 2026-10-17, cycle tuning: `UniformPlanner::fixed_block`), so the clip tail is `z - w` where it was
  `2z - w`: scaling by 2 commutes with every rounding of the row's products and sums, so the result is the same
  round(2z - w), barring a z term below 2^-125 or above 2^126; the last row is one four-lane multiply-add
  (psp2shaderperf: one cycle less in every fixed-function program). Pre-transformed programs keep `2z - w`.
- **PreTransformed**: clip-space position, colours, UV2 and UV3 pass through; stages 0 and 1 select UV1 when the source
  is UV1 and UV0 otherwise (plan ruling R8); no lighting, no matrices, no vertex uniforms.

### M17-D10: the offline bank

- **Key**: the family and every input that changes the program source:
  - NV2A vertex: all XVS words, the lowering mode, the primitive class. The gxm wrapper declares every input
    register the program reads (`VertexProgramSnapshot::used_inputs`), feeding an input the vertex declaration lacks
    from the constant default stream (zero), so the source does not depend on the declaration and the XBE scan stays
    complete by construction;
  - combiner: the 42 words plus per-stage `unit_q`, `lod_free`, control-word-bias and mirror-fold bits, each masked
    to the stages the key samples (as `set_direct_reads` does);
  - stage: the stage key plus the same per-stage bits and the certified alpha compare (M17-D20);
  - fixed-function vertex: M17-D9a's key;
  - synthetic programs (present, clear, magenta miss fragment): a repository-source family.

  Lookup hashes the key; a match is confirmed by full-key equality (spec M16's rule).
- **Identity of the build**: CMake computes a SHA-256 over every source that shapes emitted Cg (the vertex emitter
  and lowering, NativeCg, the stage Cg dialect, the fixed-function emitter, the wrappers and includes) and stamps it
  into the Vita binary with the bank format version and the fast-vertex-lowering value, as `JSRF_RECOMP_FORMAT` is
  stamped (M16-D13). Levers that change emitted programs are run-time options (M17-D22), so their states are part of
  each program's key, not of the build identity; the collector derives keys for both states of every lever. The bank header carries the same values; a mismatch refuses the bank with one log line naming
  both. The compiler and its options are *not* stamped (the Vita build has no psp2cgc): the bank builder pins the
  SDK compiler by a repository constant (`psp2cgc` 3.5.0 build 13276, its SHA-256), refuses another, and records each
  program's optimization level and options in the bank manifest, so requalifying a level needs no relink.
- **Synthetic programs** (present, clear, magenta miss fragment): renderer start refuses a
  bank that lacks any of them, as for a header mismatch.
- **Compat keys**: `--gxm-gles2-compat` changes bound mip counts and samplers and so the M17-D8 bits; the collector
  always derives both the normal and the compat key of every draw, so compat runs need no extra collection.
- **Patched objects**: a vertex program per (bank program, vertex layout) and a fragment program per (bank program,
  canonical blend key, output format), cached with full-key equality, each cache bounded by a census count plus a
  margin, never evicted while rendering, released only after the GPU is done and they are unbound. A create that
  fails (out of vertex or fragment USSE `0x805B0023`/`0x805B0024`, patcher buffer or host memory) or a full cache is
  logged with the pool and its allocated bytes, and `execute()` fails naming the key and the pool, in every mode: pools and caches are census-sized, so a failure means
  the budget is wrong, not a draw to drop.
- **Collection on the PC**: `--gxm-identities <folder>` requires `--renderer null`, forces NV2A recording before any
  guest thread starts (`xd3d8::set_gpu_vertex_recording(... || !o.gxm_identity_dir.empty())` in both boots), calls
  `frames.preserve_all()` as the census does, and runs the gxm renderer's own portable key derivation over every
  FrameList as an observer around the null backend, keeping from frame 1 every piece of persistent state it reads: a
  texture table with alpha levels, the vertex scan, the per-binding sampler classes and the fragment bits derived from
  vertex programs. It writes one identity file per bank key and none for patched programs: those are made at run time
  from a bank GXP and the draw's vertex layout or blend, are bounded by the census (36 vertex and 25 fragment per route,
  `report_statistics`' patcher line counts them) and need no collection. The collector build must match the Vita build's options; the
  identity files record them. The NV2A vertex family is seeded from the static XBE scan (`tools/gxm/vertex_bank.py
  --scan`: all programs, both lowerings and the point variant), so it is complete by construction; routes supply the
  stage, combiner and fixed-function keys.
- **Game data (AGENTS rule 3)**: identity folders, miss files (and any copy pulled from `ux0:`), banks, census output
  of keys, FrameList recordings, probe images and PMON traces hold data derived from the game and stay outside the
  repository. README's `--gxm-identities` row carries the same warning as `--shader-identities`; the bank builder, the
  record/replay tool and any probe-comparison script refuse inputs and outputs inside the repository; CPU captures go
  through `scripts/razor_cpu_capture.ps1`, which refuses repository paths; `scripts/razor_gpu_trace_settings.ps1`,
  which configures PMON traces, gains the same refusal for its trace and report paths.
- **Census** (extended `--rhi-census`): per-frame slot bytes (vertex and index runs as 64-byte-aligned copies,
  generated line indices, every NV2A draw's constant block as if it missed, fragment blocks, the guard), uniform reuse hit
  rate, scenes per target per frame, target sizes, swizzled texture bytes and image counts, and patched-family counts,
  over the four routes of M17-D3.
- **Build**: a new bank builder compiles the collected keys with `psp2cgc`, regenerates each program's Cg from its key
  with the current emitter and refuses a byte mismatch, verifies each GXP (checks equivalent to `sceGxmProgramCheck`,
  sizes, the SDB's options), and packs one file: a header, a sorted key table and 16-byte-aligned GXPs. It reads
  identity folders and the device's miss files (`--misses`, one `vertex <hex>` or `fragment <hex>` line per key) and
  refuses inputs (identities, miss files) and output inside the repository.
- **Delivery**: a file on `ux0:` (`--gxm-bank <path>`, default `ux0:data/jsrf/gxm-bank.bin`), loaded once into the
  CDRAM bank block at renderer start. Rebuilding it needs no relink.

### M17-D11: misses

No program is compiled on the device.

- **Bounded NV2A key missing**: draw with the strict program for the same bindings (M16-D3a); the collector always
  writes the strict key next to a bounded one. Counted; the first reason logged once.
- **Fragment key missing** (combiner or stage) with the vertex program present: draw with the magenta miss fragment
  program on the draw's own vertex program (umbrella spec §9). Counted; the key logged once.
- **Vertex program missing** (strict NV2A or fixed-function): `execute()` fails naming the key, as GLES2 does for an
  unavailable vertex program (`gles2_backend.cpp:363-366`); the GPU-only ruling allows neither a CPU route nor an
  omitted draw.
- Every miss is appended to the miss file (`--gxm-miss-file <path>`, default `ux0:data/jsrf/gxm-misses.txt`) for the
  next bank build. Under `--gxm-strict-bank` (every
  qualification run) and in every deterministic run any miss is fatal.
- The bank file is read and its header, synthetic programs and GXPs (`sceGxmProgramCheck` inspects only the
  program's bytes; S1 confirms it runs before `sceGxmInitialize`) are checked *before* `sceGxmInitialize`. Because that
  check trusts the GXP's own header, the bank refuses first any GXP slot shorter than the 0x40-byte header or whose size
  field (the dword at +8) is not within 3 bytes below the slot's size, as `gxmbank` checks when it builds the bank. A bank that is absent or refused there makes an explicit
  `--renderer gxm` fail renderer creation with that error (the existing renderer-creation failure path); once gxm is the
  default, the default instead falls back to gles2 with one log line naming the cause, and libgxm was never
  initialized, so vitaGL starts normally. A failure after `sceGxmInitialize` is an error, never a fallback.
- The backend reports `GXM bank: misses <n> (strict fallback <a>, magenta <b>)` from `report_statistics()`.

Amended in the same change: the GPU-only vertex spec gains a GXM paragraph (the bank replaces cold compiles; rules
above), M16-D2's GXM paragraph and the umbrella's §9 miss rule cite M17-D11.

### M17-D12: GPU levers, measured one at a time

The base design already includes the specialized program for every draw class, the highest qualifying optimization
level per family (M17-D9), non-dependent reads where M17-D8 allows them, register-buffer uniform placement (M17-D6)
and leading clears as background depth/stencil (M17-D4a). After the parity measurement (order of work, step 5), each
lever below is built on its own and kept only if all three hold: (a) it lowers GPU job time (correlated PMON, or HUD
job sums and D17's FPS method if PMON does not correlate for a GXM process); (b) it passes the device fixtures,
including M17-D1's exact discrete decisions; (c) no D17 window's median drops by more than the run-to-run spread.
Every kept lever is also compared at game level: deterministic probe runs of GXM with the lever on against GXM with
it off (both without `--gxm-gles2-compat`), every 100 frames of the four routes, judged by M17-D16's tolerance with
the lever's expected difference recorded per frame in the spikes note; and the compat comparison against GLES2 is
re-run to show compat still removes it.

GXM-only:

Each lever has a developer option, default off until the lever is kept, then default on: `--gxm-quantize-lod-bias`,
`--gxm-half-chains`, `--gxm-drop-depth-store`, `--gxm-alpha-one-targets`. Levers that change emitted programs
(quantized bias, half chains, alpha-one variants) also change keys, so the collector derives keys for each lever's
on and off state while it is under measurement.

1. **LOD bias quantized to an eighth** for stages whose bias is not one (the game's -0.8): pixel difference against
   GPU time, measured first because it decides whether the game's main texture reads can be non-dependent.
2. **Half-precision colour chains** where the fixtures stay within 2/255, with RGBA math split into two two-component
   chains (MH3's device bug with four-component half MODULATE). A half chain never computes R0.a where a mux reads it,
   the final alpha where the alpha test is on, or anything feeding either.
3. **Depth store elimination across frames**: a surface whose first pass in each of 8 consecutive frames cleared both
   planes before any draw stops storing at its frame's last scene; the first frame that breaks the pattern renders on
   background depth and stencil for that surface (a documented deviation while the lever is on) and restores
   always-store. Kept only if a census shows qualifying surfaces and the GPU gain is measured.

Driver-independent (measured on both renderers; a lever ported to GLES2 raises the D17 bar):

4. **Full-mask variants for opaque-alpha targets** (MH3's `_a1`): a per-surface certificate that every stored alpha
   byte is 255. A first-use clear (opaque black) or a colour clear whose alpha byte is 255 covering the whole surface
   grants it; any draw or clear whose colour mask includes alpha revokes it unless that write is itself proven to
   produce 255 (a clear with alpha 255); a draw whose mask excludes alpha keeps it; the certificate carries across
   frames and is lost when the surface is re-created. A draw that writes RGB only to a certified surface uses a full
   colour mask with the fragment program writing A=1, so hidden-surface removal stays on. Doctests cover each rule.
5. **Caching the opaque-alpha scan** by vertex-buffer identity (M17-D20).

Draw order inside a scene is the game's; reordering is out of scope.

### M17-D13: display and present

Three CDRAM display buffers (960×544, A8B8G8R8, pitch 960, 256-byte aligned), zeroed once at allocation, one sync
object each. The present scene samples the 640×480 back buffer with the hardware bilinear filter into the centred
725×544 rectangle and never writes outside it, so the bars stay black. The display-queue callback calls only
`sceDisplaySetFrameBuf(..., SCE_DISPLAY_SETBUF_NEXTFRAME)` and `sceDisplayWaitSetFrameBuf` (a libgxm call there fails
with `SCE_GXM_ERROR_INVALID_THREAD`). `displayQueueMaxPendingCount` starts at 3; after D15.4 passes, an interleaved
device run on the game compares 3 with 4 (MH3 uses buffers + 1 because its callback publishes completion just before
libgxm retires the entry) and the choice is recorded. The render thread adds no vblank wait; M16-D11's swap pacing in
xd3d8 is unchanged.

### M17-D14: threads and cores

`sceGxmInitialize` runs once, before the guest threads exist, so its flags are fixed then. Sony 3.570's init flags
are display-queue affinities only (CPU_0 = 0, CPU_1 = 0x10000, CPU_2 = 0x20000, `init.h:44-46`); VitaSDK's
`SCE_GXM_INITIALIZE_FLAG_DEFAULT` is the same 0, which already puts the display-queue thread and callback on user
CPU 0. M17 passes `SCE_GXM_INITIALIZE_FLAG_DISPLAY_QUEUE_THREAD_AFFINITY_CPU_2` (0x00020000; VitaSDK's
`psp2/gxm.h` declares the same name and value), and gate D15.1 checks the call accepts it. The
display-queue thread mostly waits; its placement is measured with the thread-pinning decision. Pinning the game,
render, audio and worker threads at creation (MH3 found changing a started thread's affinity had no effect) is
measured on GLES2 first and kept only if it gains; today no application thread is pinned, and once the game thread is
pinned it goes on a core other than the display queue's.

### M17-D15: correctness gates (in order, each on the devkit)

1. `sceGxmInitialize` succeeds in the native host linking vitaGL without initializing it, with the chosen flags, and
   Razor attaches to that process.
2. In Console Size: every M17-D3 pool is allocated, mapped and held before the guest block's threads start; the
   headroom block of M17-D3 is held from frame 1681 to the end of fast_route213 and attract, which complete with
   matching hashes; the boot and end-of-route lines report every pool, the patcher pools against their sizes, the
   free bytes and the heap's `mallinfo`.
3. Device fixtures, in `apps/gxm_smoke` retargeted to the renderer (`rhi::create_gxm_renderer`) through a test-only readback
   (`Backend::read_color_image`, a 2D-engine copy into the probe buffer; its checks that exist only for the diagnostic's
   contract are dropped; sampler checks sample at texel centres (as M17-D1 qualifies it); the targets are 640x480 and the textures powers of two,
   because the render-target budget holds only three sizes beyond those two and the texture arena refuses the others; the fixtures need a bank of
   their own, `gxm-smoke-bank.bin`, and a collector for their keys):
   - every stage and combiner family within 2/255 at texel centres, with M17-D1's exact discrete checks;
   - NV2A vertex programs, strict and bounded, exact against `xshader::run` through readback, including the RCC
     signed-zero, `0 × anything` and relative-address cases;
   - fixed-function semantics, missing-attribute defaults, winding, depth range and orientation, including a stage
     fragment program, patched without a vertex program, drawing from a vertex program that writes only POSITION,
     COLOR0 and float2 TEXCOORD0/1 (M17-D9a);
   - points (GLES2's 3×3 and 7×7 coverage fixtures for fixed and NV2A points), lines (indexed and non-indexed strips
     with nonzero `first`, a loop, degenerate segments, a strip that spans two slots);
   - the clear scenes of `tests/rhi/test_sdlgpu.cpp` (in-pass colour clear, depth+stencil clear keeping colour, masked
     stencil after a clear, first-use black/1/0), byte-exact against `to_byte()`;
   - each address mode on a power-of-two texture and on a non-power-of-two target; mip count 1, partial chains, LOD
     bias forms;
   - (amended 2026-10-18) every frame recorded into one of three 8 MiB uncached frame arenas, as the game's under
     `--renderer gxm` (M17-D5a), its runs drawn in place and the recording overwritten as soon as its arena fence
     passes; the title's heaviest geometry, 5,898,240 bytes of runs in one pass, drawn in place; and a 2,949,120-byte
     stream from the heap through the frame slots, which spans two slots (M17-D5, D5a item 2). Before the fixtures
     recorded into arenas, the heavy frame's runs were copied into the 2 MiB slots and the suite stopped there.
4. fast_route213, attract, `new_game.txt` and `save_game.txt` run to the end under `--renderer gxm --gxm-strict-bank`
   with zero bank misses, strict fallbacks and magenta draws, only xd3d8's allowed `range` skips in the `d3d: draws`
   lines, zero libgxm scene splits and partial renders (debug libgxm warnings and the Razor PB metric), guest hash
   logs byte-identical to `--renderer gles2 --gpu-vertices` from the same deterministic input (whose GLES2 run logs
   zero `shader cache: miss` lines: a deterministic GLES2 miss defers the pair and drops its draws), and equal counts of
   certificate decisions on both renderers (the shared M17-D20 code counts every draw for which the certificate holds,
   before either renderer chooses a program; GLES2 reports that count too). The M17-D3 headroom block is held for the whole of each route.
5. Probes within M17-D16's tolerance.

### M17-D16: probes and image comparison

`take_due_probes`/`report_probe` are implemented: after the frame's fragment notification the back buffer is copied
by `sceGxmTransferCopy` (submitted with a notification) into the probe buffer; the render thread waits for that
notification before `report_probe` reads it and before `execute()` returns, so the next frame cannot write the back
buffer under the copy (probes are off the timing path). Probes are written top row first to `--probe-dir`, as on GLES2; comparison runs
use a `host0:` folder (`notes/2026-10-17-vita-devkit-measurement.md`, rule 4).

GXM probes are compared with GLES2 probes of the same deterministic run with `--gxm-gles2-compat` on; the GLES2 run
must log zero `shader cache: miss` lines. Every run of a comparison, the GLES2 control included, passes
`--keep-every-frame` and logs `the frame queue dropped 0 frames` (amended 2026-10-18, D15.5): M5-D8 keeps the probed
frames themselves, but a frame dropped before one moves its target passes into the next frame, or loses them for want
of room, so a target the probed frame reads can hold other colour in each run (L0 measured 19 to 206 dropped frames
per probe run, and two GLES2 controls differed from their reference that way). The game thread waits for the render
thread instead (`rhi::FrameQueue::keep_every_frame`), which the run token and the virtual clock keep out of the guest:
hash logs do not change. A probe frame
passes when (a) at most 0.1% of pixels (307 of 640×480) differ by more than 2/255 in any channel, (b) no pixel differs
by more than 16/255 outside draws listed as known deviations (a table in `notes/2026-10-17-m17-gxm-spikes.md`: frame,
draw index, reason, owner; a draw enters it only with a cause found by the record/replay investigation), and (c) the dHash Hamming distance is 6 or less (M5-D6).
A GLES2-against-GLES2 control of the same frames must be byte-identical; if it is not, its maximum difference and
pixel count are added to (a) and (b). A failure is investigated draw by draw with the FrameList record/replay tool
(M17-D18).

### M17-D17: performance gate (the acceptance test)

- **Arms**: GLES2 is `--renderer gles2 --gpu-vertices` with the O3 fragment seed and its cache tag, the state cache
  on, fast vertex lowering OFF (an FVL pair of arms is optional and separate). GXM is the same `jsrf.cfg` with
  `--renderer gles2 --gpu-vertices` replaced by `--renderer gxm --gxm-strict-bank`, built with the same
  fast-vertex-lowering value. Both: `--catch-up 1`, no
  `--probe-frames`, no hashing, production clocks, the release libgxm (each renderer logs `sceGxmIsDebugVersion()`;
  debug figures are reported, never decide), Console Size. Every run logs zero `shader cache: miss` lines (GLES2) or
  zero bank misses (GXM).
- **Method** (`notes/2026-10-17-vita-devkit-measurement.md`): reboot, then at least three runs of each arm interleaved
  A-B-A-B-A-B in one session. A run's value in a window is the median of its 30-frame FPS lines; an arm's value is the
  median of its run values; the spread S of a window is the larger of the two arms' max-minus-min run values.
- **Windows**: intro (121-1111), heavy scene (1171-1441), garage (1531-1621) and gameplay (1681-2941) of
  fast_route213, and the attract demo.
- **Pass**: in every window GXM ≥ GLES2 − S; in the GPU-sensitive windows (garage, gameplay) GXM ≥ GLES2; in a window
  where GLES2 is within 0.5 fps of the display rate (the intro), GXM passes when it is too.
- **Reported**: the render thread's backend time per frame, per draw and per MiB (M17-D4), validation, texture-command
  and certificate scopes for both renderers, certified opaque draws per window (equality is checked in D15.4's deterministic runs, not here),
  GPU job times, slot overflows, bank counters, the lowering setting of both builds.
- The gate is evaluated on the build that would become the default, after the D12 levers. Only then does
  `JSRF_RHI_GXM_DEFAULT` turn ON; GLES2 stays selectable for at least one milestone, and the README documents the bank
  build. If the gate fails, gxm stays opt-in, and the numbers, the GPU split and the levers taken are recorded in
  `notes/2026-10-17-m17-gxm-spikes.md`.

### M17-D18: testability and tools

- Everything that decides is portable code with doctests on both presets: the frame walk, shadow-state deltas, slot
  and serial accounting, retirement order, the load/store planner, the clear planner, line and index generation, blend
  and sampler key canonicalization, BC block reorder and UBC2 normalization, Morton copy, budgets, bank keys, lookup,
  header checks and miss policy.
- The Vita execution core is compiled on the desktop against a libgxm recording shim (`tests/cmake/vita_gxm/`, like
  `tests/cmake/vita_*`) that asserts: scene pairing and per-target `scenesPerFrame`; reservation before draw and data
  written before draw; nothing from the display callback; retirement only after notification; no `sceGxmFinish` on the
  frame path; the probe copy's notification waited before the next back-buffer scene; every transfer inside mapped
  ranges; Razor module load before `sceGxmInitialize`, heartbeat before `AddEntry`, unload after `sceGxmTerminate`;
  a failed patcher create fails `execute()`; released programs are unbound and retired first.
- Bank programs are reflected on Windows through the SDK's `gxm_tool.dll` (it implements the `sceGxmProgram*`
  functions) when the SDK is installed; the test skips without it.
- **FrameList record/replay**: `--record-frames <first>-<last> --record-dir <folder>` (any renderer, deterministic
  runs) writes each frame list in a versioned binary format with the texture table and every texture's level bytes
  at frame start, and the colour contents of every target the frame reads before writing, read back from the
  recording renderer (GLES2 on the PC; colour only, because OpenGL ES 2.0 cannot read a depth renderbuffer);
  `--replay-dir <folder>` on the Vita replays them under either renderer and probes each frame (amended 2026-10-18:
  with the run's `--gpu-vertices`, which a GLES2 replay of NV2A draws needs; `--replay-draws <n>[,...]` replays one
  recording again through each listed draw from its start state, probed as `frame * 100000 + n`, and
  `--replay-describe` logs each draw's path, primitive, textures and blend, depth, stencil and cull state, so a probe
  difference is followed down to the draw that makes it). Recordings refuse
  paths inside the repository; the tool's tests use synthetic frame lists only. Its limits are stated: depth and
  stencil are not restored, so a replayed frame is exact only when every pass on a surface clears depth and stencil
  before using them (the investigation picks such frames, or frames whose differing draws precede any carried depth);
  a frame that reads colour history the recording renderer did not produce (for example `--renderer null`) cannot be
  replayed.

### M17-D19: what this milestone does not do

- The game thread (about 20-21 ms a frame without Razor scopes, corrected by M18; see "What the evidence says") is the other 60 fps limiter.
  Overlapping the game's draw with the next update on another core (MH3's pipelined draw: 36.2 to 42.9 fps) and further
  native hot paths are a separate milestone (M18, `2026-10-18-m18-game-thread-design.md`, which rejects the pipelined
  draw for now); M17 reports the game thread's time next to the renderer's.
- No precomputed draws, deferred contexts, MSAA, widescreen or upscaling.

### M17-D20: the opaque-alpha certificate is shared

The certificate (`opaque_stage_material`, both textures opaque at every declared level, `opaque_stage_vertices`) moves
unchanged from `libs/rhi/src/gles2/opaque_alpha.{h,cpp}` to backend-neutral RHI code (`libs/rhi/src/opaque_alpha.*`,
`rhi::detail`), with `tests/rhi/test_opaque_alpha.cpp`. Both renderers run it on the same draws (amended 2026-11-06: the
GXM renderer also certifies a draw by the region of its textures it samples, spec M27-D3, so its count is the larger); a certified draw uses
the stage program whose alpha compare is Always instead of Greater (no discard), which is part of the stage key. Its
cost (7.6 ms a frame instrumented on GLES2) counts toward each renderer's render thread and is reported on its own
scope; caching it by vertex-buffer identity is M17-D12 lever 5, measured on both renderers.

### M17-D21: what is reused, rewritten and new

- **Kept with their tests**: BC1/BC2 block reorder (`block_address`, `copy_block`), UBC2 endpoint normalization, UBC
  mip-layout math, the copy-on-write revision rule, fragment-epoch retirement, `diagnostic_support`'s line-strip index
  expansion, `blend_keys` (capacity from the census, overflow an explicit counted error), `tools/gxm/`'s psp2cgc
  invocations and digest checks (as the bank builder's base), the census (extended), and `apps/gxm_smoke`'s check
  files (retargeted).
- **Kept and changed**: NativeCg's combiner math (sampling replaced), `xshader::build_cg_vertex` (constant
  declarations, outputs, wrapper), `libs/rhi/src/gxm/shaders/fixed_function.vert.cg` and `fixed_vertices.cpp` (as the
  start of M17-D9a). The comment at `libs/rhi/src/gles2/combiner_source.h:13` saying the 42 words alone key the GXM
  bank is corrected in the change that adds the read-form bits.
- **Rewritten**: texture allocation is incremental per texture command in `execute()`'s order, on the one
  `detail::TextureTable` that `apply_texture_commands` maintains, with an O(1) id-to-record map; no per-frame copy of a
  heap or table; `manual_texture_filter`/`texture_sampling` are dropped. NativeCg's sampling, `build_cg_vertex`'s
  constant declarations and wrapper, the bank builder.
- **New**: the Cg stage dialect, RGBA8 Morton upload, the clear planner, the load/store planner, the GXM key
  derivation and collector, the recording shim, the record/replay tool, the gxm renderer itself.

### M17-D22: options, statistics and exit codes

| Option | GpuOptions / host field | Rule | Default |
|---|---|---|---|
| `--renderer gxm` | renderer choice | Vita builds only; on a PC build it is a bad command line (exit code 2, "--renderer gxm is PS Vita only") | gles2 until M17-D17 passes |
| `--gxm-strict-bank` | `gxm_strict_bank` | with `--renderer gxm`; any bank miss (strict fallback and magenta included) fails the run | off |
| `--gxm-gles2-compat` | `gxm_gles2_compat` | with `--renderer gxm`; developer comparison mode (M17-D1) | off |
| `--gxm-bank <path>` | `gxm_bank_path` | with `--renderer gxm` | `ux0:data/jsrf/gxm-bank.bin` |
| `--gxm-miss-file <path>` | `gxm_miss_path` | with `--renderer gxm` | `ux0:data/jsrf/gxm-misses.txt` |
| `--gxm-identities <folder>` | `gxm_identity_dir` | requires `--renderer null`; the folder must exist (exit code 2 otherwise); holds game data (rule 3) | not written |
| `--gxm-quantize-lod-bias=on/off`, `--gxm-half-chains=on/off`, `--gxm-drop-depth-store=on/off`, `--gxm-alpha-one-targets=on/off` | one bool each | with `--renderer gxm`; M17-D12 levers 1-4 | off until kept, then on |
| `--cache-opaque-scan=on/off` | `cache_opaque_scan` | both renderers; M17-D12 lever 5 | off until kept, then on |
| `--gxm-display-queue <3 or 4>` | `gxm_display_queue` | with `--renderer gxm`; M17-D13's trial | 3 |
| `--gxm-headroom-bytes <n>` | host field | Vita native host, any renderer; M17-D3's held block | 0 |
| `--record-frames <a>-<b>`, `--record-dir`, `--replay-dir` | host fields | M17-D18 | off |
| `--replay-draws <n>[,...]`, `--replay-describe` | host fields | with `--replay-dir`; M17-D16's draw-by-draw investigation (amended 2026-10-18) | off |
| `--keep-every-frame` | host field | both hosts, needs `--deterministic`; the probe comparison's drop-free queue (M17-D16, amended 2026-10-18) | off |

`--gpu-vertices` with `--renderer gxm` is refused (M17-D0). A refused or absent bank fails renderer creation through the
existing renderer-creation failure path; a strict-bank miss or any `execute()` failure ends the render loop with
`LoopEnd::BackendFailed`, as GLES2's errors do. On the Vita the M16-D10 clock step runs after the gxm renderer has
initialized libgxm (which powers the GPU), as it runs after vitaGL's initialization today.

`report_statistics()` writes, at render-loop exit and every 600 frames: `GXM bank: misses <n> (strict fallback <a>,
magenta <b>)`; `GXM slots: overflows <n>, split draws <n>, peak bytes <n>`; `GXM targets: scenes-per-frame overflows <n>`;
`GXM patcher: failures <n>, vertex programs <n>, fragment programs <n>`; `GXM uniforms: reused <n> of <m>`;
`GXM opaque alpha: <n> draws without fragment discard`; `GXM frame arenas: runs drawn in place <n>, runs copied <n>, resident runs <n>`
(M17-D5a: vertex and index runs read where a mapped frame arena holds them, and runs copied into the slots); and the
backend's time scopes (M17-D4). README documents each
option, these lines, the PSP2 SDK host tools a bank build needs (`psp2cgc`, `psp2shaderperf`, `psp2cgnm` or
`gxm_tool.dll`, under `<PSP2 SDK>/host_tools`), and the bank build.

## Order of work

1. **Spikes and baselines** (results in `notes/2026-10-17-m17-gxm-spikes.md`; all device runs in Console Size unless
   stated, with DevKit Size kept for continuity):
   - S0: GLES2 baseline in Console Size, three interleaved runs of the D17 GLES2 arm on fast_route213 and attract
     (completion, window medians, free memory, vitaGL pool sizes). If GLES2 does not complete in Console Size, rule on
     the decision mode before step 2.
   - First, extend `--rhi-census` (portable code, tested) with what step 1 needs: per frame, the vertex and index run
     bytes, the constant bytes of every NV2A draw (3,072 for a relative-addressed program, 16 per static binding, each
     rounded to 64), generated line indices, scenes per target size, target sizes, and per frame window the counts of
     program, texture, blend, depth and uniform-buffer changes between consecutive draws (the state-change mix). Run
     it with `--renderer null` over the four routes; provisional D3 sizes come from it. The full M17 model (uniform
     reuse, swizzled sizes, patched families) runs in step 4 once the key derivation exists, and sizes are revised.
   - S1: the D15.1/D15.2 probe in the native host (a scratch build): `sceGxmInitialize` with vitaGL linked; a
     committed synthetic GXP checked with `sceGxmProgramCheck` before `sceGxmInitialize`; every provisional D3 pool
     allocated, mapped and held; `--gxm-headroom-bytes` held from before the guest starts; then the game runs under the
     null renderer (no second renderer is initialized) to the end of fast_route213, and the host logs the committed
     stack bytes of every thread it created; Razor attached.
   - S2: one correlated PMON trace of GLES2 gameplay and the heavy scene at 222 MHz, and a CPU profile of the heavy
     scene (why FVL loses there).
   - S8 (go/no-go): a minimal native execute loop (one context, frame slots, the existing fixed-function Cg and a
     hand-written Cg stage program standing in for the new dialect) timed on the render thread at 72, 300 and 600
     synthetic draws a frame, generated on the device with the extended census's state-change mix for gameplay
     and the heavy scene, release and debug libgxm, against the GLES2 backend's `execute()` on the same
     synthetic frame lists in the same session. If native time per draw is not clearly under GLES2's and under
     M17-D4's budget, stop and revise the design.
   - S6 (done 2026-10-17, M17-D5a): GPU vertex-fetch cost of the census's peak frame geometry (estimated at about 5 MB; the census gives the figure) from uncached contiguous main memory against CDRAM, and a
     GPU-mapped FrameList arena (the game thread writes geometry where the GPU reads it, no render-thread copy) as the
     measured alternative to M17-D5's copy.
   - S7: register, memory and default uniform placement of one static-binding NV2A program and one combiner program;
     PMON job times.
   - S13: PMON from a native GXM process: does Razor correlate job metrics and flips?
2. **Guards and shared moves**: the GLSL digest test and identity-set check (M17-D9); the opaque-alpha move (M17-D20);
   `JSRF_FAST_VERTEX_LOWERING`; the xd3d8 constant generation (M17-D6).
3. **Portable core with doctests**: frame walk, shadow state, slots, planners, keys, bank format and checks, miss policy.
4. **Emitters and bank**: NativeCg sampling rewrite, Cg stage dialect, fixed-function Cg, vertex wrapper and constant
   declarations, the collector, the bank builder.
5. **The Vita execution core** on the recording shim, then on the device: init and budget, display and present,
   textures, targets and scenes, clears, draws, probes; the record/replay tool; `gxm_smoke` retargeted. Correctness
   gates D15.1-D15.5. The first time gxm draws the heavy scene and gameplay (bank misses allowed, before D15.3-D15.5),
   its backend time per draw is compared with GLES2's on the same device; if it is not under GLES2's, the work stops
   for a design review (this check blocks). Then a parity measurement with D17's method, recorded and blocking
   nothing; then display queue depth 3 against 4.
6. **GPU levers** of M17-D12, one at a time.
7. **Acceptance**: D17 on the final build; default switch only if it passes; README, AGENTS.md shader rules, spec M5
   lines 65-69, the architecture spec §9.3 (an "Amended by M16-D2 and M17-D9" note), the GPU-only spec and spec status amended in that change.

## Risks

- **Not faster.** A lever-free GXM build may tie or lose in GPU-bound windows; only D17 on the final build decides,
  and S8 stops the work early if the render-thread premise fails.
- **Bank completeness.** Routes the collector never ran have misses; the strict-bank gate runs four routes, the XBE
  scan completes the NV2A family, and a miss falls back exactly or visibly or fails explicitly, never silently.
- **Hardware filtering against the CPU reference.** Fixtures test at texel centres; the game-level comparison is
  against GLES2 on the same GPU with the documented differences switched off.
- **Console Size memory.** S1 checks the whole budget, held, before anything is built on it.
- **GPU timing for a GXM process** may not correlate in Razor (S13); the fallback is HUD job sums plus D17's FPS
  method.
