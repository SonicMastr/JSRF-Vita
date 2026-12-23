# M29a GPU Backend Waste Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or
> superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Remove the libgxm backend's certain waste (audit findings B1 to B5) and add the census that decides the unit-1 cut-out texture, without changing the picture.

**Architecture:** B1 is an anchored edit of Jet2's `host/device.cpp` in our build's edit list; B3 and B2 change what the game thread proves and what the render thread sets per draw; B4 moves the kept geometry's first block to CDRAM and makes the budget table true; B5 draws a back buffer that is shown at its own size straight into the display buffers. Every behaviour is tested on the PC (recording libgxm fake, device harness) and confirmed on the devkit by the main session.

**Tech Stack:** C++17 (`jet2/port/gxm`, doctest), Python 3 (`jet2/port/build`, unittest), libgxm through `gxm_calls.h`, WSL Ubuntu (GCC, VitaSDK).

**Spec:** `docs/superpowers/notes/2026-12-22-m29-performance-audit.md`

## Global Constraints

- Jet2 (`C:\Users\jaylo\jsrf-ref\Jet2`) is never modified. It has no licence file: nothing of it is copied into our repository. Its sources change only in our build's shadow copy, through the anchored edit lists; an anchor is the shortest text that occurs exactly the stated number of times.
- Never commit game data, generated shader sources, a shader bank, a screenshot, a log or a build output.
- Every fix here is exact: the picture, the sound and the game's results do not change. A change that is not exact is not part of this plan.
- Every libgxm, shader or kernel fact comes from the SDK reference by line, cited in a comment at the code that relies on it (`C:\Users\jaylo\.claude\skills\vita-sdk-reference\references\Graphics_Internals_Guide.md`).
- Code is readable: descriptive names, small functions, a comment for anything not obvious that says what and why and cites its source. Follow the style of the file being changed. LF line endings. Builds and tests are warning-free (`-Wall -Wextra -Werror`).
- Commits: one logical change each; `git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit`; never `git add -A`; the message ends with `Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>`. Never `git stash`. The worktree has uncommitted edits that are not ours to commit: `jet2/port/gxm/check_patches.py`, and, when this plan was written, the `run.sh` files under `jet2/port/tests/` (each moving its output folder into the worktree's `build/`). Commit only the files a task names.
- Only the main session uses the devkit. WSL: one heavy build at a time, at most 8 jobs for an agent.
- No install, no download, no advisor.
- Worktree: `C:\Users\jaylo\jsrf-wt\jet2-port` (branch `claude/wt-jet2-port`). All paths below are relative to it.

## Order, and the other M29 plans

Do the tasks in order: each task's "old text" is the file as the tasks before it left it. The anchors were checked on commit `bd5a6460` (which has M29c's tasks 1 to 4; the device numbers below were measured on `0a67bce9`). The plan `2026-12-22-m29b-shader-bank-rules.md` edits some of the same files (`gxm_sink.h`, `gxm_sink.cpp`, `programs.h`, `programs.cpp`, `gpu_gxm.cpp`, `objects.h`, `tests/sink/sink_rig.h`, `tests/device/test_platform.h`, `tests/device/test_device.cpp`). If it has been executed first and an old text here is not found as written, keep both changes: make this task's addition next to the line the other plan changed. Its `use_reference_programs` in `gxm_sink.h` follows the `keep_alpha_test` line that Tasks 4 and 7 rewrite: leave it after `keep_alpha_test`.

Rulings of the main session's review (2026-12-22), which checked Tasks 2 to 5 against the code and the SDK reference
(lines 306, 559, 2826, 3537):

- **Tasks 1 to 6 are implemented first, Task 7 later.** Task 7 rewrites the sink's frame start and end, which M29b's
  Task 1 (the frame compare) also changes. It is implemented on the merged tree, once Tasks 1 to 6 and M29b's Tasks 1
  to 4 are merged and have passed their device checks.
- **The full Vita build is the main session's.** An implementer runs every test script a step names (their Vita
  compile and link checks included, at most 8 jobs) and never `scripts/jet2_port_build.sh`. An implementer working in
  another worktree than `jet2-port` reads every path below in its own worktree.
- The `run.sh` edits named in the Global Constraints are committed (each test script now builds in its worktree's own
  `build/` folder); only `jet2/port/gxm/check_patches.py` is left uncommitted in `jet2-port`.

---

## File structure

| File | Tasks | What changes |
|---|---|---|
| `jet2/port/build/edits.py` | 1, 5 | two edits of Jet2's `device.cpp`: no front-buffer copy on the Vita; a log format the Vita knows |
| `jet2/port/tests/build/test_present_edits.py`, `test_log_format_edits.py` | 1, 5 | new: tests of those edits against the clone |
| `jet2/port/gxm/gpu_gxm.cpp` | 2, 3, 5 | region proof for anisotropic samplers; memo; pool lines in the boot log |
| `jet2/port/gxm/region.h`, `region.cpp`, `objects.h` | 3 | `RegionMemo`, grid serials |
| `jet2/port/gxm/programs.h`, `programs.cpp`, `state.h`, `state.cpp`, `gxm_calls.h`, `state_vita.cpp`, `quads.cpp` | 4 | fragment program off where colour is unused |
| `jet2/port/gxm/draw_census.h`, `draw_census.cpp` | 4, 6 | census of draws without a fragment program; the top kept texture's report |
| `jet2/port/gxm/gxm_sink.h`, `gxm_sink.cpp` | 4, 6, 7 | the above, and drawing in place into the display buffers |
| `jet2/port/gxm/memory.h`, `memory.cpp`, `context_vita.h`, `sink_resources.cpp` | 5 | geometry in CDRAM, the true budget, a spare-depth fallback |
| `jet2/port/gxm/present.h`, `targets_vita.h`, `targets_vita.cpp` | 7 | display buffer index and display textures |
| `jet2/port/tests/{sink,device,mem}/*` | 2-7 | tests |

No file is added to `jet2/port/gxm`, so no source list changes (`tests/device/run.sh` has a fixed list).

---

### Task 1: No front-buffer copy in Present (finding B1)

**Why:** Jet2's `Present` copies the back buffer into the front buffer's texture every frame, a scene of its own. The front surface is reachable only through `D3DDevice_GetBackBuffer(-1)`, and both callers (`MGameGL.cpp` near lines 271 and 1853) release it and read its size, never its pixels. Cost on the title: a scene of 1.05 ms vertex and 2.35 ms fragment with 0 draws.

**Files:**
- Create: `jet2/port/tests/build/test_present_edits.py`
- Modify: `jet2/port/build/edits.py` (`HOST_EDITS`, one entry)
- Test: `jet2/port/tests/build/test_present_edits.py`

**Interfaces:**
- Consumes: `edits.BUILD_HOST_EDITS` (list of `(file of host/, old, new, count, why)`), applied by `jet2/vita/patch_source.py` to a copy of Jet2's sources.
- Produces: nothing later tasks use.

Do not exchange the two textures instead: that would change what the back buffer holds after `Present`. Leaving the copy out changes nothing the game can see.

- [ ] **Step 1: Write the failing test**

**Create** `jet2/port/tests/build/test_present_edits.py`:

```python
#!/usr/bin/env python3
"""build/edits.py's edit of Present in Jet2's host/device.cpp: the Vita copies no back buffer into the front buffer.

    python3 jet2/port/tests/build/test_present_edits.py

JET2 names the Jet2 clone (only read); without it the test is skipped.
"""
import os
import sys
import unittest
from pathlib import Path

sys.dont_write_bytecode = True   # nothing of ours into the Jet2 clone or the source tree
BUILD = Path(__file__).resolve().parents[2] / 'build'
sys.path.insert(0, str(BUILD))
import edits  # noqa: E402

DEVICE = Path(os.environ.get('JET2', '/mnt/c/Users/jaylo/jsrf-ref/Jet2')) / 'host' / 'device.cpp'
COPY_LINES = (
    '\tTarget * front = ColourTarget(s_frontSurface);\n',
    '\tif (front->hostWidth == back->hostWidth && front->hostHeight == back->hostHeight) '
    'g_gpu->Copy(front->texture, back->texture);\n',
    '\telse ScaledCopy(front->texture, front->hostWidth, front->hostHeight, back->texture, back->hostWidth, '
    'back->hostHeight);\n',
)


@unittest.skipUnless(DEVICE.is_file(), 'no Jet2 clone at %s' % DEVICE)
class PresentEdits(unittest.TestCase):
    def test_the_copy_to_the_front_buffer_is_left_out_on_the_vita(self):
        text = DEVICE.read_text(encoding='latin-1')
        for name, old, new, count, why in edits.BUILD_HOST_EDITS:
            if name != 'device.cpp':
                continue
            self.assertEqual(text.count(old), count, why)
            text = text.replace(old, new)
        guard = text.index('#ifndef __vita__   // Present')
        end = text.index('#endif\n', guard)
        for line in COPY_LINES:
            self.assertEqual(text.count(line), 1, line)
            self.assertTrue(guard < text.index(line) < end, line)
        self.assertGreater(text.index('g_gpu->EndFrame(', end), end)   # the frame still ends with the back buffer


if __name__ == '__main__':
    unittest.main()
```

- [ ] **Step 2: Run it and see it fail**

Run: `wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && python3 jet2/port/tests/build/test_present_edits.py"`
Expected: FAIL, `ValueError: substring not found` at `text.index('#ifndef __vita__   // Present')`.

- [ ] **Step 3: Implement**

**Edit** `jet2/port/build/edits.py` (the old text occurs 1 time):

```python
     '//', 1, "the table of the game heap's blocks for overrun checks is 4 MB of BSS"),
]
```

with:

```python
     '//', 1, "the table of the game heap's blocks for overrun checks is 4 MB of BSS"),
    # --- Present ---
    ('device.cpp',
     '\tTarget * front = ColourTarget(s_frontSurface);\n'
     '\tif (front->hostWidth == back->hostWidth && front->hostHeight == back->hostHeight) '
     'g_gpu->Copy(front->texture, back->texture);\n'
     '\telse ScaledCopy(front->texture, front->hostWidth, front->hostHeight, back->texture, back->hostWidth, '
     'back->hostHeight);\n',
     '#ifndef __vita__   // Present: the front surface is reachable only through D3DDevice_GetBackBuffer(-1), whose\n'
     '                   // callers (MGameGL.cpp) release it and read its size, never its pixels\n'
     '\tTarget * front = ColourTarget(s_frontSurface);\n'
     '\tif (front->hostWidth == back->hostWidth && front->hostHeight == back->hostHeight) '
     'g_gpu->Copy(front->texture, back->texture);\n'
     '\telse ScaledCopy(front->texture, front->hostWidth, front->hostHeight, back->texture, back->hostWidth, '
     'back->hostHeight);\n'
     '#endif\n', 1, 'the front buffer gets no copy: nothing reads its pixels'),
]
```

- [ ] **Step 4: Run the tests**

