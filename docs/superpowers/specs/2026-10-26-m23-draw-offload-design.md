# M23: the draw's decisions move behind the packet (draw offload)

**Status:** design, 2026-10-26. Follows spec M18-D4 (the Direct3D recorder: the front decides, the back produces) and
spec M19-D8's device results. The user chose this over more per-class copies for the overlap (2026-10-26).

## Why

The game thread is the frame on the Vita. On the title flyover it is 40.0 ms serial (24.4 fps); of that, the Direct3D
front costs 9.0 ms (M22's census at HEAD, `m22.out/analysis/full-m22-f-p46cpu-head1.md`, owner `game/front`), and the
rows say what the 9 ms is:

| Row (title heavy window, ms a frame) | ms | What it reads |
|---|---:|---|
| `plan_draw` | 2.39 | the device's bound state, the state snapshot, the indices (the range), the texture cache |
| `snapshot_blocks_equal` | 0.65 | the state blocks the front copies for the compare |
| `TextureCache::bind` | 0.47 | the container's header fields and the cache's table |
| `index_range_blocks` | 0.35 | the index bytes |
| `refusal_for`, `plan_binds`, `prepare`, `vertex_shader`, `color_for`, `fvf_vertex_layout` | 0.60 | the bound state and the keys |
| the ring (`begin_raw`, `publish`, `commit`, `stage_packet`) and the handshake | 0.96 | the packet machinery (stays) |
| the entries (`SetVertexShaderConstant` 0.37, `set_transform` 0.22, `SetTexture`, `SetStreamSource`, `SetIndices`, ...) | 1.2 | the call's arguments (the copies stay) |
| the rest | 2.4 | small rows |

About 4.5 ms of the 9 are **decisions** that read nothing but state the call can hand over. M19-D8 showed where
overlap's cost lives: every scene shares different game objects with the draw thread (the title 24 words, Dogenzaka
282), and a copy per class crashes on teardown. Moving the front's decisions behind the packet shares no game state by
construction: the back reads packets only (M18-D4.1), on the recorder's thread, on another core. It is exact on every
scene or it fails the identity run.

## D1 The deciding back

A draw call's front part shrinks to what must be captured at call time: the call's arguments, the device's bound state
(streams, indices, the vertex shader handle, the FVF, the textures' guest addresses with their header fields, the
render targets), and the state snapshot blocks the compare reads (the front copies them already). The back runs what
the front ran: the skips and their `DrawStats`, the draw's vertex range from the staged indices, the snapshot compare,
the pipeline and its unmapped flag, the pixel key, the texture binds against a cache table that moves to the back
(texture creation and level uploads already arrive as packets, M18-D4.4), and the frame's target bookkeeping that
depends on those. M18-D4.1's owner table is rewritten by this spec: each decision names its new owner and the packet
field it reads. A skip's `warn_once` goes through `BackLog` as the back's messages do now; the `DrawStats` the front
publishes are the back's counts, read back through `BackMessages` at the frame's end.

### D1.1 The owner table (replaces M18-D4.1's rows for a draw)

Step 1 (D2 above) left the index scan and the vertex copy on the front, so the table below is what D1 moves. A draw's
packet (`DrawPacket`, `ImmediatePacket`) now holds the call's arguments and the values the front must read from state it
owns; the snapshot packet holds the per-generation decisions. "Reads" is the packet field the back's decision reads.

