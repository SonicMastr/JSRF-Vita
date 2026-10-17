cmake_minimum_required(VERSION 3.28)
project(gles2_state_cache_regression LANGUAGES CXX)
enable_testing()
get_filename_component(repo "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(JSRF_CACHE_TEST_REFERENCE_ROOT "${repo}" CACHE PATH "Unchanged RHI/xshader reference sources")
set(JSRF_CACHE_TEST_RHI_SOURCE_DIR "${repo}/libs/rhi/src" CACHE PATH "RHI sources being tested")
set(rhi_source "${JSRF_CACHE_TEST_RHI_SOURCE_DIR}")
set(reference "${JSRF_CACHE_TEST_REFERENCE_ROOT}")
file(READ "${reference}/libs/rhi/src/gxm/shaders/sampling.cginc" JSRF_GXM_SAMPLING_CG)
configure_file("${reference}/libs/rhi/src/gxm/sampling_source.h.in"
  "${CMAKE_CURRENT_BINARY_DIR}/generated/gxm_sampling_source.h" @ONLY)
set(JSRF_GLES2_STATE_CACHE "" CACHE STRING "Empty tests platform default; otherwise ON or OFF (1 or 0)")
set(sources
  test_renderer.cpp
  "${rhi_source}/gles2/gles2_backend.cpp" "${rhi_source}/gles2/programs.cpp")
foreach(source IN ITEMS frame_list arena_stats texture_table pass_clear validate vertex_payload vertex_bounds
    native_vertices program_uniforms draw_types arena_runs probe opaque_alpha)
  list(APPEND sources "${reference}/libs/rhi/src/${source}.cpp")
endforeach()
foreach(source IN ITEMS gl_api gl_driver gl_formats draw_uniforms shader_plan program_cache combiner_source
    stage_source program_inputs texture_store vita_compressed_uploader direct_reads texture_coordinate_w
    shader_identity_log)
  list(APPEND sources "${reference}/libs/rhi/src/gles2/${source}.cpp")
endforeach()
foreach(source IN ITEMS decode interpreter batch native_vertex glsl_vertex vertex_domain combiner native_vertex_empty)
  list(APPEND sources "${reference}/libs/xshader/src/${source}.cpp")
endforeach()
set(shader_header "${CMAKE_CURRENT_BINARY_DIR}/generated/gles2_shaders.h")
add_custom_command(OUTPUT "${shader_header}"
  COMMAND "${CMAKE_COMMAND}" "-DSHADER_DIR=${reference}/libs/rhi/src/gles2/shaders"
    "-DOUT=${shader_header}" -P "${reference}/libs/rhi/cmake/embed_glsl.cmake"
  DEPENDS "${reference}/libs/rhi/cmake/embed_glsl.cmake" VERBATIM)
add_executable(gles2_state_cache_regression ${sources} "${shader_header}")
target_compile_features(gles2_state_cache_regression PRIVATE cxx_std_17)
target_include_directories(gles2_state_cache_regression PRIVATE
  "${rhi_source}" "${reference}/libs/rhi/src" "${reference}/libs/rhi/include"
  "${reference}/libs/xshader/include" "${reference}/libs/xshader/src"
  "${reference}/libs/xplat/include" "${CMAKE_CURRENT_BINARY_DIR}/generated")
if(NOT JSRF_GLES2_STATE_CACHE STREQUAL "")
  target_compile_definitions(gles2_state_cache_regression PRIVATE JSRF_GLES2_STATE_CACHE=$<BOOL:${JSRF_GLES2_STATE_CACHE}>)
endif()
if(MSVC)
  target_compile_options(gles2_state_cache_regression PRIVATE /W4 /WX /fp:strict)
else()
  target_compile_options(gles2_state_cache_regression PRIVATE
    -O2 -Wall -Wextra -Werror -pedantic -fno-fast-math -ffp-contract=off -frounding-math)
endif()
add_test(NAME gles2_actual_state_sequences COMMAND gles2_state_cache_regression)
add_executable(gles2_shadow_regression test_shadow.cpp "${reference}/libs/rhi/src/draw_types.cpp")
target_compile_features(gles2_shadow_regression PRIVATE cxx_std_17)
target_include_directories(gles2_shadow_regression PRIVATE "${rhi_source}" "${reference}/libs/rhi/src"
  "${reference}/libs/rhi/include")
if(NOT JSRF_GLES2_STATE_CACHE STREQUAL "")
  target_compile_definitions(gles2_shadow_regression PRIVATE JSRF_GLES2_STATE_CACHE=$<BOOL:${JSRF_GLES2_STATE_CACHE}>)
endif()
if(MSVC)
  target_compile_options(gles2_shadow_regression PRIVATE /W4 /WX /fp:strict)
else()
  target_compile_options(gles2_shadow_regression PRIVATE
    -O2 -Wall -Wextra -Werror -pedantic -fno-fast-math -ffp-contract=off -frounding-math)
endif()
add_test(NAME gles2_shadow_fields_owners COMMAND gles2_shadow_regression)
