# M29: what the port wastes on the Vita (audit of 2026-12-22)

A static audit of the CPU and GPU work of the Jet2 port, done after the device runs of build 5468a9f9. Five
read-only auditors covered the platform layer, the game code, the per-draw path, the libgxm backend and the generated
shader programs; every claim listed in section 2 was then checked again by the main session against the code, the
disassembly or the SDK's own tool. Section 2 holds only what is certain. Section 3 holds what needs one measurement
first. The plans are named in section 5.

Paths used below: `J` is the user's Jet2 clone (never modified, nothing of it is copied here), `G` is
`jet2/port/gxm/`, "guide" is the SDK graphics guide of the `vita-sdk-reference` skill, by line.

## 1. The numbers this starts from

Title sequence, devkit, clocks 444/222/222/166, four cores.

| what | value |
|---|---|
| game thread, null renderer, one tick and one draw | 4.2 + 11.9 = 16.1 ms; a late frame runs a second tick (20.4 ms) |
| scene 0 (the game's picture), flyover | vertex 10 to 18.9 ms, fragment 36 to 51 ms; 19 to 25 scenes a second |
| scene 0, character sequence (203 to 215 draws) | fragment 55 to 68 ms; 14 to 17 scenes a second |
| scene 1 (no game draw) | vertex 1.1 to 1.3 ms, fragment 2.0 to 2.5 ms, every frame |
| scene 2 (the display) | vertex 1.3 ms, fragment 1.1 to 1.3 ms, every frame |
| a heavy frame | 553 draws, 144,640 vertices, 261,913 indices |
| alpha test in a census frame (544 draws), by indices | removed 68,609; kept for texture alpha 176,089; kept otherwise 14,198 |
| one texture (unit 1, 256x256, clamp) | on 249 draws, 199,852 indices; "0 proven by region" for every texture |

How to read a scene line: "GPU ms" is `done - max(EndScene, the previous scene's done in that pipeline)`
(`G/scene_times.cpp`), stamped by a waiter thread. It is a wall interval and includes every wait, so a saving taken
from it is an upper bound. Shader cycles are `psp2shaderperf`'s static estimate, not device time.

The earlier renderer on the same window (spec M27) drew 640x480 with GPU active 14.0 ms a frame. Three things
separate that from today: the picture is 960x544 (1.7 times the pixels, a declared setting), the alpha test stays on
most indices, and a fragment costs about twice the cycles.

## 2. Certain

Each row: what is wasted, the proof, the fix, and the line that must move. "Exact" means the picture, the sound and
the game's results do not change.

### GPU backend (plan M29a)

| id | waste | proof | fix | exact |
|---|---|---|---|---|
| B1 | Every Present copies the back buffer to a front buffer that nothing reads. In the sink the copy is a full-screen quad in a scene of its own: this is "scene 1". | `J/host/device.cpp` Present calls `g_gpu->Copy(front->texture, back->texture)`; the front surface is reachable only through `D3DDevice_GetBackBuffer(-1)`, whose two callers (`MGameGL.cpp:271`, `:1853`) release it and read its size only. `G/gxm_sink.cpp` `GxmSink::copy` ends the open scene and begins one. | The Vita build does not make the copy (a host edit). | yes |
| B2 | A draw that keeps every colour (write mask 0: shadow volumes; depth and stencil clear quads) runs a fragment program with ZERO/ONE blending over every pixel it covers. | `G/programs.cpp` `fragment_patch`: a zero mask becomes `blended` with ZERO and ONE; nothing in `G` calls `sceGxmSetFrontFragmentProgramEnable`. Guide 306: "Disable the fragment program when its color output is unused", but not when the program discards. The earlier renderer did it (spec M18 D4.14, D4.15): title 20.28 to 18.66 ms, garage 14.73 to 11.31, pictures equal. | Disable the fragment program for such a draw when it cannot discard, with a program that has no discard bound (a disabled program with a discard program bound lost every shadow on the device). | yes |
| B3 | The region certificate never fires. | `J/host/video.h`: `anisotropy = 16`, so `J/host/device.cpp` marks every smoothed sampler anisotropic; `G/gpu_gxm.cpp` `bound_by_region` skips an anisotropic sampler; the sink draws such a sampler bilinear (`G/state.cpp` `sampler_words`), and the grid exists only for a texture of one level. Census: 0 draws proven by region. | Delete the skip. Remember the result per geometry, so the proof does not run again for every draw. | yes |
| B4 | Kept geometry is in uncached main memory. | `G/memory.cpp` `geometry_arena_spec`. Device spike S6 (note `2026-10-17-m17-gxm-spikes.md`): the GPU reads 4.96 MiB of vertices in 4.04 ms from uncached main and 3.35 ms from CDRAM, and memory-bound CPU work on another core slows by 13 to 44% against 3 to 4% while it does. The four rings are budgeted as CDRAM but live in uncached main, so the room exists. | First block of the geometry arena in CDRAM, overflow as today; the budget table follows where the rings are. | yes |
| B5 | The finished picture is drawn a second time, 1:1, into the display buffer: "scene 2". | `G/gxm_sink.cpp` `end_frame` begins a scene on the display buffer and blits the back buffer; both are 960x544. | Draw the back buffer's scenes straight into the display buffer when the sizes match; keep today's path when the picture is scaled or a frame does not start with a full clear. The largest change of this list. | yes at 1:1 |

### Shader programs (plan M29b)

| id | waste | proof | fix | exact |
|---|---|---|---|---|
| S1 | The alpha test converts to an integer in every pixel that keeps it. | Generated text `int a = (int)round(saturate(result.a) * 255) ... if (!(a > r)) discard;`. Disassembly of the title's main pixel program: one multiply-add, a floor, then about 16 instructions of conversion before the kill; 41 cycles. With `if (saturate(result.a) * 255 + 0.5 < alphaReference.x + 1) discard;` the same multiply-add feeds one compare; 28 cycles. `floor(y) > r` equals `y >= r + 1` for a whole r, and r is `(float)(rs & 255)`. | A rule in `tools/jet2shaders/translate.py` for each compare function. | yes |
| S2 | A stage that passes its input through still saturates it; four in a row for a program that samples nothing. | Generated text `current = saturate(float4(colour.rgb, alpha.a))` with `colour = current`; 176 of 504 stage programs have a redundant one; 4 to 6 cycles each program. | The translator drops a pass-through block when an earlier block already saturated `current`. | yes |
| S3 | All 127 NV2A vertex programs and 137 of the 268 fixed-function ones run in per-instance mode. | `psp2shaderperf` prints the mode. Guide 236-237: per-instance is "one data instance per thread; used for programs with dynamic flow control", parallel is "up to four data instances per thread; the more efficient mode". Two constructs cause it in the NV2A programs (the reciprocal's ternary and our own address clamp) and three more in the fixed-function ones. Written as locals and a select, all 395 compile to parallel mode, none dearer in the NV2A set. | Translator rules; the bank build fails when a vertex program reports per-instance. | yes |
| S4 | Every 2D texture read is a dependent read. | The generator multiplies each coordinate by `textureScale[n].xy` in the pixel program; `psp2shaderperf` prints "0 non-dependent" for every main title program. Guide 307: only a read straight from a TEXCOORD is issued by the PDS and prefetched. The scale is (1, 1) for every texture but a sampled target or a video. | A variant without the multiply, chosen when every sampled stage's scale is (1, 1) and its blur step 0. | x times 1 is exact; the read then comes from the iterator, so one frame compare decides |

| S5 | A vertex program writes four float4 texture coordinates, a fog coordinate and two colours for every vertex, whatever the pixel program it is drawn with reads. | Found 2026-12-23 with the census's program pairs. In the title's flyover one pair shades 72% of the vertices (254 draws, 122,480 vertices of a frame): its pixel program reads `t0.xy`, `t1.xy` and the colours. Guide 1063-1075: the outputs' semantics decide the parameter buffer's packing, "a primary optimization lever"; a TEXCOORD takes 2, 3 or 4 coefficients, "so unused coefficients waste PB space". Measured on the device with that one vertex program writing two float2 in place of four float4 and the fog (`gxm-m30d`, a bank with the one program replaced): vertex job 5.91 to 5.17 ms, fragment job 17.47 to 17.01 ms in the flyover; 35 to 26 cycles a vertex in `psp2shaderperf`. | Vertex programs compiled a second time for what a pixel program reads, and chosen by the pair at a draw (plan M29f). | yes: an output nobody reads, and the components of one nobody reads, cannot reach a pixel; the frame compare draws each shot frame with the whole programs as well |

S4's size is not known: the earlier renderer saw no gain from direct reads while it was bound by the CPU. It is
built last, behind the frame compare, and kept only if the scene line moves.

Together S1, S2 and S4 take the title's main pixel program from 41 to 21 cycles with the test, 19 to 12 without.

### Game thread (plan M29c)

| id | waste | proof | fix | exact |
|---|---|---|---|---|
| C1 | Three 256-entry gamma ramps are built every tick for a function that does nothing. | `J/Jet2Decomp/src/JSRF/Event/ActMan.cpp:935-938` (`CActMan::IdleSub`) calls `setGammaRampChannel` three times and `commitGammaRamp`; `J/host/device.cpp` `D3DDevice_SetGammaRamp` is empty; the ramp's only other readers (`allocateSomeMember`, `freeSomeMember`) have no caller. 0.41% of samples, about 0.12 ms a tick. | A game edit leaves the four lines out of the Vita build. | yes |
| C2 | `PlaceOf` copies all 192 vertex constants (3,072 bytes) to change two of them. | Patched `host/device.cpp`: `memcpy(c, s_constants, sizeof c)` then two 16-byte writes; `RunVertexProgram` takes the table as const. | Save the two rows, write them, run, restore. | yes |
| C3 | A title-screen draw of at most 24 vertices has its kept geometry built, checked every frame and then thrown away, and goes the long way. | Patched `host/device.cpp`: `PlaceQuick` answers unknown for such a draw, and `DrawKept` returns false on unknown after all its checks. CTitleScreen costs 33 us a draw against 19 on average. | In `DrawKept`, place such a draw from its first vertex with `PlaceOf`'s own early exit, and draw the kept geometry when it is on the picture. | yes |

C3's count is inferred (about 36 draws a title frame); its saving is 0.15 to 0.5 ms and only on the title.

## 3. Likely, each needs one measurement first

In order of what it could give.

1. **The texture on unit 1 keeps the alpha test on 200,000 of 262,000 indices.** A decoded Xbox texture with real
   alpha (8,256 of its 65,536 texels are 0), one level, clamped. The NV2A programs compute its coordinates from a
   light dot product and `c[98]`, so no coordinate box bounds it, with or without B3. A discard program defeats
   hidden-surface removal; the earlier renderer's ablation with every draw certified took the fragment jobs from 37.8
   to 16.2 ms. The measurement: which program pairs draw with it, their `c[98]` and `c[99]`, and which rows and
   columns of the texture hold an alpha of 0. Plan M29a ends with the census that prints this.
2. **Constant blocks cost 1.7 KB a draw into uncached slot memory**, about 3 ms a frame of the game thread at 605
   draws. Registers 0 to 57 and 60 to 95 are read only through a negative relative address. The measurement: split
   the bytes-to-slots counter by kind, and assert on the PC that the address register is never negative. Plan M29c
   ends with that counter.
3. Fixed-function vertex programs write seven float4 outputs whatever the pixel program reads (34 to 23 cycles when
   trimmed). Measure scene 0's vertex line with a trimmed bank.
4. `__aeabi_memset` is a plain C loop while `memset` goes to `sceClibMemset` (1.04% of samples).
5. The SDL audio thread is not pinned (it ran 49 of its 76 ms on the render thread's core).
6. Collision vertices are transformed again for every query; floats pass through core registers
   (`-fmax-type-align=1`).
7. Depth and stencil are stored for every scene and never loaded; every attribute is a float4; index order against
   the 12-entry vertex window; a timer wait on top of the vblank flip.
8. The per-draw header, the second copy of the constants and the region proof (the last is in B3's fix).

## 4. Checked and not waste

- The picture is 960x544 where the earlier renderer drew 640x480: a setting (`renderscale`), not a defect.
- No kernel call per draw on the game thread (51 ms of kernel calls in 8 s besides the vblank wait).
- The game's own tick and draw code: nothing certain. Doubles in the vector code are needed for exact results.
- Build flags (`-O2 -mcpu=cortex-a9 -mfpu=neon -mthumb`, ThinLTO), clocks, core layout, critical sections.
- Parameter buffer, display queue, render targets made once a size, culling passed through, textures compressed
  where the game's are, indices 16-bit.
- psp2cgc options: `-O4` equals `-O3`; `-fastmath` changes nothing worth a change of results.
- Scene 2's vertex job waited 39 ms in one slow window. It fits a resource freed when frame N-2's fragment job
  retires; it costs no frame time while the GPU is bound by fragments. Not proven further.
- Three frames are queued (200 ms from queued to shown at 14 fps): a latency choice, not lost throughput.

## 5. Plans

| plan | findings |
|---|---|
| `docs/superpowers/plans/2026-12-22-m29a-gpu-backend-waste.md` | B1 to B5, and the census of finding 3.1 |
| `docs/superpowers/plans/2026-12-22-m29b-shader-bank-rules.md` | S1 to S4, and the frame compare of two banks |
| `docs/superpowers/plans/2026-12-22-m29c-game-thread-waste.md` | C1 to C3, and the counter of finding 3.2 |
| `docs/superpowers/plans/2026-12-23-m29f-vertex-outputs.md` | S5 |

What these do not do: they remove certain waste, a few milliseconds of GPU time each. They do not by themselves
bring 45 ms of fragment work under 16. The two things that decide that are finding 3.1 (the alpha test on the
unit-1 texture) and the render resolution.
