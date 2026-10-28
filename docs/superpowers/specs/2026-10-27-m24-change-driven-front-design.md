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

### D0 result (2026-10-27, `jsrf.exe` x86 debug, normal mode, catch-up 1, the build of this step)

The routes are the title (`fast_route213`, frames 1171-1441) and the Dogenzaka hub route (`dogenzaka_from_hub`, frames
6600-7600). Per frame:

| | title | hub |
|---|---:|---:|
| draws | 576.7 | 206.4 |
| repeat draws (no group changed) | 5.4% | 6.1% |
| one group changed / two / three or more | 56.2% / 15.2% / 23.1% | 48.5% / 15.5% / 29.9% |
| draws that change texture 0 / texture 1 | 65.4% / 21.7% | 75.0% / 25.8% |
| draws that change the stream / the vertex shader | 35.1% / 29.1% | 30.2% / 35.6% |
| draws that change stage 1's block / stage 0's | 15.4% / 3.8% | 20.7% / 3.4% |
| draws that change render states 57-145 / 0-56 (combiners) / the pixel shader | 6.0% / 2.1% / 4.7% | 14.6% / 1.9% / 6.8% |
| snapshot packets (new generations), 1,096 bytes each | 179.8 (202 KiB) | 77.9 (88 KiB) |
| vertex-constant packets | 1,513.5 (114 KiB) | 758.0 (59 KiB) |
| transform packets | 641.0 (60 KiB) | 234.0 (22 KiB) |
| draw packets (with their staged vertex and index bytes) | 574.7 | 204.4 |
| packets of every type | about 2,940 | about 1,310 |

What it changes in the plan:
- **D2 as written, the whole repeat draw, buys about 5% of draws.** Most draws are a different object: a new texture
  in two of three draws, a new mesh in a third. D2 becomes per-group reuse. The vertex-shader decision is reused
  while the shader is unchanged (71% of draws on the title). The stream's answer is reused while the stream is
  unchanged (65%). The generation's pipeline and pixel key are already reused (D1 makes that cheaper). The state and
  call packet split stays, because the pipeline and the pixel key change in about 31% of draws (179.8 of 576.7).
- **D3 is the largest packet saving.** Setter packets outnumber draws about four to one: 2,155 vertex-constant and
  transform packets a frame against 577 draws. Batching the setter calls between two draws cuts the title's packets
  from about 2,940 to about 1,150.
- **D4 keys its bind memo by texture, not by stage.** Texture 0 changes in 65-75% of draws, but the same textures
  recur within a frame. So the memo is a small table keyed by the texture header's address and the cache's texture
  event count, not one entry per stage.
- **D1's delta packet** replaces 202 KiB a frame of snapshot copies with the changed groups' bytes. Stage 1's block and
  the render states 57-145 are most of the changes.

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

**Ghidra reads, 2026-10-28.**
- The XDK's state flush is 0x001964A0, called from `CDevice_SetStateVB` (0x00196510) and `CDevice_SetStateUP`. It loads
  `D3D__DirtyFlags`, runs one lazy setter per set bit:
  - 0x100 → 0x00195140;
  - 0x4000 → 0x001952B0;
  - 0x800 → 0x00197F90, the texture-stage states;
  - 0x00F → 0x00195420, the four stages' textures;
  - 0x2000 → 0x00195610;
  - 0x400 → 0x001957F0;
  - 0x1000 → 0x00195F80;
  - 0x200 → 0x001962B0.

  It then stores `flags & 0xC0000070`, so every bit it consumed is cleared at each draw. Class 3 therefore holds, as
  the "if it clears" branch above: our draw clears the same bits at the same point, the hashed word now differs from
  today's on purpose, and the baselines are re-taken.
- 0x00150830, 0x00150850 and 0x00150870 are class 3, not class 4. Each ORs the word (0x3000, 0x1200, 0x1000) and
  stores one render state (0x0019E254, 0x0019E250, 0x0019E25C). Their neighbours from 0x00150890 on are class 2: they
  call `SetRenderState_Simple` with ECX = 0x40304, 0x40344/0x40348, 0x40300, 0x4035C or 0x40354, then store the slot.
