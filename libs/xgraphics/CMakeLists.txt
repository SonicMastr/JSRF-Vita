# Xbox graphics helpers (spec M3b §4.1, umbrella §7.4): Morton swizzle and pixel expansion. Portable C++17 with no
# dependencies, built for x86 and x64 alike; xd3d8 uses it to convert textures for rhi.
add_library(xgraphics STATIC
  src/swizzle.cpp
  src/pixels.cpp)
target_include_directories(xgraphics PUBLIC include PRIVATE src)
target_compile_features(xgraphics PUBLIC cxx_std_17)
