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

## D2 The vertex bytes: staged at Present, not at the call

The back cannot read guest memory (M18-D4.3; `include_fence.cpp`), and the vertex range is not known until the back has
scanned the indices. So the front stages at the call only the index bytes (`count * 2`, one memcpy, no scan), and the
vertex bytes once per frame at Present: by then the back has posted every draw's range for the frame, and the front
copies those ranges in one pass before the frame is released (the same bytes `thread` mode copies today, later and in
one place). If the back is behind at Present, the front waits for it, bounded, and counts the waits; a wait over the
bound falls back to the call-time scan for the rest of the frame (counted, so the device shows it).

This is exact only if a vertex buffer is unchanged between the call and Present. The Xbox contract says so (the GPU
reads it later), but the proof is measured, not assumed: **a check mode stages the bytes at both times and compares
them**, counting mismatches per frame on `fast_route213`, `garage_free_roam` and `dogenzaka_stage` to their ends on
the PC. One mismatch anywhere and D2 is replaced by the call-time scan with the rest of D1 kept (the scan is 0.35 ms;
the decisions are the 4 ms).

## D3 Exactness

The recorder's identity runs are the gate, as M18-D4 made them: `inline`, `deferred` and `thread` with the offload on
must give the same hash log and `--frame-digest-log` as HEAD's, on all three routes to their ends; `DrawStats` and the
skip reasons equal; the planted test still catches a packet that is not self-contained; `integration_render`'s golden
hashes unchanged. No new skip reason at the title.

## D4 The device

Serial, no overlap: p46cpu against the offload arm, ABAB in one session, the title heavy window and the Dogenzaka short
route (M19-D8's). Pass: the game thread down by at least 3 ms on the title with fps not lower; the recorder thread's ms
reported (it takes the decisions: about 10 ms today, and the third core also carries the render thread's 15). A second
leg with `--draw-thread overlap --overlap-copies on` shows what the draw thread gains, since the same ms leave it.

## Not in M23

Overlap's shared words (M19-D8 stands as measured; its crash is chased separately); the GXM renderer; the entries'
own copies (`SetVertexShaderConstant`, `set_transform`), which must capture at the call.