- The rest of the named class-4 list also sets a bit beside its stores:
  - 0x001501F0 stores a stage block's +0x0C and +0x10 and ORs `1 << stage`;
  - 0x00150950 and both paths of 0x00150970 OR 0x2000 (render states 0x0019E228-0x0019E238);
  - 0x001510D0 ORs 0x900 beside its stage-3 and render-state stores;
  - 0x0014FC20 ORs 0x1000.

  No true silent writer was found among them. The audit's "and others" are left to the check mode, which names any
  writer that slips through.
- The bits cover only the XDK's lazy state. Simple render states (class 2) set no bit, so D1 needs both signals: the
  Simple call's method and the dirty word.

The groups of D0 replace the single generation. Each derived value is recomputed when a group it reads is dirty:
the pipeline, the pixel key, the combiner and pixel uniforms, the samplers. The back receives a delta packet (the
changed groups' bytes) instead of a 1,096-byte snapshot packet per generation.

**The delta snapshot, as built (2026-10-28, ff882ac8).**
- The front keeps the bytes the back holds. A snapshot packet carries a mask of the 18 blocks (seventeen 64-byte blocks
  and the 8-byte tail) that differ from them, and those blocks packed (`xd3d8_back/snapshot_delta.h`). The back patches
  its copy.
- It needs none of the change signals.
- Identity: on `fast_route213`, deterministic, 60 s, the parent build (inline) against the delta build (inline, thread,
  deferred):
  - frame digests are equal over 3,597 frames, and over deferred's 3,596;
  - every frame's hash is equal (the header's `host-sha1` aside).
- The planted test changes one block twice, so the second packet overwrites what the first pointed at, and it is
  still caught.
- Saving: 4,483.5 MiB of packets became 4,354.4 MiB over the route, about 37 KiB a frame out of about 1.2 MiB. Most of
  the ring's bytes are vertex data, so the device saving is small. Not measured on the device.
- The compare-skip half (the three signals) can save at most about 0.45 ms, by D0: 69% of draws keep the snapshot, at
  2.2 µs a compare.

**The compare skip is not built (2026-10-28).**
- Our `SetTexture` and `SetVertexShader` OR consumed dirty bits at every call, as the XDK's do (`state.cpp`,
  `shaders.cpp`: 0x400 | 0x1200, the stage bits). Textures change at 65% of draws and vertex shaders at 29% (D0).
- So most draws carry a signal and compare anyway: the skip would save about 0.2 ms.
- Its costs:
  - clearing the dirty word changes a hashed guest global (a deliberate re-baseline);
  - under `--draw-thread overlap` the update thread's read-OR-write of the word races the draw's clear, so the skip
    would be off there;
  - a missed writer draws with stale state, which only the check mode catches.
- Telling our own ORs from the game's would need per-bit ownership that a game OR of the same bit defeats.
- The compare stays (NEON, 2.2 µs a draw). D1 is the delta snapshot alone.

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

### D3 as built (2026-10-28)

- `Recorder::send_transform` and `send_vertex_constants` (`libs/xd3d8/src/recorder.{h,cpp}`) append a record to the
  front's pending batch in `deferred` and `thread` mode. `inline` mode, the reference, sends each call as its own
  packet as before.
- `Recorder::send` sends the batch first, as one `StateBatchPacket` (`xd3d8_back/packets.h`, records read with
  memcpy), before any other packet. So does `drain()`, and so does a batch that reaches 8 KiB. The back's
  `run(StateBatchPacket&)` applies each record exactly as `run(TransformPacket&)` and `run(VertexConstantsPacket&)`
  did. Check points are unchanged: they already came once a draw or every 32 packets (M18-D4.6). What the batch saves
  is the per-packet staging (`begin_raw`, the header, `commit`).
