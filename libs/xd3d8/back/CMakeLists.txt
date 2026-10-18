# The Direct3D recorder's back (spec M18-D4.1): production of rhi::FrameLists from packets. Its include path holds rhi's,
# xshader's, xplat's and its own headers only, never xmem's, xkrnl's or the front's src (the shadows):
# src/include_fence.cpp stops the build when one of those is reachable, and tests/cmake/xd3d8_back_fence proves it does.
add_library(xd3d8_back STATIC
  src/include_fence.cpp)
target_include_directories(xd3d8_back PUBLIC include PRIVATE src)
target_compile_features(xd3d8_back PUBLIC cxx_std_17)
target_link_libraries(xd3d8_back PUBLIC rhi xshader xplat)
