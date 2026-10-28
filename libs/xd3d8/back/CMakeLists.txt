# The Direct3D recorder's back (spec M18-D4.1): production of rhi::FrameLists from packets. Its include path holds rhi's,
# xshader's, xplat's and its own headers only, never xmem's, xkrnl's or the front's src (the shadows):
# src/include_fence.cpp stops the build when one of those is reachable, and tests/cmake/xd3d8_back_fence proves it does.
add_library(xd3d8_back STATIC
  src/include_fence.cpp
  src/declaration.cpp
  src/indexed_vertices.cpp
  src/vertex_workers.cpp
  src/vertex_path.cpp
  src/fixed_function.cpp
  src/draw_state.cpp
  src/vertex_program.cpp
  src/packet_ring.cpp
  src/capture_copy.cpp
  src/handshake.cpp
  src/priority_boost.cpp
  src/back_memory.cpp
  src/back_recorder.cpp
  src/draw_production.cpp
  src/snapshot_delta.cpp
  src/back_messages.cpp)
target_include_directories(xd3d8_back PUBLIC include PRIVATE src)
target_compile_features(xd3d8_back PUBLIC cxx_std_17)
# The vertex-program worker pool (src/vertex_workers.cpp; spec M3b §4.5 "Cost") uses xplat's threads and locks.
target_link_libraries(xd3d8_back PUBLIC rhi xshader xplat)
