# M24: the change-driven Direct3D front

**Status:** design, 2026-10-27. Follows spec M18-D4 (the recorder: the front decides, the back produces) and M23 (moving
the front's decisions behind the packet saved 0.5 ms; not merged). The user asked for it on 2026-10-27, after the
front's cost was set against the Xbox's.

## Why

On the title's heavy window the game thread is about 40 ms a frame serial, and the Direct3D front is 8.9 ms of it
(Razor, `m22.out/analysis/full-m22-alg-p62.md`, owner `game/front`). Under overlap (spec M19) the front runs on the draw
thread, the job that bounds the frame once the update runs beside it: about 27 ms a job on the title, so the front is a
third of the critical path.

The XDK's own Direct3D is change-driven. A setter writes a few words into the push buffer, and a draw writes the state
groups whose dirty bits are set plus the draw itself. Our front does the whole job at every draw, about 550 draws a
frame on the heavy window:

- **`begin_draw_snapshot`** compares all 1,096 guarded bytes (0x0019DEE0-0x0019E327) with the previous draw's copy
  (`draw_snapshot.cpp`, `FrontSnapshot::same_inputs`, 0.65 ms). When anything differs it copies all 1,096 bytes, starts a
  new generation and forgets the pipeline and the pixel key.
- **`plan_draw`** (`draw_plan.cpp`, 2.4 ms) re-runs `prepare`, the vertex-shader lookup, the primitive conversion, the
  pixel key lookup, `plan_binds` (a `TextureCache::bind` per stage the program reads, 0.45 ms) and the resident check. It
  then builds a full `DrawPacket`. That packet carries the generation's `rhi::PipelineState` and `rhi::ProgramKey`, which
  are identical for every draw of a generation (`xd3d8_back/packets.h`).
- **Every setter call is a packet** (`SetVertexShaderConstant` 0.35 ms, `set_transform` 0.23 ms, `SetTexture`,
  `SetStreamSource`, ...). The ring's per-packet work (`begin_raw`, `publish`, `commit`, the check point) costs about
  1 ms.

M23 showed that the decisions themselves are cheap (about 0.5 ms). The cost is doing them, and moving their inputs, at
every call. M24 makes the front's work proportional to what changed. It moves nothing to another thread and keeps every
output byte.

**Target:** the front from 8.9 ms to 3-4 ms on the title's heavy window, measured on the device. This is an estimate:
it assumes most draws within a pass change one state group or none, which D0 measures first.

## D0 Measure what changes (first, PC and device)

A counter build (`--d3d-change-census`, a diagnostic, off by default) logs per frame window:
- draws, generations, and draws whose generation equals the previous draw's;
- for each pair of consecutive draws, which of these groups differ:
  - the snapshot's 4 stage blocks;
  - its render-state ranges, by consumer: pipeline, pixel key, combiner uniforms, pixel uniforms, samplers, fixed
    function;
  - the vertex shader or FVF, the stream, the textures, the bound target;
- packets per frame by type, with their bytes;
- setter calls by entry.

It runs on the three identity routes (`fast_route213`, `garage_free_roam`, `dogenzaka_stage`). The table it produces
decides the order of D2-D4 and replaces this section's estimates.

## D1 Change detection without the 1,096-byte compare

The compare exists because no setter sees every change (`draw_snapshot.h`). An audit of the translation (2026-10-27,
every store into 0x0019DEE0-0x0019E327) finds 70 writing functions in four classes:

1. **XDK functions we replace** (0x0018xxxx). Our replacements write through `shadows()`, which can record the slot.
2. **Game code that calls `D3DDevice_SetRenderState_Simple`** (0x0018E930, fastcall, ECX = `0x40000 | method`,
   EDX = value; facts §11) and then writes `D3D_g_RenderState[state]` (0x0019E0E0 + 4·state) itself. The call names the
   method, and the setter table at 0x001C4248 maps state to method (facts §5). Inverted at boot, it tells the replacement
   which slot the game is about to write. A method the inversion does not map to exactly one slot marks every render
   state dirty.
3. **Game code that writes texture-stage slots inline and ORs the XDK's dirty word `D3D__DirtyFlags` (0x0019DED8)**.
   One example: 0x0014FEF0, `or edx, 0x800; mov [0x19ded8], edx` beside its `[eax + 0x19df10]` stores. Our
   replacements only OR that word (`shadows.h`, `or_dirty`) and never clear it, so its value cannot show a new write.
   D1 reads what the original draw path does with the word. Verify in Ghidra the XDK draw's state flush and whether it
   clears the bits it consumes. If it clears, our draw clears the same bits at the same point, which is more faithful
   than today, and a set bit then means a change since the last draw. This changes a hashed D3D global, so the hash
   baselines are re-taken on purpose and the commit says so.
4. **About ten small game functions that write a slot with neither a call nor a dirty bit** (from the audit's list:
   0x0014FC20, 0x001501F0, 0x00150830, 0x00150850, 0x00150870, 0x00150950, 0x00150970, 0x001510D0 and others). Each is
   read in Ghidra: a tail jump into class 2, an inline write paired with a class-2 or class-3 signal, or a true silent
   writer. A true silent writer keeps its slots under a per-draw compare of just those slots, a few words instead of
   1,096 bytes.

The groups of D0 replace the single generation. Each derived value is recomputed when a group it reads is dirty:
the pipeline, the pixel key, the combiner and pixel uniforms, the samplers. The back receives a delta packet (the
changed groups' bytes) instead of a 1,096-byte snapshot packet per generation.

**The check mode.** `--d3d-change-check` (a diagnostic) runs the old compare beside the dirty tracking at every draw
and stops the run, exit code 5, naming the slot and the last writer seen, when the compare finds a difference the
tracking missed. The identity routes must run to their ends with zero misses before D1 becomes the default. A miss is
fixed at its writer, never by widening the compare silently.

## D2 The repeat draw

A draw whose inputs match the previous draw's reuses the previous decisions. The inputs are: no dirty group, the same
vertex shader or FVF, the same textures (pointers, with no texture event since), the same stream buffer and stride,
the same bound target, and no resident or Lock event. Per draw it then computes only what is per call:
- the index scan;
- the range check against the buffer;
- the count;
- the resident check for this run;
- the views.

The packet splits:
- **`DrawStatePacket`**, sent when any of those inputs changed: the pipeline, the pixel key, the program, the FVF, the
  binds, the target, `pass_without_depth`.
- **`DrawCallPacket`**, sent per draw: the primitive, the conversion, the stride, the vertex range, the index view, the
  resident pointer, the counts.

The back keeps the latest state packet and applies it to each call packet. This is the same arrangement it already has
for snapshots, keyed by generation.

Skips stay where M18-D4.1 puts them. Everything `prepare` can skip on (Vsh, Fvf, Prim, State) is a function of the
reused inputs, so a repeat draw of a skipped draw is skipped by the same rule. A repeat draw counts and warns exactly
as the first did. `DrawStats` are compared in the identity runs.

## D3 Fewer, smaller packets

- **Runs of setter calls between two draws go into one packet** (constants, transforms, render-state records), with
  one ring reservation and one publish. A draw, a Present, a Lock that waits, or a full batch closes the run.
- **`SetVertexShaderConstant` keeps its copy.** The values must be taken at the call, and the Xbox copies them into the
  push buffer too. Consecutive register ranges are merged in the batch.
- **The check point and handshake run once per batch,** not per packet (`PacketRing`, M18-D4.6). The back's view is
  unchanged, because it runs the batch's records in order.

## D4 The texture bind and the stream

- **`TextureCache::bind`** keeps a per-stage memo: (texture pointer, the cache's texture event count) maps to the
  bound id and the target size. The memo resets on `SetTexture` for that stage, on a texture creation, release or
  Lock, and on a render-target change. A repeat bind then reads no header.
- **`stream_zero`'s answer** (base, stride, readable bytes, resident record) is kept until `SetStreamSource`, a buffer
  release or Lock, or an arena change moves it. The device already remembers allocation sizes
  (`device.h AllocationSizes`).

## D5 The front's hot state

The fields a draw reads are one cache-friendly block: the dirty groups, the memo of D2 and D4, the last state packet's
values. It is laid out so a repeat draw touches a few cache lines. Today a draw walks `Device`, `FrontSnapshot`, the
texture cache table, the resident records and the stream slot. On the Cortex-A9 (32 KB L1) much of the 8.9 ms is
assumed to be misses: D0's census and a Razor capture with the Vita's cache counters, if the profiler offers them on
this build, confirm or refute that.

## Exactness

Each of D1-D4 passes the gates of M18-D4 and M23-D3 before it becomes the default:
- `inline`, `deferred` and `thread` identity runs on the three routes to their ends, with CPU and GPU vertex
  recording: hash logs and `--frame-digest-log` equal to the previous step's;
- `DrawStats` and the skip reasons equal;
- the planted not-self-contained packet test still caught;
- `integration_render`'s golden hashes unchanged, except D1's deliberate re-baseline if the dirty word is cleared;
- `--d3d-change-check` with zero misses (D1);
- `integration_diff` and `integration_native`;
- `bash scripts/portable_check.sh`;
- both Windows presets, and the Vita and Linux builds warning-free.

## The device

The Razor thread table and owner `game/front`, the title's heavy window by ticks (t1350-1620 at `--catch-up 3`, where
frames 1171-1441 fall at catch-up 1) and the Dogenzaka hub route (t6600-7600), ABA within one session. Each step is
measured on its own: serial for the game thread, and overlap for the draw thread's job.

**Pass rule:** the front at least 1 ms lighter per step, and at least 4 ms lighter for D1-D4 together, with fps not
lower.

## Order

1. D0, the census.
2. D1's Ghidra reads: the dirty word's consumer, and the class-4 writers.
3. D2, the repeat draw. It is likely the largest saving, and it needs D1's groups only for the "no dirty group" test,
   for which today's compare is a correct stand-in until D1 lands.
4. D1.
5. D3.
6. D4.
7. D5, if D0 and the cache counters point at misses.

## Not in M24

- The recorder emitting GXM command lists through deferred contexts (`sceGxmCreateDeferredContext`,
  `sceGxmExecuteCommandList`), replacing the `rhi::FrameList` round trip on the Vita. It is a candidate for a later
  milestone once the render thread is shown to bound the frame.
- Vertex buffers in an uncached guest region reached through the 32-bit wrap of `base + guest address`, which would
  remove the resident mirror's copy. It is a separate memory spec.
- Any change to the back's or the renderer's output.
