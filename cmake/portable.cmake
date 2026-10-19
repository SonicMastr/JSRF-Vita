# The portable-only build (spec M9-D8): the libraries that must build for any ISA and any compiler, and their tests.
# Configured with -DJSRF_PORTABLE_ONLY=ON by scripts/portable_check.sh (GCC and Clang on Linux x86-64, and the
# cross toolchains in cmake/toolchains/). Nothing here may depend on MSVC, Windows, x86 or 32-bit pointers.
if(MSVC)
  add_compile_options(/W4 /permissive- /utf-8 /Zc:__cplusplus /external:W0 /WX)
else()
  # Warnings are errors here: the check exists to catch what MSVC does not warn about. No contraction into fused
  # multiply-add anywhere (spec M9-D6 a, D8): GCC contracts by default outside strict ISO mode.
  add_compile_options(-Wall -Wextra -Werror -ffp-contract=off)
endif()

# CMake 3.28 scans C++20 sources for module dependencies, which with Clang needs clang-scan-deps (not installed with
# Ubuntu's clang). The project has no modules.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

add_library(doctest INTERFACE)
target_include_directories(doctest SYSTEM INTERFACE ${CMAKE_SOURCE_DIR}/external/doctest)

add_subdirectory(libs/xmem)
add_subdirectory(libs/xshader)
add_subdirectory(libs/xgraphics)
add_subdirectory(game)

# The Direct3D recorder's thread primitives (spec M18-D4.2, D4.6; plan Task T4.5): its packet ring, the handshake and
# the priority boost, which are the C++17 standard library only, so every compiler and ISA here builds them and runs
# their stress tests. The full build compiles the same files into xd3d8_back (libs/xd3d8/back).
find_package(Threads REQUIRED)
add_library(xd3d8_sync STATIC
  libs/xd3d8/back/src/packet_ring.cpp
  libs/xd3d8/back/src/capture_copy.cpp
  libs/xd3d8/back/src/handshake.cpp
  libs/xd3d8/back/src/priority_boost.cpp)
target_include_directories(xd3d8_sync PUBLIC libs/xd3d8/back/include)
target_compile_features(xd3d8_sync PUBLIC cxx_std_17)
target_link_libraries(xd3d8_sync PUBLIC Threads::Threads)

# A cross target that cannot link or run programs compiles the tests without linking them
# (cmake/toolchains/armv7-gcc.cmake), which still compiles every header they use (Float4's NEON backend among them).
option(JSRF_PORTABLE_COMPILE_ONLY "Compile the portable tests without linking or running them" OFF)
if(NOT JSRF_PORTABLE_COMPILE_ONLY)
  enable_testing()
endif()
add_subdirectory(tests)
