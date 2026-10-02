# The Xbox kernel (spec M2 §4): portable C++17 on top of xplat.
add_library(xkrnl STATIC
  src/exports.cpp
  src/implementations.cpp
  src/kernel.cpp
  src/low_pool.cpp
  src/thread_context.cpp)
target_include_directories(xkrnl PUBLIC include PRIVATE src)
target_compile_features(xkrnl PUBLIC cxx_std_17)
target_link_libraries(xkrnl PRIVATE xplat)
