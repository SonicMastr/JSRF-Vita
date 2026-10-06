# M5 hand check (spec M5 §1 criterion 4)

**How it was run.**
- Build: win-x86-debug at commit 2091800 (xd3d8's combiner path), plus the dHash and frame-queue change of e459a55, Windows 11, on the SDL GPU / Direct3D 12 backend.
- Run: a deterministic unpaced run of `tests/integration/inputs/new_game.txt` from a warm `--userdata` snapshot, `--run-for 110 --probe-frames 2100,2300,2500,2700,2900,3000,3100,3300,3500,3700`.
- Probe images went to a folder under `%TEMP%`, outside the repository. **No image of the game is committed** (AGENTS rule 3): what the frames show is described in words only.

**What was compared.**
- The before frames are the M4b-era frames of the same script and frame numbers: 2300 and 3000 from the census run that preceded the M5 spec, and 3300 from an M4c exploration run.
- The executor (an AI agent) viewed the probe images converted to PNG, side by side and enlarged around the characters. The live window was not watched.

## Results

| Frame | Phase | dHash | What it showed |
|---|---|---|---|
| 2300 | title over the attract demo | `c4d0d36179938d98` | The city under the finished title logo. Identical to the M4b-era frame to the eye: the city is drawn by the fixed-function path, which M5 left alone, so it keeps its look. |
| 2500 | attract demo | `099a1b392961f1f1` | The demo's camera under an elevated highway: dark girders against a lit skyline, a plaza with small figures. Reads as the city at dusk, nothing missing or magenta. |
| 3000 | GG's Garage, Corn talking | `108cf9516458c4f0` | Corn in close-up under the speech bubble. **Before:** flat colours (bright yellow shirt, white glove, teal hat), each part one tone, thin black outlines. **After:** the same outlines, and every surface now in two tones: a light, slightly cream tone toward the upper left, and a dark blue-teal shadow tone elsewhere, with a hard edge between them. That is the banded cel shading. The shirt reads olive in shadow, yellow multiplied by the teal. |
| 3300 | first gameplay frame outside the garage | `6cad49c8131b9a9a` | The skater seen from behind on the checkered plaza. **Before:** flat-coloured. **After:** shirt, shorts and leg warmers each in a lit tone and a teal shadow tone. The black outlines around the legs and skates are still there, and the floor, walls and skyline are unchanged. |

**Why the shadow tone is that dark** (checked with temporary logging, not committed):
- **The game's cel shader:** pixel shader 0x100097F0, 6 stages. The vertex program writes oD0 = 1, and the last stage computes R0 = V0 × T0 × T1.
- **T1 is an atlas.** It is a 256×256 swizzled A8R8G8B8 texture, and its top-left strip is the ramp: cream (250, 248, 210) for about the first fifth, then dark teal (54, 97, 103).
- **The coordinates** select that ramp. The vertex program writes oT1.x from the lighting in [0, 0.5] and leaves oT1.y at its default 0. Stage 1 is set to CLAMP (address mode 3), so the sample stays in the ramp's first row.
- **The constants and the other stages.** The game set every combiner constant to 0 in these draws, so stages 1 to 4 (the T2 and T3 overlays, weighted by C0.a) leave R0 unchanged.
- **The second shader,** 0x10009AC0, lerps toward T1 by T1.a in its last stage. Its oT1 points into a region of the atlas whose alpha is mostly 0 (the eyes' highlights).

So the shadow colour is the ramp's own, multiplied into the base texture as the definition asks. It is not an emulation artefact.

## What was not checked

- **No comparison with real hardware or xemu.** The shading follows the game's shader definitions and textures, and xemu's combiner rules (spec M5-D2), but no Xbox frame was compared. A person who knows the game should look at a garage scene once.
- **No Tokyo-to stage after the tutorial.** It needs a gameplay script, which comes with M8.
- **No fog:** `FOGENABLE` stayed 0.