- Tests:
  - `tests/xd3d8/test_recorder_modes.cpp`, "M24-D3": a run of setter calls whose source bytes change after each call
    gives inline mode's frame lists in deferred and thread mode with at least 36 fewer packets. The existing
    every-packet-type identity tests still pass.
  - The deterministic title route (`jsrf.exe`, 60 virtual seconds, `--d3d-recorder` inline, thread and deferred): the
    hash logs are equal, and the frame digests of thread and deferred equal inline's over their 3,596 frames.
    `inline` records one more frame by the run's end, as the frame lag puts the last Present's frame after it.
- Device: not yet measured (the user paused device runs, 2026-10-28).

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

## Order (revised by D0's result)

1. D0, the census (done).
2. D3, the setter batches: 2,155 packets a frame folded into about 577 batches.
3. D4, the bind memo keyed by texture, and the stream memo.
4. D2 as per-group reuse (the vertex-shader decision, the state and call packet split).
5. D1's Ghidra reads (the dirty word's consumer, the class-4 writers), then D1 with its check mode and the delta
   snapshot packet.
6. D5, if the cache counters point at misses.

## Not in M24

- The recorder emitting GXM command lists through deferred contexts (`sceGxmCreateDeferredContext`,
  `sceGxmExecuteCommandList`), replacing the `rhi::FrameList` round trip on the Vita. It is a candidate for a later
  milestone once the render thread is shown to bound the frame.
- Vertex buffers in an uncached guest region reached through the 32-bit wrap of `base + guest address`, which would
  remove the resident mirror's copy. It is a separate memory spec.
- Any change to the back's or the renderer's output.

## Status, 2026-10-28

Built and pushed, each exact: equal frame digests and hashes against its parent build, on `fast_route213` in inline,
thread and deferred mode.

| Step | Commit | What it does | Expected saving |
|---|---|---|---|
| D0 | 50cc126f | the census | none (a diagnostic) |
| D3 | 2cb26b0c | setter runs travel as one `StateBatchPacket` | about 0.5 ms |
| D1 (delta) | ff882ac8 | snapshot packets carry only the changed blocks | about 37 KiB a frame of copying |
| D4 | 222760b5 | a clean swizzled texture binds its entry at once; the setters keep no unread host maps | about 0.1-0.2 ms |

Not built:
- **D1's compare skip.** About 0.2 ms; see "The compare skip is not built".
- **D2's packet split.** `DrawPacket` is about 200 bytes. The state half (`PipelineState`, about 20 bytes;
  `ProgramKey`, about 30; the binds, the FVF, the target) would save about 100 bytes a draw, about 57 KiB a frame:
  0.05-0.1 ms.
- **D4's stream memo.** `stream_zero` was not in the profile's top rows.
- **D5.**

M24 does not reach its 4 ms pass rule; the expected total is about 1 ms. What is left of the front's 8.9 ms is per-draw
work for draws that really differ (D0: textures change at 65% of draws). `plan_draw`'s 2.4 ms cannot be split further
without a device profile. The next device session should measure D3 + D1 + D4 together against 50cc126f, in one ABA.

**Device result and the D1 revert (2026-10-28, session s65).** The first device ABA with Razor CPU captures (the earlier sessions' captures had failed: the devkit's file-serving root had moved to another project's folder, whose `hud_settings.ini` turned on the CPU and GPU HUD, which holds PerfMon and also cost the game about 13 ms a frame): the title's heavy window t1413-1683, serial, `--catch-up 1`, the build before M24 (50cc126f), M24 (cfca4392), the build before again. Razor's frame mean was 40.62, 42.12 and 40.58 ms (24.84, 23.99, 24.90 fps): M24 cost about 1.5 ms a frame. Per frame, memcmp went from 331 to 803 samples, and the block delta's packing and applying and the byte-vector inserts added about 330 more; the recorder's execute, SetVertexShaderConstant, set_transform and plan_draw saved about 0.8 ms. D1, the snapshot block delta (ff882ac8), is reverted (main cd647e23). D3 and D4 stay; their share of the cost was not measured apart.