| Decision (today in) | Owner | Reads / why it stays |
|---|---|---|
| `valid_primitive`, `count` (`DrawCounters`, the `d3d: first ...` lines), `discard_recording`, the null-index warning (`draws.cpp`) | front | Arguments of the entry; `DrawCounters` is the scene signature's draw count. |
| `stream_zero`: the stream's base, stride, `readable`, the buffer's address (`draws.cpp`) | front | Reads `StreamSlot`, the arena (`MmQueryAllocationSize`) and `ResidentBuffers`: guest memory and the front's records. The packet carries `stride`, `readable` and the run's bytes. |
| `vertex_shader(handle)` and the Vsh skip (`prepare`) | back | `vertex_shader` (the dword) against the back's table of `VertexShaderBindPacket`s (CreateVertexShader sends one; the retire removes it). Immutable states, as M18-D4.4. |
| `fvf_info` and the Fvf skip (`prepare`) | back | `vertex_shader` (an FVF code). |
| `convert_primitive` and the Prim skip; the loop/strip/fan raster-state refusal (`prepare`) | back | `primitive`; the snapshot's bytes (render states 66, 120, 121). |
| `begin_draw_snapshot` (the 1,096-byte compare, the generation) | front | The shadows are guest-visible and the game writes them; the compare is the only change detector. A changed generation sends a `SnapshotPacket`. |
| `cached_pipeline_state`, its unmapped flag, and the State skip | front computes once per generation, back skips | `SnapshotPacket::pipeline`, `pipeline_unmapped`. No longer in every draw packet; the back counts the skip. |
| `cached_pixel_key` | front computes once per generation | The front's binds need to know which stages read a texture (`program_reads_texture`); `SnapshotPacket::pixel_key` gives the back the same key. |
| the index scan (`index_range`) | front | The call-time scan D2 kept: the vertex copy needs `lo` and `hi`. Packet: `smallest`, `largest`, `first_vertex`. |
| the range check, `run_bytes`, the empty draw (`n == 0`, `count == 0`) | back | `stride`, `readable`, `first_vertex`, `input_count`, `smallest`, `largest`, `primitive`. The front tests the same inequality, and the same `drawable_count` of the same conversion, only to decide whether to copy the run and to take its side effects (below). |
| the vertex program's refusals around the viewport registers, and the `ViewportConstants` they force | back | `target` (`ClipTarget`), `stride`, `gpu`, the program found by handle. `VertexShaderState` carries the lowerer's reason (`gpu_failure`), as the front's map held it. |
| `clip_target`, `pass_without_depth` | front | Read the bound surfaces and `pass_target`: front state. They ride in the packet. |
| `ensure_frame` | front | The frame's shape is the front's (M18-D4.1). Opened for a draw that passed the range check and draws something. |
| resident naming (`may_name`, `note_named`) | front | `Lock` tracking and the guest block. The front decides it from `vertex_shader` (a program, or an FVF not XYZRHW) and `gpu`; the back reads `resident_vertices`. |
| `plan_binds`, `TextureCache::bind`, `refusal_for`, `RenderTargets::color_for`, the feedback test | front | Read the texture headers and levels in guest memory and make the upload packets (M18-D4.4). The feedback skip's **count** is the back's: `DrawBinds::feedback_stage` tells it. |
| `DrawStats` (executed, skipped by reason), the `d3d: draws` line | back | The back decides every skip now, so it counts them; at the Present of every 600th frame it logs the line and restarts the counts. `Device::stats` refers to the back's. `run_bytes` is the back's atomic, which Swap publishes. |
| Begin/End: `valid_primitive`, the vertex collection | front | Arguments and `ImmediateDraw`. Everything `prepare` and `plan_immediate` decided (Vsh, Fvf, Prim, State, range, empty) is the back's, from `primitive` and `vertex_shader` in the `ImmediatePacket`. |

**One consequence, accepted.** The front can no longer know, when it takes a draw's side effects, that the back will
skip the draw for the Vsh, Fvf, Prim, State or refusal reasons. For such a draw the front has already opened the frame,
bound its textures (a texture upload packet, which today waits for the first draw that is not skipped) and, for a
resident run, noted the buffer as named. Nothing a skipped draw leaves changes what a later executed draw draws; the
uploads come earlier. The three routes, with and without GPU vertex recording, skip no draw (the baseline logs'
`d3d: draws` lines: 0 skipped), so the identity gate below cannot see the difference; the tests that drive skips check
the counts and the warnings, not the packets that precede them. Range skips and empty draws are decided by the front's
copy of the same inequality, so they keep today's side effects exactly.

## D2 The vertex bytes: staged at the call (the premise failed, measured 2026-10-26)

The first design staged the vertex bytes once per frame at Present, after the back had posted every draw's range. That is
exact only if a vertex buffer is unchanged between the call and Present, so a check mode (`--d3d-vertex-check`,
`libs/xd3d8/src/vertex_stability_check.h`) copied each recorded draw's vertex run at the call and compared it with the
guest bytes at Swap. The deterministic runs to their ends, null renderer, CPU vertex programs:

| Route | Frames | Draws | Draws that differ at Present | Of them indexed | Frames with a difference | Bytes that differ | Worst frame |
|---|---:|---:|---:|---:|---:|---:|---:|
| `fast_route213` | 10,790 | 880,592 | 9,381 | 8,974 | 9,270 | 931,157 | 3 draws |
| `garage_free_roam` | 9,591 | 1,587,600 | 2,076 | 1,397 | 1,512 | 159,801 | 7 draws |
| `dogenzaka_stage` | 25,475 | 3,993,140 | 23,226 | 18,263 | 17,091 | 2,256,184 | 11 draws |

