# O3 fragment comparison on identical game inputs

The earlier O3 trial385 suggested lower fragment activity, but its independently
advancing scenes could not establish a causal timing gain. Its title screenshots
also differed. Retain those results; neither established shader equivalence or
a shader defect.

Trial392 replays the retained game FrameList2251 through the production VitaGL
GLES2 backend in a private JSRF startup hook. It uses recorded geometry, textures,
uniforms and command order with a common initial framebuffer. It does not run
guest gameplay or reconstruct prior target history. No CPU vertex fallback or
manual GXM wrapper is introduced.

Both variants use the same SELF, original vertex shaders and bindings. Only
three fragment-cache records differ, using the previously checked O3 payloads.
The original cache was backed up, checked before writing, and independently
restored/read back after the candidate run. Both phases completed successfully
and restored options/HUD settings.

The production readback path captures the backbuffer after draws321,322,323
and324. The affected draws are consecutive, so every shader has a before/after
image. These readbacks restart VitaGL scenes and are excluded from timing.

| GPU cache key | Draw | Pixels visibly changed by the draw (>2/255) |
|---|---:|---:|
|c2cbacf5b2aafd31|322|2|
|2aa8917e6ae2cb45|323|10|
|a23c63d04b3acdc4|324|8|

All four corresponding original/O3 images are RGB-identical: zero changed
pixels, zero maximum channel error. Each shader's visible contribution mask
also matches. This passes the existing2/255 comparison criterion for these
recorded draws without relaxing it.

Coverage is narrow: the affected objects occupy only a few pixels in this
frame. A matching final image alone would have been weaker evidence, and these
prefix images still do not cover all shader inputs or gameplay scenes. Broader
visible instances and matched-scene GPU timing remain required before claiming
a general optimization gain. No automatic shader promotion follows.

The private image reuses checked frozen GPU271 renderer objects. Its upload
owner, public readback adapter and integration objects retain their exact
hashes and each link once. The production ownership guard remains intact;
frozen-source metadata allows it to recognize the external objects. This new
diagnostic executable is not asserted to equal the historical GPU271 image.

Evidence is under Desktop/jsrf-razor/replay392-prefix-pair-v2r1/: original/ and
o3/ retain images, phase identities, logs and cache readbacks;
prefix-comparison-v2.json contains per-key statistics; cache-transition-v1/
records independent restoration. The first runner's PowerShell JSON-array
handling failure occurred before shader/configuration writes and is retained.

- SELF SHA256:2383dff7d60316836c096926dc3e9819878283c69ee931ca1528c8a8f562ecb6
- ELF SHA256:4313f6831aaf40e259f14d325b354da59c0995d0ed4addf2095f780b7d55f2c8
- Input SHA256:2ba82b066ec94a49af34060eeeae9d777195a0992dbaea5e827bc2af3e198808

The retained input and rendered images contain game data and remain outside
the repository.
