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

## Who has each core (`JET2_CORE_LOAD`)

`--env JET2_CORE_LOAD=1` logs a line for each core once a second: its idle time, each of the port's threads that ran on
it, and `other`, which is the system's threads and those the port does not name; `most` is the worst tenth of the second.

    core 0: 1011 ms: idle 95, other 21 (most 6 of 100), game 895, any core: gxm-encode 508
    core 3: 1011 ms: idle 104, other 252 (most 29 of 100)

(The numbers of the first line are made up.) A thread that may use several cores is listed on core 0's line only, as
`any core`, with its time on all of them. The kernel says which core it ran on last, so each tenth of a second of it is
counted for that core: a core's `other` can hold some of its time, or lack as much.

The fourth core is the system's own and only lent (CapUnlocker). With the encode thread pinned there, so that `other` was
the system's alone, it was 230 to 340 ms of a normal second in two runs of 100 s, 270 to 590 in six slow ones, and 825 to
890 for 35 s on end, with one to six frames a second. What the system did in that time is not known. So nothing is
pinned there, and the threads that may use it (the sound mixer, the encode, worker and scan threads) may use other cores
too: with the encode thread free to move, 99th Street lost two to five of its then 51 frames a second with 88 % of the
core taken by `JET2_CORE_HOG`.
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

`game/triangle_boxes.h` keeps the box of each of a stage's collision triangles from the moment the stage is loaded (12
bytes a triangle, 0.9 MB in the largest stage), so that a query looks only at the triangles near it and moves only their
vertices. `game/collision_far.h` then throws out a query's far triangles in NEON before the game builds their boxes. The
triangles found, and their records, are the game's byte for byte.

| Variable | What it does |
|---|---|
| `JET2_TRIANGLE_BOXES=0` | the stage's kept boxes are not used |
| `JET2_M40_COUNT=1` | a line a second (`m40:`): the walks' time a step and what they tested |
| `JET2_M40_CHECK=1` | the same line, and the game's tests run for every triangle: `differ` counts those the game keeps that the boxes or the filter would have passed over, and must be 0 |

## The stage's regions (`JET2_REGION_BOXES`)

A stage is divided into regions, and the game asks for the region of the camera, of every lit object and of whatever
moved out of its region by testing one region after the other. `game/region_boxes.h` keeps a box around each region's
places from the moment the stage is loaded, and only the regions whose box has the place are tested, in the game's order.
The answers are the game's. `JET2_REGION_BOXES=0` tests them all, as before.

## Two ways in one run (`JET2_AB`)

A way of doing the same work faster is measured against the old one in a single run: `jet2::ab::Switch name("JET2_<NAME>")`
(`profile/ab_switch.h`) picks between them, `--env JET2_<NAME>=0` keeps the old one for a run, and
`--env JET2_AB=JET2_<NAME>` turns it on and off every three seconds (`JET2_AB_SECONDS`), which
`tools/razor/ab_lines.py <log>` compares. When the new way has won, the old one and the switch are deleted.

Two are left: `JET2_M33_READAHEAD`, with which the replay on the device thread preloads the call ring's lines ahead of
the record it plays, and `JET2_M68_BOXES` (below). `JET2_GXM_MSAA` (below) is turned the same way, but it is not a
speed switch: it changes the picture's edges.

## Multisampling (the Anti-aliasing setting, `JET2_GXM_MSAA`)

The settings menu's Anti-aliasing is Off, the default, or 2x. With 2x the scenes of the game's picture are drawn with
two samples a pixel and resolved on the GPU to one colour a pixel as their tiles are stored (`gxm/msaa.h`). Jet2's
device code asks for the samples when it makes the picture's depth buffers: those of the screen's size and of a boost's
picture, which is larger than half the screen each way (`gxm/device_patches.py`). A scene takes its depth buffer's. The
HUD and other scenes without the game's depth, copies, shadows and the picture shown on the display have one sample. A
change of the setting makes the targets anew, as one of the render scale does, so it needs no restart.

For a test run `--env JET2_GXM_MSAA=<samples>` takes the setting's place: 0 is off, 1 and 2 are 2x, and 4 is 4x, which
the menu does not offer. `--env JET2_AB=JET2_GXM_MSAA` with it draws with those samples and with one in turn, three seconds
each, to measure what they cost. That is read once a frame, so all of a frame's scenes are drawn the same way.

