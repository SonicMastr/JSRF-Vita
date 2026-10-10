# The PS Vita smoke app (spec M13 §3, M15): xplat and rhi's GLES2 backend on their own, with no game code
# (main.cpp). The scene is a library of its own so the desktop tests check it (tests/rhi/test_smoke_scene.cpp).
add_library(jsrf_smoke_scene STATIC smoke_scene.cpp)
target_include_directories(jsrf_smoke_scene PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(jsrf_smoke_scene PUBLIC rhi xplat)

# jsrf_smoke.exe on the desktop (the GLES2 backend on the driver's OpenGL ES 2.0 context), the ELF of the VPK on the
# Vita.
add_executable(jsrf_smoke main.cpp)
target_link_libraries(jsrf_smoke PRIVATE jsrf_smoke_scene)

if(NOT VITA)
  return()
endif()

# The VPK: build/vita/apps/vita_smoke/jsrf_smoke.vpk, which scripts/vita_build.sh copies to build/vita/jsrf_smoke.vpk.
# UNSAFE: vitaGL's memory pools use physically contiguous memory and DMA (SceKernelDmacMgr), which a safe homebrew
# may not.
vita_create_self(jsrf_smoke.self jsrf_smoke UNSAFE)

# The LiveArea's placeholder images are generated, never committed (livearea/make_placeholder_art.py).
find_package(Python3 COMPONENTS Interpreter REQUIRED)
set(smoke_art ${CMAKE_CURRENT_BINARY_DIR}/livearea)
add_custom_command(
  OUTPUT ${smoke_art}/icon0.png ${smoke_art}/bg.png ${smoke_art}/startup.png
  COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/livearea/make_placeholder_art.py ${smoke_art}
  DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/livearea/make_placeholder_art.py
  COMMENT "Writing the smoke app's placeholder LiveArea images"
  VERBATIM)

# Title ID JSRF00001: four letters and five digits, the format vita-mksfoex expects (vita.cmake, vita_create_vpk).
jsrf_vita_create_vpk(jsrf_smoke.vpk JSRF00001 jsrf_smoke.self
  VERSION 01.00
  NAME "JSRF smoke"
  FILE ${smoke_art}/icon0.png sce_sys/icon0.png
  FILE ${smoke_art}/bg.png sce_sys/livearea/contents/bg.png
  FILE ${smoke_art}/startup.png sce_sys/livearea/contents/startup.png
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/livearea/template.xml sce_sys/livearea/contents/template.xml)
