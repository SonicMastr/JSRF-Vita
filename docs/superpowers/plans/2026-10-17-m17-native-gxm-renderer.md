# M17 Native libgxm Renderer Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A `--renderer gxm` backend for the PS Vita that drives libgxm directly and becomes the default only when it is at least as fast as the production GLES2/vitaGL renderer in every measured scene.

**Architecture:** Every decision lives in portable, doctested code under `libs/rhi/src/gxm/m17/` (frame walk, shadow state, slots, planners, keys, bank format, miss policy). A thin Vita execution core under `libs/rhi/src/gxm/m17/vita/` turns those plans into libgxm calls. It is checked on the desktop against a libgxm recording shim, then on the devkit. Programs come from an offline bank compiled by `psp2cgc` from the repository's own Cg emitters. Nothing compiles on the device.

**Tech Stack:** C++17 (rhi, xshader, xd3d8), C++20 (hosts), libgxm/SceDisplay/SceSysmem via VitaSDK stubs, PSP2 SDK `psp2cgc` 3.5.0 build 13276 and `psp2shaderperf` on Windows, Python 3 for the bank builder, doctest, CMake ≥ 3.28.

**Spec:** `docs/superpowers/specs/2026-10-17-m17-native-gxm-renderer-design.md`. Read it with this plan; decision numbers (M17-Dn) below refer to it.

## Global Constraints

- **GLSL must not change.** The GLES2 GLSL emitted by `build_glsl_vertex`, `build_combiner_source(GlslEs)`, `build_stage_source` and the fixed programs stays byte-identical through M17. It is pinned by Task 1's digest test (M17-D9).
- **No device compile.** No program is compiled on the device (M17-D11). Every miss follows M17-D11 exactly: a bounded miss falls back to strict; a fragment miss draws magenta; a missing vertex program or a patch failure makes `execute()` fail.
- **Memory placement.** GPU memory comes only from CDRAM or `USER_MAIN_PHYCONT_NC_RW` (M17-D3), and, since M17-D5a (Phase 5a), the frame arenas: one uncached `USER_RW_UNCACHE` memblock per recording that the host allocates at boot and the renderer maps READ. Render-target driver memory is one unmapped contiguous memblock per target. The guest block does not change; `kHeapBytes` drops from 64 to 40 MiB by M17-D5a, which moves the arenas' 24 MiB out of the heap.
- **No hidden waits.** `sceGxmFinish` is used only at teardown (M17-D2). Allocation failures inside `execute()` wait with `sceGxmNotificationWait`, retry once, then fail with the pool and byte count named.
- **Game data stays out of the repository** (AGENTS rule 3). This covers identities, miss files, banks, recordings, probes and traces. Every tool that writes them refuses paths inside the repository.
- **Discrete decisions are exact.** Alpha-test kill/keep and the LSB mux are exact; colour math is within 2/255 of `xshader::combiner` (M17-D1).
- **Wrap-safe serials.** A pending serial is `uint32_t(*notification - submitted) >= 0x80000000u` (M17-D5).
- **Display.** `displayQueueMaxPendingCount` = 3 until the depth trial. The init flag is `SCE_GXM_INITIALIZE_FLAG_DISPLAY_QUEUE_THREAD_AFFINITY_CPU_2` (0x00020000) (M17-D13, D14).
- **CLI and README.** CLI options, defaults and exit codes are exactly M17-D22's table, and README is updated in the same task as each option (AGENTS rule 6).
- **Process.** Build with `scripts/build.ps1`, one PowerShell process per preset. Output must be warning-free. Work test first, with doctest. Commit in the task's own scratch worktree with a `Co-Authored-By:` line naming the model. Never `git add -A`.
- **Device runs.** Timing follows `docs/superpowers/notes/2026-10-17-vita-devkit-measurement.md`: reboot, A-B-A-B, `--catch-up 1`, no probes, Console Size for decisions. Only the one devkit owner touches the device.

## Review Focus

- **A frame larger than one slot**, for example the attract demo's late title at 575-680 draws: it must continue into the next slot and still render, not fail. Task 7's `slot_ring` test "a frame spanning two slots retires both with its last scene".
- **A sampled colour target with Mirror or Wrap on a non-power-of-two size**, such as a 640×480 reflection target: it must sample like the reference. Task 11's test "linear target address modes" and a Task 31 device fixture.
- **A depth-less colour target drawn with depth test on:** it must behave like GLES2's scratch depth, so depth affects the image and nothing leaks between targets. Task 10's test "depth-less target uses per-size scratch with its own first-use flag".
- **A texture updated while the GPU still samples its old contents**, as when a Lock happens mid-frame-pair: the old frame must keep the old texels. Task 28's test "update of an in-flight texture creates a new revision and retires the old one by notification".
- **A bank built by an older emitter or a different lowering setting:** it must be refused, never used. Task 14's test "header digest mismatch refuses the bank" and Task 31's device check that the default falls back to gles2 before `sceGxmInitialize`.

---

## Phase 1: spikes and baselines (device and PC; results only in notes)

These tasks produce measurements, not product code. Private spike code lives in scratch worktrees and is never merged. Every result goes into `docs/superpowers/notes/2026-10-17-m17-gxm-spikes.md` (created by S0), one section per spike, with the run folders, commands and numbers.

### Task S0: GLES2 baseline in Console Size

**Files:**
- Create: `docs/superpowers/notes/2026-10-17-m17-gxm-spikes.md`

