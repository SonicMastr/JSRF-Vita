# Task 30's part of the shim project (plan Task 30: the patched-program cache and the draw emitter): the Vita sources
# under test, the portable core they use and the portable libraries below that, built as one OBJECT library so the
# shim's own CMakeLists adds a single line. Included from CMakeLists.txt, where `repo`, `renderer_sources`,
# `renderer_include_dirs` and `extra_test_sources` are set.
set(t30_rhi "${repo}/libs/rhi")
set(t30_generated "${CMAKE_CURRENT_BINARY_DIR}/t30_generated")

# rhi_commands compiles gles2/combiner_source.cpp against a generated copy of the sampling Cg (libs/rhi/CMakeLists.txt).
file(READ "${t30_rhi}/src/gxm/shaders/sampling.cginc" JSRF_GXM_SAMPLING_CG)
configure_file("${t30_rhi}/src/gxm/sampling_source.h.in" "${t30_generated}/gxm_sampling_source.h" @ONLY)
# The bank header's build identity (spec M17-D10), as rhi_gxm stamps it.
include("${t30_rhi}/cmake/gxm_build_identity.cmake")
jsrf_gxm_build_identity(REPO "${repo}" OUTPUT "${t30_generated}/gxm_build_identity.h" FAST_VERTEX_LOWERING 0)

set(t30_sources
  # xshader: the NV2A decoder and lowering (pure C++)
  libs/xshader/src/decode.cpp libs/xshader/src/interpreter.cpp libs/xshader/src/batch.cpp
  libs/xshader/src/native_vertex.cpp libs/xshader/src/native_vertex_empty.cpp libs/xshader/src/glsl_vertex.cpp
  libs/xshader/src/vertex_domain.cpp libs/xshader/src/combiner.cpp
  # rhi_commands: the frame list and what the key derivation reads
  libs/rhi/src/frame_list.cpp libs/rhi/src/texture_table.cpp libs/rhi/src/pass_clear.cpp libs/rhi/src/validate.cpp
  libs/rhi/src/vertex_payload.cpp libs/rhi/src/native_vertices.cpp libs/rhi/src/program_uniforms.cpp
  libs/rhi/src/gles2/combiner_source.cpp libs/rhi/src/gles2/stage_source.cpp
  libs/rhi/src/gles2/texture_coordinate_w.cpp libs/rhi/src/opaque_alpha.cpp libs/rhi/src/gles2/program_inputs.cpp
  libs/rhi/src/draw_types.cpp
  # rhi_gxm: the shared raster and blend decisions
  libs/rhi/src/gxm/blend_keys.cpp libs/rhi/src/gxm/raster_state.cpp
  # the portable M17 core
  libs/rhi/src/gxm/m17/plan_types.cpp libs/rhi/src/gxm/m17/frame_walk.cpp libs/rhi/src/gxm/m17/slot_ring.cpp
  libs/rhi/src/gxm/m17/geometry_plan.cpp libs/rhi/src/gxm/m17/state_shadow.cpp libs/rhi/src/gxm/m17/texture_layout.cpp
  libs/rhi/src/gxm/m17/sampler_words.cpp libs/rhi/src/gxm/m17/program_keys.cpp libs/rhi/src/gxm/m17/bank_format.cpp
  libs/rhi/src/gxm/m17/uniform_plan.cpp libs/rhi/src/gxm/m17/miss_policy.cpp libs/rhi/src/gxm/m17/statistics.cpp
  libs/rhi/src/gxm/m17/texture_arena.cpp libs/rhi/src/gxm/m17/vertex_inputs.cpp libs/rhi/src/gxm/m17/fixed_vertex_cg.cpp
  # the Vita core under test
  libs/rhi/src/gxm/m17/vita/texture_arena_vita.cpp libs/rhi/src/gxm/m17/vita/program_cache_vita.cpp
  libs/rhi/src/gxm/m17/vita/draw_vita.cpp)

list(TRANSFORM t30_sources PREPEND "${repo}/")
add_library(t30_core OBJECT ${t30_sources})
target_compile_features(t30_core PRIVATE cxx_std_17)
# The shim's headers come first: <psp2/gxm.h> and friends are the shim's, never a real SDK's.
target_include_directories(t30_core PRIVATE "${CMAKE_CURRENT_LIST_DIR}/shim" "${t30_rhi}/include" "${t30_rhi}/src"
  "${repo}/libs/xshader/include" "${repo}/libs/xshader/src" "${t30_generated}")
if(MSVC)
  target_compile_options(t30_core PRIVATE /W4 /WX)
else()
  target_compile_options(t30_core PRIVATE -Wall -Wextra -Werror)
endif()

list(APPEND renderer_sources $<TARGET_OBJECTS:t30_core>)
list(APPEND renderer_include_dirs "${t30_rhi}/include" "${t30_rhi}/src" "${repo}/libs/xshader/include")
list(APPEND extra_test_sources "${CMAKE_CURRENT_LIST_DIR}/draw_fixture.cpp" "${CMAKE_CURRENT_LIST_DIR}/test_draws.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/test_draws_emitter.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/test_draws_resources.cpp")
