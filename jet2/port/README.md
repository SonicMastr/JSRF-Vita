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