The log has `msaa 2x` on the `gxm scene` lines of multisampled scenes (`msaa 1x` on the others). Depth is stored a value
a sample: a depth buffer takes twice the memory with 2x (2.6 MB more for 960x544, 2.3 MB for a boost's 768x580) and four
times with 4x. The first scene of the screen with a new number of samples also makes two render targets for it.

## A box for each stage mesh (`JET2_M68_BOXES`)

The game leaves out a stage mesh whose bounding sphere is outside the view volume, and a long flat mesh of a street has a
sphere far larger than itself. When a stage model loads, a box is made around each of its meshes' vertices
(`game/mesh_boxes.h`), and the stage's list job also leaves out a mesh whose box is wholly outside one plane of the view
volume under the matrix its vertices are drawn with (`engine/view_box.h`): nothing of it could be seen, so the picture is
the same. It works where the stage's list job does (the static, sorted and transparent objects of drawMode 2 and 6).
A mesh has no box when its positions are not three floats drawn as they stand (screen-space and blended vertex kinds,
models drawn through vertex shaders), and when a part's material moves its texture, as such a mesh's draw ends with a
point of its own that is no part of it. It hides little: at the slowest place known, the end of a skate through 99th
Street, 10 of about 1270 draws, which saves no time that could be measured. A box for each part would hide at most 32
there, so none are made. `--env JET2_M68_BOXES=0` leaves the meshes to the sphere test alone. With
`JET2_M35_COUNT=1` the `stage list:` line says how many meshes and draws the boxes hid in a list and how many seen
meshes have no box.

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
| `1` | the runs are made and only the ranges that may show are drawn |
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

## The object walks' matrices and sphere tests

A stage object or pickup is placed with a push, a translation, up to three turns, a scale and a store, each a call that
loads the rows the one before has just stored. `jet2_push_placed` (`engine/MatrixStack.cpp`) does the same steps on
registers and writes once; `jet2_billboard_bone` does the same for a billboard mesh's matrix without moving the stack
(`game/place_patches.py`). `tests/game/test_place.py` runs every such place as the game's statements and as the port's.

The sphere tests after them would read a sphere NEON has just written, and finish with several transfers to the core.
They test in registers and give the core one word: `IsMeshVisible` and `TestModelVisible` without writing a matrix,
`CMGameGL::SphereVisibility` with `engine/view_volume_neon.h`; and a pickup that its draw would turn down is passed by
before its matrix is made. The same test holds each answer to the game's and the NEON sphere test to the scalar one.

## A particle system's quads are one draw

The game draws a system of mesh particles with one mesh draw a particle (168 quads in 12 systems at 99th Street).
`CParticleSystem::DrawKind3` now takes the particles of a system whose mesh is one quad (drawing mode 4, one node, one
part of two triangles) into one draw of up to 21 particles (`game/particle_batch.h`, `game/particle_batch_game.h`):
the same corners in the same order, each particle's matrix in the constants the game's skinning uses, and its alpha in
the vertex. Any other system takes the game's path.

The draw needs four vertex programs in the shader bank: the game's progress programs of draw mode 4
(`g_progressProgram04`, `14`, `24`, `34`), changed to take the colour from the vertex (`tools/jet2shaders/extract.py`
lists them for the bank). A bank without them draws the particles as the game does, and the log says so:

```
m52: a particle program is NOT in the shader bank (attributes 3f)
m52: a particle system takes the game's path: no program in the shader bank
```

With them the first line reads `is in the shader bank`, once for each of the four a stage uses. A system the batch
does not take for another reason logs its own `takes the game's path:` line, once a reason.

## One frame's draws counted (`JET2_GXM_CENSUS`)

`--env JET2_GXM_CENSUS=<seconds>` counts one frame in so many seconds and describes it in the log: its passes, blending,
depth, alpha tests and shaders, with the pixels each shades (`gxm/draw_census.h`). The counted frame takes longer.

## What a draw takes over from the one before (`JET2_GXM_CHANGES`)

Most of a frame's draws are like the one before them in most parts. The render thread skips the work of a part that is
made of the same values as the last draw's (`tests/sink`): a draw whose programs are made of what the last one's were
(shaders, state, vertex form, target format, variants) takes them without building the fragment patch and the cache's
key (`gxm_sink.h` `ProgramsKey`); the compares of its state, viewport and samplers with the last ones are of words in
core registers (`device/compare.h`); a draw of a kept mesh takes its counts and addresses from the line of the mesh's
handle that it reads anyway (`gxm/geometry.h` `GeometryWords`); and the ring's consumer steps past a record by the size
it read when it took it (`gxm/ring.cpp`).

`JET2_GXM_CHANGES=1` counts, for every draw, which parts are as the draw before had them, and logs the means a frame
once a second (`gxm/draw_changes.h`):

```
gxm: changes: a frame 1319 draws, as the draw before: programs 800, state 900, viewport 1300, scissor 1300, targets 1300, textures 500, samplers 1100, constants 300, mesh 100; all but constants and mesh 400
```

(The numbers are made up to show the fields.) Counting costs the render thread some time: not for timing runs.

## A pickup like the one before is one record

The pickups of one model are drawn one after another (42 pickups and 126 draws in one view of 99th Street, three runs).
For a pickup of draw mode 0 or 2 that draws the meshes the one before drew, with the same light and motion, the game
thread writes one record instead of the draws' calls (`game/pickup_repeat.h`, `calls/repeat.h`). The third pickup of a
run is made in full and its records are copied by the device thread; each later one writes its world matrices, and the
device thread plays the copied records again with them, in the same order with the same arguments. The first two are
made in full: the second's records can still name a state word that the first wrote only after its last draw. A wait, a
buffer change, anything else recorded in between, or matrices that would be left out differently: the pickup is made in
full. Thread mode only. `--env JET2_M73_REPEAT=0` draws every pickup as the game does (and `JET2_AB=JET2_M73_REPEAT`
switches it during a run).

`--env JET2_M73_COUNT=1` adds a line a second, the numbers of the lists since the one before:

```
m73 pickups: 60 lists, 2520 objects, 1980 repeated, 0 differing; made in full: 180 kept, 180 first, 180 second, 0 light, 0 meshes, 0 calls, 0 records, 0 pattern, 0 other, 0 many
```

(the numbers are made up to show the fields). `--env JET2_M73_CHECK=1` makes every pickup that would be repeated in
full as well and compares its records, matrices apart, with the copied ones: `differing` counts those that were not
equal, and should stay 0.

## A mesh is drawn with one call

The game draws each of a stage's meshes (about 1200 a frame) with three calls of Direct3D for its buffers,
`SetStreamSource`, `SetIndices` and `DrawIndexedVertices`. `CBufferEntryList::DrawEntryRange` makes one call of the port
instead (`game/mesh_patches.py`, `jet2_draw_mesh` in `calls/entry_points.h`), which keeps what the three look up in the
buffers' headers (`calls/mesh_records.h`) until a waiting call could have changed them, and in thread mode writes one
record into the call ring (`calls/records.h` `DrawMesh`). The vertex shader and the transform stay the game's own calls.

## The game thread's recording

The game thread writes each draw's records into the call ring for the device thread. The game writes its two state arrays
itself; a write that changes a word marks it (`calls/state_marks.h`), and before a record that can draw, the marked words
that differ from what was sent go into one record (`StateRuns`), written where it lies in the ring in one inline pass
over the marks (`calls/state_words.h`; near the ring's end it is made on the stack and copied). A call that only stores
in the device layer is left out when it says what was last recorded (`SetTexture`, `SetStreamSource`, `SetIndices`,
`SetTransform` but the projection, `SetVertexShader`; `calls/recorded_state.h`). Vertex shader constants and textures
are held back until a draw, and only the rows and stages that changed are recorded (`calls/held_constants.h`,
`held_textures.h`). A draw calls the frame
phases' first-draw mark only while a frame's first draw is waited for.

## The encode thread's work on a draw (`JET2_M49_COUNT`)

The vertex constants' rows are written from the runs of cache lines made once for a program or a kept mesh, and the
lines a block holds are one 64-bit word (`gxm/constant_rows.h`). The draw record's writer does not compare a part whose
generation it has sent, compares the rest in core registers and asks for the record's ring lines ahead. The blur and
scale answers come from masks of the pixel constants made when they change (`gxm/scale_masks.h`), and the sampled units
are filled and looked at for a target in one walk.

`--env JET2_M49_COUNT=1` adds a line a second of what a frame holds of the constants' rows: the new blocks and their
runs of lines, the blocks topped up, and the draws whose rows or vertex program are those of the draw before.

## The decider's answers kept with the mesh

Whether a draw keeps its alpha test, is drawn without blending or is left out is decided on the encode thread
(`gxm/decider.h`). A kept mesh remembers the answer for its last two sets of inputs (`gxm/decider_memo.h`): programs,
textures and what is known of their alpha, sampler modes, the state the decisions read, the pixel and vertex alpha facts.
A draw with the same inputs takes the answer. A draw with a border sampler is always decided.

`JET2_GXM_DECIDER=check` decides every draw both ways and logs a line a second; anything but 0 is a fault:

```
gxm: decider check: 0 of 512340 kept answers differ, since the start
```

`JET2_M49_COUNT=1` also logs what the answers could be taken from (the numbers are made up to show the fields):

```
gxm: decider: a frame 1270.0 draws of kept meshes, 1200.0 with the inputs of their mesh's last, 1250.0 answered from the mesh, 0.0 with a border sampler; meshes with 1, 2, 3-4, 5+ sets of inputs: 900.0 20.0 1.0 0.0
```
