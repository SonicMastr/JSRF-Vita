# M29b Shader Bank Rules Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or
> superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Remove the certain waste in the generated shader programs (findings S1 to S4 of the audit) and prove on the device that a changed bank draws the same pixels.

**Architecture:** A second bank file, built without the new rules (`build_bank.py --reference`), is loaded only when `JET2_REFERENCE_BANK` is set, and each `--shot-frames` frame is then drawn twice from the recorded ring, once with each set of programs. S1 to S3 are rules of `tools/jet2shaders/translate.py` plus a build check that no vertex program runs per instance; S4 is two new pixel variants that the device picks per draw.

**Tech Stack:** Python 3 (translator, bank builder, unittest), psp2cgc and psp2shaderperf 3.5 (Windows), C++17 with doctest (WSL), VitaSDK GCC (Vita compile and link check).

**Spec:** `docs/superpowers/notes/2026-12-22-m29-performance-audit.md`

## Global Constraints

- Jet2 (`C:\Users\jaylo\jsrf-ref\Jet2`) is never modified. It has no licence file: nothing of it is copied into our repository. Its sources change only in our build's shadow copy, through the anchored edit lists; an anchor is the shortest text that occurs exactly the stated number of times.
- Never commit game data, generated shader sources, a shader bank, a screenshot, a log or a build output.
- Every fix here is exact: the picture, the sound and the game's results do not change. A change that is not exact is not part of this plan.
- Every libgxm, shader or kernel fact comes from the SDK reference by line, cited in a comment at the code that relies on it.
- Code is readable: descriptive names, small functions, a comment for anything not obvious that says what and why and cites its source. Follow the style of the file being changed. LF line endings. Builds and tests are warning-free (`-Wall -Wextra -Werror`).
- Commits: one logical change each; `git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit`; never `git add -A`; the message ends with `Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>`. Never `git stash`. The worktree has one uncommitted edit that is not ours to commit: `jet2/port/gxm/check_patches.py`.
- Only the main session uses the devkit. WSL: one heavy build at a time, at most 8 jobs for an agent.
- No install, no download, no advisor.
- Translator tests are written by hand, never copied from a generated or a game shader (AGENTS rule 3).
- No compiler option changes; no `lerp`, `step` or 0/1 factor in place of a select.

---

## File structure

No file is created. Changed:

| File | What changes |
|---|---|
| `tools/jet2shaders/translate.py` | `reference` switch (task 1); alpha compare (2); repeated saturate (3); parallel vertex rules (4); plain reads (5) |
| `tools/jet2shaders/build_bank.py` | `--reference` (1); per-instance check (4); two variants (5) |
| `tools/jet2shaders/fallback/vertex.cg` | the transformed fallbacks' `w` select (4) |
| `tools/jet2shaders/tests/test_translate.py`, `test_build_bank.py` | tests |
| `jet2/port/gxm/programs.{h,cpp}` | reference refs and cache numbering (1); `scale_is_one`, noscale selection (5) |
| `jet2/port/gxm/gpu_gxm.{h,cpp}`, `gpu_gxm_vita.cpp`, `objects.h`, `render_platform.h`, `render_thread_vita.cpp` | load and pass the reference bank (1); decide `without_scale` (5) |
| `jet2/port/gxm/decode.{h,cpp}`, `gxm_sink.{h,cpp}` | the second drawing with reference programs (1); `without_scale` (5) |
| `jet2/port/gxm/records.h`, `encode.{h,cpp}`, `bank.{h,cpp}` | `without_scale` in the draw record; variants 5 and 6 (5) |
| `jet2/port/host/platform_main.cpp` | the usage comment (1) |
| `jet2/port/tests/{bank,ring,sink,device}/` | tests |

The player of the recorded ring is in `gxm/decode.h` and `decode.cpp` (there is no `player.*` file).

Rulings of the main session's review (2026-12-22), which checked the exactness arguments of tasks 2 to 4 against
Jet2's generator (`host/shaders.cpp`: the stage path writes nothing between its stage blocks) and the disassembly:

- **Tasks 1 to 4 are implemented first, task 5 later.** Task 5 is the only change that is not certain, and it edits
  the files M29a's renderer tasks edit (`programs.cpp`, `gxm_sink.cpp`, `gpu_gxm.cpp`, the draw record). It is
  implemented on the merged tree once tasks 1 to 4 and M29a's tasks have passed their device checks.
- **One device compare covers tasks 2 to 4.** The main session builds `bank-m29b` after task 4 and runs task 1's
  control and then one compare against `bank3`; only a differing pixel sends it back to compare rule by rule.
- **The full Vita build is the main session's.** Implementers run the Python tests, the four C++ suites (their Vita
  compile and link checks included, at most 8 jobs) and the bank build; they never run `scripts/jet2_port_build.sh`.
  An implementer working in another worktree than `jet2-port` reads every path and `git -C` below in its own worktree.

## Commands used by the tasks

Python tests (PowerShell; with `JSRF_PSP2CGC` the real-compiler tests run too):

```
$env:PYTHONDONTWRITEBYTECODE = '1'
$env:JSRF_PSP2CGC = 'F:\PSP2SDK\sdk\host_tools\bin\psp2cgc.exe'
Set-Location C:\Users\jaylo\jsrf-wt\jet2-port\tools\jet2shaders
python -m unittest
```

C++ tests and the Vita compile and link check of every `gxm/*.cpp` (PowerShell; one at a time, never beside another heavy WSL build):

```
wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && bash jet2/port/tests/bank/run.sh && bash jet2/port/tests/ring/run.sh && bash jet2/port/tests/sink/run.sh && bash jet2/port/tests/device/run.sh"
```

Bank build (PowerShell, from `C:\Users\jaylo\jsrf-wt\jet2-port`; `hlsl\` already holds the 750 sources, so `generate.py` is not rerun):

```
python tools\jet2shaders\build_bank.py --hlsl C:\Users\jaylo\jsrf-wt\jet2.out\shaders\hlsl --out C:\Users\jaylo\jsrf-wt\jet2.out\shaders\bank-m29b --psp2cgc F:\PSP2SDK\sdk\host_tools\bin\psp2cgc.exe --jobs 6 --perf
```

Time: the only logged figure is "under a minute with 6 jobs" for an earlier 934-program set (`jet2.out\opt\shaders-report.md:39`); no log times the current 1434-program set. Unchanged programs are not recompiled.

The reference bank for tasks 1 to 4 is `C:\Users\jaylo\jsrf-wt\jet2.out\shaders\bank3\bank.jet2gxm`: it is byte for byte the bank of the baseline runs (`gxm-current\bank.jet2gxm`), and today's translator reproduces the Cg of all its 1424 translated programs.

---

### Task 1: The frame compare of two program sets

**Why:** every rule below claims to change no pixel, and the project proves that on the device by drawing one frame twice. `JET2_GXM_DISCARD=check` does it for the alpha rules only.

**Decision: a second bank file, not reference variants inside one bank.** Reasons: (a) the file format, the variant numbers and the manifest stay as they are, and a normal run loads and costs nothing new (a null pointer); (b) variants inside one bank would double the variant set, add their ~2.9 MB to every run's memory unless a build flag removed them again, and need a second set of `ShaderRef` fields; (c) any bank built from the same sources can be the reference, today's `bank3` included. Programs that are the same bytes in both banks are registered once (registering one program twice is an error, Graphics Internals Guide line 789); the others are registered and patched only when a frame is drawn a second time.

**Files:**
- Modify: `tools/jet2shaders/translate.py` (`translate`), `tools/jet2shaders/build_bank.py` (`build_one`, `build`, `main`)
- Modify: `jet2/port/gxm/programs.h`, `programs.cpp`, `objects.h`, `gpu_gxm.h`, `gpu_gxm.cpp`, `gpu_gxm_vita.cpp`, `render_platform.h`, `render_thread_vita.cpp`, `decode.h`, `decode.cpp`, `gxm_sink.h`, `gxm_sink.cpp`, `jet2/port/host/platform_main.cpp`
- Test: `tools/jet2shaders/tests/test_build_bank.py`, `jet2/port/tests/bank/test_programs.cpp`, `tests/ring/fakes.h`, `tests/ring/test_records.cpp`, `tests/sink/sink_rig.h`, `tests/sink/test_sink.cpp`, `tests/device/test_platform.h`, `tests/device/test_device.cpp`

**Interfaces:**
- Consumes: `translate.translate(source, blur, alpha_test)`, `build_bank.build(...)`, `resolve_shader`, `ProgramCache`, `Player::set_shots`, `Sink::keep_alpha_test`.
- Produces: `translate.translate(..., reference=False)`; `build_bank.build(..., reference=False)` and `--reference`; `ShaderRef resolve_reference(const Bank& bank, const Bank& reference, const ShaderRef& main, bool* covered)`; `ProgramCache(const Bank&, PatcherBackend&, const Bank* reference = nullptr)`; `gpu::Shader::reference`; `GxmOptions::reference_bank_path`; `enum class ShotCompare : uint8_t { kNone, kAlphaRules, kReferencePrograms }`; `Sink::use_reference_programs(bool)`; environment `JET2_REFERENCE_BANK`.

- [ ] **Step 1: Write the failing test**

**Edit** `tools/jet2shaders/tests/test_build_bank.py` (the old text occurs 1 time):

```python
import unittest
from pathlib import Path
```

with:

```python
import unittest
from pathlib import Path
from unittest import mock
```

**Edit** `tools/jet2shaders/tests/test_build_bank.py` (the old text occurs 1 time):

```python
class MissFileTest(unittest.TestCase):
```

with:

```python
class ReferenceBuildTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary.name)
        (self.root / 'hlsl').mkdir()
        (self.root / 'hlsl' / 'a.hlsl').write_bytes(VERTEX.encode())
        (self.root / 'hlsl' / 'b.hlsl').write_bytes(PIXEL.encode())

    def tearDown(self):
        self.temporary.cleanup()

    def modes(self, **options):
        """The `reference` translate() was given, a program at a time."""
        seen = []
        real = build_bank.translate.translate

        def spy(source, **asked):
            seen.append(asked.get('reference'))
            return real(source, **asked)

        with mock.patch.object(build_bank.translate, 'translate', spy):
            build_bank.build(self.root / 'hlsl', self.root / 'bank', FakeTools(), jobs=1, fallbacks=False,
                             log=lambda text: None, **options)
        return seen

    def test_a_reference_build_translates_every_program_in_reference_mode(self):
        self.assertEqual(self.modes(reference=True), [True, True, True])

    def test_a_build_is_not_a_reference_unless_asked(self):
        self.assertEqual(self.modes(), [False, False, False])

    def test_the_command_line_asks_for_a_reference_build(self):
        arguments = ['build_bank.py', '--hlsl', 'h', '--out', 'o', '--psp2cgc', 'c', '--reference']
        with mock.patch.object(build_bank, 'build', return_value={'entries': []}) as built, \
                mock.patch.object(sys, 'argv', arguments):
            self.assertEqual(build_bank.main(), 0)
        self.assertTrue(built.call_args.kwargs['reference'])


class MissFileTest(unittest.TestCase):
```

**Edit** `jet2/port/tests/bank/test_programs.cpp` (the old text occurs 1 time):

```cpp
TEST_CASE("the table refuses to fill up and finds what it holds") {
```

with:

```cpp
// A second bank as JET2_REFERENCE_BANK holds it: the full pixel program differs, the one without blur is the same
// bytes, and the two without the alpha test are missing.
std::vector<Program> reference_programs() {
    std::vector<Program> programs = game_programs();
    programs.resize(3);   // the vertex program, the full pixel program and the one without blur
    programs[1].tag = 0x30;
    return programs;
}

TEST_CASE("a reference shader takes the other bank's programs, and the main ones where they are the same bytes") {
    Fixture f;
    Image image{reference_programs()};
    Bank reference;
    REQUIRE_MESSAGE(reference.open(image.data(), image.size()), std::string(reference.error()));
    bool covered = false;
    const ShaderRef vertex = resolve_reference(f.bank, reference, f.vertex, &covered);
    CHECK(covered);
    CHECK(vertex.full == f.vertex.full);   // the same bytes: registered once
    const ShaderRef pixel = resolve_reference(f.bank, reference, f.pixel, &covered);
    CHECK_FALSE(covered);                  // no programs without the alpha test
    CHECK(pixel.full >= static_cast<int32_t>(f.bank.size()));
    CHECK(pixel.noblur == f.pixel.noblur);
    CHECK(pixel.notest == f.pixel.notest);
    CHECK(pixel.noblur_notest == f.pixel.noblur_notest);
    const ShaderRef unknown = resolve_shader(f.bank, f.log, gpu::STAGE_PIXEL, "unknown pixel", 0);
    CHECK(resolve_reference(f.bank, reference, unknown, &covered).full == unknown.full);   // fallbacks stay
    CHECK(covered);
}

TEST_CASE("the cache draws a reference shader with the reference bank's program, registering each once") {
    Fixture f;
    Image image{reference_programs()};
    Bank reference;
    REQUIRE(reference.open(image.data(), image.size()));
    f.cache = std::make_unique<ProgramCache>(f.bank, f.backend, &reference);
    const DrawPrograms own = f.draw();
    bool covered;
    const ShaderRef vertex = resolve_reference(f.bank, reference, f.vertex, &covered);
    const ShaderRef pixel = resolve_reference(f.bank, reference, f.pixel, &covered);
    f.setup.vertex = &vertex;
    f.setup.pixel = &pixel;
    const DrawPrograms other = f.draw();
    CHECK(other.vertex == own.vertex);
    CHECK(other.fragment != own.fragment);
    CHECK(f.backend.fragment_tags == std::vector<uint8_t>{0x20, 0x30});
    CHECK(f.backend.registered_tags == std::vector<uint8_t>{0x10, 0x20, 0x30});
    f.cache.reset();
    CHECK(f.backend.ids.empty());
}

TEST_CASE("the table refuses to fill up and finds what it holds") {
```

**Edit** `jet2/port/tests/ring/fakes.h` (the old text occurs 1 time):

```cpp
    void keep_alpha_test(bool keep) override { add("keep_alpha_test").on = keep; }
```

with:

```cpp
    void keep_alpha_test(bool keep) override { add("keep_alpha_test").on = keep; }
    void use_reference_programs(bool use) override { add("use_reference_programs").on = use; }
```

**Edit** `jet2/port/tests/ring/test_records.cpp` (the old text occurs 1 time):

```cpp
    path.player.set_shots({0}, true);
```

with:

```cpp
    path.player.set_shots({0}, jet2::gxm::ShotCompare::kAlphaRules);
```

**Edit** `jet2/port/tests/ring/test_records.cpp` (the old text occurs 1 time):

```cpp
                                          "shot keep", "keep_alpha_test", "release_texture", "present"});
}
```

with:

```cpp
                                          "shot keep", "keep_alpha_test", "release_texture", "present"});
}

