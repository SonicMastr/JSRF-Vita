# M30a: The Frame Digest And Every Tick Drawn — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Two device runs of the Jet2 port can be compared frame by frame: a log line a drawn frame with a hash of everything the device layer handed the renderer, and a switch that draws every tick so that a tick is a frame.

**Architecture:** A `gpu::Device` that wraps the real one (`DigestDevice`), forwards every call unchanged and hashes the arguments by content, never by pointer. `host/renderer.cpp` puts it round the renderer when `JET2_DIGEST` is set. One anchored edit makes `HostSkipDraw` never skip when `JET2_EVERY_TICK` is set.

**Tech Stack:** C++17 (clang for the Vita through `scripts/jet2_port_build.sh`, g++ for the PC tests), doctest, Python 3 for the patch lists. Jet2's `host/gpu.h` comes from the user's clone at build and test time.

**Spec:** `docs/superpowers/specs/2026-12-23-m30-device-thread-design.md`, section 4.

## Global Constraints

- Jet2 has no licence: copy nothing of it into the repository. Our files, anchored edits of our own text, and tests that read the user's clone (`JET2`, default `/mnt/c/Users/jaylo/jsrf-ref/Jet2`, never modified) only.
- With `JET2_DIGEST` and `JET2_EVERY_TICK` unset the build behaves exactly as before: no wrapper is made, and `HostSkipDraw` runs its original lines.
- No pointer value, address or time goes into a hash.
- PC tests build with `-Wall -Wextra -Werror` and pass; they build in the worktree's own `build/` folder, never in `/tmp`.
- One commit a task, message ending with `Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>`; `git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit`; never `git add -A`; LF line endings.
- No device, no `psp2ctrl`, no `psp2run`. No downloads or installs. No subagents. No advisor.

## File Structure

| File | Responsibility |
|---|---|
| `jet2/port/digest/hash64.h` (new) | a streaming 64-bit FNV-1a hash |
| `jet2/port/digest/digest_device.h`, `.cpp` (new) | `DigestDevice`: the wrapping `gpu::Device`, content ids, the frame's hash, the log line |
| `jet2/port/host/renderer.cpp` | puts the wrapper round the renderer when `JET2_DIGEST` is set |
| `jet2/port/build/units.py` | compiles the `digest` folder with the port's other files |
| `jet2/port/device/device_patches.py`, `hooks.h` | `JET2_EVERY_TICK`: the edit of `HostSkipDraw` and the switch it reads |
| `jet2/port/tests/digest/run.sh`, `doctest_main.cpp`, `fake_device.h`, `test_digest_device.cpp` (new) | the PC tests |
| `jet2/port/tests/device_cost/test_patched_device.py` | the text test of the `HostSkipDraw` edit |

---

### Task 1: `DigestDevice`

**Files:**
- Create: `jet2/port/digest/hash64.h`, `jet2/port/digest/digest_device.h`, `jet2/port/digest/digest_device.cpp`
- Create: `jet2/port/tests/digest/run.sh`, `doctest_main.cpp`, `fake_device.h`, `test_digest_device.cpp`

**Interfaces:**
- Consumes: Jet2's `host/gpu.h` (`gpu::Device`, `gpu::Draw`, `gpu::TextureDesc`, `gpu::SubData`, `gpu::State`, `gpu::Sampler`), read it in the clone before writing anything. The layout of a texture's data: `jet2/port/gxm/texture_data.h` (`jet2::gxm::texture_faces`, `texture_data_levels`, `texture_level`), which `pack_texture_data` in `texture_data.cpp` walks row by row; walk it the same way and do not write a second formula.
- Produces:

```cpp
// jet2/port/digest/hash64.h
namespace jet2::digest {
struct Hash64 {
    uint64_t value = 0xcbf29ce484222325ull;                 // FNV-1a's offset basis
    void bytes(const void * data, size_t count);            // value = (value ^ byte) * 0x100000001b3 for each byte
    template <typename T> void pod(const T & v) { bytes(&v, sizeof v); }   // T has no padding the caller did not zero
};
}

// jet2/port/digest/digest_device.h
namespace jet2::digest {
struct Window { unsigned long first = 0, last = 0; };       // ticks, both included
bool parse_window(const char * text, Window & out);         // "2400-3400"; false for anything else
using TickFn = std::function<unsigned long()>;
using LogFn = std::function<void(const std::string &)>;
// Takes over `inner` (deletes it in its destructor). Never null.
gpu::Device * wrap(gpu::Device * inner, Window window, TickFn tick, LogFn log);
}
```

