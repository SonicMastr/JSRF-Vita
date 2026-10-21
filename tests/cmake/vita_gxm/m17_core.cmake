# The code under test, as ONE source list (plan Tasks 26-31): the Vita core, the portable M17 core it builds on, and the
# portable libraries below that, built as a single OBJECT library with the shim's headers first on the include path.
# Included once by CMakeLists.txt, which has set `repo`, `renderer_sources`, `renderer_include_dirs` and
# `extra_test_sources`. The per-task files (m17_device.cmake, scene_tests.cmake, t30_draws.cmake) only add test files;
# a source needed by a new task is added to `m17_core_sources` below, once, never to a second list.
set(m17_rhi "${repo}/libs/rhi")
set(m17_generated "${CMAKE_CURRENT_BINARY_DIR}/m17_generated")

# rhi_commands compiles gles2/combiner_source.cpp against a generated copy of the sampling Cg (libs/rhi/CMakeLists.txt).
file(READ "${m17_rhi}/src/gxm/shaders/sampling.cginc" JSRF_GXM_SAMPLING_CG)
configure_file("${m17_rhi}/src/gxm/sampling_source.h.in" "${m17_generated}/gxm_sampling_source.h" @ONLY)
# The bank header's build identity (spec M17-D10), as rhi_gxm stamps it.
include("${m17_rhi}/cmake/gxm_build_identity.cmake")
jsrf_gxm_build_identity(REPO "${repo}" OUTPUT "${m17_generated}/gxm_build_identity.h" FAST_VERTEX_LOWERING 0)

set(m17_core_sources
  # xshader: the NV2A decoder and lowering (pure C++)
  libs/xshader/src/decode.cpp libs/xshader/src/interpreter.cpp libs/xshader/src/batch.cpp
  libs/xshader/src/native_vertex.cpp libs/xshader/src/native_vertex_empty.cpp libs/xshader/src/glsl_vertex.cpp
  libs/xshader/src/vertex_domain.cpp libs/xshader/src/combiner.cpp
  # rhi_commands: the frame list and what the key derivation reads
  libs/rhi/src/frame_list.cpp libs/rhi/src/arena_stats.cpp libs/rhi/src/texture_table.cpp libs/rhi/src/pass_clear.cpp libs/rhi/src/validate.cpp
  libs/rhi/src/vertex_payload.cpp libs/rhi/src/vertex_bounds.cpp libs/rhi/src/native_vertices.cpp libs/rhi/src/program_uniforms.cpp
  libs/rhi/src/gles2/combiner_source.cpp libs/rhi/src/gles2/stage_source.cpp
  libs/rhi/src/gles2/texture_coordinate_w.cpp libs/rhi/src/opaque_alpha.cpp libs/rhi/src/diffuse_alpha.cpp libs/rhi/src/gles2/program_inputs.cpp libs/rhi/src/probe.cpp
  libs/rhi/src/draw_types.cpp libs/rhi/src/arena_runs.cpp
  # rhi_gxm: the shared raster and blend decisions
  libs/rhi/src/gxm/blend_keys.cpp libs/rhi/src/gxm/raster_state.cpp
  # the portable M17 core
  libs/rhi/src/gxm/m17/plan_types.cpp libs/rhi/src/gxm/m17/frame_walk.cpp libs/rhi/src/gxm/m17/slot_ring.cpp
  libs/rhi/src/gxm/m17/geometry_plan.cpp libs/rhi/src/gxm/m17/state_shadow.cpp libs/rhi/src/gxm/m17/fixed_cull.cpp libs/rhi/src/gxm/m17/texture_layout.cpp
  libs/rhi/src/gxm/m17/sampler_words.cpp libs/rhi/src/gxm/m17/program_keys.cpp libs/rhi/src/gxm/m17/key_table.cpp
  libs/rhi/src/gxm/m17/bank_format.cpp
  libs/rhi/src/gxm/m17/uniform_plan.cpp libs/rhi/src/gxm/m17/miss_policy.cpp libs/rhi/src/gxm/m17/statistics.cpp
  libs/rhi/src/gxm/m17/texture_arena.cpp libs/rhi/src/gxm/m17/vertex_inputs.cpp libs/rhi/src/gxm/m17/fixed_vertex_cg.cpp
  libs/rhi/src/gxm/m17/pass_plan.cpp libs/rhi/src/gxm/m17/budget.cpp libs/rhi/src/gxm/m17/present_plan.cpp
  libs/rhi/src/gxm/m17/static_data.cpp libs/rhi/src/gxm/m17/gpu_limit.cpp libs/rhi/src/gxm/m17/gpu_live.cpp
  libs/rhi/src/gxm/m17/resident_mirror.cpp
  # the Vita core under test
  libs/rhi/src/gxm/m17/vita/gpu_waits_vita.cpp libs/rhi/src/gxm/m17/vita/gpu_live_vita.cpp
  libs/rhi/src/gxm/m17/vita/device_vita.cpp libs/rhi/src/gxm/m17/vita/display_vita.cpp
  libs/rhi/src/gxm/m17/vita/razor_vita.cpp libs/rhi/src/gxm/m17/vita/target_sizes.cpp
  libs/rhi/src/gxm/m17/vita/render_targets_vita.cpp libs/rhi/src/gxm/m17/vita/scene_vita.cpp
  libs/rhi/src/gxm/m17/vita/texture_arena_vita.cpp libs/rhi/src/gxm/m17/vita/program_cache_vita.cpp
  libs/rhi/src/gxm/m17/vita/draw_vita.cpp libs/rhi/src/gxm/m17/vita/renderer_vita.cpp
  # the GXM device fixtures' frame arenas and streaming frames (apps/gxm_smoke; fixture_streaming.cmake), portable C++
  apps/gxm_smoke/frame_arenas.cpp apps/gxm_smoke/streaming_frames.cpp)
list(REMOVE_DUPLICATES m17_core_sources)   # a belt-and-braces guard: a duplicate would be a link error

list(TRANSFORM m17_core_sources PREPEND "${repo}/")
add_library(m17_core OBJECT ${m17_core_sources})
target_compile_features(m17_core PRIVATE cxx_std_17)
# The shim's headers come first: <psp2/gxm.h> and friends are the shim's, never a real SDK's.
target_include_directories(m17_core PRIVATE "${CMAKE_CURRENT_LIST_DIR}/shim" "${m17_rhi}/include" "${m17_rhi}/src"
  "${repo}/libs/xshader/include" "${repo}/libs/xshader/src" "${m17_generated}")
if(MSVC)
  target_compile_options(m17_core PRIVATE /W4 /WX)
else()
  target_compile_options(m17_core PRIVATE -Wall -Wextra -Werror)
endif()

list(APPEND renderer_sources $<TARGET_OBJECTS:m17_core>)
list(APPEND renderer_include_dirs "${m17_rhi}/include" "${m17_rhi}/src" "${repo}/libs/xshader/include"
  "${repo}/apps/gxm_smoke")
