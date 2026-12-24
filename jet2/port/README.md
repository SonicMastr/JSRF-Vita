# The Jet2-based PS Vita port

How the port is built, tested and run is in `AGENTS.md` ("The Jet2-based PS Vita port"). This file holds what an option
or a log line of a run means.

## A draw is prepared by parts (`--prepare`, `JET2_PREPARE`)

For every draw the device thread's `Prepare` makes what the renderer gets: viewport, scissor, the vertex program's
header, the pixel key and its shader, the pixel constants, the samplers and the fixed state. It keeps from the draw
before every part whose inputs did not change (`device/prepare_parts.h` has the parts, the state words each reads and
the rule). Set it with `--prepare` in `jet2.cfg` (one `--name value` a line; `platform_main.cpp` also prints that the
option is not one of its own, as for every device option) or with `--env JET2_PREPARE=<value>`, which stands before the
file's line; the device options are not read from the command line. It is read at the first frame's end, so the first
frame is prepared by parts whatever it says.

| Value | What happens |
|---|---|
| `parts` (default) | only the parts marked, or whose other inputs differ, are made again |
| `full` | every part is made for every draw: the reference |
| `check` | every draw is made by parts and then in full, the two compared field by field and constant byte by byte, and the full one drawn. Slower than `full` |

The log says the mode once (`device: prepare parts`). In `check` it then says, once a second:

```
device: prepare check since the start: 36250 compared, 0 differing
```

and, for the first 8 draws that differ, `device: prepare check differs, frame 812 draw 41: samplers -1` (the field of
the draw record, or `vertex constants byte` / `pixel constants byte` and the first byte that differs; `failed by parts`
where the parts gave no draw and the full path did). The frame counts from the start, the draw from the frame's first.

With `--device-timing 1` the device line ends with the draws prepared and how often each part was made again, per frame:

```
...; prepared 630, made again: pixel key 41, pixel constants 38, samplers 260, fixed state 55, geometry 12, vertex data 3
```

(The numbers are made up to show the fields. `samplers` counts stages, so it can exceed the draws.) A part is made
again for a changed input, never less often than the input changed; `vertex data` counts the copies of the constant
attributes into the vertex header's buffer.

## The encode thread (`JET2_GXM_ENCODE`)

The renderer turns each draw into a record for the render thread: the textures it samples, whether it can do without its
alpha test or blending or draws nothing at all (`gxm/alpha.h`, `region.h`, `decider.h`), a place in the frame's memory
for its vertices and constants, and the record itself (`gxm/backend.h`). By default a thread of its own does that, on
whichever core has time: mostly the fourth, or the second and third while the system uses that one (every core but the
game's). The device thread hands it a small packet a draw with only what changed since the draw
before, the vertex constants as the rows written (`gxm/packets.h`). Without that core (no CapUnlocker) the device thread
records the draws itself. Every value gives the same picture. Set it with `--env JET2_GXM_ENCODE=<value>`, read once at
start; the boot log says which is in effect.

| Value | What happens |
|---|---|
| `thread` (default) | the encode thread records the draws; inline when it cannot start |
| `inline` | the device thread records each draw as it comes |
| `check` | as `thread`, with every draw also sent whole and compared with what the changes made; a difference is logged |

With the encode thread, the log's counters are preceded by `gxm: encode packets: N bytes a draw` (and in `check`, how
many draws differed).

The record path's speed switches are with the others of M33, further down.

## Who has each core (`JET2_CORE_LOAD`)

`--env JET2_CORE_LOAD=1` logs a line for each core once a second: its idle time, each of the port's threads that ran on
it, and `other`, which is the system's threads and those the port does not name; `most` is the worst tenth of the second.

    core 3: 1011 ms: idle 104, other 252 (most 29 of 100), encode 508, vblank 3, sound mixer 116

The fourth core is the system's own and only lent (CapUnlocker). Every thread of the port that may run there has a name in
the report, so its `other` is not the port's. In two runs of 100 s that was 230 to 340 ms of a normal second, 270 to 590 in
six slow ones, and 825 to 890 for 35 s on end, with one to six frames a second while the encode thread was pinned there.
What the system did in that time is not known. So nothing a frame waits for may be pinned there: with the encode thread
free to move, 99th Street runs at 51 frames a second, and at 46 to 49 with 88 % of the core taken by `JET2_CORE_HOG`.
`--env JET2_CORE_HOG=<percent>@<second>` takes that much of the core from that second of the run on, to see what the game
does then.

## The scans of new textures and meshes (`JET2_GXM_SCANS`)