TEST_CASE("records: a shot frame compared between program sets is drawn again with the reference programs") {
    Path path;
    SampleDraw sample;
    path.player.set_shots({0}, jet2::gxm::ShotCompare::kReferencePrograms);
    path.recorder.submit(sample.draw);
    path.recorder.end_frame(&g_textures[1], 960, 544);
    path.recorder.present();
    path.play();
    std::vector<std::string> ops;
    for (const Call& call : path.sink.calls)
        ops.push_back(call.op == "write_shot" ? "shot " + std::string(call.data.begin(), call.data.end()) : call.op);
    CHECK(ops == std::vector<std::string>{"draw", "end_frame", "shot new", "use_reference_programs", "draw",
                                          "end_frame", "shot reference", "use_reference_programs", "present"});
    CHECK(path.sink.calls[3].on);
    CHECK_FALSE(path.sink.calls[7].on);
}
```

**Edit** `jet2/port/tests/sink/sink_rig.h` (the old text occurs 1 time):

```cpp
struct Rig {
    Rig()
        : image(prepare({game_vertex(), game_pixel(), game_pixel_noblur()})), storage(memory), ring_memory(16384),
          ring(ring_memory.data(), 65536, consumer_wake, producer_wake), progress(gpu_wake),
          recorder(ring, slots.slots, staging, progress) {
        REQUIRE(bank.open(image->data(), image->size()));
        cache = std::make_unique<ProgramCache>(bank, patcher);
```

with:

```cpp
struct Rig {
    // With `reference_programs`, the cache also reads a reference bank of them (JET2_REFERENCE_BANK).
    explicit Rig(std::vector<bank_image::Program> reference_programs = {})
        : image(prepare({game_vertex(), game_pixel(), game_pixel_noblur()})), storage(memory), ring_memory(16384),
          ring(ring_memory.data(), 65536, consumer_wake, producer_wake), progress(gpu_wake),
          recorder(ring, slots.slots, staging, progress) {
        REQUIRE(bank.open(image->data(), image->size()));
        if (!reference_programs.empty()) {
            reference_image = std::make_unique<bank_image::Image>(std::move(reference_programs));
            REQUIRE(reference_bank.open(reference_image->data(), reference_image->size()));
        }
        cache = std::make_unique<ProgramCache>(bank, patcher, reference_image ? &reference_bank : nullptr);
```

**Edit** `jet2/port/tests/sink/sink_rig.h` (the old text occurs 1 time):

```cpp
        shader.ref = resolve_shader(bank, log, stage, source, mask);
```

with:

```cpp
        shader.ref = resolve_shader(bank, log, stage, source, mask);
        shader.reference = shader.ref;
        if (reference_image) {
            bool covered;
            shader.reference = resolve_reference(bank, reference_bank, shader.ref, &covered);
        }
```

**Edit** `jet2/port/tests/sink/sink_rig.h` (the old text occurs 1 time):

```cpp
    Bank bank;
    Patcher patcher;
```

with:

```cpp
    Bank bank;
    std::unique_ptr<bank_image::Image> reference_image;
    Bank reference_bank;
    Patcher patcher;
```

**Edit** `jet2/port/tests/sink/test_sink.cpp` (the old text occurs 1 time):

```cpp
TEST_CASE("a kept line strip is drawn as the lines of its indices") {
```

with:

```cpp
TEST_CASE("the frame compare's second drawing takes the reference bank's programs") {
    bank_image::Program changed = sink_test::game_pixel();
    changed.tag = 111;
    Rig rig({sink_test::game_vertex(), changed, sink_test::game_pixel_noblur()});
    MainTargets main(rig);
    rig.submit(rig.draw(&main.colour, &main.depth));
    fake_gxm::clear_log();
    rig.sink->use_reference_programs(true);
    rig.submit(rig.draw(&main.colour, &main.depth));
    CHECK(fake_gxm::lines("fprog") == Lines{"fprog f111"});
}

TEST_CASE("a kept line strip is drawn as the lines of its indices") {
```

**Edit** `jet2/port/tests/device/test_platform.h` (the old text occurs 1 time):

```cpp
inline std::vector<std::string>& log_lines() {
```

with:

```cpp
// JET2_REFERENCE_BANK's: the full program of kPixelSource differs (its tag), the rest are the same bytes.
inline std::string write_reference_bank(const char* path) {
    bank_image::Program changed = program(kPixelSource, 1, 0, 528, 1, 0);
    changed.tag = 1;
    bank_image::Image image({
        program(kVertexSource, 0, 0, 400, 0, 0),
        changed,
        program(kPixelSource, 1, 1, 528, 1, 0),
        program(kCubeSource, 1, 0, 0, 2, 2),
        program(kPlainSource, 1, 0, 0, 0, 0),
    });
    std::FILE* file = std::fopen(path, "wb");
    std::fwrite(image.data(), 1, image.size(), file);
    std::fclose(file);
    return path;
}

inline std::vector<std::string>& log_lines() {
```

**Edit** `jet2/port/tests/device/test_platform.h` (the old text occurs 1 time):

```cpp
    explicit Harness(uint32_t slot_bytes = 1u << 20, const std::string& folder = JET2_TEST_FOLDER) {
        jet2::gxm::GxmOptions options;
        options.bank_path = write_bank((folder + "/test.jet2gxm").c_str());
```

with:

```cpp
    explicit Harness(uint32_t slot_bytes = 1u << 20, const std::string& folder = JET2_TEST_FOLDER,
                     const std::string& reference = std::string()) {
        jet2::gxm::GxmOptions options;
        options.bank_path = write_bank((folder + "/test.jet2gxm").c_str());
        options.reference_bank_path = reference;
```

**Edit** `jet2/port/tests/device/test_device.cpp` (the old text occurs 1 time):

```cpp
TEST_CASE("device: a unit the program samples gets a white texture of its kind when the game has none") {
```

with:

```cpp
TEST_CASE("device: with a reference bank a shader also gets the reference programs that differ") {
    const std::string reference = write_reference_bank(JET2_TEST_FOLDER "/reference.jet2gxm");
    Harness h(1u << 20, JET2_TEST_FOLDER, reference);
    gpu::Shader* pixel = h.device->CreateShader(gpu::STAGE_PIXEL, kPixelSource, 0);
    CHECK(pixel->reference.full > pixel->ref.full);   // numbered after the main bank's entries
    CHECK(pixel->reference.noblur == pixel->ref.noblur);
    gpu::Shader* plain = h.device->CreateShader(gpu::STAGE_PIXEL, kPlainSource, 0);
    CHECK(plain->reference.full == plain->ref.full);
}

TEST_CASE("device: a unit the program samples gets a white texture of its kind when the game has none") {
```

- [ ] **Step 2: Run it and see it fail**

Run the Python tests. Expected: `TypeError: build() got an unexpected keyword argument 'reference'` in `ReferenceBuildTest`, and `[None, None, None] != [False, False, False]`.

Run the C++ command. Expected: the bank tests fail to compile (`resolve_reference` was not declared).

- [ ] **Step 3: Implement**

**Edit** `tools/jet2shaders/translate.py` (the old text occurs 1 time):

```python
def translate(source, blur=True, alpha_test=True):
    """The whole translation of one source. blur=False makes the variant without the blur taps, alpha_test=False the
    one without the alpha test."""
```

with:

```python
def translate(source, blur=True, alpha_test=True, reference=False):
    """The whole translation of one source. blur=False makes the variant without the blur taps, alpha_test=False the
    one without the alpha test. reference=True leaves out the cost rules of M29b: the programs as they were before them,
    the second set of the device's frame compare (build_bank.py --reference)."""
```

**Edit** `tools/jet2shaders/build_bank.py` (the old text occurs 1 time):

```python
def build_one(source_path, variant, out, tools, level, timeout, previous):
```

with:

```python
def build_one(source_path, variant, out, tools, level, timeout, previous, reference=False):
```

**Edit** `tools/jet2shaders/build_bank.py` (the old text occurs 1 time):

```python
                                     alpha_test=not variant.endswith('notest'))
```

with:

```python
                                     alpha_test=not variant.endswith('notest'), reference=reference)
```

**Edit** `tools/jet2shaders/build_bank.py` (the old text occurs 1 time):

```python
def build(hlsl, out, tools, jobs=MAXIMUM_JOBS, level=3, timeout=600, perf=False, log=print, misses=(), fallbacks=True):
    """Compiles every *.hlsl of the folder, the sources recorded in the miss files and the fallbacks into out, writes
    out/manifest.json and packs out/BANK_FILE. Returns the manifest."""
```

with:

```python
def build(hlsl, out, tools, jobs=MAXIMUM_JOBS, level=3, timeout=600, perf=False, log=print, misses=(), fallbacks=True,
          reference=False):
    """Compiles every *.hlsl of the folder, the sources recorded in the miss files and the fallbacks into out, writes
    out/manifest.json and packs out/BANK_FILE. Returns the manifest. reference=True builds the second bank of the
    device's frame compare: the same programs without the cost rules (translate.translate)."""
```

**Edit** `tools/jet2shaders/build_bank.py` (the old text occurs 1 time):

```python
        return build_one(path, variant, out, tools, level, timeout, before.get(name))
```

with:

```python
        return build_one(path, variant, out, tools, level, timeout, before.get(name), reference)
```

**Edit** `tools/jet2shaders/build_bank.py` (the old text occurs 1 time):

```python
    parser.add_argument('--misses', action='append', default=[], type=Path,
```

with:

```python
    parser.add_argument('--reference', action='store_true',
                        help='translate without the M29b cost rules: the bank the device compares the new one against')
    parser.add_argument('--misses', action='append', default=[], type=Path,
```

**Edit** `tools/jet2shaders/build_bank.py` (the old text occurs 1 time):

```python
                         level=options.level, perf=options.perf, misses=options.misses)
```

with:

```python
                         level=options.level, perf=options.perf, misses=options.misses, reference=options.reference)
```

**Edit** `jet2/port/gxm/programs.h` (the old text occurs 1 time):

```cpp
ShaderRef resolve_shader(const Bank& bank, LookupLog& log, gpu::Stage stage, std::string_view source,
                         uint16_t attributes);
```

with:

```cpp
ShaderRef resolve_shader(const Bank& bank, LookupLog& log, gpu::Stage stage, std::string_view source,
                         uint16_t attributes);

// The frame compare (JET2_REFERENCE_BANK): the same shader drawn with another bank's programs, built from the same
// sources without the change under test (build_bank.py --reference). A variant whose program is the same bytes in both
// keeps its main entry, so that the patcher registers it once (a second registration of one program is an error,
// Graphics Internals Guide line 789); one that differs is numbered after the main bank's entries (bank.size() + its
// index in the reference bank), which a ProgramCache given that bank reads. *covered is false when the reference bank
// lacks a variant, which is then drawn with the main program. Fallbacks are not swapped.
ShaderRef resolve_reference(const Bank& bank, const Bank& reference, const ShaderRef& main, bool* covered);
```

**Edit** `jet2/port/gxm/programs.h` (the old text occurs 1 time):

```cpp
    ProgramCache(const Bank& bank, PatcherBackend& backend);
```

with:

```cpp
    // `reference`: the bank of the frame compare's second programs (resolve_reference), or null.
    ProgramCache(const Bank& bank, PatcherBackend& backend, const Bank* reference = nullptr);
```

**Edit** `jet2/port/gxm/programs.h` (the old text occurs 1 time):

```cpp
    bool registered(int32_t entry, uintptr_t* id);
```

with:

```cpp
    // The program of an entry number: the main bank's below its size, the reference bank's from there.
    BankProgram program_at(int32_t entry) const;
    bool registered(int32_t entry, uintptr_t* id);
```

**Edit** `jet2/port/gxm/programs.h` (the old text occurs 1 time):

```cpp
    const Bank& bank_;
    PatcherBackend& backend_;
    std::vector<uintptr_t> ids_;   // by bank entry
```

with:

```cpp
    const Bank& bank_;
    const Bank* reference_;
    PatcherBackend& backend_;
    std::vector<uintptr_t> ids_;   // by entry number (program_at)
```

**Edit** `jet2/port/gxm/programs.cpp` (the old text occurs 1 time):

```cpp
bool blur_is_off(const Bank& bank, const ShaderRef& pixel, const void* pixel_constants, size_t bytes) {
```

with:

```cpp
ShaderRef resolve_reference(const Bank& bank, const Bank& reference, const ShaderRef& main, bool* covered) {
    ShaderRef found = main;
    *covered = true;
    if (main.fallback) return found;
    const auto entry = [&](int32_t mine, ShaderVariant variant) -> int32_t {
        if (mine < 0) return -1;
        const int32_t other = reference.find(main.hash, main.stage, variant, main.mask);
        if (other < 0) {
            *covered = false;
            return mine;
        }
        const BankProgram own = bank.at(static_cast<uint32_t>(mine));
        const BankProgram theirs = reference.at(static_cast<uint32_t>(other));
        if (own.gxp_size == theirs.gxp_size && std::memcmp(own.gxp, theirs.gxp, own.gxp_size) == 0) return mine;
        return static_cast<int32_t>(bank.size()) + other;
    };
    found.full = entry(main.full, ShaderVariant::kFull);
    found.noblur = entry(main.noblur, ShaderVariant::kNoBlur);
    found.notest = entry(main.notest, ShaderVariant::kNoTest);
    found.noblur_notest = entry(main.noblur_notest, ShaderVariant::kNoBlurNoTest);
    return found;
}

bool blur_is_off(const Bank& bank, const ShaderRef& pixel, const void* pixel_constants, size_t bytes) {
```

**Edit** `jet2/port/gxm/programs.cpp` (the old text occurs 1 time):

```cpp
ProgramCache::ProgramCache(const Bank& bank, PatcherBackend& backend)
    : bank_(bank), backend_(backend), ids_(bank.size()), registrations_(bank.size(), Registration::kNone) {}
```

with:

```cpp
ProgramCache::ProgramCache(const Bank& bank, PatcherBackend& backend, const Bank* reference)
    : bank_(bank),
      reference_(reference),
      backend_(backend),
      ids_(bank.size() + (reference != nullptr ? reference->size() : 0)),
      registrations_(ids_.size(), Registration::kNone) {}

BankProgram ProgramCache::program_at(int32_t entry) const {
    const uint32_t number = static_cast<uint32_t>(entry);
    return number < bank_.size() ? bank_.at(number) : reference_->at(number - bank_.size());
}
```

**Edit** `jet2/port/gxm/programs.cpp` (the old text occurs 2 times; replace both):

```cpp
    const BankProgram program = bank_.at(static_cast<uint32_t>(entry));
```

with:

```cpp
    const BankProgram program = program_at(entry);
```

**Edit** `jet2/port/gxm/programs.cpp` (the old text occurs 1 time):

```cpp
        const BankProgram vertex_info = bank_.at(static_cast<uint32_t>(vertex.full));
        const BankProgram fragment_info = bank_.at(static_cast<uint32_t>(fragment_entry));
```

with:

```cpp
        const BankProgram vertex_info = program_at(vertex.full);
        const BankProgram fragment_info = program_at(fragment_entry);
```

**Edit** `jet2/port/gxm/objects.h` (the old text occurs 1 time):

```cpp
    jet2::gxm::ShaderRef ref;
```

with:

```cpp
    jet2::gxm::ShaderRef ref;
    // The same shader with the reference bank's programs (programs.h resolve_reference); ref when there is none.
    jet2::gxm::ShaderRef reference;
```

**Edit** `jet2/port/gxm/gpu_gxm.h` (the old text occurs 1 time):

```cpp
    std::string bank_path;          // the shader bank (bank.h), built on the user's machine
```

with:

```cpp
    std::string bank_path;          // the shader bank (bank.h), built on the user's machine
    std::string reference_bank_path;  // the frame compare's second programs (JET2_REFERENCE_BANK); empty: no compare
```

**Edit** `jet2/port/gxm/gpu_gxm.cpp` (the old text occurs 1 time):

```cpp
struct alignas(16) BankChunk {
    uint8_t bytes[16];
};
```

with:

```cpp
struct alignas(16) BankChunk {
    uint8_t bytes[16];
};

// Reads a bank file into `image` and opens `bank` over it. Empty when it did; otherwise the line for the log.
std::string open_bank(const std::string& path, std::vector<BankChunk>& image, Bank& bank) {
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return "gxm: no shader bank at " + path;
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    bool read = false;
    if (size > 0) {
        // In ordinary memory: the CPU reads it (the patcher registers programs from it), the GPU never does.
        image.resize((static_cast<size_t>(size) + sizeof(BankChunk) - 1) / sizeof(BankChunk));
        read = std::fread(image.data(), 1, static_cast<size_t>(size), file) == static_cast<size_t>(size);
    }
    std::fclose(file);
    if (!read || !bank.open(image.data(), static_cast<size_t>(size)))
        return "gxm: shader bank " + path + ": " + (read ? bank.error() : "cannot be read");
    return std::string();
}
```

**Edit** `jet2/port/gxm/gpu_gxm.cpp` (the old text occurs 1 time):

```cpp
    std::vector<BankChunk> bank_image;
    Bank bank;
```

with:

```cpp
    std::vector<BankChunk> bank_image, reference_image;
    Bank bank, reference_bank;
    bool comparing = false;  // reference_bank is open: shot frames are drawn with both
```

**Edit** `jet2/port/gxm/gpu_gxm.cpp` (the old text occurs 1 time):

```cpp
    std::FILE* file = std::fopen(i.options.bank_path.c_str(), "rb");
    if (!file) {
        log("gxm: no shader bank at " + i.options.bank_path);
        return false;
    }
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    bool read = false;
    if (size > 0) {
        // In ordinary memory: the CPU reads it (the patcher registers programs from it), the GPU never does.
        i.bank_image.resize((static_cast<size_t>(size) + sizeof(BankChunk) - 1) / sizeof(BankChunk));
        read = std::fread(i.bank_image.data(), 1, static_cast<size_t>(size), file) == static_cast<size_t>(size);
    }
    std::fclose(file);
    if (!read || !i.bank.open(i.bank_image.data(), static_cast<size_t>(size))) {
        log("gxm: shader bank " + i.options.bank_path + ": " + (read ? i.bank.error() : "cannot be read"));
        return false;
    }
```

with:

```cpp
    const std::string failed = open_bank(i.options.bank_path, i.bank_image, i.bank);
    if (!failed.empty()) {
        log(failed);
        return false;
    }
```

**Edit** `jet2/port/gxm/gpu_gxm.cpp` (the old text occurs 1 time):

```cpp
        (i.options.miss_path.empty() ? std::string("nowhere") : i.options.miss_path));
    return true;
```

with:

```cpp
        (i.options.miss_path.empty() ? std::string("nowhere") : i.options.miss_path));
    if (i.options.reference_bank_path.empty()) return true;
    const std::string reference_failed = open_bank(i.options.reference_bank_path, i.reference_image, i.reference_bank);
    if (!reference_failed.empty()) {
        log(reference_failed);
        return false;
    }
    i.comparing = true;
    log("gxm: frame compare: shot frames are drawn twice, again with the programs of " + i.options.reference_bank_path);
    return true;
```

**Edit** `jet2/port/gxm/gpu_gxm.cpp` (the old text occurs 1 time):

```cpp
                                  i.platform->memory(), width, height};
```

with:

```cpp
                                  i.platform->memory(), width, height, i.comparing ? &i.reference_bank : nullptr};
```

**Edit** `jet2/port/gxm/gpu_gxm.cpp` (the old text occurs 1 time):

```cpp
    shader->ref = resolve_shader(i.bank, *i.lookups, stage, source, attributes);
```

with:

```cpp
    shader->ref = resolve_shader(i.bank, *i.lookups, stage, source, attributes);
    shader->reference = shader->ref;
    if (i.comparing) {
        bool covered;
        shader->reference = resolve_reference(i.bank, i.reference_bank, shader->ref, &covered);
        if (!covered) {
            char line[96];
            std::snprintf(line, sizeof line, "gxm: frame compare: the reference bank lacks shader %016llx",
                          static_cast<unsigned long long>(shader->ref.hash));
            log(line);
        }
    }
```

**Edit** `jet2/port/gxm/gpu_gxm.cpp` (the old text occurs 1 time):

```cpp
    // Both variants of a pixel program draw with what the device sets up for either.
    for (const int32_t entry : {shader->ref.full, shader->ref.noblur, shader->ref.notest, shader->ref.noblur_notest}) {
        if (entry < 0) continue;
        const BankProgram program = i.bank.at(static_cast<uint32_t>(entry));
        shader->buffer_bytes = std::max(shader->buffer_bytes, program.buffer_bytes);
        shader->samplers |= program.samplers;
        shader->cubes |= program.cubes;
    }
```

with:

```cpp
    // Every program a draw with this shader may take, the frame compare's included, draws with what the device sets up
    // for any of them.
    for (const ShaderRef* ref : {&shader->ref, &shader->reference}) {
        for (const int32_t entry : {ref->full, ref->noblur, ref->notest, ref->noblur_notest}) {
            if (entry < 0) continue;
            const uint32_t number = static_cast<uint32_t>(entry);
            const BankProgram program =
                number < i.bank.size() ? i.bank.at(number) : i.reference_bank.at(number - i.bank.size());
            shader->buffer_bytes = std::max(shader->buffer_bytes, program.buffer_bytes);
            shader->samplers |= program.samplers;
            shader->cubes |= program.cubes;
        }
    }
```

**Edit** `jet2/port/gxm/gpu_gxm_vita.cpp` (the old text occurs 1 time):

```cpp
    options.miss_path = misses ? misses : jet2::gxm::kMissPath;
```

with:

```cpp
    options.miss_path = misses ? misses : jet2::gxm::kMissPath;
    // The frame compare: a second bank whose programs the shot frames are drawn again with (GxmOptions).
    const char* reference = std::getenv("JET2_REFERENCE_BANK");
    if (reference) options.reference_bank_path = reference;
```

**Edit** `jet2/port/gxm/render_platform.h` (the old text occurs 1 time):

```cpp
    uint32_t width, height;           // of the window's picture (CreateVulkan's arguments)
```

with:

```cpp
    uint32_t width, height;           // of the window's picture (CreateVulkan's arguments)
    const Bank* reference_bank;       // the frame compare's second programs (JET2_REFERENCE_BANK), or null
```

**Edit** `jet2/port/gxm/render_thread_vita.cpp` (the old text occurs 1 time):

```cpp
    const auto programs = std::make_unique<ProgramCache>(setup_->bank, patcher);
```

with:

```cpp
    const auto programs = std::make_unique<ProgramCache>(setup_->bank, patcher, setup_->reference_bank);
```

**Edit** `jet2/port/gxm/render_thread_vita.cpp` (the old text occurs 1 time):

```cpp
        // --shot-frames; JET2_GXM_DISCARD=check draws each a second time with the alpha test kept
```

with:

```cpp
        // --shot-frames; a reference bank (JET2_REFERENCE_BANK) draws each a second time with its programs, and without
        // one JET2_GXM_DISCARD=check draws it a second time with the alpha test kept
```

**Edit** `jet2/port/gxm/render_thread_vita.cpp` (the old text occurs 1 time):

```cpp
        player.set_shots(std::move(shots), discard != nullptr && std::strcmp(discard, "check") == 0);
```

with:

```cpp
        const bool check = discard != nullptr && std::strcmp(discard, "check") == 0;
        player.set_shots(std::move(shots), setup_->reference_bank != nullptr ? ShotCompare::kReferencePrograms
                                           : check ? ShotCompare::kAlphaRules
                                                   : ShotCompare::kNone);
```

**Edit** `jet2/port/gxm/decode.h` (the old text occurs 1 time):

```cpp
// A release reaches the sink in record order, but the GPU may still be reading what earlier draws used: memory is
```

with:

```cpp
// What each --shot-frames frame is drawn twice for, or kNone: once. kAlphaRules: the second drawing keeps the alpha
// test (JET2_GXM_DISCARD=check). kReferencePrograms: the second drawing takes the reference bank's programs
// (JET2_REFERENCE_BANK).
enum class ShotCompare : uint8_t { kNone, kAlphaRules, kReferencePrograms };

// A release reaches the sink in record order, but the GPU may still be reading what earlier draws used: memory is
```

**Edit** `jet2/port/gxm/decode.h` (the old text occurs 1 time):

```cpp
    // Frame shots (--shot-frames): draw with every program's alpha test while set, and write what end_frame last drew
    // into the display buffer to a file named for the frame.
    virtual void keep_alpha_test(bool keep) { (void)keep; }
```

with:

```cpp
    // Frame shots (--shot-frames): draw with every program's alpha test, or with the reference bank's programs, while
    // set, and write what end_frame last drew into the display buffer to a file named for the frame.
    virtual void keep_alpha_test(bool keep) { (void)keep; }
    virtual void use_reference_programs(bool use) { (void)use; }
```

**Edit** `jet2/port/gxm/decode.h` (the old text occurs 1 time):

```cpp
    // Frames (counted as frame()) to write shots of. With compare, each is drawn twice over, the second time with the
    // alpha test kept, and written as "rules" and "keep": the same frame's records, so the pictures differ only by what
    // the alpha rules changed.
    void set_shots(std::vector<uint32_t> frames, bool compare) {
```

with:

```cpp
    // Frames (counted as frame()) to write shots of. With a comparison, each is drawn twice over from the same records
    // and written as two pictures, which then differ only by what the second drawing changed: "rules" and "keep" for
    // the alpha rules, "new" and "reference" for the program sets. Alone it is "shot".
    void set_shots(std::vector<uint32_t> frames, ShotCompare compare) {
```

**Edit** `jet2/port/gxm/decode.h` (the old text occurs 1 time):

```cpp
    bool compare_ = false;
```

with:

```cpp
    ShotCompare compare_ = ShotCompare::kNone;
```

**Edit** `jet2/port/gxm/decode.cpp` (the old text occurs 1 time):

```cpp
// The frame has been drawn and blitted to the display buffer: write it, and draw it again with the alpha test.
void Player::shoot(const RecordHeader* end_frame) {
    sink_.write_shot(frame_, compare_ ? "rules" : "shot");
    if (compare_) {
        sink_.keep_alpha_test(true);
        for (const auto& record : replay_) play(reinterpret_cast<const RecordHeader*>(record.get()));
        play(end_frame);
        sink_.write_shot(frame_, "keep");
        sink_.keep_alpha_test(false);
    }
```

with:

```cpp
// The frame has been drawn and blitted to the display buffer: write it, and draw it again the other way (ShotCompare).
void Player::shoot(const RecordHeader* end_frame) {
    const bool compare = compare_ != ShotCompare::kNone;
    const bool programs = compare_ == ShotCompare::kReferencePrograms;
    sink_.write_shot(frame_, !compare ? "shot" : programs ? "new" : "rules");
    if (compare) {
        if (programs) sink_.use_reference_programs(true);
        else sink_.keep_alpha_test(true);
        for (const auto& record : replay_) play(reinterpret_cast<const RecordHeader*>(record.get()));
        play(end_frame);
        sink_.write_shot(frame_, programs ? "reference" : "keep");
        if (programs) sink_.use_reference_programs(false);
        else sink_.keep_alpha_test(false);
    }
```

**Edit** `jet2/port/gxm/decode.cpp` (the old text occurs 1 time):

```cpp
        if (compare_ && (type == RecordType::Draw || type == RecordType::ClearColour ||
```

with:

```cpp
        if (compare_ != ShotCompare::kNone && (type == RecordType::Draw || type == RecordType::ClearColour ||
```

**Edit** `jet2/port/gxm/gxm_sink.h` (the old text occurs 1 time):

```cpp
    void keep_alpha_test(bool keep) override { keep_alpha_test_ = keep; }
```

with:

```cpp
    void keep_alpha_test(bool keep) override { keep_alpha_test_ = keep; }
    void use_reference_programs(bool use) override { reference_programs_ = use; }
```

**Edit** `jet2/port/gxm/gxm_sink.h` (the old text occurs 1 time):

```cpp
    bool keep_alpha_test_ = false;
```

with:

```cpp
    bool keep_alpha_test_ = false;
    bool reference_programs_ = false;  // the frame compare's second drawing (ShotCompare)
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
    const ShaderRef* vertex = &draw.vertex_shader->ref;
    const ShaderRef* pixel = &draw.pixel_shader->ref;
```

with:

```cpp
    // The frame compare's second drawing takes the reference bank's programs.
    const ShaderRef* vertex = reference_programs_ ? &draw.vertex_shader->reference : &draw.vertex_shader->ref;
    const ShaderRef* pixel = reference_programs_ ? &draw.pixel_shader->reference : &draw.pixel_shader->ref;
```

**Edit** `jet2/port/host/platform_main.cpp` (the old text occurs 1 time):

```cpp
//                        --env JET2_GXM_DISCARD=check each is also drawn with every alpha test kept (-rules, -keep)
```

with:

```cpp
//                        --env JET2_GXM_DISCARD=check each is also drawn with every alpha test kept (-rules, -keep)
//                        --env JET2_REFERENCE_BANK=<bank> each is also drawn with that bank's programs (-new,
//                        -reference; build_bank.py --reference)
```

- [ ] **Step 4: Run the tests**

Python tests: `OK`. C++ command: all four suites pass, and `Vita compile check: OK` and `Vita link check: OK` are printed.

- [ ] **Step 5: Commit**

```
git -C C:\Users\jaylo\jsrf-wt\jet2-port add tools/jet2shaders/translate.py tools/jet2shaders/build_bank.py tools/jet2shaders/tests/test_build_bank.py jet2/port/gxm/programs.h jet2/port/gxm/programs.cpp jet2/port/gxm/objects.h jet2/port/gxm/gpu_gxm.h jet2/port/gxm/gpu_gxm.cpp jet2/port/gxm/gpu_gxm_vita.cpp jet2/port/gxm/render_platform.h jet2/port/gxm/render_thread_vita.cpp jet2/port/gxm/decode.h jet2/port/gxm/decode.cpp jet2/port/gxm/gxm_sink.h jet2/port/gxm/gxm_sink.cpp jet2/port/host/platform_main.cpp jet2/port/tests/bank/test_programs.cpp jet2/port/tests/ring/fakes.h jet2/port/tests/ring/test_records.cpp jet2/port/tests/sink/sink_rig.h jet2/port/tests/sink/test_sink.cpp jet2/port/tests/device/test_platform.h jet2/port/tests/device/test_device.cpp
git -C C:\Users\jaylo\jsrf-wt\jet2-port -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "jet2 gxm: draw shot frames again with a reference bank's programs" -m "Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>"
```

- [ ] **Step 6: Device check (main session only)**

This is the control of the compare itself: both sets are the same programs. Build the eboot (`JET2=/mnt/c/Users/jaylo/jsrf-ref/Jet2 bash scripts/jet2_port_build.sh` in WSL), put `bank3\bank.jet2gxm` where the device reads it, and run the title with:

```
--renderer gxm --bank <bank3> --env JET2_REFERENCE_BANK=<bank3> --shot-frames 2560,2640,2720,2800 --shot-dir <host0 folder> --run-for 104
```

The log must have `gxm: frame compare: shot frames are drawn twice`. For each of the four frames:

```
python -I tools\jet2shaders\shot_diff.py <folder>\frame2560-new.bmp <folder>\frame2560-reference.bmp
```

Confirmed: `0 of 522,240 pixels differ` four times. Any difference here is the replay's own (a target the frame reads and writes), and must be explained before the compare is used to judge a rule.

---

### Task 2: The alpha test as a float compare (finding S1)

**Why:** the generator's `int a = (int)round(saturate(result.a) * 255), r = (int)alphaReference.x; if (!(a > r)) discard;` compiles to a chain of conversions. In the title's main pixel program it is 41 cycles against 28 for the float form, where the same multiply-add feeds one `cmp.ge` (disassembly, audit). 159 of the 173 sources with a test use `a > r`; `alpha.cpp` and the census read the HLSL (`"if (!(a "`), so they are unaffected, and `has_alpha_test` and `rule_drop_alpha_test` run on the HLSL before the new rule.

The compare functions are `host/shaders.cpp`'s `tests[]`: `false`, `a < r`, `a == r`, `a <= r`, `a > r`, `a != r`, `a >= r`, `true`. `false` and `true` compare nothing and are left as written.

**Files:**
- Modify: `tools/jet2shaders/translate.py` (rule list, new rule after `rule_drop_alpha_test`, `translate`)
- Test: `tools/jet2shaders/tests/test_translate.py`, `tools/jet2shaders/tests/test_build_bank.py`

**Interfaces:**
- Consumes: `translate.translate(..., reference=False)` (task 1); `build_bank.build(..., reference=, perf=)`.
- Produces: `translate.ALPHA_COMPARE`, `translate.ALPHA_DISCARD`, `translate.rule_alpha_compare(source)`.

- [ ] **Step 1: Write the failing test**

**Edit** `tools/jet2shaders/tests/test_translate.py` (the old text occurs 1 time):

```python
import os
import sys
import unittest
```

with:

```python
import math
import os
import sys
import unittest
```

**Edit** `tools/jet2shaders/tests/test_translate.py` (the old text occurs 1 time):

```python
if __name__ == '__main__':
```

with:

```python
def alpha_tested(compare):
    """A pixel program with the generator's alpha test of `compare`, written here by hand."""
    return ('float4 main(float4 tint : COLOR0) : SV_Target {\n'
            '\tfloat4 result = tint;\n'
            '\t{\n\t\tint a = (int)round(saturate(result.a) * 255), r = (int)alphaReference.x;\n'
            '\t\tif (!(%s)) discard;\n\t}\n'
            '\treturn result;\n}\n' % compare)


class AlphaCompareTest(unittest.TestCase):
    def check(self, compare, discard):
        cg = translate.translate(alpha_tested(compare)).cg
        self.assertIn('float y = saturate(result.a) * 255 + 0.5, r = alphaReference.x;', cg)
        self.assertIn('if (%s) discard;' % discard, cg)
        self.assertNotIn('(int)', cg)

    def test_greater(self):
        self.check('a > r', 'y < r + 1')

    def test_greater_or_equal(self):
        self.check('a >= r', 'y < r')

    def test_less(self):
        self.check('a < r', '!(y < r)')

    def test_less_or_equal(self):
        self.check('a <= r', '!(y < r + 1)')

    def test_equal(self):
        self.check('a == r', '!(y >= r && y < r + 1)')

    def test_not_equal(self):
        self.check('a != r', 'y >= r && y < r + 1')

    def test_never_and_always_stay_as_written(self):
        for compare in ('false', 'true'):
            self.assertIn('if (!(%s)) discard;' % compare, translate.translate(alpha_tested(compare)).cg)

    def test_a_reference_translation_keeps_the_integers(self):
        cg = translate.translate(alpha_tested('a > r'), reference=True).cg
        self.assertIn('int a = (int)round(saturate(result.a) * 255), r = (int)alphaReference.x;', cg)

    def test_the_variant_without_the_test_is_still_found_and_made(self):
        source = alpha_tested('a >= r')
        self.assertTrue(translate.has_alpha_test(source))
        self.assertNotIn('discard', translate.translate(source, alpha_test=False).cg)

    def test_each_form_discards_exactly_when_the_integers_do(self):
        values = [k + d for k in range(256) for d in (0.0, 0.001, 0.25, 0.5, 0.999)]
        for compare, discard in translate.ALPHA_DISCARD.items():
            new = discard.replace('!', 'not ').replace('&&', 'and')
            for r in range(256):
                for y in values[max(0, 5 * (r - 2)):5 * (r + 3)]:
                    old = not eval(compare, {'a': math.floor(y), 'r': r})
                    self.assertEqual(eval(new, {'y': y, 'r': r}), old, (compare, r, y))


if __name__ == '__main__':
```

**Edit** `tools/jet2shaders/tests/test_build_bank.py` (the old text occurs 1 time):

```python
            self.assertTrue((root / 'bank' / build_bank.BANK_FILE).is_file())
```

with:

```python
            self.assertTrue((root / 'bank' / build_bank.BANK_FILE).is_file())

    def test_the_float_alpha_test_compiles_for_every_compare_function_and_costs_less(self):
        program = ('struct V2P { float4 place : SV_Position; float4 tint : COLOR0; };\n'
                   'cbuffer C : register(b1) { float4 alphaReference; };\n'
                   'float4 main(V2P i) : SV_Target {\n'
                   '\tfloat4 result = i.tint;\n'
                   '\t{\n\t\tint a = (int)round(saturate(result.a) * 255), r = (int)alphaReference.x;\n'
                   '\t\tif (!(%s)) discard;\n\t}\n'
                   '\treturn result;\n}\n')
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / 'hlsl').mkdir()
            for number, compare in enumerate(('a > r', 'a >= r', 'a < r', 'a <= r', 'a == r', 'a != r')):
                (root / 'hlsl' / ('%d.hlsl' % number)).write_bytes((program % compare).encode())
            tools = build_bank.sdk_tools(os.environ['JSRF_PSP2CGC'])
            cycles = {}
            for reference in (False, True):
                manifest = build_bank.build(root / 'hlsl', root / str(reference), tools, jobs=4, perf=True,
                                            fallbacks=False, log=lambda text: None, reference=reference)
                self.assertEqual([(e['name'], e.get('messages')) for e in manifest['entries'] if not e['ok']], [])
                cycles[reference] = {e['source']: e['perf']['cycles'] for e in manifest['entries']
                                     if e['variant'] == 'full'}
            for name in ('0.hlsl', '1.hlsl'):   # greater and greater-or-equal, the forms the title uses
                self.assertLess(cycles[False][name], cycles[True][name], name)
```

- [ ] **Step 2: Run it and see it fail**

Run the Python tests. Expected: `AlphaCompareTest` fails (`'float y = ...' not found`, `module 'translate' has no attribute 'ALPHA_DISCARD'`), and the real-compiler test fails on `assertLess` with equal cycles.

- [ ] **Step 3: Implement**

**Edit** `tools/jet2shaders/translate.py` (the old text occurs 1 time):

```python
  rule_relative_reads          the address clamped where it is written, table[address + k] read directly (cost)
```

with:

```python
  rule_alpha_compare           (not in the reference) the alpha test as a float compare (cost)
  rule_relative_reads          the address clamped where it is written, table[address + k] read directly (cost)
```

**Edit** `tools/jet2shaders/translate.py` (the old text occurs 1 time):

```python
# ---------------------------------------------------------------------------------------------------------------
# What is left of HLSL after the rules
```

with:

```python
# The alpha test with any of the generator's compare functions (Jet2 host/shaders.cpp, tests[]: "false", "a < r",
# "a == r", "a <= r", "a > r", "a != r", "a >= r", "true"). "false" and "true" compare nothing and stay as written.
ALPHA_COMPARE = re.compile(
    r'\t\{\r?\n\t\tint a = \(int\)round\(saturate\(result\.a\) \* 255\), r = \(int\)alphaReference\.x;\r?\n'
    r'\t\tif \(!\((a (?:<=?|==|!=|>=?) r)\)\) discard;\r?\n\t\}\r?\n')
# For each compare function, when the fragment is discarded: !(a OP r) with a = floor(y) (rule_alpha_compare).
ALPHA_DISCARD = {
    'a > r': 'y < r + 1',
    'a >= r': 'y < r',
    'a < r': '!(y < r)',
    'a <= r': '!(y < r + 1)',
    'a == r': '!(y >= r && y < r + 1)',
    'a != r': 'y >= r && y < r + 1',
}


def rule_alpha_compare(source):
    """The generator rounds alpha to an integer and compares integers, which psp2cgc builds as a chain of conversions
    (the title's main pixel program: 41 cycles as written, 28 with this rule, where the rounding's multiply-add feeds
    one compare). The integers are not needed. Cg's round(x) is floor(x + 0.5) (seen in the disassembly: one
    multiply-add, one floor), so with y = saturate(result.a) * 255 + 0.5 the integer a is floor(y). alphaReference.x is
    a whole number from 0 to 255 (Jet2 host/device.cpp:3205 writes (float)(rs[RS_ALPHAREF] & 255)), and for a whole r:
    floor(y) > r is y >= r + 1, floor(y) >= r is y >= r, and floor(y) == r is r <= y < r + 1. The proof is for numbers:
    only a NaN alpha, which no finite combiner input makes, could differ."""
    def compare(match):
        return ('\t{\n\t\tfloat y = saturate(result.a) * 255 + 0.5, r = alphaReference.x;\n'
                '\t\tif (%s) discard;\n\t}\n' % ALPHA_DISCARD[match.group(1)])
    return ALPHA_COMPARE.sub(compare, source)


# ---------------------------------------------------------------------------------------------------------------
# What is left of HLSL after the rules
```

**Edit** `tools/jet2shaders/translate.py` (the old text occurs 1 time):

```python
    cg = rule_relative_reads(source if alpha_test else rule_drop_alpha_test(source))
```

with:

```python
    cg = source if alpha_test else rule_drop_alpha_test(source)
    if not reference:
        cg = rule_alpha_compare(cg)
    cg = rule_relative_reads(cg)
```

- [ ] **Step 4: Run the tests**

Python tests: `OK`, the real-compiler tests included. If `assertLess` fails for `0.hlsl` or `1.hlsl`, stop: compare the two programs' `psp2shaderperf -disasm` output and report both; do not change the rule by trial.

- [ ] **Step 5: Commit**

```
git -C C:\Users\jaylo\jsrf-wt\jet2-port add tools/jet2shaders/translate.py tools/jet2shaders/tests/test_translate.py tools/jet2shaders/tests/test_build_bank.py
git -C C:\Users\jaylo\jsrf-wt\jet2-port -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "jet2 shaders: compare the alpha test in floats" -m "Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>"
```

- [ ] **Step 6: Device check (main session only)**

Build the bank (command above, `bank-m29b`). Pixels: run task 1's Step 6 with `--bank <bank-m29b> --env JET2_REFERENCE_BANK=<bank3>`; confirmed is `0 of 522,240 pixels differ` on all four `-new`/`-reference` pairs, and no `skipped no_programs` in the frame lines. Any differing pixel: revert the commit.

Time: without the reference variable, `gxm scene 0 ... GPU ms vertex V fragment F`. Today (bank3, flyover 48 to 76 s): fragment 45.41 ms (characters 43.56, later 37.07). Expected lower. The size of the saving is not known: if the line does not move, keep the rule (exact and free). Static check: `badddda2d42b7664` 41 to 28 cycles in `bank-m29b\summary` output or its manifest.

---

### Task 3: Drop the repeated saturate of a pass-through stage (finding S2)

**Why:** a texture stage that passes `current` through (`colour = current; alpha = current; current = saturate(float4(colour.rgb, alpha.a));`) costs 4 to 6 cycles and changes nothing once `current` is saturated; 176 of the 504 compiled stage programs have one (checked on `bank3\work`). The first saturation of a chain must stay, since `current` starts as the unsaturated diffuse colour.

**Files:**
- Modify: `tools/jet2shaders/translate.py` (rule list, new rule, `translate`)
- Test: `tools/jet2shaders/tests/test_translate.py`

**Interfaces:**
- Consumes: `translate.translate(..., reference=)` with `rule_alpha_compare` (tasks 1, 2).
- Produces: `translate.STAGE_BLOCK`, `translate.PASSED_THROUGH`, `translate.rule_drop_repeated_saturate(source)`.

- [ ] **Step 1: Write the failing test**

**Edit** `tools/jet2shaders/tests/test_translate.py` (the old text occurs 1 time):

```python
if __name__ == '__main__':
```

with:

```python
def stage(colour, alpha, target='current'):
    """One texture stage as the stage path writes it."""
    return ('\t{\n\t\tfloat4 colour = %s;\n\t\tfloat4 alpha = %s;\n'
            '\t\t%s = saturate(float4(colour.rgb, alpha.a));\n\t}\n' % (colour, alpha, target))


STAGES_HEAD = '\tfloat4 current = v0, temporary = 0;\n'
PASSED = stage('current', 'current')
MODULATE = stage('t0 * current', 't0 * current')


class RepeatedSaturateTest(unittest.TestCase):
    def test_a_pass_through_after_a_saturating_stage_is_dropped(self):
        source = STAGES_HEAD + MODULATE + PASSED + PASSED + '\tfloat4 result = current;\n'
        self.assertEqual(translate.rule_drop_repeated_saturate(source),
                         STAGES_HEAD + MODULATE + '\tfloat4 result = current;\n')

    def test_the_first_saturation_of_a_chain_stays(self):
        self.assertEqual(translate.rule_drop_repeated_saturate(STAGES_HEAD + PASSED + PASSED), STAGES_HEAD + PASSED)

    def test_a_write_of_temporary_does_not_saturate_current(self):
        source = STAGES_HEAD + stage('t0', 't0', 'temporary') + PASSED
        self.assertEqual(translate.rule_drop_repeated_saturate(source), source)

    def test_a_stage_that_computes_something_is_kept(self):
        for block in (stage('current', 't0'), stage('temporary', 'current'), stage('current', 'current', 'temporary')):
            source = STAGES_HEAD + MODULATE + block
            self.assertEqual(translate.rule_drop_repeated_saturate(source), source)

    def test_translate_drops_it_except_in_the_reference(self):
        source = ('float4 main(float4 v0 : COLOR0) : SV_Target {\n' + STAGES_HEAD
                  + stage('v0 * v0', 'v0') + PASSED + '\treturn current;\n}\n')
        self.assertEqual(translate.translate(source).cg.count('current = saturate('), 1)
        self.assertEqual(translate.translate(source, reference=True).cg.count('current = saturate('), 2)


if __name__ == '__main__':
```

- [ ] **Step 2: Run it and see it fail**

Run the Python tests. Expected: `AttributeError: module 'translate' has no attribute 'rule_drop_repeated_saturate'`, and the translate test counts 2.

- [ ] **Step 3: Implement**

**Edit** `tools/jet2shaders/translate.py` (the old text occurs 1 time):

```python
  rule_alpha_compare           (not in the reference) the alpha test as a float compare (cost)
```

with:

```python
  rule_alpha_compare           (not in the reference) the alpha test as a float compare (cost)
  rule_drop_repeated_saturate  (not in the reference) a texture stage that only saturates again removed (cost)
```

**Edit** `tools/jet2shaders/translate.py` (the old text occurs 1 time):

```python
# ---------------------------------------------------------------------------------------------------------------
# What is left of HLSL after the rules
```

with:

```python
# ---------------------------------------------------------------------------------------------------------------
# Texture stages that change nothing

# One stage of the texture-stage path (Jet2 host/shaders.cpp TextureStages): its saturated result goes to current or to
# temporary.
STAGE_BLOCK = re.compile(
    r'\t\{\r?\n\t\tfloat4 colour = [^\n]*;\r?\n\t\tfloat4 alpha = [^\n]*;\r?\n'
    r'\t\t(current|temporary) = saturate\(float4\(colour\.rgb, alpha\.a\)\);\r?\n\t\}\r?\n')
# The stage that only passes current through.
PASSED_THROUGH = re.compile(
    r'\t\{\r?\n\t\tfloat4 colour = current;\r?\n\t\tfloat4 alpha = current;\r?\n'
    r'\t\tcurrent = saturate\(float4\(colour\.rgb, alpha\.a\)\);\r?\n\t\}\r?\n')


def rule_drop_repeated_saturate(source):
    """A stage that passes current through saturates it and does nothing else, and saturating a saturated value gives
    the same value: once an earlier stage has written current, such a stage is removed (176 of the 504 compiled
    texture-stage programs have one, 4 to 6 cycles each). The first saturation of a chain stays: current starts as the
    diffuse colour, which nothing has saturated."""
    saturated = False

    def stage(match):
        nonlocal saturated
        if saturated and PASSED_THROUGH.fullmatch(match.group(0)):
            return ''
        saturated = saturated or match.group(1) == 'current'
        return match.group(0)

    return STAGE_BLOCK.sub(stage, source)


# ---------------------------------------------------------------------------------------------------------------
# What is left of HLSL after the rules
```

**Edit** `tools/jet2shaders/translate.py` (the old text occurs 1 time):

```python
        cg = rule_alpha_compare(cg)
    cg = rule_relative_reads(cg)
```

with:

```python
        cg = rule_alpha_compare(cg)
        cg = rule_drop_repeated_saturate(cg)
    cg = rule_relative_reads(cg)
```

- [ ] **Step 4: Run the tests**

Python tests: `OK`.

- [ ] **Step 5: Commit**

```
git -C C:\Users\jaylo\jsrf-wt\jet2-port add tools/jet2shaders/translate.py tools/jet2shaders/tests/test_translate.py
git -C C:\Users\jaylo\jsrf-wt\jet2-port -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "jet2 shaders: drop texture stages that only saturate again" -m "Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>"
```

- [ ] **Step 6: Device check (main session only)**

Build `bank-m29b` again. Pixels: `--bank <bank-m29b> --env JET2_REFERENCE_BANK=<bank3>`, four shot frames; confirmed is 0 differing pixels (this covers tasks 2 and 3 together). Any differing pixel: revert this commit and test task 2 alone again.

Time: scene 0 fragment ms, against task 2's run. Static check: `badddda2d42b7664` noblur-notest 19 to 15 cycles. If the line does not move, keep it (exact and free).

---

### Task 4: Every vertex program in parallel mode (finding S3)

**Why:** a program with dynamic flow control runs per instance, one vertex a thread; parallel mode runs up to four (Graphics Internals Guide, lines 236-237). Today all 127 NV2A and 137 of 268 fixed-function programs are per-instance, and so are the four transformed fallbacks (ids 0 to 3; the audit did not look at them), which draw the sink's clear and blit quads. Static: title NV2A mean 94.5 to 86.6 cycles; all 127 NV2A parallel (mean 102.6 to 95.0); all 268 fixed-function parallel; the title's 2D program `cc3f9ebc1d5ffdb5` 37 to 31. The `w` guards are already predicated and `reverse.z` is static flow control: they stay.

The frame compare does not swap fallbacks. Their change keeps the expression and the condition and only computes the quotient before the select, and every quad has `w` = 1 (`quads.cpp`). Compiled while planning: each of the four is 28 cycles per-instance today and 28 cycles parallel in the new form.

**Files:**
- Modify: `tools/jet2shaders/translate.py` (`rule_relative_reads`, new `rule_parallel_vertex`, `translate`), `tools/jet2shaders/build_bank.py` (new `require_parallel`, `build`), `tools/jet2shaders/fallback/vertex.cg` (`clip_position`)
- Test: `tools/jet2shaders/tests/test_translate.py`, `tools/jet2shaders/tests/test_build_bank.py`

**Interfaces:**
- Consumes: `build_bank.measure(entry, out, tools, timeout)`, `gxmbank.parse_shaderperf` (`{'cycles', 'mode', ...}`, mode `parallel` or `per-instance`), `translate(..., reference=)`.
- Produces: `translate.rule_relative_reads(source, branchless=True)`, `translate.rule_parallel_vertex(source)`, `build_bank.require_parallel(entry)`; a failed entry has `error_kind` `perf: per-instance mode`.

- [ ] **Step 1: Write the failing test**

**Edit** `tools/jet2shaders/tests/test_translate.py` (the old text occurs 1 time):

```python
        self.assertIn('float address = floor(f(x) + 0.5); '
                      'at = (int)(address >= -3.0 ? (address <= 31.0 ? address : 31.0) : -3.0);', cg)
```

with:

```python
        self.assertIn('float address = floor(f(x) + 0.5); float top = min(address, 31.0); '
                      'float pick = address >= -3.0 ? top : -3.0; at = (int)pick;', cg)
```

**Edit** `tools/jet2shaders/tests/test_translate.py` (the old text occurs 1 time):

```python
        self.assertEqual(cg.count('at = (int)(address >= 0.0 ? (address <= 41.0 ? address : 41.0) : 0.0);'), 2)
        self.assertEqual(cg.count('{ float address = floor('), 2)
```

with:

```python
        self.assertEqual(cg.count('float pick = address >= 0.0 ? top : 0.0; at = (int)pick;'), 2)
        self.assertEqual(cg.count('{ float address = floor('), 2)

    def test_the_reference_keeps_the_nested_selects(self):
        cg = translate.rule_relative_reads(CHECKED + 'at = (int)floor(x);\nr = Pick(0 + at);\n', branchless=False)
        self.assertIn('at = (int)(address >= 0.0 ? (address <= 41.0 ? address : 41.0) : 0.0);', cg)
```

**Edit** `tools/jet2shaders/tests/test_translate.py` (the old text occurs 1 time):

```python
if __name__ == '__main__':
```

with:

```python
RECIPROCAL = ('float Inverse(float v) {\n'
              '\tfloat q = v == 0 ? 100.0 : 1.0 / v;\n'
              '\treturn q > 0 ? clamp(q, 0.5, 100.0) : clamp(q, -100.0, -0.5);\n'
              '}\n')


class ParallelVertexTest(unittest.TestCase):
    def test_the_clamped_reciprocal_selects_between_locals(self):
        self.assertEqual(squeeze(translate.rule_parallel_vertex(RECIPROCAL)),
                         'float Inverse(float v) { float inverse = 1.0 / v; float q = v == 0 ? 100.0 : inverse; '
                         'float above = clamp(q, 0.5, 100.0); float below = clamp(q, -100.0, -0.5); '
                         'return q > 0 ? above : below; }')

    def test_the_attenuation_selects_a_quotient_computed_first(self):
        cg = translate.rule_parallel_vertex(
            '\t\tfloat atten = dist > lamps[2].reach.w ? 0 : 1.0 / max(dot(k, float3(1, dist, dist * dist)), 1e-6);\n')
        self.assertEqual(cg, '\t\tfloat falloff = 1.0 / max(dot(k, float3(1, dist, dist * dist)), 1e-6);\n'
                             '\t\tfloat atten = dist > lamps[2].reach.w ? 0 : falloff;\n')

    def test_the_specular_term_is_summed_first_and_selected(self):
        cg = translate.rule_parallel_vertex('\t\tif (nl > 0) specular += atten * tint * pow(x, 4);\n')
        self.assertEqual(cg, '\t\tfloat3 litSpecular = specular + (atten * tint * pow(x, 4));\n'
                             '\t\tspecular = nl > 0 ? litSpecular : specular;\n')

    def test_the_edge_shift_is_assigned_under_ifs(self):
        cg = translate.rule_parallel_vertex(
            '\tfloat2 ndc = float2(v0.x * 2 - 1 + (v0.x <= 0 ? 0 : depthRange.z), '
            '1 - v0.y * 2 - (v0.y <= 0 ? 0 : depthRange.w));\n')
        self.assertEqual(cg, '\tfloat shiftX = depthRange.z, shiftY = depthRange.w;\n'
                             '\tif (v0.x <= 0) shiftX = 0;\n'
                             '\tif (v0.y <= 0) shiftY = 0;\n'
                             '\tfloat2 ndc = float2(v0.x * 2 - 1 + shiftX, 1 - v0.y * 2 - shiftY);\n')

    def test_a_reference_translation_keeps_the_ternaries(self):
        source = RECIPROCAL + 'float4 main(float4 p : ATTR0) : SV_Position { return p * Inverse(p.w); }\n'
        self.assertIn('return q > 0 ? clamp', translate.translate(source, reference=True).cg)
        self.assertIn('return q > 0 ? above : below;', translate.translate(source).cg)


if __name__ == '__main__':
```

**Edit** `tools/jet2shaders/tests/test_build_bank.py` (the old text occurs 1 time):

```python
    def __init__(self, fail=False, varyings=('position0', 'color0', 'texcoord0')):
        self.fail = fail
        self.varyings = varyings
        self.compiled = []
```

with:

```python
    def __init__(self, fail=False, varyings=('position0', 'color0', 'texcoord0'), per_instance=()):
        self.fail = fail
        self.varyings = varyings
        self.per_instance = per_instance   # name prefixes psp2shaderperf reports in per-instance mode
        self.compiled = []
        self.measured = []

    def shaderperf(self, gxp_path, timeout):
        name = Path(gxp_path).stem
        self.measured.append(name)
        mode = 'per-instance' if name.startswith(tuple(self.per_instance)) else 'parallel'
        return 'Total estimated cost: 10 cycles, %s mode\nRegister count: 4 PAs, 4 temps, 8 SAs\n' % mode
```

**Edit** `tools/jet2shaders/tests/test_build_bank.py` (the old text occurs 1 time):

```python
class MissFileTest(unittest.TestCase):
```

with:

```python
class ParallelModeTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary.name)
        (self.root / 'hlsl').mkdir()
        (self.root / 'hlsl' / 'a.hlsl').write_bytes(VERTEX.encode())
        (self.root / 'hlsl' / 'b.hlsl').write_bytes(PIXEL.encode())
        self.vertex = build_bank.bank_name(VERTEX.encode())

    def tearDown(self):
        self.temporary.cleanup()

    def build(self, tools, **options):
        return build_bank.build(self.root / 'hlsl', self.root / 'bank', tools, jobs=1, log=lambda text: None,
                                **options)

    def failed(self, manifest):
        return [(e['name'], e['error_kind']) for e in manifest['entries'] if not e['ok']]

    def test_every_vertex_program_is_measured_and_no_other(self):
        tools = FakeTools()
        self.build(tools, fallbacks=False)
        self.assertEqual(tools.measured, [self.vertex])

    def test_a_vertex_program_in_per_instance_mode_fails_the_build(self):
        manifest = self.build(FakeTools(per_instance=(self.vertex,)), fallbacks=False)
        self.assertEqual(self.failed(manifest), [(self.vertex, 'perf: per-instance mode')])

    def test_the_fallback_vertex_programs_are_checked_too(self):
        manifest = self.build(FakeTools(per_instance=('0000000000000003-fallback',)))
        self.assertEqual(self.failed(manifest), [('0000000000000003-fallback', 'perf: per-instance mode')])

    def test_a_reference_build_is_not_checked(self):
        tools = FakeTools(per_instance=(self.vertex,))
        manifest = self.build(tools, fallbacks=False, reference=True)
        self.assertEqual(self.failed(manifest), [])
        self.assertEqual(tools.measured, [])

    def test_an_unchanged_program_is_checked_again_without_being_measured_again(self):
        self.build(FakeTools(), fallbacks=False)
        again = FakeTools()
        self.assertEqual(self.failed(self.build(again, fallbacks=False)), [])
        self.assertEqual(again.measured, [])


class MissFileTest(unittest.TestCase):
```

- [ ] **Step 2: Run it and see it fail**

Run the Python tests. Expected: `rule_parallel_vertex` missing, `rule_relative_reads() got an unexpected keyword argument 'branchless'`, the two `RelativeReadTest` texts not found, and `ParallelModeTest` with nothing measured and nothing failed.

- [ ] **Step 3: Implement**

First the translator.

**Edit** `tools/jet2shaders/translate.py` (the old text occurs 1 time):

```python
  rule_relative_reads          the address clamped where it is written, table[address + k] read directly (cost)
```

with:

```python
  rule_parallel_vertex         (not in the reference) vertex programs without dynamic flow control (guide 236-237)
  rule_relative_reads          the address clamped where it is written, table[address + k] read directly (cost)
```

**Edit** `tools/jet2shaders/translate.py` (the old text occurs 1 time):

```python
def rule_relative_reads(source):
```

with:

```python
def rule_relative_reads(source, branchless=True):
```

**Edit** `tools/jet2shaders/translate.py` (the old text occurs 1 time):

```python
    instead of zero. A source with a read or a write of another shape keeps its checks."""
```

with:

```python
    instead of zero. A source with a read or a write of another shape keeps its checks. branchless=False writes the
    clamp as it was before M29b (translate's reference)."""
```

**Edit** `tools/jet2shaders/translate.py` (the old text occurs 1 time):

```python
        # Comparisons, not clamp(): they are false for a NaN, which so takes the low end.
        statement = ('{ float address = floor(%s); %s = (int)(address >= %.1f ? (address <= %.1f ? address : %.1f) '
                     ': %.1f); }' % (value, address, low, high, high, low))
```

with:

```python
        # Comparisons, not clamp(): they are false for a NaN, which so takes the low end. Two locals, because psp2cgc
        # builds the nested selects as a branch, and a program with one runs per instance.
        if branchless:
            statement = ('{ float address = floor(%s); float top = min(address, %.1f); '
                         'float pick = address >= %.1f ? top : %.1f; %s = (int)pick; }'
                         % (value, high, low, low, address))
        else:
            statement = ('{ float address = floor(%s); %s = (int)(address >= %.1f ? (address <= %.1f ? address : %.1f) '
                         ': %.1f); }' % (value, address, low, high, high, low))
```

**Edit** `tools/jet2shaders/translate.py` (the old text occurs 1 time):

```python
# ---------------------------------------------------------------------------------------------------------------
# What is left of HLSL after the rules
```

with:

```python
# ---------------------------------------------------------------------------------------------------------------
# Vertex programs without dynamic flow control. A program with it runs per instance, one vertex a thread, where the
# parallel mode runs up to four (Graphics Internals Guide, lines 236-237). psp2cgc builds some ternaries and ifs of the
# generator's vertex programs as branches: each is rewritten so that both sides are computed into locals and one is
# selected, or assigned under a predicate. Only the chosen side is written, so a NaN or an infinity on the other side
# cannot reach the result; lerp, step or a 0/1 factor would let it. build_bank.py fails a build that still has a
# per-instance vertex program, so a construct these patterns miss is noticed there.

# A reciprocal with its zero case and then a sign-keeping clamp in two ternaries (the generator's RCC), by its shape.
SIGNED_CLAMP = re.compile(
    r'float (?P<name>\w+) = (?P<x>\w+) == 0 \? (?P<zero>[^:;]+) : 1\.0 / (?P=x);\s*'
    r'return (?P=name) > 0 \? (?P<above>clamp\([^;]*?\)) : (?P<below>clamp\([^;]*?\));')
# A light's attenuation: none beyond its range, else one over a polynomial of the distance.
ATTENUATION = re.compile(r'^(?P<indent>[ \t]*)float atten = (?P<beyond>dist > [\w\[\]\.]+) \? 0 : '
                         r'(?P<falloff>1\.0 / max\([^;]*\));', re.M)
# A light's specular term, added where the surface faces it.
SPECULAR = re.compile(r'^(?P<indent>[ \t]*)if \(nl > 0\) specular \+= (?P<term>[^;]*);', re.M)
# A transformed vertex's half-pixel shift, which a vertex on the target's left or top edge does not take.
EDGE_SHIFT = re.compile(
    r'^(?P<indent>[ \t]*)float2 ndc = float2\((?P<x>[^,;]*?) \+ \(v0\.x <= 0 \? 0 : depthRange\.z\), '
    r'(?P<y>[^,;]*?) - \(v0\.y <= 0 \? 0 : depthRange\.w\)\);', re.M)


def select_signed_clamp(match):
    return ('float inverse = 1.0 / %(x)s;\n'
            '\tfloat %(name)s = %(x)s == 0 ? %(zero)s : inverse;\n'
            '\tfloat above = %(above)s;\n'
            '\tfloat below = %(below)s;\n'
            '\treturn %(name)s > 0 ? above : below;' % match.groupdict())


def rule_parallel_vertex(source):
    source = SIGNED_CLAMP.sub(select_signed_clamp, source)
    source = ATTENUATION.sub(
        r'\g<indent>float falloff = \g<falloff>;\n\g<indent>float atten = \g<beyond> ? 0 : falloff;', source)
    source = SPECULAR.sub(
        r'\g<indent>float3 litSpecular = specular + (\g<term>);\n'
        r'\g<indent>specular = nl > 0 ? litSpecular : specular;', source)
    # An if around one assignment compiles to predication, where the ternary inside the constructor compiles to a branch
    # (cc3f9ebc1d5ffdb5, the title's 2D program: 37 cycles per instance as written, 31 parallel).
    return EDGE_SHIFT.sub(
        r'\g<indent>float shiftX = depthRange.z, shiftY = depthRange.w;\n'
        r'\g<indent>if (v0.x <= 0) shiftX = 0;\n'
        r'\g<indent>if (v0.y <= 0) shiftY = 0;\n'
        r'\g<indent>float2 ndc = float2(\g<x> + shiftX, \g<y> - shiftY);', source)


# ---------------------------------------------------------------------------------------------------------------
# What is left of HLSL after the rules
```

**Edit** `tools/jet2shaders/translate.py` (the old text occurs 1 time):

```python
        cg = rule_drop_repeated_saturate(cg)
    cg = rule_relative_reads(cg)
```

with:

```python
        cg = rule_drop_repeated_saturate(cg)
        cg = rule_parallel_vertex(cg)
    cg = rule_relative_reads(cg, branchless=not reference)
```

Then the build check.

**Edit** `tools/jet2shaders/build_bank.py` (the old text occurs 1 time):

```python
def previous_entries(out):
```

with:

```python
def require_parallel(entry):
    """Fails a vertex entry that psp2shaderperf does not report in parallel mode. A program with dynamic flow control
    runs per instance, one vertex a thread, where parallel mode runs up to four (Graphics Internals Guide, lines
    236-237); every vertex program of the bank is written to stay parallel (translate.py, fallback/vertex.cg)."""
    mode = entry['perf'].get('mode', 'unreported')   # a psp2shaderperf timeout reports none
    if mode != 'parallel':
        entry.update(ok=False, error_kind='perf: %s mode' % mode,
                     messages='psp2shaderperf reports this vertex program in %s mode' % mode)


def previous_entries(out):
```

**Edit** `tools/jet2shaders/build_bank.py` (the old text occurs 1 time):

```python
        if perf:
            todo = [e for e in entries if e['ok'] and 'perf' not in e]
            for entry, found in zip(todo, pool.map(lambda e: measure(e, out, tools, 120), todo)):
                entry['perf'] = found
    manifest = {'schema': SCHEMA, 'compiler': compiler, 'entries': entries}
```

with:

```python
        # Every vertex program is measured, for require_parallel; the rest only with perf. A reference build is the
        # programs as they were, some of them per instance, so it is not checked.
        todo = [e for e in entries
                if e['ok'] and 'perf' not in e and (perf or (e['stage'] == 'vertex' and not reference))]
        for entry, found in zip(todo, pool.map(lambda e: measure(e, out, tools, 120), todo)):
            entry['perf'] = found
    if not reference:
        for entry in entries:
            if entry['ok'] and entry['stage'] == 'vertex':
                require_parallel(entry)
    manifest = {'schema': SCHEMA, 'compiler': compiler, 'entries': entries}
```

Run the Python tests with `JSRF_PSP2CGC` set now. Expected: the hand-written pair's real-compiler test fails, listing `0000000000000000-fallback` to `0000000000000003-fallback` as per-instance. That is the last fix.

**Edit** `tools/jet2shaders/fallback/vertex.cg` (the old text occurs 1 time):

```cpp
    float w = vertex.w != 0 ? abs(1.0 / vertex.w) : 1.0;
```

with:

```cpp
    // The quotient first, then the select: with the division inside the ternary psp2cgc branches, and a program with a
    // branch runs per instance, which build_bank.py refuses. abs() stays with the division: moving only the division
    // out still branches.
    float inverse = abs(1.0 / vertex.w);
    float w = vertex.w != 0 ? inverse : 1.0;
```

- [ ] **Step 4: Run the tests**

1. Python tests with `JSRF_PSP2CGC`: `OK`.
2. The bank build. Expected: `bank: 1434 programs, 1434 compiled, 0 failed` (404 of them vertex programs, all parallel, or the build would list failures).
3. The reference translation is still today's (Git Bash, from the worktree root):

```bash
python -B - <<'EOF'
import hashlib, json, pathlib, sys
sys.path.insert(0, 'tools/jet2shaders')
import translate
root = pathlib.Path('C:/Users/jaylo/jsrf-wt/jet2.out/shaders')
count = differ = 0
for entry in json.loads((root / 'bank3/manifest.json').read_text())['entries']:
    if entry['variant'] == 'fallback':
        continue
    source = (root / 'hlsl' / entry['source']).read_bytes().decode('utf-8')
    variant = entry['variant']
    cg = translate.translate(source, blur=variant in ('full', 'notest'), alpha_test=not variant.endswith('notest'),
                             reference=True).cg
    count += 1
    differ += hashlib.sha256(cg.encode('utf-8')).hexdigest() != entry['cg_sha256']
print(count, differ)
EOF
```

Expected: `1424 0`.

- [ ] **Step 5: Commit**

```
git -C C:\Users\jaylo\jsrf-wt\jet2-port add tools/jet2shaders/translate.py tools/jet2shaders/build_bank.py tools/jet2shaders/fallback/vertex.cg tools/jet2shaders/tests/test_translate.py tools/jet2shaders/tests/test_build_bank.py
git -C C:\Users\jaylo\jsrf-wt\jet2-port -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "jet2 shaders: keep every vertex program in parallel mode, and check it" -m "Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>"
```

- [ ] **Step 6: Device check (main session only)**

Pixels: `--bank <bank-m29b> --env JET2_REFERENCE_BANK=<bank3>`, four shot frames; confirmed is 0 differing pixels. Also look at one `-new` picture: the clear and blit quads (which the compare does not swap) must be right. Any difference: revert.

Time: `gxm scene 0 ... GPU ms vertex`. Today (flyover) 17.34 ms (characters 9.09, later 12.71). Expected lower; the milliseconds cannot be predicted from the static figures. If the line does not move, keep it (exact and free).

---

### Task 5: A variant without the texture-scale multiply (finding S4)

**Why:** every 2D read is `FetchN((i.tK).xy * textureScale[K].xy)`, and the multiply makes it a dependent read; the PDS prefetches only a coordinate taken from the interpolator as it is (Graphics Internals Guide, line 307). The scale is (1, 1) for every texture but a linear one (sampled targets, video). This is the one rule whose exactness the device decides: the iterator's coordinates and the program's may differ in the last bits.

**The variant set.** Two variants, built only from the two without blur (a draw that takes a blur tap has arithmetic anyway) and only for sources with at least one plain read: `noblur-noscale` (5) and `noblur-notest-noscale` (6). Projected reads keep their division and scale: the audit's `tex2Dproj` form is not shown to be exact. On today's sources: 151 `noblur-noscale` and 71 `noblur-notest-noscale`, 222 programs, about 153 KB (+5%) on 1434 programs and 2,885,652 bytes. The audit's 474 programs and 349 KB included the projected rewrites; `e891d9455b4ff8d3`, a title program, reads only projected and gains nothing.

**Format.** `BANK_FORMAT` and the manifest's `SCHEMA` stay 1: the layout does not change. An older eboot refuses a new bank (`an entry has an unknown stage or variant`); the new eboot reads older banks, which is what the reference needs.

**Files:**
- Modify: `tools/jet2shaders/translate.py`, `tools/jet2shaders/build_bank.py` (`BANK_VARIANTS`, `variants_of`, `build_one`, `build`)
- Modify: `jet2/port/gxm/bank.h`, `bank.cpp`, `programs.h`, `programs.cpp`, `records.h`, `encode.h`, `encode.cpp`, `decode.h`, `decode.cpp`, `gpu_gxm.cpp`, `gxm_sink.h`, `gxm_sink.cpp`
- Test: `tools/jet2shaders/tests/test_translate.py`, `test_build_bank.py`, `jet2/port/tests/bank/test_bank.cpp`, `test_programs.cpp`, `tests/ring/fakes.h`, `test_records.cpp`, `tests/sink/sink_rig.h`, `test_sink.cpp`, `tests/device/test_platform.h`, `test_device.cpp`

**Interfaces:**
- Consumes: `ShaderRef`, `DrawSetup`, `resolve_reference` (task 1), `blur_is_off`, `translate(..., reference=)`.
- Produces: `translate.translate(..., scale=True)`, `rule_plain_reads`, `has_plain_read`; `build_bank.variants_of(source, reference=False)`; `ShaderVariant::kNoBlurNoScale = 5`, `kNoBlurNoTestNoScale = 6`; `ShaderRef::noblur_noscale`, `noblur_notest_noscale`; `bool scale_is_one(const Bank&, const ShaderRef& pixel, const void* pixel_constants, size_t bytes)`; `without_scale` in `DrawSetup`, `DrawInfo`, `DrawRecord`, `SinkDraw`; `FrameStats::noscale_draws`.

- [ ] **Step 1: Write the failing test**

**Edit** `tools/jet2shaders/tests/test_translate.py` (the old text occurs 1 time):

```python
if __name__ == '__main__':
```

with:

```python
class PlainReadTest(unittest.TestCase):
    def test_a_plain_read_takes_the_coordinate_as_it_is(self):
        self.assertEqual(translate.rule_plain_reads('t1 = Fetch1((i.t1).xy * textureScale[1].xy);'),
                         't1 = Fetch1((i.t1).xy);')

    def test_a_projected_read_keeps_its_arithmetic(self):
        source = 't0 = Fetch0((i.t0).xy / (i.t0).w * textureScale[0].xy);'
        self.assertEqual(translate.rule_plain_reads(source), source)
        self.assertFalse(translate.has_plain_read(source))

    def test_a_read_of_another_coordinate_keeps_its_scale(self):
        source = 't2 = Fetch2((offset).xy * textureScale[2].xy);'
        self.assertEqual(translate.rule_plain_reads(source), source)


if __name__ == '__main__':
```

**Edit** `tools/jet2shaders/tests/test_build_bank.py` (the old text occurs 1 time):

```python
CGNM = ('#attr <name> <semantic> <type> <resource>\n'
```

with:

```python
def scaled(body):
    """A pixel program with a blurred fetch and `body` as its main, in the generator's shape."""
    return ('struct V2P { float4 place : SV_Position; float4 t0 : TEXCOORD0; };\n'
            'cbuffer C : register(b1) { float4 textureScale[4]; };\n'
            'SamplerState ps : register(s0);\n'
            'Texture2D paint : register(t0);\n'
            'float4 Fetch0(float2 at) {\n'
            '\tfloat2 spread = textureScale[0].zw;\n'
            '\tfloat4 total = paint.Sample(ps, at);\n'
            '\tif (spread.x == 0) return total;\n'
            '\treturn total + paint.Sample(ps, at + spread);\n'
            '}\n'
            'float4 main(V2P i) : SV_Target {\n' + body + '}\n')


SCALED = scaled('\treturn Fetch0((i.t0).xy * textureScale[0].xy);\n')
SCALED_AND_TESTED = scaled('\tfloat4 result = Fetch0((i.t0).xy * textureScale[0].xy);\n'
                           '\t{\n\t\tint a = (int)round(saturate(result.a) * 255), r = (int)alphaReference.x;\n'
                           '\t\tif (!(a > r)) discard;\n\t}\n'
                           '\treturn result;\n')

CGNM = ('#attr <name> <semantic> <type> <resource>\n'
```

**Edit** `tools/jet2shaders/tests/test_build_bank.py` (the old text occurs 1 time):

```python
class MissFileTest(unittest.TestCase):
```

with:

```python
class NoScaleVariantTest(unittest.TestCase):
    def test_a_source_with_a_plain_read_gets_the_variants_without_the_scale(self):
        self.assertEqual(build_bank.variants_of(SCALED), ('full', 'noblur', 'noblur-noscale'))
        self.assertEqual(build_bank.variants_of(SCALED_AND_TESTED),
                         ('full', 'noblur', 'notest', 'noblur-notest', 'noblur-noscale', 'noblur-notest-noscale'))

    def test_a_reference_build_and_a_source_without_a_plain_read_get_none(self):
        self.assertEqual(build_bank.variants_of(SCALED, reference=True), ('full', 'noblur'))
        self.assertEqual(build_bank.variants_of(PIXEL), ('full', 'noblur'))

    def test_the_variant_reads_the_coordinate_as_it_is_and_is_packed_as_5(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / 'hlsl').mkdir()
            (root / 'hlsl' / 'b.hlsl').write_bytes(SCALED.encode())
            build_bank.build(root / 'hlsl', root / 'bank', FakeTools(), jobs=1, fallbacks=False,
                             log=lambda text: None)
            name = build_bank.bank_name(SCALED.encode()) + '-noblur-noscale'
            cg = (root / 'bank' / 'work' / name / 'program.cg').read_text()
            self.assertIn('Fetch0((i.t0).xy);', cg)
            _, entries = read_bank((root / 'bank' / build_bank.BANK_FILE).read_bytes())
            self.assertEqual(sorted(e['variant'] for e in entries), [0, 1, 5])


class MissFileTest(unittest.TestCase):
```

**Edit** `tools/jet2shaders/tests/test_build_bank.py` (the old text occurs 1 time):

```python
            self.assertTrue((root / 'bank' / build_bank.BANK_FILE).is_file())
```

with:

```python
            self.assertTrue((root / 'bank' / build_bank.BANK_FILE).is_file())

    def test_the_variant_without_the_scale_reads_without_dependence(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / 'hlsl').mkdir()
            (root / 'hlsl' / 'b.hlsl').write_bytes(SCALED.encode())
            tools = build_bank.sdk_tools(os.environ['JSRF_PSP2CGC'])
            manifest = build_bank.build(root / 'hlsl', root / 'bank', tools, jobs=3, perf=True, fallbacks=False,
                                        log=lambda text: None)
            reads = {e['variant']: e['perf']['texture_reads'] for e in manifest['entries']}
            self.assertEqual(reads['noblur']['non_dependent'], 0)
            self.assertEqual(reads['noblur-noscale']['non_dependent'], 1)
            self.assertEqual(reads['noblur-noscale']['dependent_unconditional'], 0)
```

**Edit** `jet2/port/tests/bank/test_bank.cpp` (the old text occurs 1 time):

```cpp
TEST_CASE("a damaged bank is refused as a whole") {
```

with:

```cpp
TEST_CASE("a bank holds the variants without the texture scale, and no variant past them") {
    std::vector<Program> programs = three_programs();
    programs.push_back(pixel_program(0x5000u, 5, 0x5, 0x22));
    programs.push_back(pixel_program(0x5000u, 6, 0x5, 0x23));
    Image image(programs);
    Bank bank;
    REQUIRE_MESSAGE(bank.open(image.data(), image.size()), std::string(bank.error()));
    CHECK(bank.find(0x5000u, ShaderStage::kPixel, ShaderVariant::kNoBlurNoScale, 0) >= 0);
    CHECK(bank.find(0x5000u, ShaderStage::kPixel, ShaderVariant::kNoBlurNoTestNoScale, 0) >= 0);
    programs.push_back(pixel_program(0x5000u, 7, 0x5, 0x24));
    Image too_far(programs);
    Bank refused;
    CHECK_FALSE(refused.open(too_far.data(), too_far.size()));
}

TEST_CASE("a damaged bank is refused as a whole") {
```

**Edit** `jet2/port/tests/bank/test_programs.cpp` (the old text occurs 1 time):

```cpp
    Image image{game_programs()};
    Bank bank;
```

with:

```cpp
    Image image;
    Bank bank;
```

**Edit** `jet2/port/tests/bank/test_programs.cpp` (the old text occurs 1 time):

```cpp
    Fixture() {
```

with:

```cpp
    explicit Fixture(std::vector<Program> programs = game_programs()) : image(std::move(programs)) {
```

**Edit** `jet2/port/tests/bank/test_programs.cpp` (the old text occurs 1 time):

```cpp
TEST_CASE("the table refuses to fill up and finds what it holds") {
```

with:

```cpp
// game_programs() and the two pixel programs without the texture scale.
std::vector<Program> programs_with_noscale() {
    std::vector<Program> programs = game_programs();
    Program unscaled = programs[1];
    unscaled.variant = 5;
    unscaled.tag = 0x24;
    Program untested_unscaled = programs[1];
    untested_unscaled.variant = 6;
    untested_unscaled.tag = 0x25;
    programs.push_back(unscaled);
    programs.push_back(untested_unscaled);
    return programs;
}

// Pixel constants with every stage's textureScale.xy (1, 1).
std::vector<float> unscaled_constants() {
    std::vector<float> constants(528 / 4, 0.0f);
    for (int unit = 0; unit < 4; ++unit) constants[336 / 4 + 4 * unit] = constants[336 / 4 + 4 * unit + 1] = 1.0f;
    return constants;
}

TEST_CASE("the scale is one only when every sampled 2D unit has textureScale.xy (1, 1)") {
    Fixture f{programs_with_noscale()};
    std::vector<float> constants = unscaled_constants();
    float* texture_scale = constants.data() + 336 / 4;
    auto one = [&] { return scale_is_one(f.bank, f.pixel, constants.data(), constants.size() * 4); };
    CHECK(one());
    texture_scale[4 * 2] = 0.5f;             // stage 2 is not sampled (samplers 0x3)
    CHECK(one());
    texture_scale[4 * 1 + 1] = 1.0f / 64;    // stage 1 is
    CHECK_FALSE(one());
    texture_scale[4 * 1 + 1] = 1.0f;
    CHECK_FALSE(scale_is_one(f.bank, f.pixel, constants.data(), 336));   // the constants stop short
    CHECK_FALSE(scale_is_one(f.bank, f.vertex, constants.data(), constants.size() * 4));   // no such variant
}

TEST_CASE("a cube unit's scale is not read") {
    std::vector<Program> programs = programs_with_noscale();
    programs[1].cubes = 0x2;
    Fixture f{programs};
    std::vector<float> constants = unscaled_constants();
    constants[336 / 4 + 4 * 1] = 0.0f;
    CHECK(scale_is_one(f.bank, f.pixel, constants.data(), constants.size() * 4));
}

TEST_CASE("a draw without blur whose scale is one takes the program without the scale, with and without the test") {
    Fixture f{programs_with_noscale()};
    f.setup.without_scale = true;
    f.draw();                      // a blurred draw keeps the scale
    f.setup.without_blur = true;
    f.draw();
    f.setup.without_test = true;
    f.draw();
    CHECK(f.backend.fragment_tags == std::vector<uint8_t>{0x20, 0x24, 0x25});
}

TEST_CASE("a reference shader takes no program without the scale that its bank does not hold") {
    Fixture f{programs_with_noscale()};
    Image image{game_programs()};
    Bank reference;
    REQUIRE(reference.open(image.data(), image.size()));
    bool covered = false;
    const ShaderRef pixel = resolve_reference(f.bank, reference, f.pixel, &covered);
    CHECK(covered);
    CHECK(pixel.noblur_noscale == -1);
    CHECK(pixel.noblur_notest_noscale == -1);
}

TEST_CASE("the table refuses to fill up and finds what it holds") {
```

**Edit** `jet2/port/tests/ring/fakes.h` (the old text occurs 1 time):

```cpp
    uint8_t stencil_ref;
    bool without_blur;
```

with:

```cpp
    uint8_t stencil_ref;
    bool without_blur;
    bool without_scale;
```

**Edit** `jet2/port/tests/ring/fakes.h` (the old text occurs 1 time):

```cpp
        c.without_blur = d.without_blur;
```

with:

```cpp
        c.without_blur = d.without_blur;
        c.without_scale = d.without_scale;
```

**Edit** `jet2/port/tests/ring/test_records.cpp` (the old text occurs 1 time):

```cpp
    info.without_blur = true;
```

with:

```cpp
    info.without_blur = true;
    info.without_scale = true;
```

**Edit** `jet2/port/tests/ring/test_records.cpp` (the old text occurs 1 time):

```cpp
    CHECK(got.without_blur);
```

with:

```cpp
    CHECK(got.without_blur);
    CHECK(got.without_scale);
```

**Edit** `jet2/port/tests/sink/sink_rig.h` (the old text occurs 1 time):

```cpp
    program.variant = 1;
    program.tag = 102;
    return program;
}
```

with:

```cpp
    program.variant = 1;
    program.tag = 102;
    return program;
}
// And that one without the texture scale.
inline bank_image::Program game_pixel_noscale() {
    bank_image::Program program = game_pixel();
    program.variant = 5;
    program.tag = 103;
    return program;
}
```

**Edit** `jet2/port/tests/sink/sink_rig.h` (the old text occurs 1 time):

```cpp
        : image(prepare({game_vertex(), game_pixel(), game_pixel_noblur()})), storage(memory), ring_memory(16384),
```

with:

```cpp
        : image(prepare({game_vertex(), game_pixel(), game_pixel_noblur(), game_pixel_noscale()})), storage(memory),
          ring_memory(16384),
```

**Edit** `jet2/port/tests/sink/sink_rig.h` (the old text occurs 1 time):

```cpp
        for (const int32_t entry : {shader.ref.full, shader.ref.noblur}) {
```

with:

```cpp
        for (const int32_t entry : {shader.ref.full, shader.ref.noblur, shader.ref.noblur_noscale}) {
```

**Edit** `jet2/port/tests/sink/sink_rig.h` (the old text occurs 1 time):

```cpp
    void submit(const gpu::Draw& d, bool without_blur = false, bool blend_off = false) {
```

with:

```cpp
    void submit(const gpu::Draw& d, bool without_blur = false, bool blend_off = false, bool without_scale = false) {
```

**Edit** `jet2/port/tests/sink/sink_rig.h` (the old text occurs 1 time):

```cpp
        info.without_blur = without_blur;
```

with:

```cpp
        info.without_blur = without_blur;
        info.without_scale = without_scale;
```

**Edit** `jet2/port/tests/sink/test_sink.cpp` (the old text occurs 1 time):

```cpp
TEST_CASE("a kept line strip is drawn as the lines of its indices") {
```

with:

```cpp
TEST_CASE("a draw the device found free of blur and of scale takes the program without either") {
    Rig rig;
    MainTargets main(rig);
    rig.submit(rig.draw(&main.colour, &main.depth));
    fake_gxm::clear_log();
    rig.submit(rig.draw(&main.colour, &main.depth), true, false, true);
    CHECK(fake_gxm::lines("fprog") == Lines{"fprog f103"});
}

TEST_CASE("a kept line strip is drawn as the lines of its indices") {
```

**Edit** `jet2/port/tests/device/test_platform.h` (the old text occurs 1 time):

```cpp
    bool without_blur = false;
```

with:

```cpp
    bool without_blur = false;
    bool without_scale = false;
```

**Edit** `jet2/port/tests/device/test_platform.h` (the old text occurs 1 time):

```cpp
        call.without_blur = d.without_blur;
```

with:

```cpp
        call.without_blur = d.without_blur;
        call.without_scale = d.without_scale;
```

**Edit** `jet2/port/tests/device/test_platform.h` (the old text occurs 1 time):

```cpp
        program(kPixelSource, 1, 1, 528, 1, 0),   // and without the blur taps
```

with:

```cpp
        program(kPixelSource, 1, 1, 528, 1, 0),   // and without the blur taps
        program(kPixelSource, 1, 5, 528, 1, 0),   // and without the texture scale
```

**Edit** `jet2/port/tests/device/test_device.cpp` (the old text occurs 1 time):

```cpp
TEST_CASE("device: a full slot continues in the next without losing a draw") {
```

with:

```cpp
TEST_CASE("device: a draw without blur reads without the scale only when every sampled stage's scale is one") {
    Harness h;
    Scene s(h);
    h.device->Submit(s.draw);  // textureScale is all zero
    const float one[2] = {1.0f, 1.0f};
    std::memcpy(&s.constants_p[336], one, sizeof one);
    s.draw.pixelConstantsGeneration = 2;
    h.device->Submit(s.draw);
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 2);
    CHECK_FALSE(draws[0].without_scale);
    CHECK(draws[1].without_scale);
}

TEST_CASE("device: a full slot continues in the next without losing a draw") {
```

- [ ] **Step 2: Run it and see it fail**

Python tests: `rule_plain_reads` missing and `variants_of() got an unexpected keyword argument 'reference'`. C++ command: the bank tests fail to compile (`kNoBlurNoScale` not a member).

- [ ] **Step 3: Implement**

**Edit** `tools/jet2shaders/translate.py` (the old text occurs 1 time):

```python
  rule_drop_blur               (variant) texture reads without the blur taps
```

with:

```python
  rule_drop_blur               (variant) texture reads without the blur taps
  rule_plain_reads             (variant) 2D reads of a pixel input without the texture scale (guide 307)
```

**Edit** `tools/jet2shaders/translate.py` (the old text occurs 1 time):

```python
# ---------------------------------------------------------------------------------------------------------------
# What is left of HLSL after the rules
```

with:

```python
# ---------------------------------------------------------------------------------------------------------------
# The variant without the texture scale

# A 2D read of a pixel input, its coordinate scaled for the host's textures of another size (Jet2 host/shaders.cpp
# TextureFetch). The multiply makes the read dependent: the PDS prefetches a read only when the coordinate comes from
# the interpolator as it is (Graphics Internals Guide, line 307). The scale is (1, 1) for every texture but a linear one
# (Jet2 host/textures.cpp:596-597: sampled render targets and video).
PLAIN_READ = re.compile(r'\bFetch(\d)\(\(i\.t(\d)\)\.xy \* textureScale\[\1\]\.xy\)')


def has_plain_read(source):
    return PLAIN_READ.search(source) is not None


def rule_plain_reads(source):
    """For draws whose every sampled 2D stage has the scale (1, 1) (jet2/port/gxm/programs.h scale_is_one): the read
    takes the interpolator's .xy as it is. A projected read keeps its division and its scale."""
    return PLAIN_READ.sub(r'Fetch\1((i.t\2).xy)', source)


# ---------------------------------------------------------------------------------------------------------------
# What is left of HLSL after the rules
```

**Edit** `tools/jet2shaders/translate.py` (the old text occurs 1 time):

```python
def translate(source, blur=True, alpha_test=True, reference=False):
```

with:

```python
def translate(source, blur=True, alpha_test=True, reference=False, scale=True):
```

**Edit** `tools/jet2shaders/translate.py` (the old text occurs 1 time):

```python
    the second set of the device's frame compare (build_bank.py --reference)."""
```

with:

```python
    the second set of the device's frame compare (build_bank.py --reference). scale=False makes the variant whose plain
    2D reads take no texture scale."""
```

**Edit** `tools/jet2shaders/translate.py` (the old text occurs 1 time):

```python
        cg = rule_drop_blur(cg)
    cg = rule_constant_blocks(cg)
```

with:

```python
        cg = rule_drop_blur(cg)
    if not scale:
        cg = rule_plain_reads(cg)
    cg = rule_constant_blocks(cg)
```

**Edit** `tools/jet2shaders/build_bank.py` (the old text occurs 1 time):

```python
<out>/<hash>-notest.gxp   (and -noblur-notest) the same without the alpha test, for draws where it cannot fail
```

with:

```python
<out>/<hash>-notest.gxp   (and -noblur-notest) the same without the alpha test, for draws where it cannot fail
<out>/<hash>-noblur-noscale.gxp  (and -noblur-notest-noscale) without the texture scale, for draws whose scales are 1
```

**Edit** `tools/jet2shaders/build_bank.py` (the old text occurs 1 time):

```python
BANK_VARIANTS = {'full': 0, 'noblur': 1, 'fallback': 2, 'notest': 3, 'noblur-notest': 4}
```

with:

```python
BANK_VARIANTS = {'full': 0, 'noblur': 1, 'fallback': 2, 'notest': 3, 'noblur-notest': 4, 'noblur-noscale': 5,
                 'noblur-notest-noscale': 6}
```

**Edit** `tools/jet2shaders/build_bank.py` (the old text occurs 1 time):

```python
def variants_of(source):
    variants = ('full', 'noblur') if translate.has_blur(source) else ('full',)
    if translate.has_alpha_test(source):
        variants += tuple('notest' if v == 'full' else 'noblur-notest' for v in variants)
    return variants
```

with:

```python
def variants_of(source, reference=False):
    """The programs of a source: every one a draw may take."""
    variants = ('full', 'noblur') if translate.has_blur(source) else ('full',)
    if translate.has_alpha_test(source):
        variants += tuple('notest' if v == 'full' else 'noblur-notest' for v in variants)
    # The device takes a program without the texture scale only where it takes the one without blur too.
    if not reference and translate.has_blur(source) and translate.has_plain_read(source):
        variants += tuple(v + '-noscale' for v in variants if v.startswith('noblur'))
    return variants
```

**Edit** `tools/jet2shaders/build_bank.py` (the old text occurs 1 time):

```python
        result = translate.translate(data.decode('utf-8'), blur=variant in ('full', 'notest'),
                                     alpha_test=not variant.endswith('notest'), reference=reference)
```

with:

```python
        result = translate.translate(data.decode('utf-8'), blur=not variant.startswith('noblur'),
                                     alpha_test='notest' not in variant, reference=reference,
                                     scale=not variant.endswith('-noscale'))
```

**Edit** `tools/jet2shaders/build_bank.py` (the old text occurs 1 time):

```python
        for variant in variants_of(data.decode('utf-8')):
```

with:

```python
        for variant in variants_of(data.decode('utf-8'), reference):
```

**Edit** `jet2/port/gxm/bank.h` (the old text occurs 1 time):

```cpp
//     9  u8       variant: 0 full, 1 without the blur taps, 2 fallback, 3 and 4: 0 and 1 without the alpha test
```

with:

```cpp
//     9  u8       variant: 0 full, 1 without the blur taps, 2 fallback, 3 and 4: 0 and 1 without the alpha test,
//                  5 and 6: 1 and 4 without the texture scale
```

**Edit** `jet2/port/gxm/bank.h` (the old text occurs 1 time):

```cpp
enum class ShaderVariant : uint8_t { kFull = 0, kNoBlur = 1, kFallback = 2, kNoTest = 3, kNoBlurNoTest = 4 };
```

with:

```cpp
enum class ShaderVariant : uint8_t {
    kFull = 0, kNoBlur = 1, kFallback = 2, kNoTest = 3, kNoBlurNoTest = 4, kNoBlurNoScale = 5,
    kNoBlurNoTestNoScale = 6
};
```

**Edit** `jet2/port/gxm/bank.cpp` (the old text occurs 1 time):

```cpp
    if (entry.stage > 1 || entry.variant > 4) return "an entry has an unknown stage or variant";
```

with:

```cpp
    if (entry.stage > 1 || entry.variant > static_cast<uint8_t>(ShaderVariant::kNoBlurNoTestNoScale))
        return "an entry has an unknown stage or variant";
```

**Edit** `jet2/port/gxm/programs.h` (the old text occurs 1 time):

```cpp
    int32_t notest = -1, noblur_notest = -1;
```

with:

```cpp
    int32_t notest = -1, noblur_notest = -1;
    // noblur and noblur_notest with each plain read's coordinate as it is, without the texture scale, or -1
    int32_t noblur_noscale = -1, noblur_notest_noscale = -1;
```

**Edit** `jet2/port/gxm/programs.h` (the old text occurs 1 time):

```cpp
bool blur_is_off(const Bank& bank, const ShaderRef& pixel, const void* pixel_constants, size_t bytes);
```

with:

```cpp
bool blur_is_off(const Bank& bank, const ShaderRef& pixel, const void* pixel_constants, size_t bytes);

// Whether a draw that takes the program without blur taps may also take it without the texture scale: there is one, and
// every 2D unit the program samples has textureScale[unit].xy == (1, 1) (a cube's coordinate is not scaled).
bool scale_is_one(const Bank& bank, const ShaderRef& pixel, const void* pixel_constants, size_t bytes);
```

**Edit** `jet2/port/gxm/programs.h` (the old text occurs 1 time):

```cpp
    bool without_test = false;  // the alpha test cannot fail (alpha.h)
```

with:

```cpp
    bool without_test = false;  // the alpha test cannot fail (alpha.h)
    bool without_scale = false;  // scale_is_one(...), used with without_blur
```

**Edit** `jet2/port/gxm/programs.cpp` (the old text occurs 1 time):

```cpp
            ref.noblur_notest = bank.find(ref.hash, ref.stage, ShaderVariant::kNoBlurNoTest, ref.mask);
```

with:

```cpp
            ref.noblur_notest = bank.find(ref.hash, ref.stage, ShaderVariant::kNoBlurNoTest, ref.mask);
            ref.noblur_noscale = bank.find(ref.hash, ref.stage, ShaderVariant::kNoBlurNoScale, ref.mask);
            ref.noblur_notest_noscale =
                bank.find(ref.hash, ref.stage, ShaderVariant::kNoBlurNoTestNoScale, ref.mask);
```

**Edit** `jet2/port/gxm/programs.cpp` (the old text occurs 1 time):

```cpp
    found.noblur_notest = entry(main.noblur_notest, ShaderVariant::kNoBlurNoTest);
    return found;
```

with:

```cpp
    found.noblur_notest = entry(main.noblur_notest, ShaderVariant::kNoBlurNoTest);
    // A reference build has no program without the scale, and its draws then take the one without blur.
    const auto if_held = [&](int32_t mine, ShaderVariant variant) -> int32_t {
        return reference.find(main.hash, main.stage, variant, main.mask) < 0 ? -1 : entry(mine, variant);
    };
    found.noblur_noscale = if_held(main.noblur_noscale, ShaderVariant::kNoBlurNoScale);
    found.noblur_notest_noscale = if_held(main.noblur_notest_noscale, ShaderVariant::kNoBlurNoTestNoScale);
    return found;
```

**Edit** `jet2/port/gxm/programs.cpp` (the old text occurs 1 time):

```cpp
        std::memcpy(&step, constants + kTextureScaleOffset + 16 * stage + 8, sizeof step);
        if (step != 0.0f) return false;
    }
    return true;
}
```

with:

```cpp
        std::memcpy(&step, constants + kTextureScaleOffset + 16 * stage + 8, sizeof step);
        if (step != 0.0f) return false;
    }
    return true;
}

bool scale_is_one(const Bank& bank, const ShaderRef& pixel, const void* pixel_constants, size_t bytes) {
    if (pixel.noblur_noscale < 0 || pixel_constants == nullptr ||
        bytes < kTextureScaleOffset + kTextureStages * 16)
        return false;
    const BankProgram program = bank.at(static_cast<uint32_t>(pixel.full));
    const unsigned sampled = program.samplers & ~program.cubes;
    const uint8_t* constants = static_cast<const uint8_t*>(pixel_constants);
    for (unsigned stage = 0; stage < kTextureStages; ++stage) {
        if (!(sampled >> stage & 1)) continue;
        float scale[2];   // textureScale[stage].xy
        std::memcpy(scale, constants + kTextureScaleOffset + 16 * stage, sizeof scale);
        if (scale[0] != 1.0f || scale[1] != 1.0f) return false;
    }
    return true;
}
```

**Edit** `jet2/port/gxm/programs.cpp` (the old text occurs 1 time):

```cpp
    if (setup.without_test && untested >= 0) fragment_entry = untested;
```

with:

```cpp
    const bool without_test = setup.without_test && untested >= 0;
    if (without_test) fragment_entry = untested;
    // The same program without the texture scale, where the bank holds one and the draw allows it (scale_is_one).
    const int32_t unscaled = without_test ? pixel.noblur_notest_noscale : pixel.noblur_noscale;
    if (noblur && setup.without_scale && unscaled >= 0) fragment_entry = unscaled;
```

**Edit** `jet2/port/gxm/records.h` (the old text occurs 1 time):

```cpp
    // Draw with the pixel program's variant without blur taps (programs.h blur_is_off, DrawSetup::without_blur). The
    // game thread decides it, from the constants while they are still in cached memory.
    uint8_t without_blur;
```

with:

```cpp
    // Draw with the pixel program's variant without blur taps (programs.h blur_is_off, DrawSetup::without_blur), and of
    // that one the variant without the texture scale (scale_is_one). The game thread decides both, from the constants
    // while they are still in cached memory. Bit-fields: the record is 132 bytes on the Vita with no spare byte.
    uint8_t without_blur : 1, without_scale : 1;
```

**Edit** `jet2/port/gxm/encode.h` (the old text occurs 1 time):

```cpp
    bool without_blur = false;                  // DrawRecord::without_blur
```

with:

```cpp
    bool without_blur = false;                  // DrawRecord::without_blur
    bool without_scale = false;                 // DrawRecord::without_scale
```

**Edit** `jet2/port/gxm/encode.cpp` (the old text occurs 1 time):

```cpp
    r->without_blur = info.without_blur;
```

with:

```cpp
    r->without_blur = info.without_blur;
    r->without_scale = info.without_scale;
```

**Edit** `jet2/port/gxm/decode.h` (the old text occurs 1 time):

```cpp
    // DrawSetup::without_blur for the program cache (programs.h).
    bool without_blur;
```

with:

```cpp
    // DrawSetup::without_blur for the program cache (programs.h).
    bool without_blur;
    bool without_scale;   // DrawSetup::without_scale
```

**Edit** `jet2/port/gxm/decode.cpp` (the old text occurs 1 time):

```cpp
    d.without_blur = r.without_blur != 0;
```

with:

```cpp
    d.without_blur = r.without_blur != 0;
    d.without_scale = r.without_scale != 0;
```

**Edit** `jet2/port/gxm/gpu_gxm.cpp` (the old text occurs 1 time):

```cpp
        pixel.ref.noblur >= 0 && blur_is_off(i.bank, pixel.ref, draw.pixelConstants, draw.pixelConstantBytes);
```

with:

```cpp
        pixel.ref.noblur >= 0 && blur_is_off(i.bank, pixel.ref, draw.pixelConstants, draw.pixelConstantBytes);
    info.without_scale =
        info.without_blur && scale_is_one(i.bank, pixel.ref, draw.pixelConstants, draw.pixelConstantBytes);
```

**Edit** `jet2/port/gxm/gpu_gxm.cpp` (the old text occurs 1 time):

```cpp
        for (const int32_t entry : {ref->full, ref->noblur, ref->notest, ref->noblur_notest}) {
```

with:

```cpp
        for (const int32_t entry : {ref->full, ref->noblur, ref->notest, ref->noblur_notest, ref->noblur_noscale,
                                    ref->noblur_notest_noscale}) {
```

**Edit** `jet2/port/gxm/gxm_sink.h` (the old text occurs 1 time):

```cpp
    uint32_t blur_draws = 0, noblur_draws = 0;   // of pixel programs that have both variants
```

with:

```cpp
    uint32_t blur_draws = 0, noblur_draws = 0;   // of pixel programs that have both variants
    uint32_t noscale_draws = 0;                  // of those without blur, drawn without the texture scale
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
    noblur_draws += other.noblur_draws;
```

with:

```cpp
    noblur_draws += other.noblur_draws;
    noscale_draws += other.noscale_draws;
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
    setup.without_blur = draw.without_blur;
```

with:

```cpp
    setup.without_blur = draw.without_blur;
    setup.without_scale = draw.without_scale;
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
    if (pixel->noblur >= 0) ++(setup.without_blur ? current_frame_.noblur_draws : current_frame_.blur_draws);
```

with:

```cpp
    if (pixel->noblur >= 0) ++(setup.without_blur ? current_frame_.noblur_draws : current_frame_.blur_draws);
    if (setup.without_blur && setup.without_scale && pixel->noblur_noscale >= 0) ++current_frame_.noscale_draws;
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
blur %u/%u noblur, %u copies
```

with:

```cpp
blur %u/%u noblur (%u noscale), %u copies
```

**Edit** `jet2/port/gxm/gxm_sink.cpp` (the old text occurs 1 time):

```cpp
mean(w.noblur_draws), mean(w.copies)
```

with:

```cpp
mean(w.noblur_draws), mean(w.noscale_draws), mean(w.copies)
```

- [ ] **Step 4: Run the tests**

1. Python tests with `JSRF_PSP2CGC`: `OK`.
2. C++ command: all four suites pass, `Vita compile check: OK`, `Vita link check: OK`.
3. Bank build into a new folder, so that task 4's bank stays: the bank build command with `--out C:\Users\jaylo\jsrf-wt\jet2.out\shaders\bank-m29b-s4`. Expected: `bank: 1656 programs, 1656 compiled, 0 failed`.

- [ ] **Step 5: Commit**

```
git -C C:\Users\jaylo\jsrf-wt\jet2-port add tools/jet2shaders/translate.py tools/jet2shaders/build_bank.py tools/jet2shaders/tests/test_translate.py tools/jet2shaders/tests/test_build_bank.py jet2/port/gxm/bank.h jet2/port/gxm/bank.cpp jet2/port/gxm/programs.h jet2/port/gxm/programs.cpp jet2/port/gxm/records.h jet2/port/gxm/encode.h jet2/port/gxm/encode.cpp jet2/port/gxm/decode.h jet2/port/gxm/decode.cpp jet2/port/gxm/gpu_gxm.cpp jet2/port/gxm/gxm_sink.h jet2/port/gxm/gxm_sink.cpp jet2/port/tests/bank/test_bank.cpp jet2/port/tests/bank/test_programs.cpp jet2/port/tests/ring/fakes.h jet2/port/tests/ring/test_records.cpp jet2/port/tests/sink/sink_rig.h jet2/port/tests/sink/test_sink.cpp jet2/port/tests/device/test_platform.h jet2/port/tests/device/test_device.cpp
git -C C:\Users\jaylo\jsrf-wt\jet2-port -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "jet2 gxm: read 2D textures without the scale where it is one" -m "Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>"
```

- [ ] **Step 6: Device check and decision (main session only)**

Build the eboot (this commit). The old bank is task 4's `bank-m29b`, the new one `bank-m29b-s4`.

1. Pixels: `--bank <bank-m29b-s4> --env JET2_REFERENCE_BANK=<bank-m29b>` with `--shot-frames 2560,2640,2720,2800`, then `shot_diff.py` on each `-new`/`-reference` pair. The frame lines must show a `noscale` count above 0; if it is 0 the variant was never taken and nothing has been tested yet.
2. Time: without the reference variable, A/B/A with `bank-m29b`, `bank-m29b-s4`, `bank-m29b`; the line `gxm scene 0 ... GPU ms vertex V fragment F` over the flyover (48 to 76 s). Before M29b this window read fragment 45.41 ms.

**Decision.** Keep the commit only if all four pairs show `0 of 522,240 pixels differ` **and** scene 0's fragment ms falls in B by more than the two A runs differ from each other. Any differing pixel, or no gain: `git revert` this commit, rebuild the eboot and use `bank-m29b`. Record either result with the numbers in the device results note.

---

## Self-review

- **Coverage.** The frame compare (task 1), S1 (task 2), S2 (task 3), S3 with the build check (task 4), S4 with its decision rule (task 5). The audit's A5 to A7 and compiler options are not planned.
- **Anchors.** A script read this file and applied every "Edit" block in order (task 1 to 5, later ones against the text earlier ones produce): each old text occurred exactly the stated number of times.
- **Python and Cg.** The same edits, applied in memory, were run through `test_translate.py` and `test_build_bank.py` after each task's Step 1 (the new tests fail) and after its Step 3 (all pass), with psp2cgc and psp2shaderperf 3.5 for the real-compiler tests. That settled the fallback form, the cheaper float alpha test and the non-dependent read of task 5.
- **C++.** Not compiled while planning (no build). Names, signatures and initialisation order were read in the headers; each task's Step 4 compiles.
- **Rules on the real sources.** On the 750 sources in `jet2.out\shaders\hlsl`: the RCC pattern matches 127 times, attenuation 152, specular 164, edge shift 12, alpha compare 169, repeated stages 105 (376 in the compiled variants), plain reads 216. `reference=True` reproduces `bank3`'s 1424 `cg_sha256`. One source of each of the 11 construct shapes among the 396 generated vertex sources, translated with tasks 1 to 4, compiles to parallel mode; the whole bank is checked by task 4's Step 4.
- **Names.** `reference` (translate, build, `gpu::Shader::reference`, `resolve_reference`, `reference_bank`), `without_scale`, `noblur_noscale`, `noblur_notest_noscale`, `ShotCompare` and `use_reference_programs` are spelled the same in all tasks.
- **Open.** Every device figure and pixel count. If task 4's bank build reports a per-instance program, that program holds a construct the four patterns do not cover: add a rule for it with its own test, do not relax the check.
