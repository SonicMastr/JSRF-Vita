# M3b hand check (spec M3b §1 criterion 4)

Run by hand: win-x86-debug at commit 7d66b7f, Windows 11, a fresh `--userdata`, no `--hidden-window`,
`--run-for 60 --probe-frames 190,550,915,1280,1940,2650,2750,2850`, `--probe-dir` in a folder under `%TEMP%` that was
deleted afterwards. **No image of the game is committed** (AGENTS rule 3): what the probe images showed is described in
words only.

How it was observed: the run had its window shown, but the executor (an AI agent working through a terminal) cannot
see the desktop, so **the live window was not watched**, and the title bar's `JSRF - frame <n>` counter was not read
off the screen. What was checked is the eight probe images (`frame_<n>.bmp`, the offscreen back buffer that the window
shows, read back by the frame probe), converted to PNG outside the repository for viewing, and the log. The probe
images are the renderer's own output for those frames, so they show what the window was given; they say nothing
about the window's size, the swapchain blit or the title bar. A person should still look at the window once.

| Frame | Phase | Probe line | What it showed |
|---|---|---|---|
| 190 | logo 1 | `probe frame 222: 10.2% differs from clear 000000, 3033 colours` | Frame 190 was skipped by the renderer, so the probe fired at the next frame it drew, 222. Black screen, "Presented by" in white rounded lettering over the blue-and-white SEGA logo with its registered mark. Readable, colours right against black. |
| 550 | logo 2 | `probe frame 550: 3.4% differs from clear ffffff, 2609 colours` | White screen, "Created by" in blue above the Smilebit logo (yellow smiley face on a green box, the name in blue). Readable and correctly coloured; the logo's own white fringes blend into the white clear. |
| 915 | logo 3 | `probe frame 915: 6.0% differs from clear 000000, 1912 colours` | Black screen, the framed grey-white striped ADX emblem with the "ADX" badge and trademark sign below it. Recognisable; the stripes read as the real emblem. |
| 1280 | logo 4 | `probe frame 1280: 5.2% differs from clear 231f20, 1152 colours` | Dark grey screen, the white Dolby Digital logo (two D shapes, "DOLBY" in a box, "DIGITAL" and the small square mark). Readable. The logo's texture sits in a very slightly lighter rectangle than the clear colour (a faint box around it): visible on close inspection, probably the logo's own alpha edge or fade, not checked against the Xbox. |
| 1940 | warning | `probe frame 1940: 14.1% differs from clear 000000, 2390 colours` | Black screen, a red circle-and-slash over a spray can, and the full anti-graffiti paragraph ("Graffiti is art. However, ..." through "SEGA does not condone ...") in white. Every line of text is legible. |
| 2650 | title | `probe frame 2650: 100.0% differs from clear 000000, 44380 colours` | The city (green elevated highways, buildings, a street with tiny figures and a van) is clearly recognisable. The title logo is part way through its fly-in: a large flat grey shape, wide white and black vertical strips running down the screen, and fragments of the "JSR" and "FUTURE" lettering at the edges. Reads as the intro animation of the logo, not a finished image; whether the strips match the Xbox frame was not checked. |
| 2750 | title | `probe frame 2750: 100.0% differs from clear 000000, 54704 colours` | The same city from another angle. The logo has nearly formed: the grey headphone-and-alien figure is a plain grey blob, "JSRF" is assembled but still offset, "JETSETRADIOFUTURE" and the lines "Original Game (c) SEGA" and "(c) Smilebit/SEGA, 2002" are readable. Thin black vertical strips remain (the animation, probably). |
| 2850 | title | `probe frame 2850: 100.0% differs from clear 000000, 56459 colours` | The finished title: the city under the 3D title logo (the grey alien head with headphones and antennae, "JSRF" and "JETSETRADIOFUTURE", the trademark sign) and the copyright line "Original Game (c) SEGA, (c) Smilebit/SEGA, 2002". A few characters stand on the street. All recognisable. |

The window: not seen live (see above). The run ended as it should: `run-for elapsed` at 61.2 s into the log, then
`exit=0`.

Known approximations visible:
- The title's grey headphone figure is a flat grey; it looks flat and without the detail the shading would give
  (spec M3b-D8: pixel shaders are texture × diffuse, not register combiners). Characters are tiny in these frames, and
  their shading was not judged.
- Frames 2650 and 2750 are mid-animation with vertical strips; the strips are very likely the logo's fly-in but were
  not compared with a reference.
- The faint lighter box around the Dolby logo (frame 1280), described above.
- The probe for frame 190 landed on frame 222 (documented behaviour, README `--probe-frames`).

Log: `rhi: SDL GPU device direct3d12`; `d3d: draws` lines `1541 executed, 0 skipped (none)`, `1663 executed, 0 skipped
(none)`, `1457 executed, 0 skipped (none)`, `1297 executed, 0 skipped (none)` (logos and warning) and `282942 executed,
0 skipped (none)` (title); the pacing line `frame 3001: 58.41 fps, game QPC drift 0.00%`; no `TRAP`, no `CRASH`, no
`0xC0000017`. Warnings: `NtSuspendThread: cannot suspend another running thread` (M3a-R4) and
`fixed-function texgen: TEXCOORDINDEX names a UV set the vertices do not have`, both as before.