**What the wrapper does (the whole specification):**

1. Every virtual of `gpu::Device` is forwarded to `inner` with the same arguments, and the result is returned unchanged. `Name()` returns the inner name.
2. Content ids, kept in three maps from the inner object's pointer to a `uint64_t`:
   - `CreateTexture(desc, initial)`: hash of `desc`'s fields one by one (width, height, depth, levels, format, kind, target, generateMips, samples; not the struct's bytes, which have padding) and, when `initial` is not null, of every face's every level in the order of `initial` (`texture_faces(desc) * texture_data_levels(desc)` entries): for each of the level's `depth` slices (`slicePitch` apart) the first `row_bytes` bytes of each of its `rows` rows (`rowPitch` apart), as `pack_texture_data` copies them. Bytes of a row beyond `row_bytes` are padding and are not hashed. When `initial` is null (a target): the fields and the count of textures created without data so far. A null result is returned and not kept.
   - `CreateShader(stage, source, attributes)`: hash of the stage, the source's bytes and the attributes.
   - `CreateGeometry(vertices, stride, vertexCount, indices, indexCount)`: hash of the three counts, `stride * vertexCount` vertex bytes and `4 * indexCount` index bytes.
   - `Release(texture)`, `Release(geometry)`: forwarded, and the id forgotten. The id of a null pointer is 0; the id of a pointer that is not in the map is 1 (it must not crash).
   - `gpu.h` lets other threads call `CreateShader`, so the three maps share one `std::mutex`, held only while a map is read or written (never across a call of `inner`).
3. The frame's hash starts fresh after each `Present()`. Each of these calls adds one tag byte and then its content, before or after forwarding (the order between calls is what matters):
   - `Submit(draw)` (tag 1): the ids of `colour`, `depth` and the four `textures`; for each stage whose texture is not null, the sampler's bytes; `viewport`; `scissor`; the ids of the two shaders; `state`'s bytes; `blendFactor`; `stencilRef`; `vertexConstantBytes` and that many bytes; `pixelConstantBytes` and that many bytes; the geometry's id; `stride`, `vertexCount`, `indexCount`; and, only when `geometry` is null, `stride * vertexCount` bytes at `vertices` (when not null) and `4 * indexCount` bytes at `indices` (when not null). Count the draw.
   - `ClearColour(target, rgba, rects, count)` (tag 2): the target's id, the four floats, `count`, and `count` rectangles when `rects` is not null.
   - `ClearDepth(target, depth, stencil, z, s)` (tag 3): the target's id and the four values.
   - `Copy(to, from)` (tag 4): the two ids.
   - `EndFrame(back, width, height)` (tag 5): the id and the two sizes.
   - `Read`, `SetHdr`, `SetHdrMetadata`, `SetVSync`, `Resize`, `Samples`, `ShaderCached`, `Name`: forwarded only.
4. `Present()`: forwards; then, if `tick()` is inside the window, logs exactly
   `digest tick <tick> frame <n> draws <d> hash <16 lower-case hex digits>` (`n` counts the `Present` calls from 1); then starts the next frame's hash and draw count.

- [ ] **Step 1: Write the fake and the failing tests**

`fake_device.h`: a `gpu::Device` that makes `gpu::Texture`, `gpu::Shader` and `gpu::Geometry` objects (define the three structs in the test with one `int` each, as the renderers do), records the name of each call in a `std::vector<std::string>`, and can be told to return null from the next create.

`test_digest_device.cpp`, one `TEST_CASE` each, with a tick the test sets and a log the test reads:

