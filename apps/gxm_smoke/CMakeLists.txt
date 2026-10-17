# The device fixtures of the native GXM renderer (spec M17-D15.3): the product's renderer, a program bank at run time. They
# need no compile-time shader directory (the diagnostic's JSRF_GXM_SHADER_DIR is not used here).
if(NOT VITA)
  return()
endif()
add_executable(jsrf_gxm_smoke main.cpp blend_checks.cpp texture_checks.cpp sampler_checks.cpp combiner_checks.cpp combiner_cases.cpp state_checks.cpp target_checks.cpp line_checks.cpp point_checks.cpp resource_checks.cpp fixed_vertex_checks.cpp pretransformed_vertex_checks.cpp)
target_link_libraries(jsrf_gxm_smoke PRIVATE rhi SceLibKernel_stub ScePower_stub)
target_include_directories(jsrf_gxm_smoke PRIVATE ${CMAKE_SOURCE_DIR}/libs/rhi/src)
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
