# The decompiled game code (spec M7-D1, M9). The core (`game`) is portable C++17 with no calling-convention keyword,
# no inline assembly and no intrinsics outside include/game/float4.h (spec M9 criterion 1), and every configuration
# builds it, the portable-only one included. The hybrid layer (hybrid/, `game_hybrid`) binds it to the original's
# conventions for the x86 host.
add_library(game STATIC src/rng.cpp src/matrix/stack.cpp src/matrix/transform.cpp src/matrix/rotate.cpp)
target_include_directories(game PUBLIC include PRIVATE src)
target_compile_features(game PUBLIC cxx_std_17)
target_link_libraries(game PUBLIC xmem)
# Spec M9-D6 a: every multiply and add rounds on its own, as the original's do. GCC and Clang would otherwise contract
# a * b + c into one fused multiply-add (GCC does by default outside strict ISO mode); MSVC's /fp:precise never does.
# PUBLIC, because Float4 and the matrix code are inline in what the tests compile too. No fast-math anywhere.
if(MSVC)
  target_compile_options(game PUBLIC $<$<COMPILE_LANGUAGE:C,CXX>:/fp:precise>)   # not for MASM (host/reserve.asm)
else()
  target_compile_options(game PUBLIC $<$<COMPILE_LANGUAGE:C,CXX>:-ffp-contract=off>)
endif()

if(JSRF_BUILD_HOST)
  add_subdirectory(hybrid)
endif()
