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
  src/resident_buffers.cpp
  src/default_state.cpp
  src/draw_state.cpp
  src/draw_snapshot.cpp
  src/change_census.cpp
  src/frame_builder.cpp
  src/texture_cache.cpp
  src/draw_stats.cpp
  src/draw_plan.cpp
  src/vertex_program.cpp
  src/kernel_log.cpp
  src/recorder.cpp
  src/recorder_thread.cpp
  src/front_log.cpp
  src/replacements.cpp)
target_include_directories(xd3d8 PUBLIC include PRIVATE src)
target_compile_features(xd3d8 PUBLIC cxx_std_17)
target_link_libraries(xd3d8 PUBLIC xd3d8_back rhi xkrnl xgraphics xshader)
# xplat's profile scopes (src/vertex_program.cpp).
target_link_libraries(xd3d8 PRIVATE xplat)
