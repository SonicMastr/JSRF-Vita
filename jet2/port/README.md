# The Jet2-based PS Vita port

How the port is built, tested and run is in `AGENTS.md` ("The Jet2-based PS Vita port"). This file holds what an option
or a log line of a run means.

## The view cull (`--cull`, `JET2_CULL`)

The GPU culls a triangle that lies outside the picture only after it has run the vertex program on every vertex
(Graphics Internals Guide line 219). The view cull proves, on the CPU and once a draw, that a kept draw cannot put a
point of any triangle into the clip volume, and leaves it out (`device/view_cull.h` holds the proof and its margins).

`--cull` in `jet2.cfg` (one `--name value` a line; `platform_main.cpp` also prints that the option is not one of its
own, as for every device option) or `--env JET2_CULL=<value>`, which stands before the file's line. The device options
are not read from the command line.

| Value | What happens |
|---|---|
| `count` | every kept draw is tested and counted; nothing is left out |
| `on` | a draw proven outside is left out before it is prepared |
| `check` | a draw proven outside is drawn with a mark. The picture check (`JET2_GXM_DISCARD=check` with `JET2_SHOT_FRAMES`) leaves it out of the first drawing of a shot frame and draws it in the second, so a difference between `rules` and `keep` shows a wrong proof. Every other frame leaves it out, as `on` does on the GPU, at the CPU cost of `count`. The `gxm` sink counts such draws as `proven_outside` among its skipped draws |
| `off` (default) | nothing is computed |

It is off by default because the game itself leaves out most of what is off the screen: on the device (2026-12-23) 2.5
of 232 tested draws a frame were outside in Professor K's scene of chapter 2 and 8.3 of 548 at the title. `on` took at
most 0.2 ms from the GPU's vertex job and changed no frame rate.

The log says the mode once (`device: cull count`) and then, once a second while it is not `off`, the means a frame:

```
device: cull count: 30 frames; per frame: tried 250.0, outside 90.0 draws 45000 indices (left 40.0/20000,
right 30.0/15000, top 0.0/0, bottom 5.0/2000, behind 15.0/8000), kept 100.0, crossing the eye 20.0; not tried:
no program 30.0, not triangles 0.0, placed 0.0, feedback 0.0, no box 0.0, end 0.0, other input 10.0,
unknown 0.0, not finite 0.0; test 3.00 us a draw, 0.75 ms a frame
```

(One line in the log; the numbers above are made up to show the fields.)

- `tried`: kept draws the test looked at. `outside`: proven to draw nothing, with their indices, by side (`top`: above
  the picture; `behind`: every vertex behind the eye).
- `kept`: not proven. `crossing the eye`: the box crosses the eye plane, so no side is proven.
- `not tried`: `no program` (no vertex program bound), `not triangles` (lines, points), `placed` (a draw the widescreen
  placement moves to a bar), `feedback` (a stage samples the target drawn to), `no box` (a position that is not finite,
  or whose w is not 1), `end` (the program does not end with the screen-space end), `other input` (the position depends
  on an input that changes from vertex to vertex besides the position), `unknown` (it depends on an operation that is
  not linear), `not finite`.
- `test`: the time of one test, measured on the sampled draws of `--device-timing 1` (else 0).

## A draw is prepared by parts (`--prepare`, `JET2_PREPARE`)

For every draw the device thread's `Prepare` makes what the renderer gets: viewport, scissor, the vertex program's
header, the pixel key and its shader, the pixel constants, the samplers and the fixed state. It keeps from the draw
before every part whose inputs did not change (`device/prepare_parts.h` has the parts, the state words each reads and
the rule). The option is set as `--cull` is: `--prepare` in `jet2.cfg` or `--env JET2_PREPARE=<value>`, and it is read at
the first frame's end, so the first frame is prepared by parts whatever it says.

| Value | What happens |
|---|---|
| `parts` (default) | only the parts marked, or whose other inputs differ, are made again |
| `full` | every part is made for every draw, as before the change: the reference |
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
