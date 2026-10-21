# The render interface (umbrella spec §9.1; spec M3a §4.2, M3b §4.2): portable C++17 over xplat, with two GPU backends:
# SDL GPU on Windows (src/sdlgpu/, Direct3D 12 with DXBC programs) and OpenGL ES 2.0 everywhere (src/gles2/; spec M13
# §3, M15), on a desktop through SDL3 and on the PS Vita through vitaGL.
add_library(rhi_commands STATIC
  src/frame_list.cpp
  src/arena_stats.cpp
  src/texture_table.cpp
  src/pass_clear.cpp
  src/validate.cpp
  src/vertex_payload.cpp
  src/vertex_draw_pool.cpp
  src/vertex_bounds.cpp
  src/vertex_reuse.cpp
  src/diffuse_alpha.cpp
  src/native_vertices.cpp
  src/program_uniforms.cpp
  src/gles2/combiner_source.cpp
  src/gles2/stage_source.cpp
  src/gles2/texture_coordinate_w.cpp
  src/opaque_alpha.cpp
  src/gles2/program_inputs.cpp
  src/draw_types.cpp)
target_include_directories(rhi_commands PUBLIC include PRIVATE src)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/src/gxm/shaders/sampling.cginc" JSRF_GXM_SAMPLING_CG)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS src/gxm/shaders/sampling.cginc)
configure_file(src/gxm/sampling_source.h.in generated/gxm_sampling_source.h @ONLY)
target_include_directories(rhi_commands PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_compile_features(rhi_commands PUBLIC cxx_std_17)
target_link_libraries(rhi_commands PUBLIC xshader)

# Native GXM shares the real frame/validation code without pulling vitaGL's
# archive compatibility wrappers or runtime compiler into the geometry app.
add_library(rhi_gxm STATIC src/gxm/stream_slots.cpp src/gxm/diagnostic_support.cpp src/gxm/blend_keys.cpp
  src/gxm/texture_heap.cpp src/gxm/raster_state.cpp src/gxm/combiner_bank.cpp src/gxm/combiner_keys.cpp src/gxm/vertex_bank.cpp src/gxm/vertex_keys.cpp src/gxm/vertex_fallback.cpp src/gxm/fixed_vertices.cpp)
# M17 native GXM renderer, portable core: plans, walks and keys with no libgxm call (libs/rhi/src/gxm/m17/).
target_sources(rhi_gxm PRIVATE src/gxm/m17/plan_types.cpp src/gxm/m17/frame_walk.cpp)
target_sources(rhi_gxm PRIVATE src/gxm/m17/slot_ring.cpp)
target_sources(rhi_gxm PRIVATE src/gxm/m17/geometry_plan.cpp)
target_sources(rhi_gxm PRIVATE src/gxm/m17/state_shadow.cpp src/gxm/m17/pass_plan.cpp src/gxm/m17/fixed_cull.cpp)
target_sources(rhi_gxm PRIVATE src/gxm/m17/texture_layout.cpp src/gxm/m17/sampler_words.cpp)
target_sources(rhi_gxm PRIVATE src/gxm/m17/program_keys.cpp src/gxm/m17/key_table.cpp src/gxm/m17/bank_format.cpp)
target_sources(rhi_gxm PRIVATE src/gxm/m17/uniform_plan.cpp)
target_sources(rhi_gxm PRIVATE src/gxm/m17/miss_policy.cpp src/gxm/m17/statistics.cpp)
target_sources(rhi_gxm PRIVATE src/gxm/m17/native_cg_fragment.cpp)
target_sources(rhi_gxm PRIVATE src/gxm/m17/stage_cg.cpp)
target_sources(rhi_gxm PRIVATE src/gxm/m17/fixed_vertex_cg.cpp)
target_sources(rhi_gxm PRIVATE src/gxm/m17/nv2a_vertex_cg.cpp)
target_sources(rhi_gxm PRIVATE src/gxm/m17/texture_arena.cpp)
# The device budget (plan Task 26), the present scene's plan and the constant data of the arena's first block (Task 27).
target_sources(rhi_gxm PRIVATE src/gxm/m17/budget.cpp src/gxm/m17/present_plan.cpp src/gxm/m17/static_data.cpp)
target_sources(rhi_gxm PRIVATE src/gxm/m17/vertex_inputs.cpp)
# M18's GPU-limit signals (spec M18-D1): the windows' arithmetic, portable.
target_sources(rhi_gxm PRIVATE src/gxm/m17/gpu_limit.cpp)
# Razor GPU live metrics per window (gpu_live.h): the entries' parsing and sums, portable.
target_sources(rhi_gxm PRIVATE src/gxm/m17/gpu_live.cpp)
# The resident mirror (spec M18-D4.13): quiet guest vertex runs copied once into GPU-friendly memory, portable.
target_sources(rhi_gxm PRIVATE src/gxm/m17/resident_mirror.cpp)
if(VITA)
  # The render thread's timed GPU waits (spec M18-D1).
  target_sources(rhi_gxm PRIVATE src/gxm/m17/vita/gpu_waits_vita.cpp)
  # The M17 Vita core (libgxm, SceDisplay, sysmem, sysmodule); it needs no shader bank, so every Vita build compiles it.
  # device_vita and display_vita are plan Tasks 26 and 27; the texture arena's glue is Task 28's.
  target_sources(rhi_gxm PRIVATE src/gxm/m17/vita/texture_arena_vita.cpp src/gxm/m17/vita/device_vita.cpp
    src/gxm/m17/vita/display_vita.cpp src/gxm/m17/vita/razor_vita.cpp)
  # Razor GPU live metrics (gpu_live_vita.h): the SDK calls in a GPU-timing build, a note elsewhere.
  target_sources(rhi_gxm PRIVATE src/gxm/m17/vita/gpu_live_vita.cpp)
  if(JSRF_VITA_RAZOR)
    target_link_libraries(rhi_gxm PRIVATE SceRazorHud_stub)
  endif()
  # Scenes, RHI target surfaces, render target sizes and clears (plan Task 29).
  target_sources(rhi_gxm PRIVATE src/gxm/m17/vita/target_sizes.cpp src/gxm/m17/vita/render_targets_vita.cpp
    src/gxm/m17/vita/scene_vita.cpp)
  # The patched-program cache (plan Task 30); it needs the bank only at run time.
  target_sources(rhi_gxm PRIVATE src/gxm/m17/vita/program_cache_vita.cpp)
  # Draws on the device (plan Task 30): slots, uniforms, streams, textures and primitives.
  target_sources(rhi_gxm PRIVATE src/gxm/m17/vita/draw_vita.cpp)
  # xplat supplies JSRF_ENABLE_RAZOR and the libperf start/stop that the Razor contract (spec M17-D2) calls.
  target_link_libraries(rhi_gxm PRIVATE xplat SceGxm_stub SceLibKernel_stub SceDisplay_stub SceSysmodule_stub)
endif()
target_include_directories(rhi_gxm PUBLIC include PRIVATE src)
target_compile_features(rhi_gxm PUBLIC cxx_std_17)
target_link_libraries(rhi_gxm PUBLIC rhi_commands)
if(NOT CMAKE_CROSSCOMPILING)
  add_executable(gxm_combiner_generator ../../tools/gxm/combiner_bank_tool.cpp)
  target_include_directories(gxm_combiner_generator PRIVATE src)
  target_link_libraries(gxm_combiner_generator PRIVATE rhi_gxm)
  add_executable(gxm_combiner_fixture_keys ../../tools/gxm/combiner_fixture_keys.cpp
    ../../apps/gxm_smoke/combiner_cases.cpp)
  target_include_directories(gxm_combiner_fixture_keys PRIVATE src ../../apps/gxm_smoke)
  target_link_libraries(gxm_combiner_fixture_keys PRIVATE rhi_gxm)
  add_executable(gxm_vertex_generator ../../tools/gxm/vertex_bank_tool.cpp)
  target_include_directories(gxm_vertex_generator PRIVATE src)
  target_link_libraries(gxm_vertex_generator PRIVATE rhi_gxm)
  # The bank builder's emitter (tools/gxmbank, plan Task 24): it links the generated build identity, so the identity it
  # prints is the one the device build checks a bank against.
  add_executable(gxm_emit_tool ../../tools/gxmbank/emit_tool.cpp)
  target_include_directories(gxm_emit_tool PRIVATE src)
  target_link_libraries(gxm_emit_tool PRIVATE rhi_gxm)
  # A host timing of the gxm renderer's per-draw work (tools/gxm_draw_bench), built only on request
  # (`--target gxm_draw_bench`): it prints nanoseconds per draw and is not a test.
  add_executable(gxm_draw_bench EXCLUDE_FROM_ALL ../../tools/gxm_draw_bench/gxm_draw_bench.cpp)
  target_include_directories(gxm_draw_bench PRIVATE src)
  target_link_libraries(gxm_draw_bench PRIVATE rhi_gxm)
endif()

add_library(rhi STATIC
  src/frame_census.cpp
  src/frame_queue.cpp
  src/null_backend.cpp
  src/probe.cpp
  src/probe_report.cpp
  src/arena_runs.cpp
  src/gles2/gl_api.cpp
  src/gles2/gl_driver.cpp
  src/gles2/gl_formats.cpp
  src/gles2/draw_uniforms.cpp
  src/gles2/programs.cpp
  src/gles2/direct_reads.cpp
  src/gles2/program_cache.cpp
  src/gles2/shader_plan.cpp
  src/gles2/shader_identity_log.cpp
  src/gles2/texture_store.cpp
  src/gles2/vita_compressed_uploader.cpp
  src/gles2/gles2_backend.cpp)
target_include_directories(rhi PUBLIC include PRIVATE src)
target_compile_features(rhi PUBLIC cxx_std_17)
# Skips GLES2 program binds and pipeline-state calls that would set what the context already holds
# (pipeline_cache.h, state_cache_control.h). ON by default on the Vita, where vitaGL's per-call CPU cost is on the
# game's frame. The M16 build measured at about 29.5 fps on the devkit ran with it (spec M16), as did the Actual152
# device route (2026-10-13-m16-vitagl-only.md). OFF elsewhere keeps every original GL call on the desktops.
if(VITA)
  set(rhi_state_cache_default ON)
else()
  set(rhi_state_cache_default OFF)
endif()
option(JSRF_GLES2_STATE_CACHE "Suppress identical GLES2 program and pipeline calls" ${rhi_state_cache_default})
target_compile_definitions(rhi PUBLIC JSRF_GLES2_STATE_CACHE=$<BOOL:${JSRF_GLES2_STATE_CACHE}>)
# Non-dependent texture reads in the direct GLES2 fragment programs (spec M16-D2b, gles2/direct_reads.h). OFF keeps
# every program source, and so every persistent pair identity and seeded Vita cache, unchanged until a device run
# qualifies the new sources. ON changes the identities of the pairs it affects: they compile cold once.
option(JSRF_GLES2_NONDEPENDENT_READS "Direct GLES2 fragment programs read their texture varyings directly" OFF)
target_compile_definitions(rhi PUBLIC JSRF_GLES2_NONDEPENDENT_READS=$<BOOL:${JSRF_GLES2_NONDEPENDENT_READS}>)
# Bounded NV2A vertex arithmetic (xshader/gpu_vertex.h, M16 GPU vertex-cost
# note): xd3d8 also builds the bounded program, and draws whose bound inputs and
# constants are finite within 2^24 select it. Spec M16-D3a: the Vita defaults to ON
# (the devkit qualification found no heavy-scene loss and no heap failure with the
# proof on the render thread and the recordings reserved once); every other target
# defaults to OFF, where nobody measured it. The option is
# renderer-neutral (spec M17): the GLES2 and gxm code read only the define
# JSRF_FAST_VERTEX_LOWERING. Its first name, JSRF_GLES2_FAST_VERTEX_LOWERING, is a
# deprecated alias that sets this option.
if(VITA)
  set(rhi_fast_vertex_default ON)
else()
  set(rhi_fast_vertex_default OFF)
endif()
option(JSRF_FAST_VERTEX_LOWERING "Select bounded GPU vertex arithmetic for qualifying draws" ${rhi_fast_vertex_default})
# Only an ON alias warns and acts: an OFF one is what a build tree configured before the rename holds in its cache
# (the old option's default), and must neither warn nor change the new option.
if(JSRF_GLES2_FAST_VERTEX_LOWERING)
  message(WARNING "JSRF_GLES2_FAST_VERTEX_LOWERING is deprecated; use JSRF_FAST_VERTEX_LOWERING")
  set(JSRF_FAST_VERTEX_LOWERING ON CACHE BOOL "Select bounded GPU vertex arithmetic for qualifying draws" FORCE)
endif()
target_compile_definitions(rhi PUBLIC
  JSRF_FAST_VERTEX_LOWERING=$<BOOL:${JSRF_FAST_VERTEX_LOWERING}>)
target_link_libraries(rhi PUBLIC xplat xshader rhi_commands rhi_gxm)

# The M17 build identity (spec M17-D10): a digest of the Cg emitter sources and the settings that shape emitted Cg,
# stamped into the binary and compared with a bank's header. Tests: tests/cmake/gxm_build_identity.
include(cmake/gxm_build_identity.cmake)
if(JSRF_FAST_VERTEX_LOWERING)
  set(gxm_fast_vertex_lowering 1)
else()
  set(gxm_fast_vertex_lowering 0)
endif()
set(gxm_identity_dir ${CMAKE_CURRENT_BINARY_DIR}/generated/gxm_identity)
jsrf_gxm_build_identity(REPO "${CMAKE_SOURCE_DIR}" OUTPUT "${gxm_identity_dir}/gxm_build_identity.h"
  FAST_VERTEX_LOWERING ${gxm_fast_vertex_lowering})
target_include_directories(rhi_gxm PUBLIC "$<BUILD_INTERFACE:${gxm_identity_dir}>")
target_link_libraries(rhi PRIVATE SDL3::SDL3-static)

# Native GXM geometry bring-up is opt-in, using offline GXP binaries generated
# by scripts/gxm_shaders.ps1. It is deliberately not a host renderer option.
set(JSRF_GXM_SHADER_DIR "" CACHE PATH "Offline GXM diagnostic shaders, never committed")
set(JSRF_GXM_COMBINER_DIR "" CACHE PATH "Private verified offline native combiner bank")
set(JSRF_GXM_COMBINER_TOOL "" CACHE FILEPATH "Current host native combiner emitter")
if(JSRF_GXM_COMBINER_DIR)
  if(NOT VITA OR NOT JSRF_GXM_SHADER_DIR OR NOT JSRF_GXM_COMBINER_TOOL)
    message(FATAL_ERROR "Native combiner bank requires Vita, fixed shaders and a current host emitter")
  endif()
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  set(gxm_combiner_cpp ${CMAKE_CURRENT_BINARY_DIR}/generated/gxm_combiner_bank.cpp)
  add_custom_target(gxm_combiner_bank_verify
    COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/gxm/combiner_bank.py embed
      --directory "${JSRF_GXM_COMBINER_DIR}" --repo ${CMAKE_SOURCE_DIR}
      --tool "${JSRF_GXM_COMBINER_TOOL}" --output "${gxm_combiner_cpp}"
    BYPRODUCTS "${gxm_combiner_cpp}"
    COMMENT "Verifying exact native combiner key/current Cg/strict GXP/SDB identity" VERBATIM)
  add_dependencies(rhi_gxm gxm_combiner_bank_verify)
  target_sources(rhi_gxm PRIVATE "${gxm_combiner_cpp}")
else()
  target_sources(rhi_gxm PRIVATE src/gxm/combiner_bank_empty.cpp)
endif()
set(JSRF_GXM_VERTEX_DIR "" CACHE PATH "Private compiled NV2A-to-GXM vertex bank, never committed")
set(JSRF_GXM_VERTEX_TOOL "" CACHE FILEPATH "Current host gxm_vertex_generator used to verify the offline bank")
if(JSRF_GXM_VERTEX_DIR)
  if(NOT VITA OR NOT JSRF_GXM_SHADER_DIR OR NOT JSRF_GXM_VERTEX_TOOL)
    message(FATAL_ERROR "JSRF_GXM_VERTEX_DIR requires the Vita diagnostic shader bank and a current host JSRF_GXM_VERTEX_TOOL")
  endif()
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  set(gxm_vertex_cpp ${CMAKE_CURRENT_BINARY_DIR}/generated/gxm_vertex_bank.cpp)
  # Always verify at build time, including an edited words/source/identity
  # file or emitter header. The embedder writes only if bytes changed.
  add_custom_target(gxm_vertex_bank_verify
    COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/gxm/vertex_bank.py embed
      --directory "${JSRF_GXM_VERTEX_DIR}" --repo ${CMAKE_SOURCE_DIR}
      --tool "${JSRF_GXM_VERTEX_TOOL}" --output "${gxm_vertex_cpp}"
    BYPRODUCTS "${gxm_vertex_cpp}"
    COMMENT "Verifying exact native vertex microcode, current Cg and strict GXP/SDB identity"
    VERBATIM)
  add_dependencies(rhi_gxm gxm_vertex_bank_verify)
  target_sources(rhi_gxm PRIVATE "${gxm_vertex_cpp}")
else()
  target_sources(rhi_gxm PRIVATE src/gxm/vertex_bank_empty.cpp)
endif()
if(VITA AND JSRF_GXM_SHADER_DIR)
  target_sources(rhi_gxm PRIVATE src/gxm/point_programs_vita.cpp)
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  set(gxm_generated_dir ${CMAKE_CURRENT_BINARY_DIR}/generated)
  file(MAKE_DIRECTORY ${gxm_generated_dir})
  add_custom_command(OUTPUT ${gxm_generated_dir}/gxm_diagnostic_shaders.h
    COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/gxm/verify_shader_bank.py
      "${JSRF_GXM_SHADER_DIR}" ${CMAKE_CURRENT_SOURCE_DIR}/src/gxm/shaders
    COMMAND ${CMAKE_COMMAND} "-DSHADER_DIR=${JSRF_GXM_SHADER_DIR}"
      "-DOUT=${gxm_generated_dir}/gxm_diagnostic_shaders.h"
      -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_gxp.cmake
    DEPENDS ${JSRF_GXM_SHADER_DIR}/diagnostic.vert.gxp ${JSRF_GXM_SHADER_DIR}/diagnostic.frag.gxp
      ${JSRF_GXM_SHADER_DIR}/present.vert.gxp ${JSRF_GXM_SHADER_DIR}/present.frag.gxp
      ${JSRF_GXM_SHADER_DIR}/texture.vert.gxp ${JSRF_GXM_SHADER_DIR}/texture.frag.gxp
      ${JSRF_GXM_SHADER_DIR}/texture_linear.frag.gxp
      ${JSRF_GXM_SHADER_DIR}/combiner.vert.gxp ${JSRF_GXM_SHADER_DIR}/combiner.frag.gxp
      ${JSRF_GXM_SHADER_DIR}/combiner.vert.sdb ${JSRF_GXM_SHADER_DIR}/combiner.frag.sdb
      ${JSRF_GXM_SHADER_DIR}/identity.json
      ${JSRF_GXM_SHADER_DIR}/diagnostic.vert.sdb ${JSRF_GXM_SHADER_DIR}/diagnostic.frag.sdb
      ${JSRF_GXM_SHADER_DIR}/present.vert.sdb ${JSRF_GXM_SHADER_DIR}/present.frag.sdb
      ${JSRF_GXM_SHADER_DIR}/texture.vert.sdb ${JSRF_GXM_SHADER_DIR}/texture.frag.sdb
      ${JSRF_GXM_SHADER_DIR}/texture_linear.frag.sdb
      src/gxm/shaders/diagnostic.vert.cg src/gxm/shaders/diagnostic.frag.cg
      src/gxm/shaders/present.vert.cg src/gxm/shaders/present.frag.cg
      src/gxm/shaders/texture.vert.cg src/gxm/shaders/texture.frag.cg
      src/gxm/shaders/texture_linear.frag.cg
      src/gxm/shaders/sampling.cginc
      src/gxm/shaders/combiner.vert.cg src/gxm/shaders/combiner.frag.cg
      ${JSRF_GXM_SHADER_DIR}/diagnostic_point.vert.gxp ${JSRF_GXM_SHADER_DIR}/diagnostic_point.vert.sdb
      ${JSRF_GXM_SHADER_DIR}/texture_point.vert.gxp ${JSRF_GXM_SHADER_DIR}/texture_point.vert.sdb
      ${JSRF_GXM_SHADER_DIR}/combiner_point.vert.gxp ${JSRF_GXM_SHADER_DIR}/combiner_point.vert.sdb
      src/gxm/shaders/diagnostic_point.vert.cg src/gxm/shaders/texture_point.vert.cg
      src/gxm/shaders/combiner_point.vert.cg
      ${JSRF_GXM_SHADER_DIR}/fixed_function.vert.gxp ${JSRF_GXM_SHADER_DIR}/fixed_function.vert.sdb
      src/gxm/shaders/fixed_function.vert.cg
      ${CMAKE_SOURCE_DIR}/tools/gxm/verify_shader_bank.py
      ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_gxp.cmake
    VERBATIM)
  target_sources(rhi_gxm PRIVATE src/gxm/memory_vita.cpp src/gxm/diagnostic_vita.cpp src/gxm/display_vita.cpp
    src/gxm/raster_vita.cpp
    src/gxm/fragment_programs_vita.cpp
    src/gxm/combiner_programs_vita.cpp
    src/gxm/vertex_programs_vita.cpp
    src/gxm/texture_memory_vita.cpp
    src/gxm/target_surfaces_vita.cpp
    ${gxm_generated_dir}/gxm_diagnostic_shaders.h)
  target_include_directories(rhi_gxm PRIVATE ${gxm_generated_dir})
  target_link_libraries(rhi_gxm PRIVATE SceGxm_stub SceLibKernel_stub SceDisplay_stub)
else()
  target_sources(rhi_gxm PRIVATE src/gxm/diagnostic_stub.cpp)
endif()

# The native GXM renderer that ties the rhi_gxm parts together (plan Task 31, spec M17-D0). It lives in `rhi`, not rhi_gxm,
# because it uses the probe report (probe_report.cpp), which `rhi` owns. Every Vita build compiles it, whichever renderer the
# host selects, so it cannot rot; off the Vita create_gxm_renderer is a stub that returns an error.
if(VITA)
  target_sources(rhi PRIVATE src/gxm/m17/vita/renderer_vita.cpp)
else()
  target_sources(rhi PRIVATE src/gxm/m17/renderer_stub.cpp)
endif()

# Where the GLES2 backend's context comes from (src/gles2/gl_context.h).
if(VITA)
  # vitaGL and what it needs from VitaSDK: vitaShaRK and the SceShaccCg runtime compiler it drives, NEON math, and the
  # system modules it calls.
  target_sources(rhi PRIVATE src/gles2/context_vita.cpp src/gles2/program_cache_vita.cpp
    src/gles2/vita_upload_completion.cpp)
  # Set on the owning target before generation; no late source replacement.
  target_compile_definitions(rhi PRIVATE JSRF_VITA_SHADER_SEED_DIR="${JSRF_VITA_SHADER_SEED_DIR}")
  # The program cache's directory and namespace tag (program_cache.h, vita_program_cache_driver). Both become C string
  # literals, hence the bounded character sets. The directory is a child of ux0:data/jsrf, which the cache creates
  # before it (program_cache_vita.cpp). An empty tag keeps the driver string, and so the warm cache, of every earlier
  # build. Give each driver string its own directory: the warm-up plan files are named by slot, not by driver.
  #
  # The default folder follows the bounded vertex lowering (spec M16-D3a): its bounded programs are extra program pairs,
  # so a folder seeded without them would compile those cold on the device, minutes on the render thread. A build with
  # the lowering has its own default folder, shaders-fvl, which README "Preparing the Vita's shader cache offline"
  # seeds with them; without the lowering the default stays shaders. The cache variable is empty unless the user sets
  # it, so switching the lowering in an existing build tree moves the default with it, and an explicit value wins.
  set(JSRF_VITA_SHADER_CACHE_DIR "" CACHE STRING
    "Vita program cache directory (empty: ux0:data/jsrf/shaders-fvl with the bounded vertex lowering, else ux0:data/jsrf/shaders)")
  set(JSRF_VITA_SHADER_CACHE_TAG "" CACHE STRING "Vita program cache namespace tag (empty: the default namespace)")
  if(JSRF_VITA_SHADER_CACHE_DIR)
    set(rhi_shader_cache_dir "${JSRF_VITA_SHADER_CACHE_DIR}")
  elseif(JSRF_FAST_VERTEX_LOWERING)
    set(rhi_shader_cache_dir "ux0:data/jsrf/shaders-fvl")
  else()
    set(rhi_shader_cache_dir "ux0:data/jsrf/shaders")
  endif()
  if(NOT rhi_shader_cache_dir MATCHES "^ux0:data/jsrf/[A-Za-z0-9][A-Za-z0-9_.-]*$")
    message(FATAL_ERROR "JSRF_VITA_SHADER_CACHE_DIR must be ux0:data/jsrf/<name>: a letter or digit, then letters, "
      "digits, _ . -")
  endif()
  string(LENGTH "${JSRF_VITA_SHADER_CACHE_TAG}" rhi_cache_tag_length)
  if(rhi_cache_tag_length GREATER 512 OR
     NOT JSRF_VITA_SHADER_CACHE_TAG MATCHES "^([A-Za-z0-9_.:=-]+( [A-Za-z0-9_.:=-]+)*)?$")
    message(FATAL_ERROR "JSRF_VITA_SHADER_CACHE_TAG must be at most 512 characters: words of letters, digits and "
      "_ . : = - separated by single spaces")
  endif()
  target_compile_definitions(rhi PRIVATE JSRF_VITA_SHADER_CACHE_DIR="${rhi_shader_cache_dir}"
    JSRF_VITA_SHADER_CACHE_TAG="${JSRF_VITA_SHADER_CACHE_TAG}")
  set(JSRF_VITAGL_LIBRARY "" CACHE FILEPATH "vitaGL archive (scripts/build_vitagl.sh); empty: VitaSDK's installed one")
  if(JSRF_VITAGL_LIBRARY)
    if(NOT EXISTS "${JSRF_VITAGL_LIBRARY}")
      message(FATAL_ERROR "JSRF_VITAGL_LIBRARY does not exist: ${JSRF_VITAGL_LIBRARY}")
    endif()
    set(rhi_vitagl_archive "${JSRF_VITAGL_LIBRARY}")
  else()
    find_library(rhi_vitagl_archive vitaGL REQUIRED)
  endif()
  # What the archive is (cmake/vitagl_identity.cmake): its SHA-256, whether its compressed uploads read the caller's
  # bytes after the call (TEXTURE_UPLOADS_SPEEDHACK=1: the direct uploader, gles2/vita_compressed_uploader.h), and
  # whether the shader cache may parse its program serialization (program_cache.h). Known archives are listed below;
  # scripts/build_vitagl.sh's archives describe themselves in a sidecar.
  include(cmake/vitagl_identity.cmake)
  jsrf_vitagl_identity(ARCHIVE "${rhi_vitagl_archive}" NM "${CMAKE_NM}"
    RAZOR "${JSRF_VITA_RAZOR}" GPU_TRACE "${JSRF_VITA_RAZOR_GPU_TRACE}"
    PATCHES "${CMAKE_CURRENT_SOURCE_DIR}/../../tools/vitagl/ed51b21-makefile-strict.patch"
            "${CMAKE_CURRENT_SOURCE_DIR}/../../tools/vitagl/ed51b21-gpu_utils-const.patch"
    # The M16 devkit's speedhack archives, scripts/build_vitagl.sh's razor-gpu (7f118305) and razor-cpu (2cfcb43d)
    # profiles as first built (2026-10-13-m16-vitagl-only.md): the same objects, with time stamps in their headers.
    DIRECT_SHAS 7f118305a3c538ae711e7961839168519b6e6ff9a51d0898d0468e4ca3dc7a4b
                2cfcb43d4e8625bd4bdfe84a2d28eab0b0c25120cf9e39b865c684be813fdcb5
    # Archives whose serializer bytes and relocations match the trusted one: VitaSDK's installed vitaGL (11e733b5)
    # and the M16 profiling and speedhack builds. Each record's driver string holds the archive's own SHA-256.
    CACHE_SHAS 11e733b57b5cb486ea77d7d9e180ec6ab0fcf976f3e549059e0f5404d227c2a1
               adba70e4d7f3d4ef8aac4be49772366a4b2c8bf1bbe113b08d594c834b464597
               3ecb04aba6e94b054de74f5f7917300b72991209796b0fda4938920586bcbc88
               7f118305a3c538ae711e7961839168519b6e6ff9a51d0898d0468e4ca3dc7a4b
               2cfcb43d4e8625bd4bdfe84a2d28eab0b0c25120cf9e39b865c684be813fdcb5
    OUT_SHA rhi_vitagl_sha256 OUT_DIRECT rhi_vitagl_direct_source OUT_CACHE rhi_vitagl_cache_verified)
  if(NOT rhi_vitagl_cache_verified)
    message(STATUS "vitaGL archive has unverified program serialization; shader cache disabled")
  endif()
  message(STATUS "vitaGL archive ${rhi_vitagl_sha256}: direct compressed uploads ${rhi_vitagl_direct_source}, "
    "verified shader cache ${rhi_vitagl_cache_verified}")
  target_compile_definitions(rhi PRIVATE JSRF_VITAGL_SHA256="${rhi_vitagl_sha256}"
    JSRF_VITAGL_CACHE_VERIFIED=${rhi_vitagl_cache_verified})
  # Link the same archive whose checksum identifies shader-cache serialization.
  target_link_libraries(rhi PRIVATE "${rhi_vitagl_archive}" vitashark SceShaccCgExt mathneon taihen_stub SceShaccCg_stub
    SceKernelDmacMgr_stub SceGxm_stub SceDisplay_stub SceAppMgr_stub SceCommonDialog_stub SceIme_stub
    SceSysmodule_stub)
  if(JSRF_VITA_RAZOR)
    # Static archives resolve left to right: vitaGL introduces these imports.
    target_link_libraries(rhi PRIVATE SceRazorCapture_stub SceRazorHud_stub)
  endif()
  target_compile_definitions(rhi PRIVATE JSRF_VITAGL_DIRECT_SOURCE_VERIFIED=${rhi_vitagl_direct_source})
else()
  target_sources(rhi PRIVATE src/gles2/context_sdl.cpp)
endif()

# The GLES2 programs (spec M13 §3): GLSL ES 1.00 sources embedded as strings in a generated header, compiled by the
# driver when the backend starts (vitaGL translates them to Cg for vitaShaRK on the Vita).
set(rhi_glsl_dir ${CMAKE_CURRENT_SOURCE_DIR}/src/gles2/shaders)
set(rhi_generated_dir ${CMAKE_CURRENT_BINARY_DIR}/generated)
file(MAKE_DIRECTORY ${rhi_generated_dir})
set(rhi_glsl_sources
  ${rhi_glsl_dir}/common.glsl ${rhi_glsl_dir}/alpha_test.glsl ${rhi_glsl_dir}/fixed.vert.glsl
  ${rhi_glsl_dir}/stages.frag.glsl ${rhi_glsl_dir}/combiners.frag.glsl ${rhi_glsl_dir}/present.vert.glsl
  ${rhi_glsl_dir}/present.frag.glsl)
add_custom_command(
  OUTPUT ${rhi_generated_dir}/gles2_shaders.h
  COMMAND ${CMAKE_COMMAND} -DSHADER_DIR=${rhi_glsl_dir} -DOUT=${rhi_generated_dir}/gles2_shaders.h
          -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_glsl.cmake
  DEPENDS ${rhi_glsl_sources} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_glsl.cmake
  COMMENT "Embedding the GLES2 programs"
  VERBATIM)
target_sources(rhi PRIVATE ${rhi_generated_dir}/gles2_shaders.h)
target_include_directories(rhi PRIVATE ${rhi_generated_dir})

if(NOT WIN32)
  return()
endif()

# The SDL GPU backend (spec M3a-D3, M3b §4.2), Windows only: its device takes DXBC, which pins Direct3D 12.
target_sources(rhi PRIVATE
  src/sdlgpu/sdlgpu_backend.cpp
  src/sdlgpu/fixed_programs.cpp
  src/sdlgpu/gpu_formats.cpp
  src/sdlgpu/pipeline_cache.cpp
  src/sdlgpu/sampler_cache.cpp
  src/sdlgpu/texture_store.cpp
  src/sdlgpu/frame_upload.cpp
  src/sdlgpu/render_target.cpp
  src/sdlgpu/fixed_resources.cpp
  src/sdlgpu/frame_probe.cpp)

# The fixed GPU programs (spec M3b §4.4, M3b-D3): HLSL compiled at build time by the Windows SDK's fxc to DXBC shader
# model 5.1, then embedded as byte arrays in a generated header, so no compiled shader is committed. The developer
# shell (scripts/build.ps1, or an IDE's Visual Studio environment) puts the SDK's bin folder on PATH and sets
# WindowsSdkVerBinPath (risk M3b-R6).
find_program(JSRF_FXC fxc
  HINTS "$ENV{WindowsSdkVerBinPath}x64" "$ENV{WindowsSdkVerBinPath}x86"
  DOC "fxc.exe, the HLSL compiler of the Windows SDK")
if(NOT JSRF_FXC)
  message(FATAL_ERROR "fxc.exe (the HLSL compiler) was not found. It ships with the Windows SDK: install the "
    "Windows SDK component of Visual Studio or of the Build Tools, then build from their developer shell "
    "(scripts/build.ps1 enters it).")
endif()

set(rhi_shader_dir ${CMAKE_CURRENT_SOURCE_DIR}/src/sdlgpu/shaders)

# One fxc run. /T: the profile. /E main: the entry point. /WX: a shader warning fails the build like a C++ one
# (AGENTS.md: output stays warning-free). /Fo: the compiled DXBC.
function(rhi_compile_hlsl profile source output)
  add_custom_command(
    OUTPUT ${output}
    COMMAND ${JSRF_FXC} /nologo /WX /T ${profile} /E main /I ${rhi_shader_dir} /Fo ${output} ${source}
    DEPENDS ${source} ${rhi_shader_dir}/fixed_common.hlsli
    COMMENT "fxc ${profile} ${source}"
    VERBATIM)
endfunction()
rhi_compile_hlsl(vs_5_1 ${rhi_shader_dir}/fixed.vs.hlsl ${rhi_generated_dir}/fixed.vs.dxbc)
rhi_compile_hlsl(ps_5_1 ${rhi_shader_dir}/fixed.ps.hlsl ${rhi_generated_dir}/fixed.ps.dxbc)
add_custom_command(
  OUTPUT ${rhi_generated_dir}/fixed_shaders.h
  COMMAND ${CMAKE_COMMAND} -DVS=${rhi_generated_dir}/fixed.vs.dxbc -DPS=${rhi_generated_dir}/fixed.ps.dxbc
          -DOUT=${rhi_generated_dir}/fixed_shaders.h -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_shaders.cmake
  DEPENDS ${rhi_generated_dir}/fixed.vs.dxbc ${rhi_generated_dir}/fixed.ps.dxbc
          ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_shaders.cmake
  COMMENT "Embedding the fixed GPU programs"
  VERBATIM)
# Listing the header as a source makes the target depend on it, so it is generated before fixed_programs.cpp compiles.
target_sources(rhi PRIVATE ${rhi_generated_dir}/fixed_shaders.h)