A new texture's texels and a new mesh's vertices are scanned for facts that only make their draws cheaper: draws
without the alpha test or without blending, fewer constant rows, shadow volumes left out (`gxm/scans.h`). By default a
thread of low priority does the scans after the creation, on the cores that are idle when a scene is cut to, so the cut
does not wait for them. A draw made before its object's results have arrived (a frame or more later) is drawn with the
same picture, only without the saving. Set it with `--env JET2_GXM_SCANS=<value>`.

| Value | What happens |
|---|---|
| `worker` (default) | the scan thread scans; a creation past 8 MB of data waiting to be scanned is scanned at once |
| `inline` | every creation is scanned at once, on the thread that creates: the reference |

Any other value means `worker`. The boot log says which is in effect. Each second with creations the log has, as they
apply:

```
gxm: textures created 52 in 25.0 ms: unswizzle and convert 9.0, alpha scan and grid 0.0, staging copy 12.0, rest 4.0
gxm: geometry created 210 in 8.0 ms: scans 0.0, staging copy 5.0, rest 3.0
gxm: scans on the worker: 262 jobs, 5600000 bytes, 130.0 ms, at most 9 frames to publication, 0 scanned at once
```

(The numbers are made up to show the fields.) The times of the first two lines are the creating thread's. The third is
the scan thread's work whose results arrived in that second: `frames to publication` is the longest wait from a
creation to its results reaching the object, and `scanned at once` counts creations the creating thread had to scan
itself because 8 MB were already waiting; if it is often not 0, the limit is too small for the scene.

## The vertices of kept meshes (`JET2_GXM_PACK`)

Jet2 hands the renderer every vertex attribute as a float4. A mesh kept on the GPU is stored compactly instead, in
formats close to the game's own (`gxm/vertex_layout.h`): float1 to float4 attributes as that many floats, a colour or
four bytes as four normalised bytes, the packed normal and short types as three floats. The vertex program is patched
for that layout, so the shaders still read float4s. Draws whose vertices are sent with the draw keep float4s. Set it with
`--env JET2_GXM_PACK=<value>`.

| Value | What happens |
|---|---|
| unset (default) | kept meshes are stored in the game's formats |
| `0` | kept meshes are stored as float4s, as before: the reference for a comparison |

The packed forms rest on the components a format leaves out reading as 0, 0, 0, 1, which the SDK's guide does not state.
On the Vita the picture is that of `0` (2026-12-24, Skyscraper district).

The boot log says which is in effect. Each second in which meshes are kept, the log has

```
gxm: kept meshes 812, 6200000 bytes (15000000 as float4s), 6200000 in CDRAM, 0 in main memory
```

(The numbers are made up to show the fields.) `bytes` is what the meshes take of the geometry memory (CDRAM first, then
main memory), and the number in brackets what they would take as float4s.

## The speed switches of M33 (`JET2_M33_*`)

Each is on by default and does the same work another way; `--env <NAME>=0` turns it off for a run, and `JET2_AB=<name>`
turns it on and off in one run (`profile/ab_switch.h`).

| Switch | Thread | What it changes |
|---|---|---|
| `JET2_M33_SAMPLE` | device | a kept draw's two sample words are compared by the verify worker, not at the draw |
| `JET2_M33_TABLE` | device | a kept draw of an unchanged entry is found in a two-line table (`device/kept_table.h`) |
| `JET2_M33_PIXELKEY` | device | a state's pixel shader seen before is found by comparing the words it is made from (`device/pixel_key_memo.h`); not used by `JET2_PREPARE=full` or check mode's full pass |
| `JET2_M33_PREPARE` | device | short ways in PlaceQuick, CurrentTargets, the constants' generation and DrawPlaced |
| `JET2_M33_READAHEAD` | device | the replay preloads the call ring's lines ahead of the record it plays |
| `JET2_M33_PIXELDIGEST` | device | the pixel key memo compares a digest of the live words, one line per way (`device/pixel_key_memo.h`) |
| `JET2_M33_SCALAR` | device | the small compares of each draw are made in core registers (`device/compare.h`) |
| `JET2_M33_ONEGEN` | device | a kept draw asks one count of each buffer's writes, not two (`device/generations.h` since) |
| `JET2_M33_FIXED` | device | the fixed pipeline's lights and material are copied only after a write of one, its matrices made only after a transform |
| `JET2_M33_TEXAHEAD` | device | `SetTexture` preloads the texture header and its memo entry |
| `JET2_M33_GXM_NOTE_USE` | device | a draw no longer notes the frame its resources are used in |
| `JET2_M33_GXM_PUBLISH` | device | draws reach the render thread in groups of eight, a new target's at once |
| `JET2_M33_GXM_RECORD` | device | a draw record holds only what differs from the draw before |
| `JET2_M33_SAME_STATE` | game | a call that says what the last one of its kind said is not recorded (`calls/recorded_state.h`) |
| `JET2_M33_CONSTANTS` | game | vertex shader constants are held back until a draw, and only changed rows recorded (`calls/held_constants.h`) |
| `JET2_M33_SAME_SHADER` | game | the vertex shader that is selected already is not recorded again |
| `JET2_M33_HELD_TEXTURES` | game | textures are held back until a draw and go with its state words (`calls/held_textures.h`) |
| `JET2_M33_STATE_WORDS` | game | a write of a state word marks that word, not the eight around it |
| `JET2_M33_STATE_ONE` | game | the changed state words of a draw go into one record, not one a run |
| `JET2_M33_FACTS_TABLE` | game | the table of recent vertex buffers has 4096 slots, not 512 (`calls/buffers.h`) |
| `JET2_M33_MATERIAL` | game | the stage's mesh function asks GetMaterialPart for the one word it uses |
| `JET2_M33_LIST_ASKS` | game | the stage's sorted list preloads the objects ahead |
| `JET2_M33_PICKUPS`, `JET2_M33_PARTICLES` | game | the walks over pickups and particles preload ahead (`game/object_walks.h`) |
| `JET2_M33_MIX_VOICE` | mixer | a voice's 32 samples are made at once (`audio/sinc_frame.h`) |
| `JET2_M33_MIX_WALK` | mixer | only the buffers that can need it are looked at (`audio/awake_voices.h`) |
| `JET2_M33_MIX_DIRECT` | mixer | the direct path looks only at the bins a voice wrote |
| `JET2_M33_MIX_BUS` | mixer | volume ramps, low passes, the stereo fold and the quiet limiter in vector registers (`audio/gain_ramp.h`) |
| `JET2_M34_RUNS` | device | with `JET2_GXM_RUNS=1`, only the runs of a kept mesh that may show are drawn |

