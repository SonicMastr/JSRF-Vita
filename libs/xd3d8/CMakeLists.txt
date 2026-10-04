# Xbox D3D8 replacements (spec M3a §4.3): portable C++17 over rhi and xkrnl.
add_library(xd3d8 STATIC
  src/formats.cpp
  src/vblank.cpp
  src/surfaces.cpp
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
  src/frame_builder.cpp
  src/texture_cache.cpp
  src/vertex_path.cpp
  src/draw_stats.cpp
  src/fixed_function.cpp
  src/draw_recorder.cpp
  src/declaration.cpp
  src/vertex_program.cpp
  src/replacements.cpp)
target_include_directories(xd3d8 PUBLIC include PRIVATE src)
target_compile_features(xd3d8 PUBLIC cxx_std_17)
target_link_libraries(xd3d8 PUBLIC rhi xkrnl xgraphics xshader)
