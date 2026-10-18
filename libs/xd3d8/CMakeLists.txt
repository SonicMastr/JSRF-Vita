# Xbox D3D8 replacements (spec M3a §4.3): portable C++17 over rhi and xkrnl. Since spec M18-D4.1 in two parts: the front
# here (the entry points, the guest-visible state and every decision) and the back in back/ (production from packets),
# which the front links.
add_subdirectory(back)
add_library(xd3d8 STATIC
  src/formats.cpp
  src/vblank.cpp
  src/surfaces.cpp
  src/render_targets.cpp
  src/device.cpp
  src/present.cpp
  src/resources.cpp
  src/targets.cpp
  src/shadows.cpp
  src/state.cpp
  src/shaders.cpp
  src/draws.cpp
  src/default_state.cpp
  src/draw_state.cpp
  src/draw_snapshot.cpp
  src/frame_builder.cpp
  src/texture_cache.cpp
  src/vertex_path.cpp
  src/draw_stats.cpp
  src/fixed_function.cpp
  src/draw_recorder.cpp
  src/indexed_vertices.cpp
  src/declaration.cpp
  src/vertex_program.cpp
  src/vertex_workers.cpp
  src/replacements.cpp)
target_include_directories(xd3d8 PUBLIC include PRIVATE src)
target_compile_features(xd3d8 PUBLIC cxx_std_17)
target_link_libraries(xd3d8 PUBLIC xd3d8_back rhi xkrnl xgraphics xshader)
# The vertex-program worker pool (src/vertex_workers.cpp; spec M3b §4.5 "Cost") uses xplat's threads and locks.
target_link_libraries(xd3d8 PRIVATE xplat)
