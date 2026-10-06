# The decompiled game code (spec M7-D1, M9). The core (`game`) is portable C++17 with no calling-convention keyword,
# no inline assembly and no intrinsics outside include/game/float4.h (spec M9 criterion 1), and every configuration
# builds it, the portable-only one included. The hybrid layer (hybrid/, `game_hybrid`) binds it to the original's
# conventions for the x86 host.
add_library(game STATIC src/rng.cpp)
target_include_directories(game PUBLIC include PRIVATE src)
target_compile_features(game PUBLIC cxx_std_17)
target_link_libraries(game PUBLIC xmem)

if(JSRF_BUILD_HOST)
  add_subdirectory(hybrid)
endif()