## Runs of kept meshes that show nothing (`JET2_GXM_RUNS`)

The GPU's vertex work is the limit in the busiest views: tiling throws most triangles away because they face away or lie
outside the screen. A kept mesh's triangles, in their order, can be cut into runs of consecutive triangles, each with a
box of its positions and a cone of its triangles' normals (`gxm/runs.h`). A run is left out of a draw only when it
provably shows nothing: its box is behind the eye, or in front of it and outside one edge of the pixels the draw can
write, or in front of it with every triangle facing the culled way. The triangles drawn are the mesh's own, in their own
order, so depth ties and blending give the same picture. Only draws whose vertex program makes its position linearly from
ATTR0 (`gxm/position_form.h`: the transforming fixed pipeline and NV2A programs without relative addressing) are tested.
All of it is the recording half's (`JET2_GXM_ENCODE`: the encode thread by default): it puts what the test needs into
the draw's record, tests the mesh's runs where it makes the other decisions and writes the index ranges there. The
render thread draws a range at a time (a draw with nothing to show is not drawn at all); the device thread does nothing
a draw for it.
Set it with `--env JET2_GXM_RUNS=<value>`.

| Value | What happens |
|---|---|
| unset (default) | no runs are made; every draw is whole |
| `count` | the runs are made and tested and every draw is drawn whole; a line a second says what would be left out |
| `1` | the runs are made and only the ranges that may show are drawn; the switch `JET2_M34_RUNS=0` (or `JET2_AB=JET2_M34_RUNS`) draws meshes whole again, within the same run |
| `check` | as `1`, and each shot frame (`JET2_SHOT_FRAMES`) is drawn twice, as `cut` and as `whole`, which must be the same picture (not while the reference bank, the alpha check or the row check draw shot frames twice) |

`JET2_GXM_RUNS_SIZE` sets the triangles of a run (default 32, 8 to 1024), `JET2_GXM_RUNS_GAP` the indices a draw
rather takes along than start another range (default 48). With the runs on the log has, each second, per frame:

```
gxm: runs: a frame 400 draws with runs (800 kept without, 20 left out whole), 160000 triangles, 4000 facing away, 43000 out of view; indices 300000 of 430000, vertices only left out use 72000 of 250000; 5500 runs tested, 480 ranges, test 0.60 ms; without runs: program 100 (20000 vertices), lines 0 (0), one run 690 (15000), other 10 (900); 397 meshes hold 2150000 bytes of runs
```

(The numbers are made up to show the fields.) `vertices only left out use` is what a draw of the ranges would at least
save of the vertex work (only `count` computes it; 0 otherwise), and `test` the time of the test itself on the recording
thread (every 16th draw timed). The counting of vertices is not in that time but slows that thread while counting. With `1`, `indices D of I` is what was submitted of what the tested draws have. `without runs` names the
kept draws that are not tested and the vertices of their meshes: a vertex program whose position is not linear in ATTR0,
lines or wireframe, a mesh no longer than one run, and any other (a mesh whose runs could not be made, or drawn as
another topology than it was made for).
