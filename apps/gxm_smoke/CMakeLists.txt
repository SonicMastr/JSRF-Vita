# The device fixtures of the native GXM renderer (spec M17-D15.3): the product's renderer, a program bank at run time. They
# need no compile-time shader directory (the diagnostic's JSRF_GXM_SHADER_DIR is not used here).
#
# The fixtures' frames and checks are portable C++ (fixture_suite.cpp and the *_checks.cpp files; smoke_log.h and the
# renderer interface in smoke_renderer.h are all they need from the platform), so they build on the desktop too: the key
# collector gxm_smoke_collect runs the very same suite on an observer backend to learn which programs the fixtures need
# (collect_keys.h). The Vita app below runs them on the product renderer.
add_library(gxm_smoke_checks STATIC fixture_suite.cpp smoke_log.cpp blend_checks.cpp texture_checks.cpp sampler_checks.cpp
  combiner_checks.cpp combiner_cases.cpp state_checks.cpp target_checks.cpp line_checks.cpp point_checks.cpp
  resource_checks.cpp fixed_vertex_checks.cpp pretransformed_vertex_checks.cpp nv2a_vertex_checks.cpp
  raster_offset_checks.cpp camera_plane_checks.cpp streaming_frames.cpp frame_arenas.cpp)
# tests/xshader holds microcode_builder.h, the NV2A microcode encoder nv2a_vertex_checks.cpp writes its programs with
# (header-only, the standard library alone).
target_include_directories(gxm_smoke_checks PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
  PRIVATE ${CMAKE_SOURCE_DIR}/libs/rhi/src ${CMAKE_SOURCE_DIR}/tests/xshader)
target_link_libraries(gxm_smoke_checks PUBLIC rhi_gxm)
target_compile_features(gxm_smoke_checks PUBLIC cxx_std_17)
if(NOT VITA)
  # The collector needs host_common's identity files, which the Vita build does not use for the fixtures.
  add_library(gxm_smoke_collector STATIC collect_keys.cpp)
  target_link_libraries(gxm_smoke_collector PUBLIC gxm_smoke_checks jsrf_host_common)
  add_executable(gxm_smoke_collect collect_main.cpp)
  target_link_libraries(gxm_smoke_collect PRIVATE gxm_smoke_collector)
  return()
endif()
add_executable(jsrf_gxm_smoke main.cpp)
target_link_libraries(jsrf_gxm_smoke PRIVATE gxm_smoke_checks rhi SceLibKernel_stub ScePower_stub)
# host_common/frame_arena_plan.h and host_native/vita/budget.h: the game's frame arenas, which main.cpp allocates the same
# way (header-only decisions and sizes; nothing of either host is linked).
target_include_directories(jsrf_gxm_smoke PRIVATE ${CMAKE_SOURCE_DIR}/libs/rhi/src ${CMAKE_SOURCE_DIR}/host_common
  ${CMAKE_SOURCE_DIR}/host_native)
vita_create_self(jsrf_gxm_smoke.self jsrf_gxm_smoke UNSAFE)
find_package(Python3 COMPONENTS Interpreter REQUIRED)
set(gxm_art ${CMAKE_CURRENT_BINARY_DIR}/livearea)
add_custom_command(OUTPUT ${gxm_art}/icon0.png ${gxm_art}/bg.png ${gxm_art}/startup.png
  COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/apps/vita_smoke/livearea/make_placeholder_art.py
    ${gxm_art} "JSRF STREAM"
  DEPENDS ${CMAKE_SOURCE_DIR}/apps/vita_smoke/livearea/make_placeholder_art.py
  COMMENT "Writing synthetic GXM app metadata images" VERBATIM)
jsrf_vita_create_vpk(jsrf_gxm_smoke.vpk JSRF00003 jsrf_gxm_smoke.self
  VERSION 01.00 NAME "GXM RHI checks"
  FILE ${gxm_art}/icon0.png sce_sys/icon0.png
  FILE ${gxm_art}/bg.png sce_sys/livearea/contents/bg.png
  FILE ${gxm_art}/startup.png sce_sys/livearea/contents/startup.png
  FILE ${CMAKE_SOURCE_DIR}/apps/vita_smoke/livearea/template.xml sce_sys/livearea/contents/template.xml)
if(JSRF_VITA_RAZOR)
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/jsrf_gxm_razor.self
    COMMAND ${VITA_MAKE_FSELF} ${CMAKE_CURRENT_BINARY_DIR}/jsrf_gxm_smoke.velf
      ${CMAKE_CURRENT_BINARY_DIR}/jsrf_gxm_razor_stock.self
    COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/razor/razor_self.py
      ${CMAKE_CURRENT_BINARY_DIR}/jsrf_gxm_smoke.velf ${CMAKE_CURRENT_BINARY_DIR}/jsrf_gxm_razor_stock.self
      ${CMAKE_CURRENT_BINARY_DIR}/jsrf_gxm_razor.self
    DEPENDS jsrf_gxm_smoke-velf ${CMAKE_CURRENT_BINARY_DIR}/jsrf_gxm_smoke.velf
      ${CMAKE_SOURCE_DIR}/tools/razor/razor_self.py
    COMMENT "Retaining native GXM RHI Razor symbols" VERBATIM)
  add_custom_target(jsrf_gxm_razor_self DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/jsrf_gxm_razor.self)
endif()