```cpp
// 1. "every call reaches the inner device with its arguments": call each virtual once; the fake's list names them in
//    order, and the create calls return the fake's objects.
// 2. "equal frames give equal lines": build the same frame twice (two textures with data, a target, two shaders, a
//    kept geometry, a draw with constants and sent vertices, a clear, a copy, EndFrame, Present) in two wrappers with
//    two fakes whose objects have different addresses: the two log lines are equal but for nothing.
// 3. "a line names the tick, the frame and the draws": tick 2500, the second Present, three draws:
//    the line starts with "digest tick 2500 frame 2 draws 3 hash ".
// 4. "outside the window nothing is logged": window 100-200, tick 99 and tick 201: no line; tick 100 and 200: a line.
// 5. One case for each hashed field, changing only that field between two otherwise equal frames and requiring
//    different hashes: a texel of a texture; a texture's width; a shader's source; a vertex of a kept geometry; an
//    index of a kept geometry; a state byte; a sampler byte of a stage with a texture; the viewport; the scissor; the
//    blend factor; the stencil reference; a vertex constant byte; a pixel constant byte; a sent vertex; a sent index;
//    a clear colour; a clear rectangle; the clear depth; which texture a copy reads; EndFrame's width.
// 6. "a sampler of a stage with no texture is not hashed": change it, equal hashes.
// 7. "the order of two draws matters": swap them, different hashes.
// 8. "a null create is passed on and not kept": the fake returns null, the wrapper returns null, a draw with a null
//    texture hashes as one without.
// 9. "a released object's id is forgotten": create, release, create another with other content at the same address
//    (the fake reuses the object): the draw hashes as the new content.
// 10. "parse_window": "2400-3400" gives 2400 and 3400; "", "abc", "5", "9-3" give false.
```

`run.sh`: as `jet2/port/tests/sink/run.sh` does it (read that file): `JET2` names the clone, `-isystem "$JET2/host" -isystem "$JET2/host/posix"` give `gpu.h` and its `<windows.h>`; build into `<worktree>/build/jet2-digest-tests`; compile `jet2/port/digest/*.cpp`, `jet2/port/gxm/texture_data.cpp` and the tests with `g++ -std=c++17 -O2 -Wall -Wextra -Werror`; run the binary; then compile `jet2/port/digest/*.cpp` for the Vita with the compiler and flags `tests/sink/run.sh` uses for the gxm sources (compile only). `SKIP` with a message when the clone is missing.

- [ ] **Step 2: Run the tests, see them fail to build**

Run (WSL): `bash jet2/port/tests/digest/run.sh`
Expected: a compile error, `digest_device.h` not found.

- [ ] **Step 3: Write `hash64.h`, `digest_device.h`, `digest_device.cpp`** to the specification above.

- [ ] **Step 4: Run the tests, see them pass**

Run: `bash jet2/port/tests/digest/run.sh`
Expected: all test cases pass, no warning.

- [ ] **Step 5: Commit**

```bash
git add jet2/port/digest jet2/port/tests/digest
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "jet2 port: a device that hashes what the renderer is handed, a line a frame"
```

---

### Task 2: The wrapper round the renderer

**Files:**
- Modify: `jet2/port/host/renderer.cpp`, `jet2/port/build/units.py` (`port_units`: add the `digest` folder), `jet2/port/build/compiler.py` (`shared_digest`: add `config.PORT / 'digest'` to the folders)
- Modify: `jet2/port/host/platform_main.cpp` (the options comment at the top: name `JET2_DIGEST`)

**Interfaces:**
- Consumes: `jet2::digest::wrap`, `parse_window` (Task 1); Jet2's `unsigned long HostTicks();` (C++ linkage, `host/device.cpp`) and `HostLog` (`host/host.h`).
- Produces: with `--env JET2_DIGEST=<first>-<last>` in `jet2.cfg`, the log has `digest: ticks <first> to <last>` once and then a `digest tick ...` line for each drawn frame in the window. A value that does not parse is a `HostFatal` naming the form.

- [ ] **Step 1: In `jet2_create_renderer`**, after the device is made (both the null and the GXM branch), wrap it when `getenv("JET2_DIGEST")` is set:

```cpp
unsigned long HostTicks();   // host/device.cpp: the ticks of the game's logic so far

static gpu::Device * with_digest(gpu::Device * device) {
	const char * text = getenv("JET2_DIGEST");
	if (!text) return device;
	jet2::digest::Window window;
	if (!jet2::digest::parse_window(text, window)) HostFatal("JET2_DIGEST is <first tick>-<last tick>, not \"%s\"", text);
	HostLog("digest: ticks %lu to %lu", window.first, window.last);
	return jet2::digest::wrap(device, window, [] { return HostTicks(); }, [](const std::string & line) { HostLog("%s", line.c_str()); });
}
```