Run: `wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && python3 jet2/port/tests/build/test_present_edits.py && bash jet2/port/tests/device_cost/run.sh"`
Expected: `OK` from the new test; `run.sh` passes (it runs `device/check_patches.py --jet2`, which applies every patch list to the clone's sources).

- [ ] **Step 5: Commit**

```bash
git add jet2/port/build/edits.py jet2/port/tests/build/test_present_edits.py
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "jet2 port: Present copies no back buffer into the front buffer on the Vita

Nothing reads the front surface's pixels (MGameGL.cpp's two GetBackBuffer(-1) callers).

Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>"
```

- [ ] **Step 6: Device check (main session only)**

Build with `bash scripts/jet2_port_build.sh` (WSL, `JET2` set, `JET2_JOBS` at most 8) and run the title against the baseline (build `0a67bce9`: eboot `jet2.out\gxm-head\eboot.bin`, bank `jet2.out\gxm-current\bank.jet2gxm`), flyover window 48-76 s.
Confirmed when: the frame has 2 scene lines instead of 3 and the line with 0 draws (today 1.05 ms vertex, 2.35 ms fragment) is gone; with `--renderer null` the line `... copies, ... reads ...` shows 0.00 copies (today 1.00). Exact and free: it stays.

---

### Task 2: The region certificate covers anisotropic samplers (finding B3)

**Why:** `bound_by_region` gives up on any anisotropic sampler, so no title cut-out is ever proven by region (census: "0 proven by region" on every texture). The sink draws an anisotropic sampler as bilinear (`state.cpp` `sampler_words`), and a grid exists only for a texture of one level (`CreateTexture`), so no sample reaches past the coordinates' box. The skip is waste.

**Files:**
- Modify: `jet2/port/gxm/gpu_gxm.cpp` (`bound_by_region`)
- Test: `jet2/port/tests/device/test_platform.h`, `jet2/port/tests/device/test_device.cpp`

**Interfaces:**
- Consumes: `jet2::gxm::AlphaDecision` (`alpha.h`), `SinkDraw::alpha`, `bank_image::Program`.
- Produces: in `device_test`: `Call::alpha` (uint8_t), `kCoordinateSource`, `kCutoutSource`; in `test_device.cpp`: `struct CutoutScene : Scene` with `gpu::Texture* make_holed(uint32_t x, uint32_t y)` and `gpu::Geometry* geometry` (Task 3 uses them).

- [ ] **Step 1: Write the failing test**

**Edit** `jet2/port/tests/device/test_platform.h` (the old text occurs 1 time):

```cpp
#include "bank_image.h"
```

with:

```cpp
#include "alpha.h"
#include "bank_image.h"
```

**Edit** `jet2/port/tests/device/test_platform.h` (the old text occurs 1 time):

```cpp
    bool without_blur = false;
```

with:

```cpp
    bool without_blur = false;
    uint8_t alpha = 0;   // jet2::gxm::AlphaDecision
```

**Edit** `jet2/port/tests/device/test_platform.h` (the old text occurs 1 time):

```cpp
        call.without_blur = d.without_blur;
```

with:

```cpp
        call.without_blur = d.without_blur;
        call.alpha = d.alpha;
```

**Edit** `jet2/port/tests/device/test_platform.h` (the old text occurs 1 time):

```cpp
inline std::string write_bank(const char* path) {
```

with:

```cpp
// A vertex program that hands ATTR9 through as texture coordinate set 0, and a pixel program whose alpha is unit 0's
// texture at that set, tested against a reference (the forms region.h and alpha.h read off the translator's HLSL).
constexpr const char* kCoordinateSource =
    "V2P main(VIn i) {\n\tfloat4 v9 = i.a9;\n\t{\n\t\tfloat4 t = v9;\n\t\tt.w = 1;\n\t\to.t0 = t;\n\t}\n}\n";
constexpr const char* kCutoutSource =
    "float4 main(V2P i) : SV_Target {\n"
    "\tfloat4 t0 = float4(1, 1, 1, 1);\n"
    "\tt0 = Fetch0((i.t0).xy * textureScale[0].xy);\n"
    "\tfloat4 current = v0, temporary = 0;\n"
    "\t{\n\t\tfloat4 alpha = t0;\n\t\tcurrent = saturate(float4(colour.rgb, alpha.a));\n\t}\n"
    "\tfloat4 result = current;\n"
    "\t{\n\t\tint a = (int)round(saturate(result.a) * 255), r = (int)alphaReference.x;\n\t\tif (!(a > r)) discard;\n\t}\n"
    "\treturn result;\n}\n";
inline bank_image::Program coordinate_program() {
    bank_image::Program p = program(kCoordinateSource, 0, 0, 400, 0, 0);
    p.mask = 1 | 1u << 9;
    p.attributes = {0, 9};
    return p;
}
// `variant` 0: with the alpha test; 3 (ShaderVariant::kNoTest): without.
inline bank_image::Program cutout_program(uint8_t variant, uint8_t flags) {
    bank_image::Program p = program(kCutoutSource, 1, variant, 528, 1, 0);
    p.flags = flags;
    return p;
}

inline std::string write_bank(const char* path) {
```

**Edit** `jet2/port/tests/device/test_platform.h` (the old text occurs 1 time):

```cpp
        program(kPlainSource, 1, 0, 0, 0, 0),
```

with:

```cpp
        program(kPlainSource, 1, 0, 0, 0, 0),
        coordinate_program(),
        cutout_program(0, jet2::gxm::kProgramDiscards),
        cutout_program(3, 0),
```

**Edit** `jet2/port/tests/device/test_device.cpp` (the old text occurs 1 time):

```cpp
std::string file_text(const std::string& path) {
```

with:

```cpp
// A cut-out draw of kept geometry: the texture has a texel of alpha 0, but none where the draw's coordinates are.
struct CutoutScene : Scene {
    explicit CutoutScene(Harness& harness) : Scene(harness) {
        draw.vertexShader = harness.device->CreateShader(gpu::STAGE_VERTEX, kCoordinateSource, 1 | 1u << 9);
        draw.pixelShader = harness.device->CreateShader(gpu::STAGE_PIXEL, kCutoutSource, 0);
        // position, then the coordinate set; the coordinates' box is texels 0.4 to 1.2 of 4
        const std::vector<float> corners = {0, 0, 0, 1, 0.1f, 0.1f, 0, 1, 1, 0, 0, 1, 0.3f, 0.1f, 0, 1,
                                            0, 1, 0, 1, 0.1f, 0.3f, 0, 1};
        geometry = harness.device->CreateGeometry(corners.data(), 32, 3, indices.data(), 3);
        draw.geometry = geometry;
        draw.vertices = nullptr;
        draw.indices = nullptr;
        draw.stride = 32;
        texture = make_holed(3, 3);
        draw.textures[0] = texture;
        gpu::Sampler& sampler = draw.samplers[0];
        sampler.minLinear = sampler.magLinear = 1;
        sampler.anisotropic = 1;
        sampler.maxAnisotropy = 16;
        sampler.address[0] = sampler.address[1] = gpu::ADDRESS_CLAMP;
        const float scale[4] = {1, 1, 0, 0};   // textureScale[0]: no scaling, no blur step
        std::memcpy(constants_p.data() + 336, scale, sizeof scale);
        const float reference = 0;             // alphaReference.x
        std::memcpy(constants_p.data() + 320, &reference, sizeof reference);
    }
    // 4x4, opaque but for the texel (x, y).
    gpu::Texture* make_holed(uint32_t x, uint32_t y) {
        gpu::TextureDesc desc;
        desc.width = 4;
        desc.height = 4;
        std::vector<uint8_t> texels(64, 255);
        texels[(y * 4 + x) * 4 + 3] = 0;
        const gpu::SubData data{texels.data(), 16, 64};
        return harness.device->CreateTexture(desc, &data);
    }
    gpu::Geometry* geometry = nullptr;
};

std::string file_text(const std::string& path) {
```

**Append** to the end of `jet2/port/tests/device/test_device.cpp`:

```cpp

TEST_CASE("device: an anisotropic cut-out whose coordinates miss the holes loses its alpha test") {
    Harness h;
    CutoutScene s(h);
    h.device->Submit(s.draw);
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 1);
    CHECK(draws[0].alpha == static_cast<uint8_t>(jet2::gxm::AlphaDecision::kRemovedRegion));
}
```

- [ ] **Step 2: Run it and see it fail**

Run: `wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && bash jet2/port/tests/device/run.sh"`
Expected: the new case FAILS: the decision is `kKeptTexture` (8), not `kRemovedRegion` (3).

- [ ] **Step 3: Implement**

**Edit** `jet2/port/gxm/gpu_gxm.cpp` (the old text occurs 1 time):

```cpp
        // anisotropic samples reach past the box; so do the blur's taps, unless the program drawn has none
        if (sampler->anisotropic && sampler->maxAnisotropy > 1) continue;
```

with:

```cpp
        // the blur's taps reach past the box, unless the program drawn has none. An anisotropic sampler needs no rule of
        // its own: the sink draws it as bilinear (state.cpp sampler_words, "anisotropic filtering is linear
        // filtering"), and a grid exists only for a texture of one level (CreateTexture), so no sample of it reaches
        // past the box.
```

- [ ] **Step 4: Run the tests**

Run: `wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && bash jet2/port/tests/device/run.sh && bash jet2/port/tests/sink/run.sh"`
Expected: all cases pass (both builds of the device tests, the sink tests and the Vita compile).

- [ ] **Step 5: Commit**

```bash
git add jet2/port/gxm/gpu_gxm.cpp jet2/port/tests/device/test_platform.h jet2/port/tests/device/test_device.cpp
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "jet2 gxm: prove the alpha test by region for anisotropic samplers too

They are drawn bilinear and grids exist only for one-level textures.

Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>"
```

- [ ] **Step 6: Device check (main session only)**

Run the title with `--env JET2_GXM_DISCARD=check --shot-frames 2560,2640,2720,2800 --shot-dir <folder outside the repository>`.
Confirmed when: the census shows `removed region D/I` with D above 0 and `proven by region` above 0 on a texture line (today 0 everywhere), and each `frameN-rules.bmp` equals its `frameN-keep.bmp` (0 differing pixels). How many draws it frees is unknown. The change is exact and free: it stays either way. Any differing pixel means revert.

---

### Task 3: Do not repeat the region proof every frame (finding B3, the proof's cost)

**Why:** The proof walks up to 256 cells and costs about 600-1500 cycles a call on the game thread, for a few hundred draws a frame, and its inputs (the geometry's box, the texture's grid, the scale and the wrap) are the same from frame to frame.

**Files:**
- Modify: `jet2/port/gxm/region.h`, `jet2/port/gxm/region.cpp`, `jet2/port/gxm/objects.h`, `jet2/port/gxm/gpu_gxm.cpp` (`Impl`, `CreateTexture`, `bound_by_region`)
- Test: `jet2/port/tests/sink/test_region.cpp`, `jet2/port/tests/device/test_device.cpp`

**Interfaces:**
- Consumes: `region_min_alpha(grid, width, height, box, wrap_u, wrap_v)`, `AlphaGrid`, `CoordinateBox`; in the tests, `grid_with_one_hole()`, `texels(u0, v0, u1, v1)` and `CutoutScene` (Task 2).
- Produces: `AlphaGrid::serial` (uint32_t, 0 = never remembered); `struct RegionMemo`; `uint8_t remembered_min_alpha(RegionMemo&, const AlphaGrid&, uint32_t width, uint32_t height, const CoordinateBox&, uint32_t slot, float scale_u, float scale_v, bool wrap_u, bool wrap_v)`; `gpu::Geometry::region_memo[4]`.

Why the memo cannot be stale: a texture object's address can be reused after it is destroyed, and `GxmDevice::Copy` drops a texture's grid; both are covered because a grid carries a number that is never used twice. The box cannot change (kept geometry's boxes are set at creation, and the memo lives in the geometry, so it dies with it). The scale is compared by its bits, the wrap and the box slot by value.

- [ ] **Step 1: Write the failing test**

**Append** to the end of `jet2/port/tests/sink/test_region.cpp`:

```cpp

TEST_CASE("region: a remembered answer is reused only while nothing it depends on has changed") {
    AlphaGrid grid = grid_with_one_hole();
    grid.serial = 7;
    const CoordinateBox near_hole = texels(36, 4, 39, 7);
    RegionMemo memo;
    const auto ask = [&](uint32_t slot, float scale, bool wrap) {
        return remembered_min_alpha(memo, grid, 64, 64, near_hole, slot, scale, scale, wrap, wrap);
    };
    CHECK(ask(1, 1.0f, false) == 0);
    grid.smallest[2][10] = 255;          // the same serial: the grid is not looked at again
    CHECK(ask(1, 1.0f, false) == 0);
    grid.serial = 8;                     // another texture, or a replaced content
    CHECK(ask(1, 1.0f, false) == 255);
    grid.smallest[2][10] = 0;
    CHECK(ask(1, 1.0f, false) == 255);
    CHECK(ask(2, 1.0f, false) == 0);     // another box of the geometry
    grid.smallest[2][10] = 255;
    CHECK(ask(2, 1.0f, false) == 0);
    CHECK(ask(2, 1.0f, true) == 255);    // another wrap
    grid.smallest[2][10] = 0;
    CHECK(ask(2, 1.0f, true) == 255);
    CHECK(ask(2, 1.0f + 1.0f / 1024.0f, true) == 0);   // another scale
    grid.serial = 0;                     // a grid without a number is never remembered
    CHECK(ask(2, 1.0f, true) == 0);
    grid.smallest[2][10] = 255;
    CHECK(ask(2, 1.0f, true) == 255);
}
```

**Append** to the end of `jet2/port/tests/device/test_device.cpp`:

```cpp

TEST_CASE("device: a remembered region answer does not outlive the texture it was computed for") {
    Harness h;
    CutoutScene s(h);
    h.device->Submit(s.draw);
    s.draw.textures[0] = s.make_holed(0, 0);   // a hole inside the coordinates' box
    h.device->Submit(s.draw);
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 2);
    CHECK(draws[0].alpha == static_cast<uint8_t>(jet2::gxm::AlphaDecision::kRemovedRegion));
    CHECK(draws[1].alpha == static_cast<uint8_t>(jet2::gxm::AlphaDecision::kKeptRegion));
}
```

- [ ] **Step 2: Run it and see it fail**

Run: `wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && bash jet2/port/tests/sink/run.sh"`
Expected: does not compile: `'RegionMemo' was not declared` in `test_region.cpp`. (The device case passes already; it guards the memo.)

- [ ] **Step 3: Implement**

**Edit** `jet2/port/gxm/region.h` (the old text occurs 1 time):

```cpp
    uint8_t smallest[kCells][kCells];   // [row][column]; a cell without a texel holds 255
};
```

with:

```cpp
    uint8_t smallest[kCells][kCells];   // [row][column]; a cell without a texel holds 255
    // Names this grid's content for a RegionMemo: the device numbers each texture's grid and never reuses a number.
    // A grid with 0 is never remembered.
    uint32_t serial = 0;
};
```

**Edit** `jet2/port/gxm/region.h` (the old text occurs 1 time):

```cpp
uint8_t region_min_alpha(const AlphaGrid& grid, uint32_t width, uint32_t height, const CoordinateBox& box, bool wrap_u,
                         bool wrap_v);
```

with:

```cpp
uint8_t region_min_alpha(const AlphaGrid& grid, uint32_t width, uint32_t height, const CoordinateBox& box, bool wrap_u,
                         bool wrap_v);

// The last answer of region_min_alpha for one texture unit of a kept geometry: the same draw comes every frame, and the
// walk over the cells costs the game thread a microsecond or two each time. Everything the answer depends on that can
// differ is compared: the grid by its serial (a new texture, or a replaced content, brings a new grid; the texture's
// size is fixed with it), the geometry's box by its slot (the memo lives in the geometry, whose boxes never change), the
// texture scale by its bits, and the wrap.
struct RegionMemo {
    uint32_t grid = 0;                   // AlphaGrid::serial; 0: empty
    uint32_t scale_u = 0, scale_v = 0;   // the bits of textureScale[unit].xy
    uint8_t slot = 0, wrap = 0, smallest = 0;
};
// region_min_alpha of `box` times the scale (not negative), remembered in `memo`.
uint8_t remembered_min_alpha(RegionMemo& memo, const AlphaGrid& grid, uint32_t width, uint32_t height,
                             const CoordinateBox& box, uint32_t slot, float scale_u, float scale_v, bool wrap_u,
                             bool wrap_v);
```

**Edit** `jet2/port/gxm/region.cpp` (the old text occurs 1 time):

```cpp
    for (uint32_t row = 0; row < kCells; ++row) {
        if ((rows >> row & 1) == 0) continue;
```

with:

```cpp
    for (uint32_t row = 0; row < kCells && smallest != 0; ++row) {   // nothing is smaller than 0
        if ((rows >> row & 1) == 0) continue;
```

**Edit** `jet2/port/gxm/region.cpp` (the old text occurs 1 time):

```cpp
int coordinate_attribute(std::string_view vertex_hlsl, int set) {
```

with:

```cpp
uint8_t remembered_min_alpha(RegionMemo& memo, const AlphaGrid& grid, uint32_t width, uint32_t height,
                             const CoordinateBox& box, uint32_t slot, float scale_u, float scale_v, bool wrap_u,
                             bool wrap_v) {
    uint32_t bits_u, bits_v;
    std::memcpy(&bits_u, &scale_u, sizeof bits_u);
    std::memcpy(&bits_v, &scale_v, sizeof bits_v);
    const uint8_t wrap = static_cast<uint8_t>((wrap_u ? 1 : 0) | (wrap_v ? 2 : 0));
    if (grid.serial != 0 && memo.grid == grid.serial && memo.slot == slot && memo.wrap == wrap &&
        memo.scale_u == bits_u && memo.scale_v == bits_v)
        return memo.smallest;
    const CoordinateBox scaled{box.u0 * scale_u, box.v0 * scale_v, box.u1 * scale_u, box.v1 * scale_v, box.known};
    memo = RegionMemo{grid.serial, bits_u, bits_v, static_cast<uint8_t>(slot), wrap,
                      region_min_alpha(grid, width, height, scaled, wrap_u, wrap_v)};
    return memo.smallest;
}

int coordinate_attribute(std::string_view vertex_hlsl, int set) {
```

**Edit** `jet2/port/gxm/objects.h` (the old text occurs 1 time):

```cpp
    jet2::gxm::CoordinateBox boxes[16];     // of each float4's x and y (region.h)
```

with:

```cpp
    jet2::gxm::CoordinateBox boxes[16];     // of each float4's x and y (region.h)
    jet2::gxm::RegionMemo region_memo[4];   // per texture unit, the game thread's (region.h)
```

**Edit** `jet2/port/gxm/gpu_gxm.cpp` (the old text occurs 1 time):

```cpp
    uint64_t logged_at_ns = 0;
```

with:

```cpp
    uint64_t logged_at_ns = 0;
    uint32_t grid_serials = 0;   // numbers each texture's alpha grid (region.h RegionMemo)
```

**Edit** `jet2/port/gxm/gpu_gxm.cpp` (the old text occurs 1 time):

```cpp
                             initial->rowPitch))
            texture->alpha_grid = std::move(grid);
```

with:

```cpp
                             initial->rowPitch)) {
            grid->serial = ++i.grid_serials;
            texture->alpha_grid = std::move(grid);
        }
```

**Edit** `jet2/port/gxm/gpu_gxm.cpp` (the old text occurs 1 time):

```cpp
        CoordinateBox box = draw.geometry->boxes[attribute_offset(mask, static_cast<uint8_t>(attribute)) /
                                                 kVertexVectorBytes];
        if (!box.known || !(scale[0] >= 0) || !(scale[1] >= 0)) continue;
        box.u0 *= scale[0];
        box.u1 *= scale[0];
        box.v0 *= scale[1];
        box.v1 *= scale[1];
        bounds.texture[unit] = region_min_alpha(*texture->alpha_grid, texture->desc.width, texture->desc.height, box,
                                                repeats(u), repeats(v)) /
                               255.0f;
```

with:

```cpp
        const uint32_t slot = attribute_offset(mask, static_cast<uint8_t>(attribute)) / kVertexVectorBytes;
        const CoordinateBox& box = draw.geometry->boxes[slot];
        if (!box.known || !(scale[0] >= 0) || !(scale[1] >= 0)) continue;
        bounds.texture[unit] = remembered_min_alpha(draw.geometry->region_memo[unit], *texture->alpha_grid,
                                                    texture->desc.width, texture->desc.height, box, slot, scale[0],
                                                    scale[1], repeats(u), repeats(v)) /
                               255.0f;
```

- [ ] **Step 4: Run the tests**

Run: `wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && bash jet2/port/tests/sink/run.sh && bash jet2/port/tests/device/run.sh"`
Expected: all pass, the Vita compile included.

- [ ] **Step 5: Commit**

```bash
git add jet2/port/gxm/region.h jet2/port/gxm/region.cpp jet2/port/gxm/objects.h jet2/port/gxm/gpu_gxm.cpp jet2/port/tests/sink/test_region.cpp jet2/port/tests/device/test_device.cpp
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "jet2 gxm: remember the region proof per kept geometry and texture unit

Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>"
```

- [ ] **Step 6: Device check (main session only)**

A Razor CPU sampling capture of the title with symbols (the project's usual one), with Task 2 in place on both sides.
Confirmed when: `region_min_alpha` falls out of the game thread's samples (only `remembered_min_alpha` remains, small). The saving is not measured yet: the estimate is under 1 ms a frame. Exact and free: it stays either way.

---

### Task 4: No fragment program where the colour goes nowhere (finding B2)

**Why:** A zero write mask is patched as a ZERO/ONE blend with the program running (`programs.cpp` `fragment_patch`), and depth and stencil clears use the same path, so the fragment program of every shadow volume pass and clear shades pixels nobody sees. The earlier renderer's GPU time on this title fell from 20.28 to 18.66 ms a frame with the same rule (spec M18 D4.15).

**Files:**
- Modify: `jet2/port/gxm/programs.h`, `programs.cpp`, `state.h`, `state.cpp`, `gxm_calls.h`, `state_vita.cpp`, `gxm_sink.h`, `gxm_sink.cpp`, `quads.cpp`, `draw_census.h`, `draw_census.cpp`
- Test: `jet2/port/tests/sink/fake_gxm.cpp`, `sink_rig.h`, `test_sink.cpp`, `test_state.cpp`, `test_census.cpp`

**Interfaces:**
- Consumes: `BankProgram::flags` with `kProgramDiscards` and `kProgramWritesDepth` (`bank.h`, set from the compiler's reflection by `tools/jet2shaders/build_bank.py`), `DrawState`, `DrawSetup`, `ProgramCache::programs_for`.
- Produces: `bool colour_unused(const gpu::State&)`; `DrawPrograms::fragment_discards_or_writes_depth`; `bool DrawState::set_fragment_off(GxmContext*, bool off)`; `void DrawState::allow_fragment_off(bool)`; `calls::set_fragment_program_enable(GxmContext*, uint32_t mode)`; `value::kFragmentProgramEnabled/Disabled`; `CensusDraw::fragment_off`; `void GxmSink::count_draw(const SinkDraw&, uint32_t indices, bool fragment_off)`; `GxmSink::keep_alpha_test` with a body in `gxm_sink.h` (Task 7 replaces it).

The rule (spec D4.14 and D4.15 of `2026-10-18-m18-game-thread-design.md`): a disabled fragment program with a discard program bound lost every stencil shadow on the device. So the program is disabled only when the program that is bound neither discards nor writes depth (`Graphics_Internals_Guide.md` line 306). This covers the draws whose alpha test was removed (the variant without the test has no discard) and those whose program has none. Only the front call is made: two-sided rendering is off in every scene (`DrawState::scene_began`), and the back call applies only with it (line 2826). The setting is sticky (line 559), so `DrawState` shadows it and `scene_began` keeps the shadow.

- [ ] **Step 1: Write the failing test**

**Edit** `jet2/port/tests/sink/fake_gxm.cpp` (the old text occurs 1 time):

```cpp
void set_two_sided(GxmContext*, uint32_t mode) { add("two_sided %u", mode); }
```

with:

```cpp
void set_two_sided(GxmContext*, uint32_t mode) { add("two_sided %u", mode); }
void set_fragment_program_enable(GxmContext*, uint32_t mode) {
    add("fragment_enable %d", mode == value::kFragmentProgramEnabled);
}
```

**Edit** `jet2/port/tests/sink/sink_rig.h` (the old text occurs 1 time):

```cpp
struct Rig {
```

with:

```cpp
// A pixel program that discards, and its variant without the alpha test.
inline bank_image::Program game_pixel_cut() {
    bank_image::Program program = game_pixel();
    program.hash = fnv1a64("ps_cut");
    program.flags = kProgramDiscards;
    program.tag = 105;
    return program;
}
inline bank_image::Program game_pixel_cut_notest() {
    bank_image::Program program = game_pixel_cut();
    program.variant = 3;
    program.flags = 0;
    program.tag = 106;
    return program;
}

struct Rig {
```

**Edit** `jet2/port/tests/sink/sink_rig.h` (the old text occurs 1 time):

```cpp
        fake_gxm::reset();
        return std::make_unique<bank_image::Image>(std::move(programs));
```

with:

```cpp
        fake_gxm::reset();
        programs.push_back(game_pixel_cut());
        programs.push_back(game_pixel_cut_notest());
        return std::make_unique<bank_image::Image>(std::move(programs));
```

**Edit** `jet2/port/tests/sink/sink_rig.h` (the old text occurs 1 time):

```cpp
        create_shader(pixel_shader, gpu::STAGE_PIXEL, "ps_game", 0);
```

with:

```cpp
        create_shader(pixel_shader, gpu::STAGE_PIXEL, "ps_game", 0);
        create_shader(cut_shader, gpu::STAGE_PIXEL, "ps_cut", 0);   // its alpha test discards
```

**Edit** `jet2/port/tests/sink/sink_rig.h` (the old text occurs 1 time):

```cpp
        info.blend_off = blend_off;
```

with:

```cpp
        info.blend_off = blend_off;
        info.alpha = alpha;
```

**Edit** `jet2/port/tests/sink/sink_rig.h` (the old text occurs 1 time):

```cpp
    gpu::Shader vertex_shader, pixel_shader;
```

with:

```cpp
    gpu::Shader vertex_shader, pixel_shader, cut_shader;
    uint8_t alpha = 0;   // jet2::gxm::AlphaDecision of the next submit
```

**Edit** `jet2/port/tests/sink/test_sink.cpp` (the old text occurs 1 time):

```cpp
                "fprog f9", "stream 0 sink", "vubo 0 sink", "fubo 0 sink",
```

with:

```cpp
                "fprog f9", "fragment_enable 1", "stream 0 sink", "vubo 0 sink", "fubo 0 sink",
```

**Edit** `jet2/port/tests/sink/test_sink.cpp` (the old text occurs 1 time):

```cpp
    CHECK(fake_gxm::lines("fprog") == Lines{"fprog f9:m15"});   // colour is kept: blend ZERO/ONE
```

with:

```cpp
    CHECK(fake_gxm::lines("fprog") == Lines{"fprog f9:m15"});   // colour is kept: blend ZERO/ONE
    CHECK(fake_gxm::lines("fragment_enable") == Lines{"fragment_enable 0"});   // and the program does not run
```

**Append** to the end of `jet2/port/tests/sink/test_sink.cpp`:

```cpp

TEST_CASE("a draw whose colour goes nowhere runs without its fragment program") {
    Rig rig;
    MainTargets main(rig);
    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.state.writeMask = 0;
    rig.submit(d);
    CHECK(fake_gxm::lines("fragment_enable") == Lines{"fragment_enable 0"});
    fake_gxm::clear_log();
    rig.submit(d);
    CHECK(fake_gxm::lines("fragment_enable").empty());   // the context keeps it
    d.state.writeMask = 15;
    rig.submit(d);
    CHECK(fake_gxm::lines("fragment_enable") == Lines{"fragment_enable 1"});
}

TEST_CASE("a blend that keeps the target as it is runs without its fragment program") {
    Rig rig;
    MainTargets main(rig);
    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.state.blendEnable = 1;
    d.state.blendOp = gpu::OP_ADD;
    d.state.srcColour = d.state.srcAlpha = gpu::BLEND_ZERO;
    d.state.dstColour = d.state.dstAlpha = gpu::BLEND_ONE;
    rig.submit(d);
    CHECK(fake_gxm::lines("fragment_enable") == Lines{"fragment_enable 0"});
    fake_gxm::clear_log();
    d.state.srcColour = gpu::BLEND_ONE;
    rig.submit(d);
    CHECK(fake_gxm::lines("fragment_enable") == Lines{"fragment_enable 1"});
}

TEST_CASE("a program that can discard keeps running; without its alpha test it need not") {
    Rig rig;
    MainTargets main(rig);
    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.pixelShader = &rig.cut_shader;
    d.state.writeMask = 0;
    rig.submit(d);
    CHECK(fake_gxm::lines("fragment_enable") == Lines{"fragment_enable 1"});   // the discard shapes depth and stencil
    fake_gxm::clear_log();
    rig.alpha = static_cast<uint8_t>(AlphaDecision::kRemovedOpaque);
    rig.submit(d);
    CHECK(fake_gxm::lines("fprog") == Lines{"fprog f106:m15"});
    CHECK(fake_gxm::lines("fragment_enable") == Lines{"fragment_enable 0"});
}

TEST_CASE("the frame check's second drawing runs every fragment program") {
    Rig rig;
    MainTargets main(rig);
    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.state.writeMask = 0;
    rig.submit(d);
    rig.sink->keep_alpha_test(true);
    fake_gxm::clear_log();
    rig.submit(d);
    CHECK(fake_gxm::lines("fragment_enable") == Lines{"fragment_enable 1"});
    rig.sink->keep_alpha_test(false);
}
```

**Append** to the end of `jet2/port/tests/sink/test_state.cpp`:

```cpp

TEST_CASE("the fragment program is turned off and on only when it changes, and stays over a scene") {
    fake_gxm::reset();
    DrawState draw_state;
    CHECK(draw_state.set_fragment_off(fake_gxm::context(), true));
    CHECK(fake_gxm::log() == std::vector<std::string>{"fragment_enable 0"});
    draw_state.scene_began(fake_gxm::context());
    fake_gxm::clear_log();
    CHECK(draw_state.set_fragment_off(fake_gxm::context(), true));
    CHECK(fake_gxm::log().empty());
    draw_state.allow_fragment_off(false);
    CHECK_FALSE(draw_state.set_fragment_off(fake_gxm::context(), true));
    CHECK(fake_gxm::log() == std::vector<std::string>{"fragment_enable 1"});
}
```

**Edit** `jet2/port/tests/sink/test_census.cpp` (the old text occurs 1 time):

```cpp
    glass.blended = true;
```

with:

```cpp
    glass.blended = true;
    glass.fragment_off = true;
```

**Edit** `jet2/port/tests/sink/test_census.cpp` (the old text occurs 1 time):

```cpp
opaque discard writing depth 2");
```

with:

```cpp
opaque discard writing depth 2; fragment program off 1");
```

- [ ] **Step 2: Run it and see it fail**

Run: `wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && bash jet2/port/tests/sink/run.sh"`
Expected: does not compile: `value::kFragmentProgramEnabled` is not declared, `set_fragment_off` is no member of `DrawState`, `fragment_off` is no member of `CensusDraw`.

- [ ] **Step 3: Implement**

**Edit** `jet2/port/gxm/gxm_calls.h` (the old text occurs 1 time):

```cpp
constexpr uint32_t kAddressRepeat = 0, kAddressMirror = 1, kAddressClamp = 2;
```

with:

```cpp
constexpr uint32_t kAddressRepeat = 0, kAddressMirror = 1, kAddressClamp = 2;
constexpr uint32_t kFragmentProgramEnabled = 0, kFragmentProgramDisabled = 0x00200000;   // SceGxmFragmentProgramMode
```

**Edit** `jet2/port/gxm/gxm_calls.h` (the old text occurs 1 time):

```cpp
inline void set_two_sided(GxmContext* c, uint32_t mode) { sceGxmSetTwoSidedEnable(c, SceGxmTwoSidedMode(mode)); }
```

with:

```cpp
inline void set_two_sided(GxmContext* c, uint32_t mode) { sceGxmSetTwoSidedEnable(c, SceGxmTwoSidedMode(mode)); }
// Front faces only: two-sided rendering stays off (DrawState::scene_began), and the back-face call applies only with it
// (Graphics Internals Guide line 2826).
inline void set_fragment_program_enable(GxmContext* c, uint32_t mode) {
    sceGxmSetFrontFragmentProgramEnable(c, SceGxmFragmentProgramMode(mode));
}
```

**Edit** `jet2/port/gxm/gxm_calls.h` (the old text occurs 1 time):

```cpp
void set_two_sided(GxmContext* c, uint32_t mode);
```

with:

```cpp
void set_two_sided(GxmContext* c, uint32_t mode);
void set_fragment_program_enable(GxmContext* c, uint32_t mode);
```

**Edit** `jet2/port/gxm/state_vita.cpp` (the old text occurs 1 time):

```cpp
static_assert(kTwoSidedDisabled == SCE_GXM_TWO_SIDED_DISABLED, "two sided");
```

with:

```cpp
static_assert(kTwoSidedDisabled == SCE_GXM_TWO_SIDED_DISABLED, "two sided");
static_assert(kFragmentProgramEnabled == SCE_GXM_FRAGMENT_PROGRAM_ENABLED, "fragment program mode");
static_assert(kFragmentProgramDisabled == SCE_GXM_FRAGMENT_PROGRAM_DISABLED, "fragment program mode");
```

**Edit** `jet2/port/gxm/state.h` (the old text occurs 1 time):

```cpp
    bool set_scissor(GxmContext* context, const RECT& scissor, uint32_t width, uint32_t height, Gaps& gaps);
```

with:

```cpp
    bool set_scissor(GxmContext* context, const RECT& scissor, uint32_t width, uint32_t height, Gaps& gaps);
    // Turns the fragment program off for the next draws, or on again. Off is for a draw whose colour goes nowhere and
    // whose program neither discards nor writes depth, which would be lost with it (Graphics Internals Guide line 306).
    // The context keeps the setting like the rest of the state (line 559), also over scenes. True when it is off.
    bool set_fragment_off(GxmContext* context, bool off);
    // False keeps every program running: the second drawing of the frame check (JET2_GXM_DISCARD=check).
    void allow_fragment_off(bool allow) { fragment_off_allowed_ = allow; }
```

**Edit** `jet2/port/gxm/state.h` (the old text occurs 1 time):

```cpp
    uint32_t cull_ = kUnset, polygon_ = kUnset, bias_ = kUnset;
```

with:

```cpp
    uint32_t cull_ = kUnset, polygon_ = kUnset, bias_ = kUnset;
    uint32_t fragment_mode_ = kUnset;
    bool fragment_off_allowed_ = true;
```

**Edit** `jet2/port/gxm/state.cpp` (the old text occurs 1 time):

```cpp
}  // namespace jet2::gxm
```

with:

```cpp
bool DrawState::set_fragment_off(GxmContext* context, bool off) {
    const bool disable = off && fragment_off_allowed_;
    const uint32_t mode = disable ? value::kFragmentProgramDisabled : value::kFragmentProgramEnabled;
    if (mode != fragment_mode_) calls::set_fragment_program_enable(context, fragment_mode_ = mode);
    return disable;
}

}  // namespace jet2::gxm
```

**Edit** `jet2/port/gxm/programs.h` (the old text occurs 1 time):

```cpp
FragmentPatch fragment_patch(const gpu::State& state, gpu::Format target, bool* approximated);
```

with:

```cpp
FragmentPatch fragment_patch(const gpu::State& state, gpu::Format target, bool* approximated);

// Whether nothing of the draw's colour reaches the target: no channel is written, or the blend adds zero of the source
// to one of the destination.
bool colour_unused(const gpu::State& state);
```

**Edit** `jet2/port/gxm/programs.h` (the old text occurs 1 time):

```cpp
    bool vertex_fallback = false, pixel_fallback = false;
};
```

with:

```cpp
    bool vertex_fallback = false, pixel_fallback = false;
    bool fragment_discards_or_writes_depth = false;   // of the fragment program that is bound (bank flags)
};
```

**Edit** `jet2/port/gxm/programs.cpp` (the old text occurs 1 time):

```cpp
bool blur_is_off(const Bank& bank, const ShaderRef& pixel, const void* pixel_constants, size_t bytes) {
```

with:

```cpp
bool colour_unused(const gpu::State& state) {
    if ((state.writeMask & 15) == 0) return true;
    return state.blendEnable != 0 && state.blendOp == gpu::OP_ADD && state.srcColour == gpu::BLEND_ZERO &&
           state.dstColour == gpu::BLEND_ONE && state.srcAlpha == gpu::BLEND_ZERO && state.dstAlpha == gpu::BLEND_ONE;
}

bool blur_is_off(const Bank& bank, const ShaderRef& pixel, const void* pixel_constants, size_t bytes) {
```

**Edit** `jet2/port/gxm/programs.cpp` (the old text occurs 1 time):

```cpp
        programs.pixel_fallback = pixel.fallback;
```

with:

```cpp
        programs.pixel_fallback = pixel.fallback;
        programs.fragment_discards_or_writes_depth =
            (fragment_info.flags & (kProgramDiscards | kProgramWritesDepth)) != 0;
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
    bindings_.programs(context, programs.vertex, programs.fragment);
```

with:

```cpp
    bindings_.programs(context, programs.vertex, programs.fragment);
    // A program whose colour goes nowhere need not run, unless it discards or writes depth (state.h).
    const bool fragment_off = state_.set_fragment_off(
        context, colour_unused(*setup.state) && !programs.fragment_discards_or_writes_depth);
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
    if (census_frame_) count_draw(draw, stream.index_count);
```

with:

```cpp
    if (census_frame_) count_draw(draw, stream.index_count, fragment_off);
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
void GxmSink::count_draw(const SinkDraw& draw, uint32_t indices) {
```

with:

```cpp
void GxmSink::count_draw(const SinkDraw& draw, uint32_t indices, bool fragment_off) {
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
    seen.indices = indices;
```

with:

```cpp
    seen.indices = indices;
    seen.fragment_off = fragment_off;
```

**Edit** `jet2/port/gxm/gxm_sink.h` (the old text occurs 1 time):

```cpp
    void count_draw(const SinkDraw& draw, uint32_t indices);   // while a census frame is being drawn
```

with:

```cpp
    void count_draw(const SinkDraw& draw, uint32_t indices, bool fragment_off);   // while a census frame is drawn
```

**Edit** `jet2/port/gxm/gxm_sink.h` (the old text occurs 1 time):

```cpp
    void keep_alpha_test(bool keep) override { keep_alpha_test_ = keep; }
```

with:

```cpp
    void keep_alpha_test(bool keep) override {
        keep_alpha_test_ = keep;
        state_.allow_fragment_off(!keep);   // the check's second drawing runs every program
    }
```

**Edit** `jet2/port/gxm/quads.cpp` (the old text occurs 1 time):

```cpp
    bindings_.programs(context_, programs.vertex, programs.fragment);
```

with:

```cpp
    bindings_.programs(context_, programs.vertex, programs.fragment);
    // A depth or stencil clear has no colour to write and its program no discard, so it runs without the program.
    state_.set_fragment_off(context_, colour_unused(state) && !programs.fragment_discards_or_writes_depth);
```

**Edit** `jet2/port/gxm/draw_census.h` (the old text occurs 1 time):

```cpp
    bool cull_none = false;         // both faces go to the tiler
```

with:

```cpp
    bool cull_none = false;         // both faces go to the tiler
    bool fragment_off = false;      // drawn without its fragment program (state.h set_fragment_off)
```

**Edit** `jet2/port/gxm/draw_census.h` (the old text occurs 1 time):

```cpp
    uint32_t discard_depth_ = 0;   // discarding, not blended, writing depth: the ones that stop the ISP
```

with:

```cpp
    uint32_t discard_depth_ = 0;   // discarding, not blended, writing depth: the ones that stop the ISP
    uint32_t fragment_off_ = 0;    // drawn without a fragment program
```

**Edit** `jet2/port/gxm/draw_census.cpp` (the old text occurs 1 time):

```cpp
    if (discards && !draw.blended && draw.depth_write) ++discard_depth_;
```

with:

```cpp
    if (discards && !draw.blended && draw.depth_write) ++discard_depth_;
    if (draw.fragment_off) ++fragment_off_;
```

**Edit** `jet2/port/gxm/draw_census.cpp` (the old text occurs 1 time):

```cpp
        char line[400];
```

with:

```cpp
        char line[512];
```

**Edit** `jet2/port/gxm/draw_census.cpp` (the old text occurs 1 time):

```cpp
                      "opaque discard writing depth %u",
```

with:

```cpp
                      "opaque discard writing depth %u; fragment program off %u",
```

**Edit** `jet2/port/gxm/draw_census.cpp` (the old text occurs 1 time):

```cpp
                      greater_, other_test_, kills_, clips_, discard_depth_);
```

with:

```cpp
                      greater_, other_test_, kills_, clips_, discard_depth_, fragment_off_);
```

- [ ] **Step 4: Run the tests**

Run: `wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && bash jet2/port/tests/sink/run.sh && bash jet2/port/tests/device/run.sh"`
Expected: all pass; the Vita compile and link check pass (`sceGxmSetFrontFragmentProgramEnable` is in `SceGxm_stub`).

- [ ] **Step 5: Commit**

```bash
git add jet2/port/gxm/programs.h jet2/port/gxm/programs.cpp jet2/port/gxm/state.h jet2/port/gxm/state.cpp jet2/port/gxm/gxm_calls.h jet2/port/gxm/state_vita.cpp jet2/port/gxm/gxm_sink.h jet2/port/gxm/gxm_sink.cpp jet2/port/gxm/quads.cpp jet2/port/gxm/draw_census.h jet2/port/gxm/draw_census.cpp jet2/port/tests/sink/fake_gxm.cpp jet2/port/tests/sink/sink_rig.h jet2/port/tests/sink/test_sink.cpp jet2/port/tests/sink/test_state.cpp jet2/port/tests/sink/test_census.cpp
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "jet2 gxm: no fragment program for draws whose colour is unused and that cannot discard

Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>"
```

- [ ] **Step 6: Device check (main session only)**

Title, flyover window, then the same with `--env JET2_GXM_DISCARD=check --shot-frames 2560,2640,2720,2800`.
Confirmed when: the census's first line ends with `fragment program off N`, N in the tens (the title has about 36 volume draws a frame); scene 0's fragment time falls (today 45.41 ms in the flyover, summed over the GPU's cores); every `frameN-rules.bmp` equals its `frameN-keep.bmp`. A differing pixel (a lost shadow) means revert. If the time does not move but the pixels match, it stays: it costs one compare a draw.

---

### Task 5: Kept geometry in video memory, a true budget table (finding B4)

**Why:** Kept vertex and index buffers are in uncached main memory. Device spike S6 (`docs/superpowers/notes/2026-10-17-m17-gxm-spikes.md`, table (a)): the GPU reads 4.96 MiB of vertices in 4.04 ms from uncached main and 3.35 ms from CDRAM, and memory-bound CPU work on another core slows by 13 to 44% against 3 to 4% meanwhile. The budget counts the four context rings (8.75 MiB) as CDRAM although they are in uncached main, so the room exists.

**The CDRAM sum (MiB), `default_budget()` after this task**

| Entry | MiB |
|---|---|
| parameter-buffer (libgxm's) | 16 |
| patcher-buffer, patcher-vertex-usse, patcher-fragment-usse | 1 + 2 + 4 |
| display-buffer-0 to 2 (each 2,088,960 bytes, rounded to 256 KiB) | 6 |
| targets | 24 |
| textures | 48 |
| geometry (new, first block) | 8 |
| spare-depth (new entry: `SpareDepth`, 2,611,200 bytes rounded) | 2.5 |
| **total** | **111.5 = 116,916,224 bytes, of 112 = 117,440,512** |

Today the table says 109.75 MiB (rings 0.5 + 4 + 4 + 0.25 counted, geometry and spare depth not). With the rings out and the spare depth in, the geometry's first block that fits is 8 MiB (today's 16 would make 119.5). The overflow grows from 2 to 3 segments of 8 MiB (uncached main, mapped only when needed), so the pool stays 32 MiB, which `device/device_patches.py` tells Jet2 ("the GXM renderer's geometry pool is 32 MiB").

**CPU reads of the kept arena** (CDRAM is slow to read: S6, NEON read 9.64 ms/MiB against 7.59 uncached): only `GxmSink::expand_strip`, which copies two indices per line of a kept line strip, per such draw per frame, a few bytes each; kept line strips are rare, so it costs microseconds. The boxes and `min_w` of a geometry come from the game's memory (`GxmDevice::CreateGeometry`), `write_geometry` only writes, sequentially (memcpy write is 3.2 ms/MiB to either), and `sceGxmDraw` only hands the GPU the pointers.

Also: Jet2 prints its kept megabytes with `%zu`, which the Vita's printf does not know ("zu MB kept"); this task's check needs the number.

**Files:**
- Create: `jet2/port/tests/build/test_log_format_edits.py`
- Modify: `jet2/port/build/edits.py` (`HOST_EDITS`, two entries)
- Modify: `jet2/port/gxm/memory.h`, `jet2/port/gxm/memory.cpp`, `jet2/port/gxm/context_vita.h` (`ContextSizes`), `jet2/port/gxm/sink_resources.cpp` (`SpareDepth::get`), `jet2/port/gxm/gpu_gxm.cpp` (boot log)
- Test: `jet2/port/tests/mem/test_memory.cpp`, `jet2/port/tests/sink/test_sink.cpp`, `jet2/port/tests/device/test_device.cpp`

**Interfaces:**
- Consumes: Task 1's entry in `edits.py` (the new entries follow it); `arena_spec`, `budget_line`, `BudgetEntry{name, kind, bytes, why}`, `FakeMemory::cdram_left`.
- Produces: `jet2gxm::kRingMemory` (`MemoryKind`), `jet2gxm::kSpareDepthBytes`; `kGeometryArenaBytes = 8u << 20`, `kGeometryOverflowSegments = 3`.

- [ ] **Step 1: Write the failing tests**

**Create** `jet2/port/tests/build/test_log_format_edits.py`:

```python
#!/usr/bin/env python3
"""build/edits.py's edit of Jet2's frame statistics line in host/device.cpp: the Vita's printf knows no %zu.

    python3 jet2/port/tests/build/test_log_format_edits.py

JET2 names the Jet2 clone (only read); without it the test is skipped.
"""
import os
import sys
import unittest
from pathlib import Path

sys.dont_write_bytecode = True   # nothing of ours into the Jet2 clone or the source tree
BUILD = Path(__file__).resolve().parents[2] / 'build'
sys.path.insert(0, str(BUILD))
import edits  # noqa: E402

DEVICE = Path(os.environ.get('JET2', '/mnt/c/Users/jaylo/jsrf-ref/Jet2')) / 'host' / 'device.cpp'


@unittest.skipUnless(DEVICE.is_file(), 'no Jet2 clone at %s' % DEVICE)
class LogFormatEdits(unittest.TestCase):
    def test_the_frame_statistics_print_the_kept_megabytes(self):
        text = DEVICE.read_text(encoding='latin-1')
        for name, old, new, count, why in edits.BUILD_HOST_EDITS:
            if name != 'device.cpp':
                continue
            self.assertEqual(text.count(old), count, why)
            text = text.replace(old, new)
        self.assertNotIn('%zu MB kept', text)
        self.assertEqual(text.count('indices; %u MB kept",'), 1)
        self.assertEqual(text.count('(unsigned)(GeometryKept() >> 20));'), 1)


if __name__ == '__main__':
    unittest.main()
```

**Edit** `jet2/port/tests/mem/test_memory.cpp` (the old text occurs 1 time):

```cpp
    // parameter 16 + rings 0.5+4+4+0.25 + patcher 1+2+4 + display 6 + targets 24 + textures 48 = 109.75 MiB
    CHECK(totals.cdram == 115081216u);
```

with:

```cpp
    // parameter 16 + patcher 1+2+4 + display 6 + targets 24 + textures 48 + geometry 8 + spare depth 2.5 = 111.5 MiB
    CHECK(totals.cdram == 116916224u);
    for (const BudgetEntry& entry : budget)
        if (entry.name.find("ring") != std::string::npos) CHECK(entry.kind == kRingMemory);
```

**Edit** `jet2/port/tests/mem/test_memory.cpp` (the old text occurs 1 time):

```cpp
    CHECK(geometry_arena_spec().primary_kind == MemoryKind::UncachedMain);
```

with:

```cpp
    CHECK(geometry_arena_spec().primary_kind == MemoryKind::Cdram);
    CHECK(geometry_arena_spec().primary_bytes == (8u << 20));
    CHECK(geometry_arena_spec().primary_bytes + kGeometryOverflowSegments * kGeometryOverflowSegmentBytes == (32u << 20));
```

**Append** to the end of `jet2/port/tests/sink/test_sink.cpp`:

```cpp

TEST_CASE("a depth-less scene larger than the screen takes main memory for its depth when video memory is full") {
    Rig rig;
    gpu::Texture big;
    rig.create_target(big, 1024, 1024);
    rig.memory.cdram_left = 0;
    fake_gxm::clear_log();
    rig.submit(rig.draw(&big, nullptr));
    CHECK(fake_gxm::lines("begin_scene").size() == 1);
    CHECK(rig.sink->stats().errors == 0);
}
```

**Append** to the end of `jet2/port/tests/device/test_device.cpp`:

```cpp

TEST_CASE("device: the boot log says where the geometry pool is") {
    Harness h;
    const auto& lines = log_lines();
    CHECK(std::find(lines.begin(), lines.end(), "gxm memory: gxm-geometry cdram 8388608") != lines.end());
}
```

- [ ] **Step 2: Run them and see them fail**

Run: `wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && python3 jet2/port/tests/build/test_log_format_edits.py; bash jet2/port/tests/mem/run.sh; bash jet2/port/tests/sink/run.sh -tc='a depth-less*'; bash jet2/port/tests/device/run.sh"`
Expected: the build test fails (`%zu MB kept` still there); the mem tests do not compile (`kRingMemory` is not declared); the sink case fails (no `begin_scene`, one error); the device case fails (no such line).

- [ ] **Step 3: Implement**

The log format. **Edit** `jet2/port/build/edits.py` (the old text occurs 1 time, after Task 1):

```python
     '#endif\n', 1, 'the front buffer gets no copy: nothing reads its pixels'),
]
```

with:

```python
     '#endif\n', 1, 'the front buffer gets no copy: nothing reads its pixels'),
    # --- the frame statistics ---
    ('device.cpp', 'indices; %zu MB kept",', 'indices; %u MB kept",', 1, "the Vita's printf knows no %zu"),
    ('device.cpp', 'GeometryKept() >> 20);', '(unsigned)(GeometryKept() >> 20));', 1, 'the argument of that %u'),
]
```

The sizes. **Edit** `jet2/port/gxm/memory.h` (the old text occurs 1 time):

```cpp
constexpr uint32_t kGeometryArenaBytes = 16u << 20;
constexpr uint32_t kGeometryOverflowSegmentBytes = 8u << 20;
constexpr uint32_t kGeometryOverflowSegments = 2;
```

with:

```cpp
// The kept geometry's first block is in CDRAM, where the GPU reads it faster and slows the CPU less (spike S6,
// docs/superpowers/notes/2026-10-17-m17-gxm-spikes.md, table (a)); 8 MiB is what the CDRAM budget leaves for it. The
// overflow segments stay in uncached main memory, and three of them keep the pool at 32 MiB, which Jet2's device.cpp is
// told (device/device_patches.py: with more than 24 MiB of kept geometry it throws unused entries away sooner).
constexpr uint32_t kGeometryArenaBytes = 8u << 20;
constexpr uint32_t kGeometryOverflowSegmentBytes = 8u << 20;
constexpr uint32_t kGeometryOverflowSegments = 3;
// libgxm writes the context's four rings on the CPU for every draw and scene, so they are in uncached main memory and
// not in video memory, which the CPU is slow to reach (our GPU checklist, "Placement").
constexpr MemoryKind kRingMemory = MemoryKind::UncachedMain;
// The depth buffer of scenes without one (sink_resources.cpp SpareDepth): 960x544 in DF32 and S8 is 2,611,200 bytes.
constexpr uint32_t kSpareDepthBytes = 960u * 544u * 5u;
```

**Edit** `jet2/port/gxm/memory.h` (the old text occurs 1 time):

```cpp
// The arenas of the budget: textures and targets in CDRAM, geometry in uncached main memory, each with the budget's
// overflow segments. Textures and geometry are mapped read-only; targets read-write.
```

with:

```cpp
// The arenas of the budget: textures, targets and geometry in CDRAM, each with the budget's overflow segments in
// uncached main memory. Textures and geometry are mapped read-only; targets read-write.
```

**Edit** `jet2/port/gxm/memory.cpp` (the old text occurs 1 time):

```cpp
    add("vdm-ring", MemoryKind::Cdram, kVdmRingBytes, "context ring, M17's validated size");
    add("vertex-ring", MemoryKind::Cdram, kVertexRingBytes, "context ring, M17's validated size");
    add("fragment-ring", MemoryKind::Cdram, kFragmentRingBytes, "context ring, M17's validated size");
    add("fragment-usse-ring", MemoryKind::Cdram, kFragmentUsseRingBytes, "context ring, M17's validated size");
```

with:

```cpp
    add("vdm-ring", kRingMemory, kVdmRingBytes, "context ring, M17's validated size");
    add("vertex-ring", kRingMemory, kVertexRingBytes, "context ring, M17's validated size");
    add("fragment-ring", kRingMemory, kFragmentRingBytes, "context ring, M17's validated size");
    add("fragment-usse-ring", kRingMemory, kFragmentUsseRingBytes, "context ring, M17's validated size");
```

**Edit** `jet2/port/gxm/memory.cpp` (the old text occurs 1 time):

```cpp
    add("textures", MemoryKind::Cdram, kTextureArenaBytes,
        "what the other CDRAM pools leave (the design asked 64 MiB; M17 used 24)");
```

with:

```cpp
    add("textures", MemoryKind::Cdram, kTextureArenaBytes,
        "what the other CDRAM pools leave (the design asked 64 MiB; M17 used 24)");
    add("geometry", MemoryKind::Cdram, kGeometryArenaBytes, "kept vertex and index buffers (CreateGeometry)");
    add("spare-depth", MemoryKind::Cdram, kSpareDepthBytes, "the depth buffer of scenes without one (SpareDepth)");
```

**Edit** `jet2/port/gxm/memory.cpp` (the old text occurs 1 time):

```cpp
    add("geometry", MemoryKind::UncachedMain, kGeometryArenaBytes, "kept vertex and index buffers (CreateGeometry)");
```

with nothing (delete the line).

**Edit** `jet2/port/gxm/memory.cpp` (the old text occurs 1 time):

```cpp
    return arena_spec("gxm-geometry", MemoryKind::UncachedMain, kGeometryArenaBytes, kGeometryOverflowSegmentBytes,
```

with:

```cpp
    return arena_spec("gxm-geometry", MemoryKind::Cdram, kGeometryArenaBytes, kGeometryOverflowSegmentBytes,
```

**Edit** `jet2/port/gxm/context_vita.h` (the old text occurs 1 time):

```cpp
    // libgxm writes the four rings on the CPU for every draw and scene, so they are in uncached main memory and not in
    // video memory, which the CPU is slow to reach (our GPU checklist, "Placement"). The budget's table says CDRAM, as
    // M17 had them; set it to Cdram to compare on the device.
    jet2gxm::MemoryKind ring_memory = jet2gxm::MemoryKind::UncachedMain;
```

with:

```cpp
    // Where the four rings are; the reason, and the budget's entries, are with kRingMemory (memory.h). Set Cdram to
    // compare on the device.
    jet2gxm::MemoryKind ring_memory = jet2gxm::kRingMemory;
```

**Edit** `jet2/port/gxm/sink_resources.cpp` (the old text occurs 1 time):

```cpp
    jet2gxm::MemoryBlock block;
    if (!memory_.map_block("gxm-spare-depth", jet2gxm::MemoryKind::Cdram, jet2gxm::MemoryAccess::ReadWrite,
                           jet2gxm::round_to_granule(layout.bytes, jet2gxm::MemoryKind::Cdram), block, err))
        return nullptr;
```

with:

```cpp
    jet2gxm::MemoryBlock block;
    const auto map = [&](jet2gxm::MemoryKind kind) {
        return memory_.map_block("gxm-spare-depth", kind, jet2gxm::MemoryAccess::ReadWrite,
                                 jet2gxm::round_to_granule(layout.bytes, kind), block, err);
    };
    // Video memory first. A depth-less target larger than the screen (the graffiti editor's 1024x1024) may not find room
    // there; this depth is never loaded or stored, so where it lies does not change the picture.
    if (!map(jet2gxm::MemoryKind::Cdram) && !map(jet2gxm::MemoryKind::UncachedMain)) return nullptr;
```

**Edit** `jet2/port/gxm/gpu_gxm.cpp` (the old text occurs 1 time):

```cpp
    i.slots = std::make_unique<jet2gxm::FrameSlots>(i.slot_block.base, i.options.slot_bytes);
```

with:

```cpp
    // Where each pool's first block is, in the boot log.
    for (const jet2gxm::ArenaSpec& spec :
         {jet2gxm::texture_arena_spec(), jet2gxm::geometry_arena_spec(), jet2gxm::target_arena_spec()})
        log(jet2gxm::budget_line({spec.name, spec.primary_kind, spec.primary_bytes, ""}));
    i.slots = std::make_unique<jet2gxm::FrameSlots>(i.slot_block.base, i.options.slot_bytes);
```

- [ ] **Step 4: Run the tests**

Run: `wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && python3 jet2/port/tests/build/test_log_format_edits.py && python3 jet2/port/tests/build/test_present_edits.py && bash jet2/port/tests/mem/run.sh && bash jet2/port/tests/sink/run.sh && bash jet2/port/tests/device/run.sh && bash jet2/port/tests/device_cost/run.sh"`
Expected: all pass, warning-free.

- [ ] **Step 5: Commit (two)**

```bash
git add jet2/port/build/edits.py jet2/port/tests/build/test_log_format_edits.py
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "jet2 port: the frame statistics print the kept megabytes on the Vita

Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>"
git add jet2/port/gxm/memory.h jet2/port/gxm/memory.cpp jet2/port/gxm/context_vita.h jet2/port/gxm/sink_resources.cpp jet2/port/gxm/gpu_gxm.cpp jet2/port/tests/mem/test_memory.cpp jet2/port/tests/sink/test_sink.cpp jet2/port/tests/device/test_device.cpp
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "jet2 gxm: kept geometry's first block in CDRAM; the budget table puts the rings where they are

Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>"
```

- [ ] **Step 6: Device check (main session only)**

Title; flyover window.
Confirmed when: the boot log has `gxm memory: gxm-geometry cdram 8388608` and no `gxm: geometry not kept`; the statistics line reads `N MB kept` with a number (compare with 8: above 8, one `gxm: a graphics memory block is added` line is expected and the excess is in uncached main); scene 0's vertex ms per thousand vertices falls (today 0.134 in the flyover, 0.127 in its heaviest second). If it does not move, revert the geometry arena and its budget entry (they cost 8 MiB of CDRAM margin) and keep the log fix, the rings' correction and the spare-depth fallback.

---

### Task 6: Census of the texture that keeps the most indices' alpha test (the note's section 3, item 1)

**Why:** A BGRA8 texture on unit 1 keeps the alpha test on about 200,000 of 262,000 indices (8,256 of its 65,536 texels are 0), and no coordinate box bounds its coordinates, with or without Task 2. Deciding whether a certificate is possible needs: which program pairs draw with it, their `c[98]` and `c[99]`, and where its alpha is 0. This task only measures.

**Files:**
- Modify: `jet2/port/gxm/draw_census.h`, `jet2/port/gxm/draw_census.cpp`, `jet2/port/gxm/gxm_sink.cpp` (`count_draw`)
- Test: `jet2/port/tests/sink/test_census.cpp`

**Interfaces:**
- Consumes: `CensusDraw` as Task 4 left it, `AlphaGrid` (`region.h`; Task 3 added `serial`), `gpu::Shader::coordinates`, `AlphaFormula::plain`, `gpu::Texture::alpha_grid`, `SinkDraw::vertex_constants`/`pixel_constants`.
- Produces: `DiscardFacts::compare`; `CensusDraw::{vertex_program, coordinate, plain, scale, has_constants, constants, has_grid, grid}`; the census lines below.

The census runs for one frame in five seconds, so this costs nothing otherwise. Vertex constants: Jet2's `shaders.cpp` writes `screen, screenView, depthRange, reverse, float4 defaults[16]` (20 float4) before `float4 c[]`, so `c[98]` is at byte 1888. Pixel constants: `alphaReference` at 320, `textureScale[4]` at 336.

- [ ] **Step 1: Write the failing test**

**Edit** `jet2/port/tests/sink/test_census.cpp` (the old text occurs 1 time):

```cpp
#include <string>
#include <vector>
```

with:

```cpp
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>
```

**Edit** `jet2/port/tests/sink/test_census.cpp` (the old text occurs 1 time):

```cpp
    CHECK(greater.greater);
    CHECK_FALSE(discard_facts("if (!(a >= r)) discard;").greater);
```

with:

```cpp
    CHECK(greater.greater);
    CHECK(std::string(greater.compare) == ">");
    CHECK_FALSE(discard_facts("if (!(a >= r)) discard;").greater);
    CHECK(std::string(discard_facts("if (!(a >= r)) discard;").compare) == ">=");
```

**Edit** `jet2/port/tests/sink/test_census.cpp` (the old text occurs 1 time):

```cpp
    cutout.discard = {kAlphaTest, true};
```

with:

```cpp
    cutout.discard.bits = kAlphaTest;
    cutout.discard.greater = true;
```

**Append** to the end of `jet2/port/tests/sink/test_census.cpp`:

```cpp

TEST_CASE("census: the texture with the most indices kept for its alpha is described per program pair") {
    int texture = 0;
    CensusDraw cut;
    cut.program = 0xA;
    cut.vertex_program = 0x1;
    cut.discard.bits = kAlphaTest;
    cut.discard.greater = true;
    std::strcpy(cut.discard.compare, ">");
    cut.decision = AlphaDecision::kKeptTexture;
    cut.texture = &texture;
    cut.plain = true;
    cut.scale[0] = 1.0f;
    cut.scale[1] = 0.5f;
    cut.has_constants = true;
    cut.constants[0][3] = 0.25f;
    cut.has_grid = true;
    std::memset(cut.grid.smallest, 255, sizeof cut.grid.smallest);
    cut.grid.smallest[1][2] = 0;
    cut.indices = 90;
    CensusDraw other = cut;
    other.program = 0xB;
    other.coordinate = 9;
    other.has_constants = false;
    other.indices = 30;
    DrawCensus census;
    census.add(other);
    census.add(cut);
    census.add(cut);
    std::vector<std::string> lines;
    census.report(
        [](void* context, const char* line) { static_cast<std::vector<std::string>*>(context)->push_back(line); },
        &lines, 1);
    const auto has = [&](const std::string& text) {
        return std::any_of(lines.begin(), lines.end(),
                           [&](const std::string& line) { return line.find(text) != std::string::npos; });
    };
    CHECK(has("(most indices kept for its alpha): 3 draws 210 indices, 2 program pairs"));
    CHECK(has("gxm census   pair vs 0000000000000001 ps 000000000000000a: 2 draws 180 indices; coordinates computed; "
              "keeps a > 0/255; scale 1 0.5"));
    CHECK(has("gxm census   pair constants: c98 0 0 0 0.25; c99 0 0 0 0"));
    CHECK(has("gxm census   pair vs 0000000000000001 ps 000000000000000b: 1 draws 30 indices; coordinates ATTR9; "
              "keeps a > 0/255; scale 1 0.5"));
    CHECK(has("gxm census   grid row  1: ff ff 00 ff ff ff ff ff ff ff ff ff ff ff ff ff"));
}
```

- [ ] **Step 2: Run it and see it fail**

Run: `wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && bash jet2/port/tests/sink/run.sh -tc='census:*'"`
Expected: does not compile (`compare`, `vertex_program`, `coordinate` ... are no members).

- [ ] **Step 3: Implement**

**Edit** `jet2/port/gxm/draw_census.h` (the old text occurs 1 time):

```cpp
#include <unordered_set>

#include "alpha.h"
```

with:

```cpp
#include <unordered_set>
#include <vector>

#include "alpha.h"
#include "region.h"
```

**Edit** `jet2/port/gxm/draw_census.h` (the old text occurs 1 time):

```cpp
    bool greater = false;   // the alpha test keeps a > r, the usual one
```

with:

```cpp
    bool greater = false;   // the alpha test keeps a > r, the usual one
    char compare[3] = {};   // the alpha test's comparison, ">" or ">="
```

**Edit** `jet2/port/gxm/draw_census.h` (the old text occurs 1 time):

```cpp
    uint32_t zero_first = 0, texels_first = 0, zero_rest = 0, texels_rest = 0;
};
```

with:

```cpp
    uint32_t zero_first = 0, texels_first = 0, zero_rest = 0, texels_rest = 0;
    // of the vertex program and that texture's unit, for the report of the texture that keeps the most
    uint64_t vertex_program = 0;
    int coordinate = -1;          // the attribute coordinate set `unit` is handed through from; -1: computed
    bool plain = false;           // the texture is read at that set as it is, times textureScale (alpha.h)
    float scale[2] = {};          // textureScale[unit].xy
    bool has_constants = false;
    float constants[2][4] = {};   // the vertex constants c[98] and c[99]
    bool has_grid = false;
    AlphaGrid grid{};             // the texture's smallest alpha in 16x16 cells (region.h)
};
```

**Edit** `jet2/port/gxm/draw_census.h` (the old text occurs 1 time):

```cpp
    struct Cutout {
        CensusDraw facts;
        uint32_t draws = 0, indices = 0, region = 0;
    };
```

with:

```cpp
    struct Pair {
        CensusDraw first;   // one of the pair's draws
        uint32_t draws = 0, indices = 0;
    };
    struct Cutout {
        CensusDraw facts;
        uint32_t draws = 0, indices = 0, region = 0;
        uint32_t kept_draws = 0, kept_indices = 0;   // of those, the ones drawn with their alpha test
        std::vector<Pair> pairs;                     // those by (vertex program, pixel program)
    };
    static void add_pair(Cutout& cutout, const CensusDraw& draw);
    // The texture with the most indices kept for its alpha: its program pairs and its alpha grid.
    void report_top(void (*log)(void* context, const char* line), void* context) const;
```

**Edit** `jet2/port/gxm/draw_census.cpp` (the old text occurs 1 time):

```cpp
        facts.greater = hlsl.compare(test + 8, 3, "> r") == 0;
```

with:

```cpp
        facts.greater = hlsl.compare(test + 8, 3, "> r") == 0;
        const size_t right = hlsl.find(" r", test + 8);   // after the comparison of "a > r" or "a >= r"
        if (right != std::string_view::npos && right - (test + 8) < sizeof facts.compare)
            hlsl.copy(facts.compare, right - (test + 8), test + 8);
```

**Edit** `jet2/port/gxm/draw_census.cpp` (the old text occurs 1 time):

```cpp
        cutout.indices += draw.indices;
    }
```

with:

```cpp
        cutout.indices += draw.indices;
        if (draw.decision != AlphaDecision::kRemovedRegion) add_pair(cutout, draw);
    }
```

**Edit** `jet2/port/gxm/draw_census.cpp` (the old text occurs 1 time):

```cpp
void DrawCensus::report(void (*log)(void* context, const char* line), void* context, uint32_t frame) {
```

with:

```cpp
void DrawCensus::add_pair(Cutout& cutout, const CensusDraw& draw) {
    ++cutout.kept_draws;
    cutout.kept_indices += draw.indices;
    for (Pair& pair : cutout.pairs) {
        if (pair.first.vertex_program != draw.vertex_program || pair.first.program != draw.program) continue;
        ++pair.draws;
        pair.indices += draw.indices;
        return;
    }
    cutout.pairs.push_back(Pair{draw, 1, draw.indices});
}

void DrawCensus::report_top(void (*log)(void* context, const char* line), void* context) const {
    const std::pair<const void* const, Cutout>* top = nullptr;
    for (const auto& entry : cutouts_)
        if (top == nullptr || entry.second.kept_indices > top->second.kept_indices) top = &entry;
    if (top == nullptr || top->second.kept_indices == 0) return;
    const Cutout& cutout = top->second;
    char line[400];
    std::snprintf(line, sizeof line,
                  "gxm census top texture %p (most indices kept for its alpha): %u draws %u indices, %u program pairs",
                  top->first, cutout.kept_draws, cutout.kept_indices, static_cast<unsigned>(cutout.pairs.size()));
    log(context, line);
    std::vector<Pair> pairs = cutout.pairs;
    std::sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) { return a.indices > b.indices; });
    for (const Pair& pair : pairs) {
        const CensusDraw& draw = pair.first;
        char coordinates[16] = "computed";
        if (draw.coordinate >= 0) std::snprintf(coordinates, sizeof coordinates, "ATTR%d", draw.coordinate);
        std::snprintf(line, sizeof line,
                      "gxm census   pair vs %016llx ps %016llx: %u draws %u indices; coordinates %s%s; keeps a %s %u/255; "
                      "scale %g %g",
                      static_cast<unsigned long long>(draw.vertex_program),
                      static_cast<unsigned long long>(draw.program), pair.draws, pair.indices, coordinates,
                      draw.plain ? "" : " (not sampled plainly)", draw.discard.compare, draw.alpha_reference,
                      draw.scale[0], draw.scale[1]);
        log(context, line);
        if (!draw.has_constants) continue;
        const float(&c)[2][4] = draw.constants;
        std::snprintf(line, sizeof line, "gxm census   pair constants: c98 %g %g %g %g; c99 %g %g %g %g", c[0][0],
                      c[0][1], c[0][2], c[0][3], c[1][0], c[1][1], c[1][2], c[1][3]);
        log(context, line);
    }
    const CensusDraw& first = pairs.front().first;
    if (!first.has_grid) {
        log(context, "gxm census   no alpha grid (not one level of BGRA8 or BC)");
        return;
    }
    for (uint32_t row = 0; row < AlphaGrid::kCells; ++row) {
        int used = std::snprintf(line, sizeof line, "gxm census   grid row %2u:", row);
        for (uint32_t column = 0; column < AlphaGrid::kCells; ++column)
            used += std::snprintf(line + used, sizeof line - used, " %02x", first.grid.smallest[row][column]);
        log(context, line);
    }
}

void DrawCensus::report(void (*log)(void* context, const char* line), void* context, uint32_t frame) {
```

**Edit** `jet2/port/gxm/draw_census.cpp` (the old text occurs 1 time):

```cpp
        }
    }
    DrawCensus next;
```

with:

```cpp
        }
        report_top(log, context);
    }
    DrawCensus next;
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
    seen.program = pixel.ref.hash;
```

with:

```cpp
    seen.program = pixel.ref.hash;
    seen.vertex_program = draw.vertex_shader->ref.hash;
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
        seen.unit = static_cast<uint32_t>(unit);
```

with:

```cpp
        seen.unit = static_cast<uint32_t>(unit);
        seen.coordinate = draw.vertex_shader->coordinates[unit];
        seen.plain = (pixel.formula.plain >> unit & 1) != 0;
        // A target's content changes under the game thread and it has no grid: only a texture's grid is read here.
        if (!texture->desc.target && texture->alpha_grid) {
            seen.has_grid = true;
            seen.grid = *texture->alpha_grid;
        }
        // PixelConstants.textureScale (Jet2 shaders.cpp), four float4 at byte 336
        constexpr uint32_t kTextureScale = 336;
        if (draw.pixel_constants != nullptr && draw.pixel_constant_bytes >= kTextureScale + 16 * (unit + 1u))
            std::memcpy(seen.scale, draw.pixel_constants + kTextureScale + 16 * unit, sizeof seen.scale);
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
    seen.decision = static_cast<AlphaDecision>(draw.alpha);
```

with:

```cpp
    // The vertex constants c[98] and c[99]: Jet2's shaders.cpp puts c[] after 20 float4 of its own (VertexHeader).
    constexpr uint32_t kConstant98 = (20 + 98) * 16;
    if (draw.vertex_constants != nullptr && draw.vertex_constant_bytes >= kConstant98 + sizeof seen.constants) {
        std::memcpy(seen.constants, draw.vertex_constants + kConstant98, sizeof seen.constants);
        seen.has_constants = true;
    }
    seen.decision = static_cast<AlphaDecision>(draw.alpha);
```

- [ ] **Step 4: Run the tests**

Run: `wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && bash jet2/port/tests/sink/run.sh && bash jet2/port/tests/device/run.sh"`
Expected: all pass, warning-free (the existing census case still has its 4 lines: it has no texture, so no top report).

- [ ] **Step 5: Commit**

```bash
git add jet2/port/gxm/draw_census.h jet2/port/gxm/draw_census.cpp jet2/port/gxm/gxm_sink.cpp jet2/port/tests/sink/test_census.cpp
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "jet2 gxm: census of the texture that keeps the most indices' alpha test

Its program pairs, their c98 and c99, the alpha reference and its 16x16 alpha grid.

Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>"
```

- [ ] **Step 6: Device check (main session only)**

Run the title; read the `gxm census top texture` block of a flyover census frame (with Tasks 1 to 5 in place).
How to read it against a possible proof: in the census seen so far, the vertex program `05246bc9e7edcee5` computes this unit's coordinates as `u = a * c98.x + c98.y`, `v = b * c98.z + c98.w` with `a` and `b` computed per vertex (read the translated HLSL under `jet2.out\shaders\hlsl`; never copy it into the repository). A v-only certificate is possible for a pair if `c98.z == 0` (so `v = c98.w` for every vertex) and every grid row that `v * scale_y` can reach (CLAMP, plus one texel for bilinear) holds no cell at or below the reference in any of its 16 columns (for `>`: no cell `<= reference`; for `>=`: no cell `< reference`). Then the alpha test of those draws cannot fail whatever `u` is, and a later plan can certify them; if instead `c98.z != 0` or the reachable rows hold such cells, no box of this kind works and the finding is closed. Report the pairs, their constants, the grid and this verdict in the audit note.

---

### Task 7: Draw the back buffer straight into the display buffers at 1:1 (finding B5)

**Why:** `GxmSink::end_frame` draws the finished 960x544 back buffer a second time, 1:1, into the display buffer: the last scene of the frame (about 1.0 to 1.3 ms of fragment time). The largest change of this plan; do it last.

**How it works** (the resolved points; each names its place):

- (a) Which surface, sync and render target a back-buffer scene begins with (`begin_scene`): the display buffer being drawn (`Presenter::drawing()`: its `surface` and `sync`), the render target of the back buffer's size (960x544, as before) and the game's depth buffer. Colour surfaces swizzle on store only, so the same fragment programs draw into an A8B8G8R8 display buffer as into the ARGB target.
- When: only for a texture that the last `end_frame` showed at 1:1 (`picture_`) and only when the frame's **first** scene of it clears it whole (`SceneStart::colour_quad`), since the display buffer holds the picture of three frames ago. A frame that starts otherwise keeps today's path (the note's decision): it draws into the back buffer's own memory and is copied at the end.
- (b) What a draw or copy samples mid-frame (`view_of`): the display buffer that holds the picture's pixels, through a linear `U8U8U8U8_ABGR` texture of it (`texture_init_display`, stride 960), or the back buffer's own words when its memory holds them. A draw never samples the target it draws (Jet2 copies first: `device.cpp`, `copyTo`), and a scene sampling the drawn buffer comes after the scene that wrote it (scenes run in submission order, guide line 580).
- (c) The frame's notification (`end_frame`): when the frame's picture is already in this display buffer, the last scene of the frame carries `done`, whatever it draws (scenes run in order); if no scene is open, an empty scene of the picture carries it. Otherwise the display scene carries it, as today.
- (d) A frame that does not start with a full clear (`begin_scene`, `home_`): the picture's pixels are in a display buffer after an in-place frame; the first scene draws them back from there (an opaque full-screen blit, first in the scene) before anything else, into the back buffer's own memory. The same rule runs when the frame shows something else (`return_to_memory`).
- (e) Screenshots and the check: `write_shot` already reads `presenter_.drawing().pixels`, which is the picture either way. The check's second drawing (`keep_alpha_test(true)`, `Player::shoot`) starts from the state saved at the last `present` (`frame_start_*`), so it restores from the same buffer as the first. `GxmSink::read` of a picture in a display buffer copies from it, swapping red and blue.
- (f) `pad_heartbeat`, `presenter_.mark_drawn()` stay at the end of `end_frame`; the scene count is `scenes_.take_count()` plus 1 only when there is a display scene.

**Files:**
- Modify: `jet2/port/gxm/present.h`, `gxm_calls.h`, `targets_vita.h`, `targets_vita.cpp`, `gxm_sink.h`, `gxm_sink.cpp`
- Test: `jet2/port/tests/sink/fake_gxm.cpp`, `sink_rig.h`, `test_sink.cpp`

**Interfaces:**
- Consumes: `Presenter`, `Scenes`/`SceneStart`, `Quads::blit`, `BlitSource`, `picture_rect`, `TextureEntry`, `SinkConfig::display[i].pixels`; `GxmSink::keep_alpha_test` as Task 4 left it.
- Produces: `uint32_t Presenter::drawing_index() const`; `calls::texture_init_display(TextureWords*, const void* pixels, uint32_t width, uint32_t height)`; `jet2gxm::init_display_texture`; in the sink `view_of`, `blit_whole`, `return_to_memory`, `draw_display_scene`, `end_scene(const Notification* = nullptr)`.

- [ ] **Step 1: Write the failing test**

**Edit** `jet2/port/tests/sink/fake_gxm.cpp` (the old text occurs 1 time):

```cpp
    uint32_t next_colour = 0, next_depth = 0, next_texture = 0;
```

with:

```cpp
    uint32_t next_colour = 0, next_depth = 0, next_texture = 0;
    uint32_t next_display = 200;   // the display buffers' textures are t201 to t203
```

**Edit** `jet2/port/tests/sink/fake_gxm.cpp` (the old text occurs 1 time):

```cpp
bool colour_surface_init(ColourSurface* out, const jet2gxm::ColourLayout& layout, uint8_t* memory) {
```

with:

```cpp
bool texture_init_display(TextureWords* out, const void* pixels, uint32_t, uint32_t) {
    *out = {{++state().next_display, 0, 0, 0}};
    add("texture_init_display t%u %s", out->words[0], fake_gxm::where(pixels).c_str());
    return true;
}
bool colour_surface_init(ColourSurface* out, const jet2gxm::ColourLayout& layout, uint8_t* memory) {
```

**Edit** `jet2/port/tests/sink/sink_rig.h` (the old text occurs 1 time):

```cpp
            fake_gxm::name_region(display_pixels[i], sizeof display_pixels[i], "display" + std::to_string(i));
            config.display[i] = {&display_surfaces[i], fake_gxm::sync_object(i), display_pixels[i]};
```

with:

```cpp
            fake_gxm::name_region(display_pixels[i].data(), display_pixels[i].size(), "display" + std::to_string(i));
            config.display[i] = {&display_surfaces[i], fake_gxm::sync_object(i), display_pixels[i].data()};
```

**Edit** `jet2/port/tests/sink/sink_rig.h` (the old text occurs 1 time):

```cpp
    uint8_t display_pixels[3][64] = {};
```

with:

```cpp
    // Whole 960x544 buffers: the sink reads a picture it has drawn straight into one.
    std::vector<uint8_t> display_pixels[3] = {std::vector<uint8_t>(960 * 544 * 4), std::vector<uint8_t>(960 * 544 * 4),
                                              std::vector<uint8_t>(960 * 544 * 4)};
```

**Append** to the end of `jet2/port/tests/sink/test_sink.cpp`:

```cpp

namespace {

// The back buffer at the display's size, as the title's.
struct DisplayTargets {
    gpu::Texture colour, depth;
    explicit DisplayTargets(Rig& rig) {
        rig.create_target(colour, 960, 544);                       // c1, t3
        rig.create_target(depth, 960, 544, gpu::FORMAT_DEPTH);     // d2
        fake_gxm::clear_log();
    }
    // A frame: the back buffer cleared (unless `clear` is false), one draw, the end and the present.
    void frame(Rig& rig, bool clear = true) {
        if (clear) rig.clear_colour(colour);
        rig.submit(rig.draw(&colour, &depth));
        rig.end_frame(colour, 960, 544);
    }
};

}  // namespace

TEST_CASE("a back buffer at the display's size that a frame clears is drawn straight into the display buffer") {
    Rig rig;
    DisplayTargets back(rig);
    back.frame(rig);   // the first frame is copied: the sink has not shown this picture before
    fake_gxm::clear_log();
    back.frame(rig);
    CHECK(fake_gxm::lines("begin_scene") == Lines{"begin_scene 960x544 colour=c101 depth=d2 sync=sync1"});
    CHECK(fake_gxm::lines("end_scene") == Lines{"end_scene - fragment=2"});
    CHECK(fake_gxm::lines("draw").size() == 2);   // the clear and the game's draw, no copy
    CHECK(fake_gxm::lines("heartbeat") == Lines{"heartbeat c101 sync1"});
    CHECK(fake_gxm::lines("queue") == Lines{"queue sync0 sync1 display1+0 vsync=1"});
    CHECK(rig.sink->last_frame().scenes == 1);
}

TEST_CASE("a frame that does not clear the back buffer draws into its memory and gets the last picture first") {
    Rig rig;
    DisplayTargets back(rig);
    back.frame(rig);
    back.frame(rig);   // the picture is in display buffer 1
    fake_gxm::clear_log();
    back.frame(rig, false);
    CHECK(fake_gxm::lines("begin_scene") == Lines{"begin_scene 960x544 colour=c1 depth=d2 sync=none",
                                                  "begin_scene 960x544 colour=c102 depth=d1 sync=sync2"});
    CHECK(fake_gxm::lines("tex 0 t202").size() == 1);   // the picture comes back from display buffer 1
    CHECK(fake_gxm::lines("draw").size() == 3);         // the restore, the game's draw, the copy
    CHECK(rig.sink->last_frame().scenes == 2);
}

TEST_CASE("copies and reads of a back buffer drawn into the display buffer see its pixels") {
    Rig rig;
    DisplayTargets back(rig);
    gpu::Texture copy;
    rig.create_target(copy, 960, 544);   // c2
    back.frame(rig);
    fake_gxm::clear_log();
    rig.clear_colour(back.colour);
    rig.submit(rig.draw(&back.colour, &back.depth));   // in place, display buffer 1
    rig.recorder.copy(&copy, &back.colour);
    rig.play();
    CHECK(fake_gxm::lines("tex 0 t202").size() == 1);
    rig.display_pixels[1][0] = 10;   // red of the first pixel: display buffers are A8B8G8R8
    rig.display_pixels[1][2] = 30;   // blue
    std::vector<uint8_t> pixels;
    uint32_t width = 0, height = 0;
    CHECK(rig.sink->read(&back.colour, pixels, width, height));
    REQUIRE(pixels.size() == 960u * 544u * 4u);
    CHECK(pixels[0] == 30);   // blue, green, red, alpha, as gpu.h Read gives them
    CHECK(pixels[2] == 10);
}

TEST_CASE("showing something else gives the back buffer its pixels back first") {
    Rig rig;
    DisplayTargets back(rig);
    gpu::Texture small;
    rig.create_target(small, 640, 480);   // c2
    back.frame(rig);
    back.frame(rig);
    fake_gxm::clear_log();
    rig.clear_colour(small);
    rig.end_frame(small, 640, 480);
    CHECK(fake_gxm::lines("begin_scene") == Lines{"begin_scene 960x544 colour=c1 depth=d1 sync=none",
                                                  "begin_scene 640x480 colour=c2 depth=d1 sync=none",
                                                  "begin_scene 960x544 colour=c102 depth=d1 sync=sync2"});
    CHECK(fake_gxm::lines("tex 0 t202").size() == 1);
}

TEST_CASE("the frame check's second drawing starts from the same picture as the first") {
    Rig rig;
    DisplayTargets back(rig);
    back.frame(rig);
    back.frame(rig);   // the picture is in display buffer 1
    fake_gxm::clear_log();
    rig.submit(rig.draw(&back.colour, &back.depth));   // no clear: drawn into the back buffer's own memory
    rig.recorder.end_frame(&back.colour, 960, 544);
    rig.play();
    rig.sink->keep_alpha_test(true);
    rig.submit(rig.draw(&back.colour, &back.depth));
    rig.recorder.end_frame(&back.colour, 960, 544);
    rig.play();
    rig.sink->keep_alpha_test(false);
    CHECK(fake_gxm::lines("tex 0 t202").size() == 2);   // both drawings restore from display buffer 1
}
```

- [ ] **Step 2: Run it and see it fail**

Run: `wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && bash jet2/port/tests/sink/run.sh"`
Expected: it compiles (the fake's `texture_init_display` needs no declaration yet) and the new cases FAIL: every frame still draws a display scene, so the first case sees two `begin_scene` lines.

- [ ] **Step 3: Implement**

**Edit** `jet2/port/gxm/present.h` (the old text occurs 1 time):

```cpp
    const DisplayBuffer& drawing() const { return buffers_[back_]; }
```

with:

```cpp
    const DisplayBuffer& drawing() const { return buffers_[back_]; }
    uint32_t drawing_index() const { return back_; }   // which of the three that is
```

**Edit** `jet2/port/gxm/gxm_calls.h` (the old text occurs 1 time):

```cpp
inline bool texture_init_target(TextureWords* out, const jet2gxm::ColourLayout& layout, const uint8_t* memory) {
    std::string err;
    return jet2gxm::init_target_texture(*out, layout, memory, err);
}
```

with:

```cpp
inline bool texture_init_target(TextureWords* out, const jet2gxm::ColourLayout& layout, const uint8_t* memory) {
    std::string err;
    return jet2gxm::init_target_texture(*out, layout, memory, err);
}
// A display buffer (A8B8G8R8, linear, its stride the width) as a texture.
inline bool texture_init_display(TextureWords* out, const void* pixels, uint32_t width, uint32_t height) {
    std::string err;
    return jet2gxm::init_display_texture(*out, static_cast<const uint8_t*>(pixels), width, height, err);
}
```

**Edit** `jet2/port/gxm/gxm_calls.h` (the old text occurs 1 time):

```cpp
bool texture_init_target(TextureWords* out, const jet2gxm::ColourLayout& layout, const uint8_t* memory);
void texture_set_filters(TextureWords* t, uint32_t min, uint32_t mag, uint32_t mip);
```

with:

```cpp
bool texture_init_target(TextureWords* out, const jet2gxm::ColourLayout& layout, const uint8_t* memory);
bool texture_init_display(TextureWords* out, const void* pixels, uint32_t width, uint32_t height);
void texture_set_filters(TextureWords* t, uint32_t min, uint32_t mag, uint32_t mip);
```

**Edit** `jet2/port/gxm/targets_vita.h` (the old text occurs 1 time):

```cpp
bool init_target_texture(SceGxmTexture& out, const ColourLayout& layout, const uint8_t* memory, std::string& err);
```

with:

```cpp
bool init_target_texture(SceGxmTexture& out, const ColourLayout& layout, const uint8_t* memory, std::string& err);
// A display buffer as a texture: linear A8B8G8R8 (context_vita.cpp create_display_buffers), whose implicit stride is
// the width rounded up to 8, which 960 is.
bool init_display_texture(SceGxmTexture& out, const uint8_t* pixels, uint32_t width, uint32_t height, std::string& err);
```

**Edit** `jet2/port/gxm/targets_vita.cpp` (the old text occurs 1 time):

```cpp
bool init_depth_surface(SceGxmDepthStencilSurface& out, const DepthLayout& layout, uint8_t* memory, std::string& err) {
```

with:

```cpp
bool init_display_texture(SceGxmTexture& out, const uint8_t* pixels, uint32_t width, uint32_t height, std::string& err) {
    const int status = sceGxmTextureInitLinear(&out, pixels, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, width, height, 1);
    if (status < 0) {
        err = code_text("sceGxmTextureInitLinear (display)", status);
        return false;
    }
    return true;
}

bool init_depth_surface(SceGxmDepthStencilSurface& out, const DepthLayout& layout, uint8_t* memory, std::string& err) {
```

**Edit** `jet2/port/gxm/gxm_sink.h` (the old text occurs 1 time):

```cpp
    void keep_alpha_test(bool keep) override {
        keep_alpha_test_ = keep;
        state_.allow_fragment_off(!keep);   // the check's second drawing runs every program
    }
```

with:

```cpp
    void keep_alpha_test(bool keep) override;
```

**Edit** `jet2/port/gxm/gxm_sink.h` (the old text occurs 1 time):

```cpp
    void end_scene();
```

with:

```cpp
    void end_scene(const Notification* own_fragment = nullptr);

    // The picture: the back buffer shown 1:1, which a frame that clears it whole draws straight into a display buffer.
    struct PictureView {
        const TextureWords* words;
        uint32_t identity;
        TextureShapeFacts facts;
    };
    // The texture that shows an entry's pixels: a display buffer's when the picture lives there.
    PictureView view_of(const TextureEntry& entry) const;
    // Draws a view over the whole open scene, pixel for pixel.
    void blit_whole(const PictureView& view);
    // Gives the picture's own memory its pixels back, when a display buffer holds them.
    void return_to_memory();
    // The scene that draws a picture into the display buffer (black around a smaller one), carrying `done`.
    bool draw_display_scene(TextureEntry* picture, uint32_t width, uint32_t height, const Notification& done);
```

**Edit** `jet2/port/gxm/gxm_sink.h` (the old text occurs 1 time):

```cpp
    uint32_t width_ = 0, height_ = 0;  // of the open scene
```

with:

```cpp
    uint32_t width_ = 0, height_ = 0;  // of the open scene

    TextureEntry* picture_ = nullptr;   // the back buffer shown 1:1 by the last end_frame, or null
    int32_t home_ = -1;                 // the display buffer that holds its pixels; -1: its own memory does
    bool picture_used_ = false;         // this frame has begun a scene of it
    bool in_place_ = false;             // this frame draws it into the display buffer
    // picture_ and home_ as the frame began, for the check's second drawing (keep_alpha_test).
    TextureEntry* frame_start_picture_ = nullptr;
    int32_t frame_start_home_ = -1;
    TextureWords display_words_[kDisplayBuffers] = {};
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
constexpr uint32_t kWhite2d = 1, kWhiteCube = 2;   // identities of the sink's own textures
```

with:

```cpp
constexpr uint32_t kWhite2d = 1, kWhiteCube = 2;   // identities of the sink's own textures
constexpr uint32_t kDisplayIdentity = 4;           // 4 to 6: the display buffers as textures

// Whether a picture shown at width x height is the display buffer pixel for pixel.
bool one_to_one(const TextureEntry& picture, uint32_t width, uint32_t height) {
    return picture.format == gpu::FORMAT_BGRA8 && picture.width == kDisplayWidth && picture.height == kDisplayHeight &&
           width == kDisplayWidth && height == kDisplayHeight;
}
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
    if (!memory_.init(err) || spare_depth_.get(kDisplayWidth, kDisplayHeight, err) == nullptr) return false;
```

with:

```cpp
    if (!memory_.init(err) || spare_depth_.get(kDisplayWidth, kDisplayHeight, err) == nullptr) return false;
    for (uint32_t i = 0; i < kDisplayBuffers; ++i)
        if (!calls::texture_init_display(&display_words_[i], config_.display[i].pixels, kDisplayWidth,
                                         kDisplayHeight)) {
            err = "gxm: cannot make a texture of a display buffer";
            return false;
        }
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
    if (scenes_.open() && (entry == colour_ || entry == depth_)) end_scene();
    textures_.release(*texture);
```

with:

```cpp
    if (scenes_.open() && (entry == colour_ || entry == depth_)) end_scene();
    // A later texture may get the same entry's address: forget what is remembered of this one.
    if (entry == picture_) {
        picture_ = nullptr;
        home_ = -1;
    }
    if (entry == frame_start_picture_) {
        frame_start_picture_ = nullptr;
        frame_start_home_ = -1;
    }
    textures_.release(*texture);
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
    calls::depth_surface_set(surface, start.load, start.store, start.background_depth, start.background_stencil);
    check(calls::begin_scene(config_.context, target, nullptr,
                             colour != nullptr ? &colour->colour_surface : nullptr, surface));
```

with:

```cpp
    const bool picture = colour != nullptr && colour == picture_;
    // The frame draws the picture straight into the display buffer only when its first scene clears it whole: the
    // buffer still holds the picture of three frames ago (the display buffers rotate).
    if (picture && !picture_used_) {
        picture_used_ = true;
        in_place_ = start.colour_quad;
    }
    const bool to_display = picture && in_place_;
    calls::depth_surface_set(surface, start.load, start.store, start.background_depth, start.background_stencil);
    check(calls::begin_scene(config_.context, target, to_display ? presenter_.drawing().sync : nullptr,
                             to_display ? presenter_.drawing().surface
                                        : colour != nullptr ? &colour->colour_surface : nullptr,
                             surface));
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
    scene_info_.depth_clear = start.depth_quad || start.stencil_quad;
```

with:

```cpp
    scene_info_.depth_clear = start.depth_quad || start.stencil_quad;
    scene_info_.display = to_display;
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
    height_ = sized->height;

    if (start.colour_quad || start.depth_quad || start.stencil_quad) {
```

with:

```cpp
    height_ = sized->height;

    if (picture) {
        const int32_t drawn = to_display ? static_cast<int32_t>(presenter_.drawing_index()) : -1;
        // The pixels are in a display buffer other than the one drawn: they come first, unless the scene clears.
        if (home_ >= 0 && home_ != drawn && !start.colour_quad) blit_whole(view_of(*colour));
        home_ = drawn;
    }
    if (start.colour_quad || start.depth_quad || start.stencil_quad) {
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
void GxmSink::end_scene() {
    if (!scenes_.open()) return;
    Timed timed(current_frame_.scene_us);
    finish_scene(nullptr);
    scenes_.end();
    colour_ = depth_ = nullptr;
}
```

with:

```cpp
void GxmSink::end_scene(const Notification* own_fragment) {
    if (!scenes_.open()) return;
    Timed timed(current_frame_.scene_us);
    finish_scene(own_fragment);
    scenes_.end();
    colour_ = depth_ = nullptr;
}

GxmSink::PictureView GxmSink::view_of(const TextureEntry& entry) const {
    if (&entry == picture_ && home_ >= 0)
        return {&display_words_[home_], kDisplayIdentity + static_cast<uint32_t>(home_), entry.facts};
    return {&entry.words, entry.identity, entry.facts};
}

void GxmSink::blit_whole(const PictureView& view) {
    BlitSource blit;
    blit.words = view.words;
    blit.identity = view.identity;
    blit.facts = view.facts;
    if (!quads_.blit(width_, height_, {0, 0, static_cast<float>(width_), static_cast<float>(height_)}, {0, 0, 1, 1},
                     blit, depth_ != nullptr, stats_.gaps))
        ++stats_.errors;
}

void GxmSink::return_to_memory() {
    if (picture_ == nullptr || home_ < 0) return;
    end_scene();
    picture_used_ = true;   // a scene of its own memory, not of the display buffer
    in_place_ = false;
    if (begin_scene(picture_, nullptr)) end_scene();
}
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
    BlitSource blit;
    blit.words = &source->words;
    blit.identity = source->identity;
    blit.facts = source->facts;
    const QuadRect rect{0, 0, static_cast<float>(width), static_cast<float>(height)};
```

with:

```cpp
    const PictureView view = view_of(*source);
    BlitSource blit;
    blit.words = view.words;
    blit.identity = view.identity;
    blit.facts = view.facts;
    const QuadRect rect{0, 0, static_cast<float>(width), static_cast<float>(height)};
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
    jet2gxm::read_colour(entry->texture->target->colour, entry->texture->target->memory.data, pixels);
```

with:

```cpp
    if (entry == picture_ && home_ >= 0) {
        // Display buffers hold red, green, blue, alpha; Read gives blue, green, red, alpha (gpu.h).
        const auto* from = static_cast<const uint8_t*>(config_.display[home_].pixels);
        pixels.resize(size_t(kDisplayWidth) * kDisplayHeight * 4);
        for (size_t at = 0; at < pixels.size(); at += 4) {
            pixels[at] = from[at + 2];
            pixels[at + 1] = from[at + 1];
            pixels[at + 2] = from[at];
            pixels[at + 3] = from[at + 3];
        }
    } else {
        jet2gxm::read_colour(entry->texture->target->colour, entry->texture->target->memory.data, pixels);
    }
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
        bindings_.texture(config_.context, unit, texture->identity, texture->words, texture->facts,
                          *draw.samplers[unit], stats_.gaps);
```

with:

```cpp
        const PictureView view = view_of(*texture);
        bindings_.texture(config_.context, unit, view.identity, *view.words, view.facts, *draw.samplers[unit],
                          stats_.gaps);
```

**Edit** `jet2/port/gxm/gxm_sink.cpp`: replace the whole of `end_frame`, from `void GxmSink::end_frame(gpu::Texture* back, uint32_t width, uint32_t height, uint32_t frame) {` (occurs 1 time) up to and excluding `// Every presented frame is completed, in order: the counter covers the older ones (gpu_progress.h).` (occurs 1 time), with:

```cpp
bool GxmSink::draw_display_scene(TextureEntry* picture, uint32_t width, uint32_t height, const Notification& done) {
    Timed timed(current_frame_.scene_us);
    GxmContext* context = config_.context;
    const DisplayBuffer& display = presenter_.drawing();
    RenderTarget* target = calls::render_target(config_.render_targets, kDisplayWidth, kDisplayHeight, 1);
    std::string error;
    DepthSurface* depth = spare_depth_.get(kDisplayWidth, kDisplayHeight, error);
    if (target == nullptr || depth == nullptr) {
        ++stats_.errors;
        return false;
    }
    calls::depth_surface_set(depth, false, false, 0.0f, 0);
    check(calls::begin_scene(context, target, display.sync, display.surface, depth));
    state_.scene_began(context);

    const PictureRect rect = picture_rect(width, height);
    if (!rect.covers_display) {
        ClearValues black;
        black.colour = true;
        black.rgba[3] = 1.0f;
        if (!quads_.clear(kDisplayWidth, kDisplayHeight, {0, 0, kDisplayWidth, kDisplayHeight}, black, false,
                          stats_.gaps))
            ++stats_.errors;
    }
    if (picture != nullptr) {
        const PictureView view = view_of(*picture);
        BlitSource blit;
        blit.words = view.words;
        blit.identity = view.identity;
        blit.facts = view.facts;
        // Scaled, and so filtered, only when the picture is not shown at its own size (gpu_vulkan.cpp EndFrame).
        blit.linear = rect.x1 - rect.x0 != static_cast<float>(picture->width) ||
                      rect.y1 - rect.y0 != static_cast<float>(picture->height);
        if (!quads_.blit(kDisplayWidth, kDisplayHeight, {rect.x0, rect.y0, rect.x1, rect.y1}, {0, 0, 1, 1}, blit,
                         false, stats_.gaps))
            ++stats_.errors;
    }

    scene_info_ = SceneInfo{};
    scene_info_.width = kDisplayWidth;
    scene_info_.height = kDisplayHeight;
    scene_info_.display = true;
    scene_info_.depth_clear = false;
    scene_info_.draws = picture != nullptr ? 1 : 0;
    finish_scene(&done);
    return true;
}

void GxmSink::end_frame(gpu::Texture* back, uint32_t width, uint32_t height, uint32_t frame) {
    TextureEntry* shown = TextureRecords::of(back);
    if (shown != nullptr && shown->kind != TextureEntry::Kind::Colour) shown = nullptr;
    const bool same = shown != nullptr && one_to_one(*shown, width, height);
    // The frame shows something else: the old picture's memory gets its pixels back and is forgotten.
    if (shown != picture_ || !same) {
        return_to_memory();
        picture_ = nullptr;
        home_ = -1;
    }
    if (shown != nullptr) materialise(*shown);

    const DisplayBuffer& display = presenter_.drawing();
    const auto drawn = static_cast<int32_t>(presenter_.drawing_index());
    const uint32_t word = frame % kNotificationWords;
    const Notification done{config_.notification_words + word, frame + 1};
    // Already drawn in this display buffer: the frame's end rides on its last scene, whatever that scene draws (scenes
    // run in the order they are submitted, Graphics Internals Guide line 580). Without an open scene an empty one of the
    // picture carries it.
    const bool in_place = same && shown == picture_ && home_ == drawn;
    if (in_place) {
        if (!scenes_.open() && !begin_scene(shown, nullptr)) return;
        end_scene(&done);
    } else {
        end_scene();
        if (!draw_display_scene(shown, width, height, done)) return;
    }
    scene_place_ = 0;
    if (census_frame_) census_.report(config_.log, config_.log_context, frame);
    // the next frame is counted every five seconds
    const uint64_t now_us = calls::now_us();
    census_frame_ = now_us - census_at_us_ >= 5000000;
    if (census_frame_) census_at_us_ = now_us;
    ended_[word] = frame;
    check(calls::pad_heartbeat(display.surface, display.sync));   // lets Razor find the frame's end
    presenter_.mark_drawn();
    current_frame_.scenes = scenes_.take_count() + (in_place ? 0 : 1);
    // What the next frame starts with. A picture that only a display buffer held is in this one now.
    if (home_ >= 0) home_ = drawn;
    picture_ = same ? shown : nullptr;
    picture_used_ = in_place_ = false;
}

void GxmSink::keep_alpha_test(bool keep) {
    keep_alpha_test_ = keep;
    state_.allow_fragment_off(!keep);   // the check's second drawing runs every program
    // The second drawing starts where the frame started: the same buffers hold the same pixels.
    if (keep) {
        picture_ = frame_start_picture_;
        home_ = frame_start_home_;
        picture_used_ = in_place_ = false;
    }
}

```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
    {
        Timed timed(current_frame_.queue_us);
        if (!presenter_.show()) ++stats_.errors;
    }
```

with:

```cpp
    {
        Timed timed(current_frame_.queue_us);
        if (!presenter_.show()) ++stats_.errors;
    }
    // What the frame check's second drawing starts from (keep_alpha_test).
    frame_start_picture_ = picture_;
    frame_start_home_ = home_;
```

- [ ] **Step 4: Run the tests**

Run: `wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && bash jet2/port/tests/sink/run.sh && bash jet2/port/tests/device/run.sh && bash jet2/port/tests/mem/run.sh"`
Expected: all pass, the Vita compile and link included; the existing frame tests (640x480 and the undrawn 960x544 one) pass unchanged.

- [ ] **Step 5: Commit**

```bash
git add jet2/port/gxm/present.h jet2/port/gxm/gxm_calls.h jet2/port/gxm/targets_vita.h jet2/port/gxm/targets_vita.cpp jet2/port/gxm/gxm_sink.h jet2/port/gxm/gxm_sink.cpp jet2/port/tests/sink/fake_gxm.cpp jet2/port/tests/sink/sink_rig.h jet2/port/tests/sink/test_sink.cpp
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "jet2 gxm: draw a cleared 1:1 back buffer straight into the display buffers

Frames that do not clear it keep the copying path; samples, copies and reads follow where the pixels are.

Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>"
```

- [ ] **Step 6: Device check (main session only)**

Title and a stage; flyover window, then the frame check (`--env JET2_GXM_DISCARD=check --shot-frames 2560,2640,2720,2800`) and `--shot-frames` images of the same frames on the baseline. One new cost to watch: the back buffer's first scene now waits on the display buffer's sync object until the display has let the buffer go (guide line 2162), where today only the final copy did; with three buffers it normally has.
Confirmed when: the scene lines go from 2 to 1 (from 3 before Task 1) and the first is labelled `display`; the sum of fragment ms per frame falls by about 1.0 to 1.3 ms; `queued to shown` does not rise (today 131 ms at 21 fps) and fps is not lower; no tearing or flicker by eye; every `frameN-rules.bmp` equals its `frameN-keep.bmp`, and the shots equal the baseline's by eye (menus, the title, a stage, the pause screen, which is drawn over the previous picture and so takes the copying path). A wrong picture means revert. If the lines are right but no time is gained, keep it only if nothing else moved; it is exact.

---

## Self-review

- **Coverage:** B1 Task 1, B3 Tasks 2 and 3 (skip, then memo), B2 Task 4, B4 Task 5 (with the `%zu` line), the unit-1 census Task 6, B5 Task 7. Each task ends with a device line naming today's value.
- **Anchors:** all the edits were applied in plan order to copies of the files of `bd5a6460` held in memory: each old text occurred the stated number of times at its turn, `end_frame`'s two bounding lines once each. Texts that an earlier task changes (Task 3's `bound_by_region` after Task 2, Task 4's `keep_alpha_test` replaced by Task 7, Task 5's `edits.py` entry after Task 1) quote the earlier task's new text. Nothing was compiled or run while writing the plan.
- **Names:** `RegionMemo`/`remembered_min_alpha` (Task 3); `colour_unused`, `set_fragment_off`, `allow_fragment_off`, `set_fragment_program_enable`, `fragment_off` (Task 4); `kRingMemory`, `kSpareDepthBytes` (Task 5); `Pair`, `add_pair`, `report_top` (Task 6); `picture_`, `home_`, `view_of`, `blit_whole`, `return_to_memory`, `draw_display_scene`, `drawing_index`, `texture_init_display`, `init_display_texture` (Task 7) are spelled the same in code and tests.
- **Printf:** no new `%zu` anywhere.
- **Open:** nothing is left to guess. Unknown savings: Tasks 2 and 3 (stay: exact and free).
