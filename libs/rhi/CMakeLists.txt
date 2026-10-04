# The render interface (umbrella spec §9.1; spec M3a §4.2): portable C++17 over xplat.
add_library(rhi STATIC
  src/frame_list.cpp
  src/validate.cpp
  src/frame_queue.cpp
  src/null_backend.cpp
  src/sdlgpu/sdlgpu_backend.cpp)
target_include_directories(rhi PUBLIC include PRIVATE src)
target_compile_features(rhi PUBLIC cxx_std_17)
target_link_libraries(rhi PUBLIC xplat)
target_link_libraries(rhi PRIVATE SDL3::SDL3-static)