- [ ] **Step 2: Check what can be checked without the port's build.** The whole port is built by the main session after the merge (another build is running in WSL; do not run `scripts/jet2_port_build.sh`). Run `python3 -m py_compile jet2/port/build/units.py jet2/port/build/compiler.py`, run `bash jet2/port/tests/build/run.sh` if that folder has one (the build scripts' own tests), and read `renderer.cpp` once more against `host/host.h` in the clone for the exact signatures of `HostLog` and `HostFatal`.

- [ ] **Step 3: Commit**

```bash
git add jet2/port/host/renderer.cpp jet2/port/host/platform_main.cpp jet2/port/build/units.py jet2/port/build/compiler.py
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "jet2 port: JET2_DIGEST puts the hashing device round the renderer"
```

---

### Task 3: Every tick drawn

**Files:**
- Modify: `jet2/port/device/device_patches.py` (a new list `PACING`, joined into `HOST_EDITS` before `AFTER_GXM`), `jet2/port/device/hooks.h`
- Test: `jet2/port/tests/device_cost/test_patched_device.py`

**Interfaces:**
- Produces: `jet2::device::every_tick()`; with `--env JET2_EVERY_TICK=1` `HostSkipDraw` returns 0 for every tick, having counted it as before.

- [ ] **Step 1: Write the failing text test** in `test_patched_device.py` (use its `patched` and `function` helpers):

```python
def test_every_tick_is_asked_before_the_skip_rule():
    body = function(patched('device.cpp'), 'extern "C" int HostSkipDraw(void) {')
    asked = body.index('if (jet2::device::every_tick()) return 0;')
    assert body.index('ApplyTickRate();') < asked < body.index('if (!s_device || s_fast || net::Session()) return 0;')
```

- [ ] **Step 2: Run it, see it fail**

Run: `bash jet2/port/tests/device_cost/run.sh`
Expected: the new test fails (`ValueError: substring not found`).

- [ ] **Step 3: The switch and the edit**

`hooks.h`, in `namespace jet2::device`:

```cpp
// JET2_EVERY_TICK=1: every tick of the game's logic is drawn, so a tick is a frame and two runs draw the same frames
// (the frame digest compares them). The game then runs slower than real time below 60 frames a second.
inline bool every_tick() {
    static const bool on = [] { const char * v = getenv("JET2_EVERY_TICK"); return v && atoi(v) != 0; }();
    return on;
}
```

(`hooks.h` must include `<stdlib.h>` for it.) `device_patches.py`:

```python
# Testing: a run whose frames another run can be compared with (docs/superpowers/specs/2026-12-23-m30-..., section 4)
PACING = [
    before('device.cpp', '\tif (!s_device || s_fast || net::Session()) return 0;\n',
           '\tif (jet2::device::every_tick()) return 0;   // [jet2/port] JET2_EVERY_TICK: a tick is a frame\n',
           'no tick goes undrawn'),
]
```

and `HOST_EDITS = ... + PER_DRAW + PACING + AFTER_GXM`.

- [ ] **Step 4: Run the tests, see them pass**

Run: `bash jet2/port/tests/device_cost/run.sh`
Expected: all pass; `check_patches.py` reports one more anchor than before.

- [ ] **Step 5: Commit**

```bash
git add jet2/port/device/device_patches.py jet2/port/device/hooks.h jet2/port/tests/device_cost/test_patched_device.py
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "jet2 port: JET2_EVERY_TICK draws every tick"
```

---

## After the tasks (the main session)

1. Review, merge into `claude/wt-jet2-port`, build the whole port (`scripts/jet2_port_build.sh`): `link: succeeded`, no compile failure.
2. Device, title, `--env JET2_EVERY_TICK=1 --env JET2_DIGEST=<a window of the flyover>`: the same build twice. Equal digest lines mean the tool can be used as evidence (spec section 8, check 1). If they differ, find the first differing tick and what in that frame is not a function of the tick.
3. Try `--env JSRF_SHOT=<seconds>` (Jet2's own shots, by the game's clock) with every tick drawn; if the files arrive, they are the pictures by tick of the spec.
4. Record the numbers; delete the run's files.
