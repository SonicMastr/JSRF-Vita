# M15 device validation procedure

The native and smoke VPKs build and their package contents are checked. TMServer has launched the smoke build on the connected devkit; input and
vitaGL initialization were observed. The initial return-value bug is fixed,
but shader compilation stops before the scene. Native execution is pending. This procedure prepares Task 9 without
claiming its results. The local staging folder and its game translation, save
snapshot and hash references remain outside the repository (AGENTS rule 3).

Install the smoke (`JSRF00001`) and native (`JSRF00002`) VPKs with VitaShell.
Supply the extracted NTSC-U game at `ux0:data/jsrf/game/`, including
`default.xbe`. The runtime compiler `libshacccg.suprx` comes from the user's own
Vita; README gives vitaGL's required locations. Check the smoke quad, tone and
controls first, and retain `smoke.log`.

For the deterministic comparison, copy the existing PC warm snapshot's contents
to a separate `ux0:data/jsrf/verify-userdata/`, and copy the committed
`tests/integration/inputs/new_game.txt` to `ux0:data/jsrf/new_game.txt`. Use this
`ux0:data/jsrf/jsrf.cfg`:

```text
--renderer gles2
--mute
--deterministic
--unpaced
--run-for 60
--replacements none
--userdata ux0:data/jsrf/verify-userdata
--input-script ux0:data/jsrf/new_game.txt
--hash-log ux0:data/jsrf/vita-hashes.txt
--log ux0:data/jsrf/verify.log
```

The PC reference has 3,597 frames from this route and the same initial warm
snapshot with no overrides. The first device run writes its hashes without
`--hash-compare`, so a newlib math mismatch does not stop the route early.
Compare the returned log against that reference on the PC or rerun with
`--hash-compare` pointing to its copy. Never compare a default-overrides run
against this no-overrides reference: the heap's stale bytes differ. Repeat the
default-overrides comparison with its matching PC reference and fresh warm
snapshot after the no-overrides route is understood.

Before the second cache run, restore the original warm snapshot and preserve
the first log. The smoke app shares these programs and can populate the cache,
so remove the owned shader cache first when a cold compile is intended.
Three successful cache stores should become three cache hits;
images and hashes must agree. Cache rejection/import failure compiles source.
Keep the cache failure lines if any entry does not reload. Files under
`ux0:data/jsrf/shaders/` are owned shader cache entries and can be removed to
force a cold compile.

For the interactive audio/control and speed check, replace the entire config
with just `--renderer gles2`. This removes the verification userdata and log
overrides as well as the deterministic, script, mute, run-for, replacements
and hash options. Defaults use regular saves at `ux0:data/jsrf/userdata/` and
`jsrf.log`. Check the logos,
title and garage, sound, both sticks, triggers and touch mappings. Retain frame
timing lines at the title and garage; the unpaced verification run measures
correctness and does not establish real-time speed. Start+Select for two host
seconds exits both modes.

Inspect CPU TLS isolation, free-memory phases, arena budget, successful-exit
portable x87 counts and the last complete line on failure. Device findings must
settle memory fit, cache rendering, newlib math and one pacing rule before M15
is complete. Vita3K may test functional paths if the user permits its download;
it cannot supply hardware Cortex-A9 timing for M16.
