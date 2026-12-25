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

## The collision walks' triangles (`JET2_M40_*`)

`game/collision_far.h` throws out a query's far triangles in NEON before the game builds their boxes; the result arrays
are the game's byte for byte.

| Variable | What it does |
|---|---|
| `JET2_M40_TRIANGLES` | a speed switch, on by default (`=0` the game's own tests; `JET2_AB` compares) |
| `JET2_M40_COUNT=1` | a line a second (`m40:`): the walks' time a step and what they tested |
| `JET2_M40_CHECK=1` | the same line, and the game's tests run for every triangle: `differ` counts those the game keeps that the filter would have thrown out, and must be 0 |

## The speed switches of M33 (`JET2_M33_*`)

Each is on by default and does the same work another way; `--env <NAME>=0` turns it off for a run, and `JET2_AB=<name>`
turns it on and off in one run (`profile/ab_switch.h`).

| Switch | Thread | What it changes |
|---|---|---|
| `JET2_M33_SAMPLE` | device | a kept draw's two sample words are compared by the verify worker, not at the draw |
| `JET2_M45_LOOKS` | device | a kept draw's sample words are looked at every second frame, half of the table in each |
| `JET2_M33_TABLE` | device | a kept draw of an unchanged entry is found in a two-line table (`device/kept_table.h`) |
| `JET2_M33_PIXELKEY` | device | a state's pixel shader seen before is found by comparing the words it is made from (`device/pixel_key_memo.h`); not used by `JET2_PREPARE=full` or check mode's full pass |
| `JET2_M33_PREPARE` | device | short ways in PlaceQuick, CurrentTargets, the constants' generation and DrawPlaced |
| `JET2_M33_READAHEAD` | device | the replay preloads the call ring's lines ahead of the record it plays |
| `JET2_M33_PIXELDIGEST` | device | the pixel key memo compares a digest of the live words, one line per way (`device/pixel_key_memo.h`) |
| `JET2_M47_DIGEST` | device | the digest is made again only for the windows of words written since the last one (`device/pixel_key_memo.h`) |
| `JET2_M47_BARRIER` | device | a kept draw reads its two buffers' generations behind one barrier (`device/generation_memo.h`) |
| `JET2_M33_SCALAR` | device | the small compares of each draw are made in core registers (`device/compare.h`) |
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
| `JET2_M38_WRITE_COMPARE` | game | a write of a state word marks it only when it changes it (`calls/state_marks.h`) |
| `JET2_M38_TRANSFORM` | game | `SetTransform` compares the matrix inline (`calls/recorded_state.h`) |
| `JET2_M33_MATERIAL` | game | the stage's mesh function asks GetMaterialPart for the one word it uses |
| `JET2_M33_LIST_ASKS` | game | the stage's sorted list preloads the objects ahead |
| `JET2_M33_PICKUPS`, `JET2_M33_PARTICLES` | game | the walks over pickups and particles preload ahead (`game/object_walks.h`) |
| `JET2_M33_MIX_VOICE` | mixer | a voice's 32 samples are made at once (`audio/sinc_frame.h`) |
| `JET2_M33_MIX_WALK` | mixer | only the buffers that can need it are looked at (`audio/awake_voices.h`) |
| `JET2_M33_MIX_DIRECT` | mixer | the direct path looks only at the bins a voice wrote |
| `JET2_M33_MIX_BUS` | mixer | volume ramps, low passes, the stereo fold and the quiet limiter in vector registers (`audio/gain_ramp.h`) |
| `JET2_M56_INPUTS` | device | a draw's change tests read their inputs where they lie before they build a key (`device/prepare_parts.h`) |
| `JET2_M34_RUNS` | device | while the runs are tested (`JET2_GXM_RUNS`), only the runs of a kept mesh that may show are drawn |

## Runs of kept meshes that show nothing (`JET2_GXM_RUNS`)

The GPU's vertex work is the limit in the busiest views: tiling throws most triangles away because they face away or lie
outside the screen. A kept mesh's triangles, in their order, can be cut into runs of consecutive triangles, each with a
box of its positions (`gxm/runs.h`; six bytes a run, in steps of the mesh's box). A run is left out of a draw only when
it provably shows nothing: its box is behind the eye, or in front of it and outside one edge of the pixels the draw can
write. The triangles drawn are the mesh's own, in their own order, so depth ties and blending give the same picture.
The mesh's whole box is asked first: a mesh wholly in view is drawn whole and one wholly out of it is left out, without
a look at its runs, so only a mesh that an edge of the view cuts costs more than that. Runs that only face away are
drawn: the test for them found 2.6 % of the triangles at Skyscraper and was most of the data and the time.
Only draws whose vertex program makes its position linearly from
ATTR0 (`gxm/position_form.h`: the transforming fixed pipeline and NV2A programs without relative addressing) are tested.
All of it is the recording half's (`JET2_GXM_ENCODE`: the encode thread by default): it tests the draw's runs
where the draw is recorded and writes the index ranges into the draw's record when not all of the mesh is to be drawn.
The runs of all meshes lie side by side in memory of their own, 64 KB at a time (`gxm/run_pass.h`), a mesh's found from
the line of its handle that the test reads first. Draws in a row with the same program, matrix, viewport and scissor
share one view. The render thread draws a range at a time (a draw with nothing to show is not drawn at all).
Set it with `--env JET2_GXM_RUNS=<value>`.

| Value | What happens |
|---|---|
| `0` | no runs are made; every draw is whole |
| `count` | the runs are made and tested and every draw is drawn whole; a line a second says what would be left out |
| `1` | the runs are made and only the ranges that may show are drawn; the switch `JET2_M34_RUNS=0` (or `JET2_AB=JET2_M34_RUNS`) draws meshes whole again, within the same run |
| unset (default) or `auto` | as `1` while the GPU's vertex job is what costs: the runs are tested while the mean of the last 30 frames' vertex jobs is above 15 ms, and not again below 11 ms; while off, a draw costs one look at a flag. The picture is the same either way |
| `check` | as `1`, and each shot frame (`JET2_SHOT_FRAMES`) is drawn twice, as `cut` and as `whole`, which must be the same picture (not while the reference bank, the alpha check or the row check draw shot frames twice) |

`JET2_GXM_RUNS_SIZE` sets the triangles of a run (default 32, 8 to 1024), `JET2_GXM_RUNS_GAP` the indices a draw
rather takes along than start another range (default 48). With `1` or `auto` the log says once a second how many meshes hold runs
and their bytes (with `auto`, also in how many frames they were tested and the vertex job). With `count` and `check` it says, per frame:

```
gxm: runs: a frame 400 draws with runs (800 kept without, 20 left out whole, 110 cut by the view's edge), 160000 triangles, 43000 out of view; indices 300000 of 430000, vertices only left out use 72000 of 250000; 1800 runs tested, 480 ranges, 150 views made, test 0.60 ms; without runs: program 100 (20000 vertices), lines 0 (0), one run 690 (15000), other 10 (900); 397 meshes hold 40000 bytes of runs
```

(The numbers are made up to show the fields.) `cut by the view's edge` is the draws whose runs are looked at (`runs
tested` counts theirs), `views made` the draws that could not share the view of the draw before. `vertices only left out use` is what a draw of the ranges would at least save of the vertex work
(only `count` computes it; 0 otherwise), and `test` the time of the test itself on the recording thread (every 16th draw
timed). The counting of vertices is not in that time but slows that thread while counting. `indices D of I` is what
would be submitted of what the tested draws have. `without runs` names the kept draws that are not tested and the
vertices of their meshes: a vertex program whose position is not linear in ATTR0, lines or wireframe, a mesh no longer
than one run, and any other (a mesh whose runs could not be made, or drawn as
another topology than it was made for).

## The speed switches of M44 (`JET2_M44_*`)

The game thread's small maths, each made another way with the game's values (`game/maths_patches.py`); on by default,
`--env <NAME>=0` for the game's code. `tests/game/test_m44_maths.py` compares each with the game's.

| Switch | What it changes |
|---|---|
| `JET2_M44_VOLUME` | the six-plane volume test (regions, talk triggers, computer players) in one function, without a call for each plane (`game/volume_inside.h`) |
| `JET2_M44_SEEN` | Jet2's table of regions in sight is read by the camera's region, not all 1596 entries (`game/seen_index.h`) |

## The object walks' matrices and sphere tests (`JET2_M50_*`)

A stage object or pickup is placed with a push, a translation, up to three turns, a scale and a store, each a call that
loads the rows the one before has just stored. `jet2_push_placed` (`engine/MatrixStack.cpp`) does the same steps on
registers and writes once; `jet2_billboard_bone` does the same for a billboard mesh's matrix without moving the stack
(`game/place_patches.py`). On by default, `--env JET2_M50_PLACE=0` for the game's calls. `tests/game/test_place.py`
runs every patched place both ways.

The sphere tests after them read a sphere NEON has just written, and finish with several transfers to the core.
`JET2_M50_CULL` (on by default) tests in registers and gives the core one word: `IsMeshVisible` and `TestModelVisible`
without writing a matrix, `CMGameGL::SphereVisibility` with `engine/view_volume_neon.h`; and a pickup that its draw
would turn down is passed by before its matrix is made. The same test holds each answer to the game's and the NEON
sphere test to the scalar one.

## A particle system's quads are one draw (`JET2_M52_BATCH`)

The game draws a system of mesh particles with one mesh draw a particle (168 quads in 12 systems at 99th Street).
`CParticleSystem::DrawKind3` now takes the particles of a system whose mesh is one quad (drawing mode 4, one node, one
part of two triangles) into one draw of up to 21 particles (`game/particle_batch.h`, `game/particle_batch_game.h`):
the same corners in the same order, each particle's matrix in the constants the game's skinning uses, and its alpha in
the vertex. Any other system takes the game's path. On by default; `--env JET2_M52_BATCH=0` for the game's draws, or
`JET2_AB=JET2_M52_BATCH` to alternate in one run.

The draw needs four vertex programs in the shader bank: the game's progress programs of draw mode 4
(`g_progressProgram04`, `14`, `24`, `34`), changed to take the colour from the vertex (`tools/jet2shaders/extract.py`
lists them for the bank). A bank without them draws the particles as the game does, and the log says so:

```
m52: a particle program is NOT in the shader bank (attributes 3f)
m52: a particle system takes the game's path: no program in the shader bank
```

With them the first line reads `is in the shader bank`, once for each of the four a stage uses. A system the batch
does not take for another reason logs its own `takes the game's path:` line, once a reason.

## What a draw takes over from the one before (`JET2_M41_*`, `JET2_GXM_CHANGES`)

Most of a frame's draws are like the one before them in most parts. The render thread skips the work of a part that is
made of the same values as the last draw's; the calls libgxm gets are the same either way (`tests/sink`). Each step has
a speed switch (on unless `=0`):

| Switch | What it keeps |
|---|---|
| `JET2_M41_PROGRAMS` | a draw whose programs are made of what the last one's were (shaders, state, vertex form, target format, variants) takes them without building the fragment patch and the cache's key (`gxm_sink.h` `ProgramsKey`) |
| `JET2_M41_COMPARE` | each draw's compares of its state, viewport and samplers with the last ones are words in core registers, not calls of `memcmp` (`device/compare.h`) |
| `JET2_M41_GEOMETRY` | a draw of a kept mesh takes its counts and addresses from the line of the mesh's handle that it reads anyway, not from a second line behind it (`gxm/geometry.h` `GeometryWords`) |
| `JET2_M41_RING` | the ring's consumer steps past a record by the size it read when it took it, not by the record's header read again after the draw (`gxm/ring.cpp`) |

`JET2_GXM_CHANGES=1` counts, for every draw, which parts are as the draw before had them, and logs the means a frame
once a second (`gxm/draw_changes.h`):

```
gxm: changes: a frame 1319 draws, as the draw before: programs 800, state 900, viewport 1300, scissor 1300, targets 1300, textures 500, samplers 1100, constants 300, mesh 100; all but constants and mesh 400
```

(The numbers are made up to show the fields.) Counting costs the render thread some time: not for timing runs.

## A mesh is drawn with one call (`JET2_M48_*`)

The game draws each of a stage's meshes (about 1200 a frame) with three calls of Direct3D for its buffers,
`SetStreamSource`, `SetIndices` and `DrawIndexedVertices`. `CBufferEntryList::DrawEntryRange` makes one call of the port
instead (`game/mesh_patches.py`, `jet2_draw_mesh` in `calls/entry_points.h`), which keeps what the three look up in the
buffers' headers (`calls/mesh_records.h`) until a waiting call could have changed them. The vertex shader and the
transform stay the game's own calls. Each step has a speed switch (on unless `=0`):

| Switch | What it changes |
|---|---|
| `JET2_M48_MESH_CALL` | a mesh is drawn with `jet2_draw_mesh`, from a record of its buffers' lookups |
| `JET2_M48_ONE_RECORD` | `jet2_draw_mesh` writes one record into the call ring (`calls/records.h` `DrawMesh`) for the stream, the indices and the draw, in place of up to three |

## The game thread's recording (`JET2_M61_*`)

The game thread writes each draw's records into the call ring for the device thread. These change how, not what: the
records are the same. Each is on unless `=0`, and `--env JET2_AB=<name>` turns it off and on as the run goes.

| Switch | What it changes |
|---|---|
| `JET2_M61_FLUSH` | the changed state words of a draw and its textures are written straight into the ring, in one inline pass over the marked words, in place of runs made on the stack and copied (`calls/engine.cpp`, `calls/state_words.h`). Near the ring's end, and with `JET2_M33_STATE_ONE` or `JET2_M33_STATE_WORDS` off, the older way is taken |
| `JET2_M61_MARK` | a draw calls the frame phases' first-draw mark only while a frame's first draw is waited for, not every time |

## The speed switches of M49 (`JET2_M49_*`)

The encode thread's work on a draw, done another way with the same records and constant blocks; on by default,
`--env <NAME>=0` or `JET2_AB=<name>` as for M33.

| Switch | What it changes |
|---|---|
| `JET2_M49_ROW_SPANS` | the vertex constants' rows are written from the runs of cache lines made once for a program or a kept mesh, and the lines a block holds are one 64-bit word; else the rows' bits are walked each draw (`gxm/constant_rows.h`) |
| `JET2_M49_RECORD` | the draw record's writer does not compare a part whose generation it has sent, compares the rest in core registers, and asks for the record's ring lines ahead |
| `JET2_M49_ANSWERS` | the blur and scale answers come from masks of the pixel constants made when they change (`gxm/scale_masks.h`), and the sampled units are filled and looked at for a target in one walk |

`--env JET2_M49_COUNT=1` adds a line a second of what a frame holds of the constants' rows: the new blocks and their
runs of lines, the blocks topped up, and the draws whose rows or vertex program are those of the draw before.

## The decider's answers kept with the mesh (`JET2_M55_KEPT_ANSWERS`)

Whether a draw keeps its alpha test, is drawn without blending or is left out is decided on the encode thread
(`gxm/decider.h`). A kept mesh remembers the answer for its last two sets of inputs (`gxm/decider_memo.h`): programs,
textures and what is known of their alpha, sampler modes, the state the decisions read, the pixel and vertex alpha facts.
A draw with the same inputs takes the answer. On by default, `=0` off, `JET2_AB=JET2_M55_KEPT_ANSWERS` in turns. A draw
with a border sampler is always decided.

`JET2_GXM_DECIDER=check` decides every draw both ways and logs a line a second; anything but 0 is a fault:

```
gxm: decider check: 0 of 512340 kept answers differ, since the start
```

`JET2_M49_COUNT=1` also logs what the answers could be taken from (the numbers are made up to show the fields):

```
gxm: decider: a frame 1270.0 draws of kept meshes, 1200.0 with the inputs of their mesh's last, 1250.0 answered from the mesh, 0.0 with a border sampler; meshes with 1, 2, 3-4, 5+ sets of inputs: 900.0 20.0 1.0 0.0
```