The game does rewrite vertex memory between a draw and the frame's end (about 1% of draws on the title route, 0.6% on the
stage), so **D2 is replaced by the call-time scan** (the rule this section set): the front scans the indices and copies the
vertex run at the call, as it does today, and only D1 is built. The scan stays on the front (0.35 ms a frame); the front
passes the range the scan found, and the bytes of a run the buffer's size covers, in the draw's packet.

## D3 Exactness

The recorder's identity runs are the gate, as M18-D4 made them: `inline`, `deferred` and `thread` with the offload on
must give the same hash log and `--frame-digest-log` as HEAD's, on all three routes to their ends; `DrawStats` and the
skip reasons equal; the planted test still catches a packet that is not self-contained; `integration_render`'s golden
hashes unchanged. No new skip reason at the title.

### D3 result (2026-10-26, branch `claude/m23-offload`, commit 4a196f8d)

HEAD's baseline (origin/main 10a4c75f, `inline`) against the branch, on `fast_route213`, `garage_free_roam` and
`dogenzaka_stage` to their ends, each with CPU and with GPU vertex recording (`--gxm-identities`), `jsrf-native` and
`jsrf.exe --skip-draw-every 2`: 12 runs a mode, `--hash-log` and `--frame-digest-log` equal frame for frame in `inline`,
`thread` and `deferred` (36 of 36; the D1 build without the clean-bind lookup also 36 of 36). The `d3d: draws` and
`d3d: first` lines are equal and no run skips a draw. `integration_render` (golden hashes), `integration_diff` and
`integration_native` pass; `bash scripts/portable_check.sh` passes; both Windows presets and the Vita and Linux GCC
builds are warning-free; the xd3d8 doctests pass (324 cases, including `test_draw_decisions.cpp` and the recorder-modes
planted test).

## D4 The device

Serial, no overlap: p46cpu against the offload arm, ABAB in one session, the title heavy window and the Dogenzaka short
route (M19-D8's). Pass: the game thread down by at least 3 ms on the title with fps not lower; the recorder thread's ms
reported (it takes the decisions: about 10 ms today, and the third core also carries the render thread's 15). A second
leg with `--draw-thread overlap --overlap-copies on` shows what the draw thread gains, since the same ms leave it.

## Not in M23

Overlap's shared words (M19-D8 stands as measured; its crash is chased separately); the GXM renderer; the entries'
own copies (`SetVertexShaderConstant`, `set_transform`), which must capture at the call.

### D4 result (devkit session 2026-10-26, Razor thread table, serial, `fast_route213` frames 1171-1441, catch-up 1)

Arms: `m23basecpu` = origin/main 10a4c75f (the control), `m23cpu` = the branch, `p46cpu` = the arm the brief named.

| Leg | Game thread ms | fps | `d3d recorder` thread ms | render ms | owner `game/front` ms |
|---|---:|---:|---:|---:|---:|
| base a | 39.82 | 24.95 | 15.36 | 27.23 | 9.00 |
| offload a | 39.31 | 25.30 | 15.32 | 26.69 | 8.75 |
| base b | 39.89 | 24.98 | 15.31 | 26.96 | 9.05 |
| offload b | 39.38 | 25.22 | 15.45 | 26.68 | 8.75 |
| p46cpu | 40.70 | 24.50 | 17.31 | 27.50 | 8.86 |

The offload is 0.5 ms lighter on the game thread than the control (1.3 ms against p46cpu) with fps up 0.3 and the
recorder thread unchanged. **It fails D4's pass rule (3 ms).** The Dogenzaka short route (`dogenzaka_from_hub`, ticks
6600-7600), p46cpu against the offload: 26.69 against 26.91 ms, fps 33.9 against 34.4 (one leg each; the second pair
and the probe leg were lost when the devkit lost its game data and power). A PC run in `thread` mode (Linux GCC, 35
virtual seconds, three pairs) shows no wall-time difference beyond its noise.

Why so little: the decisions the owner table moved are cheap. `plan_draw` itself went from 2.35 to 2.14 ms and
`TextureCache::bind` from 0.42 to 0.40 ms (the clean-bind lookup removed `refusal_for`'s 0.14 ms but the rest of the bind is
the loads of the header and the entry). What remains on the front is the snapshot compare (0.7), the ring's per-packet
work (`begin_raw`, `publish`, `commit`, the check point: about 1 ms), the index scan (0.33), `stream_zero` (0.32) and the
loads of guest and device state those functions touch first. M23's 4.5 ms of "decisions" was an overestimate; the
removable part was about 0.5 ms. **Ruling: the branch is not merged**; the code stays on `claude/m23-offload` (exact on
all 36 identity runs) if a later change makes the rest of the front's cost movable.