- [ ] **Step 1:** Find how the devkit switches memory mode (`bootparam:/memory_size_switch`; `docs/superpowers/notes/2026-10-09-m15-memory.md`; run416's `memory-setting.log`). Record the procedure in the note.
- [ ] **Step 2:** Reboot into Console Size. Run the M17-D17 GLES2 arm three times on `tests/integration/inputs/fast_route213.txt` (180 s) and three times on `tests/integration/inputs/none.txt` (300 s), interleaved. Use `--catch-up 1` and no probes.
- [ ] **Step 3:** Record for each run:
  - completion and exit code;
  - medians for the windows 121-1111, 1171-1441, 1531-1621, 1681-2941 and attract;
  - the boot's free user/CDRAM/contiguous bytes;
  - vitaGL's pool sizes;
  - the number of `shader cache: miss` lines (must be 0).
- [ ] **Step 4:** If GLES2 does not complete in Console Size, stop, write the facts in the note and report: the decision mode needs a ruling (spec order of work, step 1).
- [ ] **Step 5:** Restore the original memory mode and record it.

### Task S1: libgxm init and budget probe in the native host

**Files:**
- Private scratch worktree only: a `--gxm-budget-probe` path in `host_native/boot.cpp`.

- [ ] **Step 1:** In the native host, in a scratch build with vitaGL linked but not initialized, first call `sceGxmProgramCheck` on a committed synthetic GXP, then `sceGxmInitialize` with `SCE_GXM_INITIALIZE_FLAG_DISPLAY_QUEUE_THREAD_AFFINITY_CPU_2`. Log both results.
- [ ] **Step 2:** Before the guest starts, allocate, map and hold every provisional M17-D3 pool (sizes from S9) and the headroom block: `--gxm-headroom-bytes 3670016`, which is 2.5 MiB + 1 MiB, cached, every page touched. Run the game under `--renderer null` to the end of fast_route213 in Console Size; no second renderer initializes. Log `mallinfo`, the free bytes, and the committed stack bytes of every thread the host created.
- [ ] **Step 3:** Attach Razor (HUD and capture modules loaded before `sceGxmInitialize`), take one PMON, and record whether it correlates job metrics and flips (S13).
- [ ] **Step 4:** Measure thread-stack use, to revise N. Record everything in the note. If a pool cannot be held, the note gives the numbers, and D3 is revised before Phase 3 sizes depend on it.

### Task S2: GLES2 GPU split and the heavy scene

- [ ] **Step 1:** Take one correlated PMON trace of GLES2 gameplay and of the heavy scene at 222 MHz. The documented method is in `docs/optimizations.md` (runs 176/177).
- [ ] **Step 2:** Take a CPU profile of the heavy scene with control and FVL builds. Record which thread limits it and why FVL loses there (the device agent's task 2 of 2026-10-17 covers part of this).
- [ ] **Step 3:** Record vertex and fragment activity per frame in the note.

### Task S8: go/no-go, native per-draw cost

**Files:**
- Private scratch app: `apps/gxm_spike/` in a scratch worktree, never merged.

- [ ] **Step 1:** Write a minimal native loop:
  - one immediate context and three frame slots in contiguous memory;
  - the existing `libs/rhi/src/gxm/shaders/fixed_function.vert.cg` plus one hand-written Cg stage program (`tex2D(t0, uv.xy) * diffuse`, alpha test Greater), compiled with `psp2cgc -O3`;
  - per-draw state deltas only.
- [ ] **Step 2:** Generate synthetic frames on the device with 72, 300 and 600 draws a frame. Use the state-change mix (program, texture and blend changes per draw) that `--rhi-census` reports for fast_route213 gameplay and the heavy scene.
- [ ] **Step 3:** Time the render thread per frame on the release and debug libgxm. Time the GLES2 backend's `execute()` on the same synthetic frame lists, in the same session.
- [ ] **Step 4:** Record ms per draw for both. The gate is clearly under GLES2's per-draw time, and under 1.0 ms per 100 draws plus 2.0 ms per MiB copied. If either fails, stop the plan here and report with the numbers.

### Task S6/S7: memory and uniform placement

- [x] **Step 1 (S6):** Measure GPU vertex-fetch time for about 5 MB a frame from uncached contiguous main memory against CDRAM, using draws over each pool and PMON. Also measure a GPU-mapped arena variant, where the CPU writes geometry directly where the GPU reads it. Done 2026-10-17 with notification timing instead of PMON, plus CPU write/read costs, contention and a game-level scratch build (spikes note "S6"); the design is spec M17-D5a.
- [ ] **Step 2 (S7):** Build one static-binding NV2A vertex program and one combiner program three ways: `#pragma register_buffer`, `#pragma memory_buffer`, and default uniforms. Compare PMON vertex and fragment job time, and psp2shaderperf SA and `lda` counts.
- [ ] **Step 3:** Record both in the note. M17-D5 and D6 are revised if the numbers say so.

### Task S9: census extension and first PC census

**Files:**
- Modify: `libs/rhi/src/frame_census.cpp`, `libs/rhi/include/rhi/frame_census.h`
- Test: `tests/rhi/test_frame_census.cpp`

- [ ] **Step 0:** Write tests on synthetic frames for the new per-frame fields:
  - `vertex_index_run_bytes`;
  - `nv2a_constant_bytes`: 3,072 per relative-addressed draw, 16 × bindings otherwise, each rounded up to 64;
  - `generated_line_index_bytes`: 2·(count−1)·2 per LineStrip;
  - `scenes_per_target_size` (size → passes);
  - `target_sizes`;
  - per-window counts of changes between consecutive draws: `program_changes`, `texture_changes`, `blend_changes`, `depth_changes`, `uniform_buffer_changes`. Windows come from a new `--rhi-census-windows 121-1111,1171-1441,1531-1621,1681-2941`.

  Run; expect FAIL. Implement. Run both presets; expect PASS. Commit.
- [ ] **Step 1:** Run `--rhi-census` with `--renderer null` on fast_route213 (through frame 2941), none.txt, new_game.txt and save_game.txt. Record per route the new fields, plus the existing texture bytes and image counts.
- [ ] **Step 2:** Set provisional D3 sizes in the note: slot size = maximum route peak × 1.25, rounded up to a whole MiB, and checked that 3 slots fit in 26 MiB of contiguous memory. Texture arena = peak × 1.25.

### Task S10: thread pinning on GLES2 (M17-D14)

- [ ] **Step 1:** In a scratch build, create the game thread, the render thread, the audio mixer DPC thread and the vertex workers on fixed application cores. The game thread runs alone on one core. Thread creation is `xplat_thread_create`; affinity is set at creation.
- [ ] **Step 2:** Time A-B-A-B against production on fast_route213 with `--catch-up 1`. Record the result. The pinning is proposed for the repository only if it gains beyond the spread in some window and loses in none.

---

## Phase 2: guards and shared moves

Each task here is independent; run them in parallel scratch worktrees.

### Task 1: GLSL digest guard

**Files:**
- Create: `tests/rhi/test_glsl_digests.cpp`
- Create: `tests/support/glsl_digest_inputs.h`, with synthetic programs and keys only
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Produces: `uint64_t test_support::fnv1a64(std::string_view)`, and the digest table `kGlslDigests` (name → digest) that every later emitter task must keep green.

- [ ] **Step 1:** Write `TEST_CASE("GLSL emitted by every emitter is pinned (spec M17-D9)")`. For each named synthetic input, it emits GLSL and `CHECK(fnv1a64(source) == kGlslDigests.at(name))`. The inputs:
  - `build_glsl_vertex`: strict, bounded, relative, bounded+relative, EXP/LOG/LIT, auxiliary outputs;
  - `build_combiner_source(GlslEs)`: bump, alpha compare, `lod_free`/`unit_q` on and off;
  - `build_stage_source`: lod_free on and off;
  - the fixed GLSL programs.
- [ ] **Step 2:** Run it with an empty table. Expect a failure that prints each actual digest.
- [ ] **Step 3:** Fill `kGlslDigests` from the current tree. This is the baseline; the commit message says so.
- [ ] **Step 4:** Run `jsrf_tests.exe -tc="GLSL emitted*"` on win-x64-debug and win-x86-debug. Expect PASS on both.
- [ ] **Step 5:** Capture PC identity sets for later comparison. Run fast_route213 and none.txt with `--renderer gles2 --gpu-vertices --shader-identities <folder outside repo>` for 600 s, then collect with `tools/shaderseed/shaderseed.py collect`. Store the folder path in the spikes note as the baseline set.
- [ ] **Step 6:** Commit.

### Task 2: move the opaque-alpha certificate into shared RHI code

**Files:**
- Move: `libs/rhi/src/gles2/opaque_alpha.{h,cpp}` → `libs/rhi/src/opaque_alpha.{h,cpp}`, namespace `rhi::detail`
- Modify: `libs/rhi/src/gles2/gles2_backend.cpp`, `libs/rhi/src/gles2/texture_store.h`, `libs/rhi/CMakeLists.txt`, `tests/rhi/test_opaque_alpha.cpp`

**Interfaces:**
- Produces:
  - `rhi::detail::TextureAlphaLevels`;
  - `bool rhi::detail::opaque_texture_level(...)`, `opaque_stage_material(const DrawCall&)` and `opaque_stage_vertices(const std::vector<uint8_t>& arena, const DrawCall&)`, with signatures unchanged from today.

- [ ] **Step 1:** Change `tests/rhi/test_opaque_alpha.cpp` to include `opaque_alpha.h` from the new path and use `rhi::detail`. Add `TEST_CASE("certificate decisions are counted before program selection")` for a new `rhi::detail::OpaqueCounter` with `uint64_t certified() const`. Both renderers increment it whenever the certificate holds, whatever program they then choose, and GLES2 reports the count. Build; expect a compile failure.
- [ ] **Step 2:** Move the files and update the includes and namespace. Behaviour does not change.
- [ ] **Step 3:** Run the full `jsrf_tests.exe` on both presets. Expect all PASS, including Task 1's digests.
- [ ] **Step 4:** Commit.

### Task 3: renderer-neutral fast-vertex-lowering option

**Files:**
- Modify: `libs/rhi/CMakeLists.txt`, `scripts/vita_build.sh`, `README.md`, `tests/cmake/vita_recomp_flags/check.py`

- [ ] **Step 1:** Add a check to `check.py`: configuring with `JSRF_FAST_VERTEX_LOWERING=ON` compiles rhi with `-DJSRF_FAST_VERTEX_LOWERING=1`, and the old `JSRF_GLES2_FAST_VERTEX_LOWERING=ON` alias does too. Run the ctest in WSL; expect FAIL.
- [ ] **Step 2:** Rename the option. The old name stays a deprecated alias that sets the new one, with a CMake warning. `vita_build.sh` accepts both environment variables. Both the GLES2 and gxm code read only the new define.
- [ ] **Step 3:** Run the ctest; expect PASS. Run both presets' `jsrf_tests.exe`; expect PASS.
- [ ] **Step 4:** Update the README paragraph. Commit.

### Task 4: xd3d8 constant generation

**Files:**
- Modify: `libs/xd3d8/src/vertex_program.cpp` (`write_viewport_constants`, around lines 166-167), the `SetVertexShaderConstant` implementation in xd3d8, `libs/rhi/include/rhi/vertex_payload.h`, `libs/rhi/src/vertex_payload.cpp`
- Test: `tests/xd3d8/test_vertex_program.cpp`, `tests/rhi/test_vertex_payload.cpp`

**Interfaces:**
- Produces:
  - `uint64_t VertexDrawData::constant_generation() const`;
  - xd3d8 bumps the device's constant generation only when written constant bytes differ.

- [ ] **Step 1:** Write `TEST_CASE("constant generation changes only when constant bytes change")`:
  - two draws with no SetVertexShaderConstant between them have equal `constant_generation()`;
  - a SetVertexShaderConstant with identical bytes keeps it;
  - one with different bytes bumps it;
  - `write_viewport_constants` with unchanged viewport keeps it.
- [ ] **Step 2:** Run; expect FAIL (no member).
- [ ] **Step 3:** Implement. The generation is a `uint64_t` on the xd3d8 device, copied into `VertexDrawData` at creation.
- [ ] **Step 4:** Run both presets' `jsrf_tests.exe`; expect PASS.
- [ ] **Step 5:** Commit.

### Task 5: CLI options and GpuOptions (M17-D22)

**Files:**
- Modify: `host_common/cli.{h,cpp}`, `libs/rhi/include/rhi/rhi.h` (`GpuOptions`), `README.md`
- Test: `tests/host_common/test_log_cli.cpp`

**Interfaces:**
- Produces `GpuOptions` fields:
  - `bool gxm_strict_bank`;
  - `bool gxm_gles2_compat`;
  - `std::string gxm_bank_path` (default `ux0:data/jsrf/gxm-bank.bin`);
  - `std::string gxm_miss_path` (default `ux0:data/jsrf/gxm-misses.txt`);
  - `bool gxm_quantize_lod_bias, gxm_half_chains, gxm_drop_depth_store, gxm_alpha_one_targets, cache_opaque_scan`;
  - `uint32_t gxm_display_queue` (default 3).
- Produces `Options` fields: `std::filesystem::path gxm_identity_dir`, `uint64_t gxm_headroom_bytes` and `Renderer::Gxm`.

- [ ] **Step 1:** Write the CLI tests:
  - `--renderer gxm` parses on a build where `JSRF_RHI_GXM_AVAILABLE` is defined;
  - on a PC build it is a bad command line with the message "--renderer gxm is PS Vita only";
  - each `--gxm-*` option without `--renderer gxm` is refused (except `--gxm-identities` and `--gxm-headroom-bytes`);
  - `--gpu-vertices --renderer gxm` is refused with "--gpu-vertices requires --renderer gles2 (gxm always runs NV2A vertices on the GPU)";
  - `--gxm-identities` requires `--renderer null` and an existing folder;
  - lever options take `=on` or `=off`;
  - `--gxm-display-queue` accepts only 3 or 4;
  - `--gxm-headroom-bytes` takes a whole number;
  - `--cache-opaque-scan=on|off` works with both renderers;
  - the defaults are those of M17-D22.
- [ ] **Step 2:** Run; expect FAIL.
- [ ] **Step 3:** Implement the parsing and validation, and map the options to the GpuOptions fields.
- [ ] **Step 4:** Run both presets; expect PASS.
- [ ] **Step 5:** Add the README rows: the options table, the `--gxm-identities` rule-3 warning, the exit codes, and `psp2cgc` as a bank-build prerequisite. Commit.

---

## Phase 3: portable core (`libs/rhi/src/gxm/m17/`, built into `rhi_gxm` on every target)

All files are C++17 with no libgxm include. Types that mirror libgxm enums are plain enums whose numeric values equal the SDK's, each with a `static_assert` in the Vita-only translation unit.

### Task 6: core types and frame walk

**Files:**
- Create: `libs/rhi/src/gxm/m17/plan_types.h` (enums: `GxmPrimitive`, `PolygonMode`, `CullMode`, `DepthFunc`, `StencilOp`, `TextureFilter`, `AddressMode`; struct `DrawPlan`)
- Create: `libs/rhi/src/gxm/m17/frame_walk.{h,cpp}`
- Test: `tests/rhi/test_gxm_frame_walk.cpp`
- Modify: `libs/rhi/CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Produces: `struct FrameCursor` and `template <class Visitor> void walk_frame(const FrameList&, Visitor&)`. The visitor has `begin_pass(const PassBegin&)`, `clear(const ClearOp&)`, `draw(const DrawCall&)`, `end_pass()`, `present()`, `create/update/destroy(...)`, called in command order with one counter per kind (`rhi.h:63-65`).

- [ ] **Step 1:** Write a test that walks a FrameList built with absorbed resources and target passes (`frame_list.cpp:139-213`) and asserts the exact visitor call sequence. Also cover a resource-only frame.
- [ ] **Step 2:** Run; expect FAIL. Implement. Run both presets; expect PASS. Commit.

### Task 7: frame slots and serials

**Files:**
- Create: `libs/rhi/src/gxm/m17/slot_ring.{h,cpp}`
- Test: `tests/rhi/test_gxm_slot_ring.cpp`

**Interfaces:**
- Produces:
  - `bool serial_pending(uint32_t notified, uint32_t submitted)`;
  - `class SlotRing { SlotRing(std::array<Region,3>, size_t guard_bytes=16); std::optional<Span> reserve(size_t bytes, size_t align); void begin_frame(uint32_t serial); void end_frame(); bool waiting_can_help() const; void retired(uint32_t notified); Stats stats() const; }`;
  - `Span{size_t slot; size_t offset; size_t size;}`.

- [ ] **Step 1:** Write the tests:
  - `serial_pending` across the 2^32 wrap;
  - reserve respects alignment and the 16-byte end guard;
  - "a frame spanning two slots retires both with its last scene";
  - a frame needing more than two slots returns `nullopt` with the byte count in `Stats`;
  - reuse only after `retired()` passes the slot's serial;
  - `waiting_can_help()` is true while a pending slot blocks a request (the caller then waits for the newest submitted serial, M17-D2, never an older one) and false after a failure no wait can cure.
- [ ] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS. Commit.

### Task 8: geometry plan (indices, strips, splits)

**Files:**
- Create: `libs/rhi/src/gxm/m17/geometry_plan.{h,cpp}`
- Reuse: `libs/rhi/src/gxm/diagnostic_support.{h,cpp}` line-strip expansion (`diagnostic_index_count`, `diagnostic_write_indices`)
- Test: `tests/rhi/test_gxm_geometry_plan.cpp`

**Interfaces:**
- Produces: `struct GeometryPlan { GxmPrimitive prim; IndexSource source; uint32_t index_count; size_t generated_index_bytes; size_t stream_offset; std::vector<Split> splits; }`, `GeometryPlan plan_geometry(const DrawCall&)` and `void write_generated_indices(const FrameList&, const DrawCall&, const GeometryPlan&, uint8_t* dst)`.
- `IndexSource` is `{ArenaIndices, StaticSequential, Generated}`.

- [ ] **Step 1:** Write the tests:
  - TriangleList, Strip, LineList and PointList with and without indices;
  - an indexed and a non-indexed LineStrip with `first > 0` give 2·(count−1) U16 indices in source order;
  - a converted loop keeps its closing segment;
  - unaligned arena index reads (memcpy);
  - a non-indexed strip of 70,000 vertices splits at an even vertex, overlapping by 2;
  - a list splits at a multiple of 3;
  - the stream offset is `first × stride`.
- [ ] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS. Commit.

### Task 9: shadow state and deltas

**Files:**
- Create: `libs/rhi/src/gxm/m17/state_shadow.{h,cpp}`
- Test: `tests/rhi/test_gxm_state_shadow.cpp`

**Interfaces:**
- Produces:
  - `struct BoundState` (programs, stream bases, textures[16], vertex/fragment uniform buffer bases, depth, stencil, cull, polygon mode, fragment-program enable, viewport);
  - `class StateShadow { Delta diff(const BoundState& wanted) const; void apply(const Delta&); void scene_began(); void invalidate(Field mask); }`.

- [ ] **Step 1:** Write the tests:
  - an unchanged draw emits no delta;
  - a primitive change sets polygon mode LINE/POINT/FILL;
  - after `scene_began()` the viewport, region clip and default-buffer reservation are marked unknown, but programs and textures stay known;
  - a zero colour mask keeps the program and selects ZERO/ONE ADD blend;
  - clear invalidation marks exactly the touched fields.
- [ ] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS. Commit.

### Task 10: pass, clear and depth load/store planner

**Files:**
- Create: `libs/rhi/src/gxm/m17/pass_plan.{h,cpp}`
- Uses: `libs/rhi/src/pass_clear.h` (`first_use_clear`)
- Test: `tests/rhi/test_gxm_pass_plan.cpp`

**Interfaces:**
- Produces:
  - `struct SurfaceKey{TextureId color; TextureId depth; uint16_t w,h; bool scratch;}`;
  - `struct PassPlan{SurfaceKey surface; bool load_depth_stencil; bool store_depth_stencil; std::optional<float> background_depth; std::optional<uint8_t> background_stencil; std::vector<ClearDraw> clear_draws; bool color_first_use_black;}`;
  - `class SurfaceHistory` (written flags, stored-in-frame flags, carried across frames);
  - `std::vector<PassPlan> plan_passes(const FrameList&, SurfaceHistory&)`.

- [ ] **Step 1:** Write the tests, taking the names from spec C10(f):
  - "depth-only leading clear with stored stencil must load";
  - "stencil-only leading clear with stored depth must load";
  - "leading clear of both planes becomes background, no load";
  - "pass with no clear whose draws use only stencil loads and the earlier scene stores";
  - "only scenes with depth or stencil work store, and the last such scene of the frame always stores";
  - "a scene with a depth attachment and no depth work neither loads nor stores";
  - "depth-less target uses per-size scratch with its own first-use flag";
  - "first-use colour clears to opaque black, depth 1, stencil 0";
  - "non-leading clear becomes geometry in command order with full-target viewport";
  - "colour clear stores to_byte(rgba)".
- [ ] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS. Commit.

### Task 11: texture layout, control words and LOD bias

**Files:**
- Create: `libs/rhi/src/gxm/m17/texture_layout.{h,cpp}` (Morton copy for RGBA8; BC block reorder and UBC2 endpoint normalization moved from `texture_heap`; linear target stride rounded to 8 pixels)
- Create: `libs/rhi/src/gxm/m17/sampler_words.{h,cpp}`
- Test: `tests/rhi/test_gxm_texture_layout.cpp`, `tests/rhi/test_gxm_sampler_words.cpp`

**Interfaces:**
- Produces:
  - `void morton_copy_rgba8(const uint8_t* src, uint32_t w, uint32_t h, uint8_t* dst)`;
  - `void reorder_bc(TextureFormat, const uint8_t* src, uint32_t w, uint32_t h, uint8_t* dst)`;
  - `uint32_t linear_target_stride(uint32_t width)`;
  - `enum class BiasForm{Dropped, ControlWord, ShaderBias}`;
  - `BiasForm classify_bias(float bias, bool white_texture, uint32_t bound_mip_count, Filter min, Filter mag)`;
  - `uint32_t encode_lod_bias(float bias)` (requires ControlWord; result = bias × 8 + 31 in 0..63);
  - `struct SamplerWords{...}` and `SamplerWords make_sampler_words(const Sampler&, uint32_t supplied_levels, bool compat_level0)`.

- [ ] **Step 1:** Write the tests:
  - Morton order for 4×4 and 8×2;
  - BC1/BC2 reorder round trip;
  - UBC2 endpoints come out descending;
  - `classify_bias`: 0 and −0 Dropped; −0.75 ControlWord; −0.8 ShaderBias; 4.0 ControlWord; 4.125 ShaderBias; −3.875 ControlWord; −4.0 ShaderBias;
  - mip count 1 with min == mag gives Dropped;
  - `encode_lod_bias(-0.75) == 25`;
  - `mipmaps == false` gives mip count 1;
  - mip Point gives filter disabled with the supplied count;
  - compat_level0 gives count 1;
  - "linear target address modes": Mirror on a target sets the shader-fold flag and CLAMP.
- [ ] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS. Commit.

### Task 12: program keys and the collector's key derivation

**Files:**
- Create: `libs/rhi/src/gxm/m17/program_keys.{h,cpp}`
- Test: `tests/rhi/test_gxm_program_keys.cpp`

**Interfaces:**
- Consumes: `CombinerKey` (`libs/rhi/src/gles2/combiner_source.h`), `StageProgramKey` (`stage_source.h`), Task 11's `classify_bias`, and Task 2's `opaque_stage_*`.
- Produces:
  - `struct VertexProgramKey{Family; std::vector<uint32_t> xvs; Lowering; bool points; FixedVertexKey fixed;}`;
  - `struct FragmentProgramKey{Family; CombinerKey combiner; StageProgramKey stage; std::array<StageReadBits,4> reads; CompareFunc certified_alpha;}`;
  - `struct DrawKeys{VertexProgramKey vertex; FragmentProgramKey fragment; std::optional<VertexProgramKey> strict_fallback;}`;
  - `class KeyDeriver { DrawKeys derive(const FrameList&, const DrawCall&, bool compat); void apply_texture_commands(const FrameList&); }`. It keeps texture alpha levels and bound mip counts across frames.
  - Full-key `operator==` and a `std::hash`-compatible hash.

- [ ] **Step 1:** Write the tests:
  - per-stage read bits are masked to sampled stages;
  - a −0.8 bias stage sets ShaderBias;
  - the certified alpha compare is Always only when Task 2's certificate passes;
  - a bounded draw also yields a strict fallback key;
  - compat changes the read bits of a partial-chain texture;
  - points set the points bit;
  - two draws differing only in a bit no source reads give equal keys.
- [ ] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS. Commit.

### Task 13: uniform block planner

**Files:**
- Create: `libs/rhi/src/gxm/m17/uniform_plan.{h,cpp}`
- Test: `tests/rhi/test_gxm_uniform_plan.cpp`

**Interfaces:**
- Consumes: Task 4's `constant_generation()`.
- Produces:
  - `class UniformPlanner { Block nv2a_constants(const VertexDrawData&); Block fragment_block(const FragmentProgramKey&, const DrawCall&); Block fixed_block(const VertexUniforms&); bool default_needs_reserve(ProgramId, const DefaultValues&, bool scene_began); Stats stats() const; }`;
  - `Block{bool reuse; size_t bytes; size_t align=64;}`;
  - `std::vector<FieldRef> fragment_layout(const FragmentProgramKey&)`, which the Cg emitter (Task 16) and the CPU writer share.

- [ ] **Step 1:** Write the tests:
  - equal generation, snapshot and lowering reuse the block;
  - a different snapshot under the same generation writes a new block;
  - relative-addressed blocks are 3,072 B and static ones 16 B × bindings, rounded to 64;
  - fragment and fixed reuse compares against the host copy;
  - the default buffer is re-reserved after `scene_began` and after a program change, and otherwise only when values change;
  - `fragment_layout` includes the LOD bias for ShaderBias stages and nothing the key does not read.
- [ ] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS. Commit.

### Task 14: bank format, lookup and checks

**Files:**
- Create: `libs/rhi/src/gxm/m17/bank_format.{h,cpp}`
- Test: `tests/rhi/test_gxm_bank_format.cpp`

**Interfaces:**
- Produces:
  - `struct BankHeader{char magic[8]="JSRFGXMB"; uint32_t format; uint8_t emitter_sha256[32]; uint32_t fast_vertex_lowering; uint32_t cg_options_mask; uint32_t entry_count; ...}`;
  - `class BankView { static std::optional<BankView> open(std::span<const uint8_t>, const BuildIdentity&, std::string& why); const uint8_t* find(const VertexProgramKey&) const; const uint8_t* find(const FragmentProgramKey&) const; const uint8_t* synthetic(SyntheticProgram) const; }`.
  - `BuildIdentity` comes from the generated header of Task 21.

- [ ] **Step 1:** Write the tests:
  - "header digest mismatch refuses the bank";
  - a format mismatch refuses;
  - a fast-vertex-lowering mismatch refuses;
  - a missing synthetic program refuses;
  - lookup returns null for an absent key;
  - a hash collision with unequal keys returns null (full-key equality);
  - GXP offsets are 16-byte aligned;
  - a truncated file refuses.
  - Every refusal names both values in `why`.
- [ ] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS. Commit.

### Task 15: miss policy and backend statistics

**Files:**
- Create: `libs/rhi/src/gxm/m17/miss_policy.{h,cpp}`, `libs/rhi/src/gxm/m17/statistics.{h,cpp}`
- Test: `tests/rhi/test_gxm_miss_policy.cpp`

**Interfaces:**
- Produces:
  - `enum class Resolution{Exact, StrictFallback, Magenta, Fail}`;
  - `Resolution resolve(const DrawKeys&, const BankView&, bool strict_or_deterministic, MissLog&)`;
  - `class MissLog { void append(const std::string& key_text); const std::vector<std::string>& pending() const; }`;
  - `struct BackendStats`, with `std::vector<std::string> statistic_lines() const` producing the exact M17-D22 line formats.

- [ ] **Step 1:** Write the tests:
  - a bounded miss with strict present gives StrictFallback;
  - a fragment miss gives Magenta;
  - a vertex miss gives Fail;
  - any miss under strict gives Fail;
  - each key is logged once;
  - `statistic_lines()` equals the M17-D22 strings exactly.
- [ ] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS. Commit.

---

## Phase 4: emitters, collector and bank builder

### Task 16: NativeCg sampling rewrite

**Files:**
- Modify: `libs/rhi/src/gles2/combiner_source.{h,cpp}`, only the NativeCg path; fix the comment at `combiner_source.h:13`
- Test: `tests/rhi/test_combiner_source.cpp` (replace the test at :161-168)

- [ ] **Step 1:** Replace the old test with:
  - "NativeCg emits direct tex2D for unit_q and control-word-bias stages": the source contains `tex2D(stage_texture0, frag_uv0.xy)` and no `gxm_sample`;
  - "NativeCg keeps tex2Dbias for a shader-bias stage";
  - "NativeCg declares only Task 13's fragment_layout fields in a register_buffer block": it contains `#pragma register_buffer`;
  - "NativeCg folds Mirror for target stages".
  - Run Task 1's digest test as well.
- [ ] **Step 2:** Run; expect FAIL on the new tests and PASS on the digests.
- [ ] **Step 3:** Implement. Remove `kSamplingCg`/`gxm_sample` from NativeCg, and every read becomes unconditional. Mark `libs/rhi/src/gxm/shaders/sampling.cginc` diagnostic-only.
- [ ] **Step 4:** Run both presets; expect PASS, with the digests unchanged.
- [ ] **Step 5:** Compile one emitted combiner with `psp2cgc -profile sce_fp_psp2 -O3` in a test that skips without the SDK. Commit.

### Task 17: Cg stage dialect

**Files:**
- Modify: `libs/rhi/src/gles2/stage_source.{h,cpp}` (add a `StageDialect::NativeCg`)
- Test: `tests/rhi/test_stage_source.cpp`

- [ ] **Step 1:** Write the tests:
  - "Cg stage source matches GLSL arithmetic op for op": a structural comparison over every StageOp and arg;
  - "alpha test is byte-rounded floor(x*255+0.5) against alpha_ref";
  - certified Always emits no `discard`;
  - the read form follows the key bits;
  - the GLSL digests are unchanged.
- [ ] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS. Run the psp2cgc compile check, which skips without the SDK. Commit.

### Task 18: fixed-function and pre-transformed vertex Cg

**Files:**
- Create: `libs/rhi/src/gxm/m17/fixed_vertex_cg.{h,cpp}`
- Starting point: `libs/rhi/src/gxm/shaders/fixed_function.vert.cg`, `fixed_vertices.cpp`
- Test: `tests/rhi/test_gxm_fixed_vertex_cg.cpp`

**Interfaces:**
- Produces: `struct FixedVertexKey{VertexMode mode; bool lighting; TexSource tex_source[2]; bool tex_matrix[2]; bool diffuse_d3dcolor, specular_d3dcolor, point_size_input, points;}` and `std::string build_fixed_vertex_cg(const FixedVertexKey&)`.

- [ ] **Step 1:** Write the tests, one per M17-D9a rule:
  - position `(xyz,1)` even for Float4;
  - `.zyxw` swizzle only with the D3DCOLOR bit;
  - texture-matrix `(u,v,1,0)`;
  - CameraSpaceNormal `(n,1)`;
  - lit diffuse formula;
  - PreTransformed R8 UV selection;
  - PSIZE `max(1,s)` only with points;
  - TEXCOORD outputs contiguous from 0;
  - VertexUniforms in a `register_buffer` block.
- [ ] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS. Run the psp2cgc compile check for every key combination. Commit.

### Task 19: NV2A vertex Cg wrapper and constant declarations

**Files:**
- Modify: `libs/xshader/src/glsl_vertex.cpp` (Cg dialect only), `libs/xshader/include/xshader/cg_vertex.h`
- Create: `libs/rhi/src/gxm/m17/nv2a_vertex_cg.{h,cpp}`
- Test: `tests/xshader/test_glsl_vertex.cpp`, `tests/rhi/test_gxm_nv2a_vertex_cg.cpp`

**Interfaces:**
- Produces: `std::string build_nv2a_vertex_cg(const VertexProgramSnapshot&, xshader::VertexArithmetic, bool points)`.

- [ ] **Step 1:** Write the tests:
  - static programs declare `uniform float4 nv_constant_<slot> : BUFFER[0]` in ascending slot order;
  - relative programs declare `nv_constants[192] : BUFFER[0]` under `#pragma memory_buffer`;
  - auxiliary outputs appear only with `points`;
  - the window-to-clip tail matches `programs.cpp:429-468` term for term;
  - TEXCOORD outputs are contiguous;
  - the GLSL digests are unchanged.
- [ ] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS. Run the psp2cgc compile check for the fixture programs. Commit.

### Task 20: synthetic programs

**Files:**
- Create: `libs/rhi/src/gxm/m17/shaders/present.vert.cg`, `present.frag.cg`, `clear.vert.cg`, `clear.frag.cg`, `magenta.frag.cg`, `white_stage.frag.cg`
- Test: `tests/rhi/test_gxm_synthetic_programs.cpp`, which checks that the sources exist, have contiguous TEXCOORDs and compile with psp2cgc when the SDK is present

- [ ] **Step 1:** Write the tests:
  - the clear program writes byte/255 colour from an attribute;
  - present samples TEXCOORD0;
  - magenta writes (1,0,1,1).
- [ ] **Step 2:** Run; expect FAIL. Add the sources. Run; expect PASS. Commit.

### Task 21: build identity stamp

**Files:**
- Create: `libs/rhi/cmake/gxm_build_identity.cmake`, which generates `gxm_build_identity.h` with the SHA-256 over the emitter source list, `kBankFormat = 1`, the fast-vertex-lowering value and the Cg options mask
- Test: `tests/cmake/gxm_build_identity/` (a configure-only ctest)

- [ ] **Step 1:** Write the ctest:
  - configuring twice gives the same digest;
  - touching one listed emitter file changes it;
  - the header holds the fast-vertex-lowering value.
  - Run; expect FAIL.
- [ ] **Step 2:** Implement, and wire it into rhi_gxm. Run; expect PASS. Commit.

### Task 22: the PC collector `--gxm-identities`

**Files:**
- Create: `host_common/gxm_identities.{h,cpp}`, a FrameList observer around the null backend that writes one identity file per key
- Modify: `host/boot.cpp:687`, `host_native/boot.cpp:621` (`set_gpu_vertex_recording(... || !o.gxm_identity_dir.empty())`), and both boots' `frames.preserve_all()` condition
- Test: `tests/host_common/test_gxm_identities.cpp`

**Interfaces:**
- Consumes: Task 12's `KeyDeriver`.
- Produces: identity files `<fnv64 of key text>.gxmkey`. Each holds the key as canonical text, the normal or compat flag, the fast-vertex-lowering value, and the lever states under measurement (patched programs are made at run time and need no identity files, spec M17-D10).

- [ ] **Step 1:** Write the tests:
  - a synthetic FrameList with one NV2A bounded draw writes the bounded, strict and compat keys;
  - a second identical frame writes nothing new;
  - an output folder inside the repository is refused.
- [ ] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS.
- [ ] **Step 3:** Run on the PC: `jsrf.exe --renderer null --gxm-identities <outside> --input-script tests/integration/inputs/fast_route213.txt --run-for 600`. Expect identities written and exit 0.
- [ ] **Step 4:** Commit.

### Task 23: census, full M17 model

**Files:**
- Modify: `libs/rhi/src/frame_census.cpp`, `libs/rhi/include/rhi/frame_census.h`
- Test: `tests/rhi/test_frame_census.cpp`

- [ ] **Step 1:** Write tests on a synthetic frame for the full-model fields, built on Task S9's:
  - slot bytes (runs aligned to 64, generated line indices, every NV2A constant block as if it missed, fragment blocks, the 16-byte guard);
  - uniform reuse hits, reported separately;
  - swizzled texture bytes;
  - patched-family counts.
- [ ] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS.
- [ ] **Step 3:** Rerun S9's four routes and update the spikes note's D3 sizes. Commit.

### Task 24: the bank builder

**Files:**
- Create: `tools/gxmbank/gxmbank.py` (collect, emit, compile, verify, pack, check) and `tools/gxmbank/emit_tool.cpp` (a PC executable that emits Cg for a key file through Tasks 16-20's emitters)
- Create: `tools/gxmbank/test_gxmbank.py` (ctest `gxmbank`)
- Modify: `tests/CMakeLists.txt`, `README.md`, AGENTS.md's tools line

- [ ] **Step 1:** Write unit tests:
  - inputs or outputs inside the repository are refused;
  - a psp2cgc whose SHA-256 is not the pinned build 13276 is refused;
  - a regenerated-Cg mismatch is refused;
  - the pack layout round-trips through a Python reader of Task 14's format;
  - the manifest records each entry's O-level and options;
  - the -O3 failure falls back to -O2 and is recorded.
  - Run; expect FAIL.
- [ ] **Step 2:** Implement the builder:
  - `collect` merges identity folders and the XBE scan (`tools/gxm/vertex_bank.py --scan`: every program, both lowerings, point variants);
  - `build` runs psp2cgc per family:
    - fragments: `-O3`, fast precision off;
    - bounded vertex: `-O3`;
    - strict vertex: fast math off, at the qualified level, recorded;
  - `verify` uses psp2shaderperf for fragment and bounded programs, and a disassembly branch scan with a 60 s timeout for strict ones, checking `lda` and SA counts;
  - reflection uses `gxm_tool.dll` or `psp2cgnm`, checking BUFFER offsets against the CPU layout and TEXCOORD contiguity;
  - `pack` writes the bank.
- [ ] **Step 3:** Run the tests; expect PASS.
- [ ] **Step 4:** Build a real bank from Task 22's fast_route213 identities (outside the repository). Expect zero failures, and record the counts.
- [ ] **Step 5:** Commit.

---

## Phase 5: the Vita execution core

### Task 25: libgxm recording shim

**Files:**
- Create: `tests/cmake/vita_gxm/` (CMakeLists.txt, `gxm_shim.{h,cpp}` recording every libgxm, SceDisplay and sysmem call the core uses, simulated notifications, `run_tests.cpp`)

**Interfaces:**
- Produces: `struct GxmCall{std::string name; std::vector<uint64_t> args;}` and `const std::vector<GxmCall>& shim_calls()`. Also `void shim_complete_fragment(uint32_t serial)` and `shim_complete_vertex`.

- [ ] **Step 1:** Write the shim and a first test that compiles an empty renderer translation unit against it. Configure, build and run with ctest. Expect PASS. Commit.
- Later Phase 5 tasks add their assertions to `run_tests.cpp`.

### Task 26: device init, memory budget, render targets and the Razor contract

**Files:**
- Create: `libs/rhi/src/gxm/m17/vita/device_vita.{h,cpp}` (init, pools, mapping, render targets, display buffers, teardown) and `libs/rhi/src/gxm/m17/budget.{h,cpp}` (portable pool table from the census sizes, with the boot log lines)
- Create: `libs/rhi/include/rhi/gxm_renderer.h` (`std::unique_ptr<Backend> create_gxm_renderer(xplat_window*, const GpuOptions&, std::string& err)`)
- Test: `tests/rhi/test_gxm_budget.cpp`, plus shim assertions

- [ ] **Step 1:** Write the tests:
  - the portable budget's lines equal `gxm memory: <pool> <kind> <mapping> <bytes>`;
  - render-target driver memory is unmapped, one memblock per target;
  - scenesPerFrame is per size and capped at 8.
  - Shim: Razor modules load before `sceGxmInitialize`; the init flag is 0x00020000; every pool is mapped exactly once; no `sceGxmFinish` before teardown; teardown order follows the SDK.
- [ ] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS.
- [ ] **Step 3:** On the devkit (owner only): boot `--renderer gxm` to renderer start in Console Size. Check that the pool lines match the budget and the free bytes are logged (gate D15.1, D15.2 partial).
- [ ] **Step 4:** Commit.

### Task 27: display queue and present

**Files:**
- Create: `libs/rhi/src/gxm/m17/vita/display_vita.{h,cpp}`
- Test: shim assertions

- [ ] **Step 1:** Write the shim tests:
  - the callback calls only `sceDisplaySetFrameBuf(NEXTFRAME)` and `sceDisplayWaitSetFrameBuf`;
  - `sceGxmPadHeartbeat` comes before `AddEntry`;
  - display buffers are zeroed once;
  - the present draws only the 725×544 rectangle at x=117.
- [ ] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS. Commit.

### Task 28: textures on the device

**Files:**
- Create: `libs/rhi/src/gxm/m17/vita/texture_arena_vita.{h,cpp}`, with incremental allocation on the shared `detail::TextureTable`, an O(1) id map, copy-on-write revisions and notification retirement
- Test: `tests/rhi/test_gxm_texture_arena.cpp`, running the portable allocator logic on a fake memory span

- [ ] **Step 1:** Write the tests:
  - "update of an in-flight texture creates a new revision and retires the old one by notification";
  - a non-power-of-two Sampled texture is refused with its size named;
  - a full arena waits for retirements, retries once, then fails with the bytes;
  - alpha levels are updated per accepted level upload.
- [ ] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS. Commit.

### Task 29: scenes, targets and clears on the device

**Files:**
- Create: `libs/rhi/src/gxm/m17/vita/scene_vita.{h,cpp}`
- Test: shim assertions

- [ ] **Step 1:** Write the shim tests:
  - `BeginScene` and `EndScene` pair up;
  - force-load and force-store follow Task 10's plans;
  - background depth and stencil are set for leading clears;
  - clear draws happen in command order with the full-target viewport;
  - a depth-less target passes its scratch surface with depth and stencil data;
  - the per-size scenesPerFrame limit is respected.
- [ ] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS. Commit.

### Task 30: draws on the device

**Files:**
- Create: `libs/rhi/src/gxm/m17/vita/program_cache_vita.{h,cpp}` (patcher, bounded caches keyed by full key, failure memo) and `libs/rhi/src/gxm/m17/vita/draw_vita.{h,cpp}` (slots, uniforms, streams, primitives)
- Test: shim assertions

- [ ] **Step 1:** Write the shim tests:
  - a reservation comes before each draw that needs a default buffer;
  - data is written before the draw;
  - no repeated create after a failed create;
  - a patch failure fails `execute()` naming the pool;
  - LINE mode for lines, POINT for points;
  - stream base = slot + `first × stride`;
  - a point-size check failure leaves resources untouched;
  - uniform reuse skips `sceGxmSetVertexUniformBuffer`.
- [ ] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS. Commit.

### Task 31: probes, statistics, host wiring and fixtures

**Files:**
- Create: `libs/rhi/src/gxm/m17/vita/renderer_vita.cpp` (the `Backend` subclass tying Tasks 26-30 together; `execute()` order per M17-D4; probes per M17-D16; `report_statistics()`)
- Modify: `host_native/boot.cpp` (`--renderer gxm` selection; clock step after renderer init; bank refusal before `sceGxmInitialize` with gles2 fallback once gxm is the default)
- Modify: `scripts/vita_build.sh` (always compile gxm sources)
- Retarget: `apps/gxm_smoke/` checks to `create_gxm_renderer` with a test-only readback. Drop the diagnostic-only checks, and switch sampler checks to texel centres.

- [ ] **Step 1:** Write the shim tests:
  - a probe copy is waited on before the next back-buffer scene;
  - `report_statistics()` emits Task 15's lines;
  - a refused bank fails creation before any `sceGxmInitialize` call.
- [ ] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS.
- [ ] **Step 3:** Build the Vita package: `bash scripts/vita_build.sh`. Expect warning-free.
- [x] **Step 4:** Devkit owner: run gxm_smoke's fixtures (gate D15.3). Expect every family to pass, including the exact discrete checks. Commit. (2026-10-18: PASS, every family, after the NV2A family (`nv2a_vertex_checks.cpp`) found the native Cg's NaN tests taking an infinity for a NaN, fixed with `nv_isnan`; `raster_offset_checks.cpp` added. Spikes note, "Device gates D15.3-D15.5 and the baseline".)

### Task 32: FrameList record/replay

**Files:**
- Create: `host_common/frame_record.{h,cpp}` (versioned binary format; texture bytes and target contents at frame start, read back from the recording renderer) and `host_native/frame_replay.cpp` (replays under either renderer and probes each frame)
- Test: `tests/host_common/test_frame_record.cpp` (synthetic round trip, refusal of in-repository paths)

- [ ] **Step 1:** Write the tests. Run; expect FAIL. Implement. Run; expect PASS. Commit.

### Task 33: correctness gates and the parity measurement (devkit owner)

- [x] **Step 1:** Build the bank from all four routes plus the XBE scan. Stage it to `ux0:data/jsrf/gxm-bank.bin`. (2026-10-18: emitter `e535d80e...`, bank `24d3dd63...`, 532 + 5 programs.)
- [x] **Step 2 (D15.4):** Run the four routes under `--renderer gxm --gxm-strict-bank --deterministic`. Expect: (2026-10-18: PASS on all four routes, DevKit Size; libgxm scene splits and partial renders not observable with the release libgxm and no Razor build. Spikes note.)
  - zero misses;
  - only `range` skips;
  - zero scene splits and partial renders;
  - hash logs byte-identical to `--renderer gles2 --gpu-vertices`;
  - equal opaque-certified counts;
  - the headroom block held throughout.
- [x] **Step 3 (D15.5):** Run deterministic probe runs, every 100 frames, on both renderers with `--gxm-gles2-compat`. Compare with the M17-D16 tolerances. Expect PASS, or a known-deviation entry with a cause found by replay. (2026-10-18: FAIL. Two causes found and removed under compat (the fixed-function viewport origin, which also explains the speech bubble's 1 px edge, and the W clamp); edge coverage flips and small regions remain, and the probe runs without hash logs drop frames, so the next comparison must be drop-free. Spikes note.) (2026-10-18, drop-free with `--keep-every-frame` and the GLES2-arithmetic twins: fast_route213 44 of 44 frames pass, new_game 34 of 35, save_game 57 of 59, every GLES2 control byte-identical; attract's gxm arms not run. **Accepted by the user's ruling** ("Consider O2 fixed and move on"), with frames 3400 (1 px over 16/255 on new_game and save_game) and save_game 4400 (81 px) open as known-deviation candidates whose replay cause is not yet recorded. Spikes note, "D15.5 drop-free".)
- [ ] **Step 4:** Take a parity measurement with D17's method (three interleaved runs each, Console Size). Record it; it blocks nothing. (2026-10-18: a DevKit Size baseline of the gated build is in the spikes note; Console Size not yet run.)
- [ ] **Step 5:** Compare display queue depth 3 against 4 the same way. Record the choice.

---

## Phase 5a: zero-copy frame arenas (spec M17-D5a)

Added 2026-10-17 after spike S6 (spikes note "S6"). The recordings' vertex and index runs are drawn where the arenas hold
them: on the Vita every recording's arena is an 8 MiB memblock the host allocates at boot (`USER_RW_UNCACHE` mapped READ
for gxm, cached `USER_RW` for gles2), the gxm renderer passes a vertex notification at every `sceGxmEndScene`, and the render
loop parks each executed recording until the vertex notification of its frame's last scene. The tasks run in this order,
each test first, each its own commit. Nothing here shapes emitted Cg, so the emitter digest must not change: the
`gxm_build_identity` ctest and the digest the build prints are checked against main after Task 40.

### Task 36: FrameList on a block

**Files:**
- Modify: `libs/rhi/include/rhi/rhi.h`, `libs/rhi/src/frame_list.cpp` (`rhi::ArenaBlock`, `rhi::ArenaView`, `FrameList::bind_block`, the spill)
- Modify: the readers that bound `const std::vector<uint8_t>&`: `libs/rhi/src/opaque_alpha.{h,cpp}` (`opaque_stage_vertices`), `libs/rhi/src/gles2/texture_store.{h,cpp}` (`TextureStore::upload`), `libs/rhi/src/sdlgpu/frame_upload.cpp`; `host_common/frame_record.cpp` (copies the view's bytes)
- Test: `tests/rhi/test_frame_arena_block.cpp`; the tests that compared `arena()` with a vector compare its bytes

**Interfaces:**
- Produces:
  - `struct ArenaBlock { uint8_t* data; size_t bytes; size_t guard_bytes; }`: lent storage, `bytes` of arena followed by `guard_bytes` the arena never records into (the GPU's overfetch guard);
  - `class ArenaView` with `data()`, `size()`, `capacity()`, `empty()`, `max_size()`, `begin()`, `end()` and `operator[]`, made implicitly from a `const std::vector<uint8_t>&` (tests and texture uploads pass vectors);
  - `ArenaView FrameList::arena() const`, `void FrameList::bind_block(const ArenaBlock&)` (an empty recording only), `const ArenaBlock& FrameList::block() const`, `bool FrameList::outgrew_block() const`.
- Rules: `append` and `allocate` keep their contracts (4-byte aligned ranges, offsets from the arena's start). On a block, `allocate` writes nothing and alignment padding is not zeroed; `reserve` never touches the arena (the draw and command vectors are still reserved). A range that would end past the block spills: the arena continues in a heap vector holding a copy of the bytes recorded so far, and `outgrew_block()` is true until `reset()`. `reset()` returns the recording to its block and frees the spill's vector. A moved recording takes its block with it; a copied one owns its bytes on the heap.

- [x] **Step 1:** Write the tests:
  - append on a block writes the bytes in the block at 4-byte aligned offsets, and leaves the padding bytes as they were (the block filled with 0xCD first);
  - allocate on a block returns the range and writes nothing to it;
  - `reserve` on a block keeps `data()` and `capacity()` (the block) whatever it is asked for;
  - a frame that outgrows its block continues on the heap with every byte it recorded, and `outgrew_block()` is set;
  - `reset()` keeps the block and clears `outgrew_block()`; the next frame records into the block again;
  - moving a bound recording moves the block; copying one gives a heap copy with the same bytes;
  - `absorb_resources` into a bound frame within the queue's limits (`capacity()`) stays in the block;
  - `opaque_stage_vertices`, `TextureStore::upload` and the SDL GPU upload accept the view.
- [x] **Step 2:** Run; expect FAIL (it does not compile). Implement. Run both presets; expect PASS. Commit.

### Task 37: FrameQueue lends each block to one recording

**Files:**
- Modify: `libs/rhi/include/rhi/rhi.h` (`FrameReservation::blocks`), `libs/rhi/src/frame_queue.cpp`
- Test: `tests/rhi/test_arena_bounds.cpp`

**Interfaces:**
- Produces: `FrameReservation { size_t arena_bytes; size_t draws; std::vector<ArenaBlock> blocks; }`. A fresh recording takes the next block not yet lent (under the queue's lock) instead of reserving `arena_bytes`; a fresh recording beyond the blocks reserves `arena_bytes` on the heap as before. Blocks need a fresh-recording budget (the queue then keeps every returned recording, so a block is never discarded); a queue given blocks without one stops at construction. `push` counts a frame that outgrew its block as "over their reservation".

- [x] **Step 1:** Write the tests:
  - the three fresh recordings of a queue with three blocks are bound to the three blocks, one each, in order;
  - recycled and re-acquired, the recordings come back on the same blocks, and no block is ever lent twice at once;
  - a fourth fresh recording (budget 4, three blocks) reserves a heap arena;
  - a dropped frame returns to the spares on its block, and its target passes move into the receiving frame's block;
  - a frame that outgrew its block is counted in `frames_over_reservation`.
- [x] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS. Commit.

### Task 38: arena fences and the render loop's parking

**Files:**
- Modify: `libs/rhi/include/rhi/rhi.h` (`Backend::arena_fence`, `arena_fence_passed`, `wait_arena_fence`), `host_common/frame_recorder.cpp` (forwards them), `host_common/render_loop.{h,cpp}` (parking, `LoopResult` counters), `host_native/boot.cpp` (the exit line)
- Test: `tests/host_common/test_render_loop.cpp`

**Interfaces:**
- Produces: `virtual uint32_t arena_fence()` (0 when the backend reads nothing of the frame after `execute()`: GLES2, null, SDL GPU), `virtual bool arena_fence_passed(uint32_t)` (never waits), `virtual void wait_arena_fence(uint32_t)` (the loop passes the newest fence it holds, which is the newest submitted serial, M17-D2). `LoopResult` gains `recordings_parked`, `parked_peak`, `fence_waits` and `fence_wait_ns`; jsrf-native logs `render: recordings parked <n> (at most <m> at once), arena fence waits <k> (<ms> ms)` at exit.

- [x] **Step 1:** Write the tests, with a fake backend whose fences pass when the test says:
  - fence 0 recycles the frame at once;
  - a parked recording returns only after its fence passed, recycled at the top of a turn without a wait;
  - parked recordings return oldest first;
  - with the queue empty and a recording parked, the loop waits for the newest parked fence, never an older one, and recycles what passed;
  - no wait while the queue has a frame to execute;
  - a dropped frame is recycled by `push` at once and never parked;
  - the counters.
- [x] **Step 2:** Run; expect FAIL. Implement. Run both presets; expect PASS. Commit.

### Task 39: the gxm renderer's vertex notification and fence

**Files:**
- Modify: `libs/rhi/src/gxm/m17/vita/device.h` (`SceneSerials::vertex_word`, notification region entry 2), `device_vita.cpp` (zeroes it), `scene_vita.cpp` and `display_vita.cpp` (every `sceGxmEndScene` passes `{vertex_word, next}` beside `{word, next}`), `renderer_vita.cpp` (the three Backend calls)
- Test: shim assertions in `tests/cmake/vita_gxm/scene_tests.cpp`, `test_display.cpp` and `test_renderer.cpp`

- [x] **Step 1:** Write the shim tests:
  - every `sceGxmEndScene`, the present's included, passes both notifications with the same serial, the vertex one on region entry 2;
  - `arena_fence()` is 0 after a frame that drew nothing in place, otherwise the frame's last (present) serial;
  - `arena_fence_passed` stays false while only the fragment notification has completed and turns true when the vertex word reaches the fence;
  - `wait_arena_fence` waits on the vertex word for the newest submitted serial.
- [x] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS. Commit.

### Task 40: the gxm renderer draws the runs in place; 2 MiB slots

**Files:**
- Modify: `libs/rhi/include/rhi/rhi.h` (`GpuOptions::frame_arenas`), `libs/rhi/src/gxm/m17/budget.{h,cpp}` (`PoolMemory::UncachedMain`, pools `frame-arena-<i>` mapped READ, slots of 2 MiB), `vita/device.h` and `device_vita.cpp` (maps each host block READ once, logs its line, unmaps it at teardown and never frees it), `vita/draw_vita.{h,cpp}` (in place or the slot path; the FVL proof by `VertexBoundsScan::bounded` in place), `statistics.{h,cpp}` (the arena line)
- Modify: `tests/cmake/vita_gxm/gxm_shim_memory.cpp` (user memory may be mapped only when uncached, `USER_RW_UNCACHE`)
- Test: `tests/rhi/test_gxm_budget.cpp`, `tests/cmake/vita_gxm/test_device.cpp`, `test_draws_emitter.cpp` and `test_renderer.cpp`

- [x] **Step 1:** Write the tests:
  - budget: three 2 MiB slots (8 MiB of contiguous memory with the two driver blocks, room for 18 more sizes); one `frame-arena-<i> uncached-main read <bytes>` pool per block, outside the CDRAM and contiguous totals, counted as a memblock;
  - device: each frame arena mapped READ exactly once and logged, unmapped at teardown and not freed; the shim refuses to map cached user memory;
  - emitter: a draw whose vertex and index runs lie in a mapped arena binds the run itself as its stream base and passes the index pointer into the arena, with no slot reservation for either; the same draw from a heap frame copies into the slot; a frame that outgrew its block takes the slot path; every stream and index pointer the shim sees lies in a mapped range;
  - an undecided FVL draw in place is decided as `VertexBoundsScan::bounded` decides it, bounded and strict;
  - renderer: the end-to-end frame on a mapped block puts no run in a slot, and `arena_fence()` is its present serial.
- [x] **Step 2:** Run; expect FAIL. Implement. Run; expect PASS. Check the emitter digest is main's. Commit.

### Task 41: the Vita host's frame arenas

**Files:**
- Create: `host_common/frame_arena_plan.h` (the portable plan: how many blocks, their size, cached or uncached, from the platform, the renderer, `--recording-budget`, `--recording-arena` and the census), `host_native/vita/frame_arenas.{h,cpp}` (allocates the blocks, zeroes each guard page, logs)
- Modify: `host_native/vita/budget.h` (`kHeapBytes` 64 -> 40 MiB), `host_native/boot.cpp` (the blocks before the queue and any guest thread; the reservation lends them; gxm maps them), `host_native/CMakeLists.txt`, README (memory, log lines)
- Test: `tests/host_common/test_frame_arenas.cpp`

- [x] **Step 1:** Write the tests: the Vita's default plan is three 8 MiB blocks with a 4 KiB guard (an arena of 8,384,512 bytes), uncached for gxm and cached for gles2 and null; no blocks with `--recording-budget 0`, `--recording-arena 0`, the census or the identity collector, or on a desktop; `--recording-budget 4` gives four; `--recording-arena <n>` sizes them.
- [x] **Step 2:** Run; expect FAIL. Implement. Run both presets, the shim, the portable check and the Vita build; expect PASS. Commit.
- [x] **Step 3 (devkit owner):** A-B-A-B on fast_route213 (three 180 s runs an arm, `--catch-up 1`, DevKit Size, a reboot before every run, the fast state): main's gxm, zero-copy gxm, main's GLES2 and zero-copy GLES2, gxm with `--gxm-strict-bank`, zero misses and `--gxm-scope-windows`; two `--deterministic` probe runs, copy (main) and zero-copy, byte-identical at frames 400, 1300, 1600 and 2000; one Console Size run of zero-copy gxm for the memory lines. Record the results in the spikes note's S6 section. Done
  2026-10-18 (spikes note, S6 "Implemented and measured"): zero-copy gxm against main gxm heavy +7.5%, garage +3.8%,
  gameplay +9.9%; GLES2 unchanged; probes byte-identical; heap high 31.1 MB.

---

## Phase 6: GPU levers (devkit owner plus one implementer each)

### Task 34: one task per M17-D12 lever, in order

The levers are 1 (quantized LOD bias), 2 (half chains), 3 (depth store elimination) and 4 (alpha-one targets), then 5 (opaque-scan caching, on both renderers).

For each lever:
- [ ] **Step 1:** Write its doctests:
  - the lever's planner or emitter rules;
  - for lever 4, the certificate's grant, keep and revoke rules from M17-D12;
  - for lever 2, the rule that no half value feeds R0.a under a mux or the tested alpha.
- [ ] **Step 2:** Implement behind its M17-D22 option, default off. Rebuild the bank with keys for on and off.
- [ ] **Step 3:** On the device, run the fixtures, a PMON or HUD job-sum comparison, and A-B-A-B FPS against the previous build.
- [ ] **Step 4:** Keep the lever only if all three conditions of M17-D12 hold. Then run M17-D12's game-level comparison: deterministic probes every 100 frames of the four routes, lever on against off, with the expected differences recorded. Rerun the compat comparison against GLES2. Make it default on, record the result, and commit.

## Phase 7: acceptance

### Task 35: the D17 gate and the switch

- [ ] **Step 1:** Run M17-D17 exactly on the final build: three interleaved runs per arm, Console Size, release libgxm, every window.
- [ ] **Step 2:** If it passes:
  - set `JSRF_RHI_GXM_DEFAULT` ON in `cmake/vita_build.cmake` and `libs/rhi/CMakeLists.txt`, with the configure test in `tests/cmake/vita_recomp_flags/check.py`;
  - update README (renderer default, bank build, statistics lines);
  - update AGENTS.md's shader rules;
  - update spec M5 lines 65-69, the architecture spec §9.3 note, the GPU-only spec's GXM paragraph, M16-D2's GXM paragraph and the umbrella §9 miss rule;
  - set the spec status to done.
- [ ] **Step 3:** If it fails, gxm stays opt-in. Record the numbers, the GPU split and the levers taken in the spikes note.
- [ ] **Step 4:** Remove the diagnostic's Vita-only sources (`*_vita.cpp` under `libs/rhi/src/gxm/`, the `JSRF_GXM_SHADER_DIR` bank, `sampling.cginc`), together with the portable parts that nothing uses any more. Run both presets, the full ctest and the Vita build.
- [ ] **Step 5:** Run the final whole-branch `sdd-reviewer` review (AGENTS "How work is organised"), fix what it finds in one round, and commit.
