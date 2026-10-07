# The PS Vita build (spec M13 §3, M15), configured by cmake/toolchains/vita.cmake: the libraries the port runs on, the
# native host's core, and the smoke app with its VPK.
#   xmem, xshader, xgraphics   portable C++17, as in the portable check (cmake/portable.cmake)
#   xplat                      SDL3's Vita port, plus src/vita/ (libs/xplat/CMakeLists.txt)
#   rhi                        with the GLES2 backend on vitaGL (no SDL GPU backend)
#   xkrnl, game, native_runtime   jsrf-native's core (spec M14 Task 13): the kernel, the decompiled game code (and its
#                              translation, game_recomp, with -DJSRF_RECOMP_DIR) and the native host's runtime; the
#                              libraries over guest memory and the executable come with M15
#   apps/vita_smoke            jsrf_smoke.vpk, title ID JSRF00001
include("${VITASDK}/share/vita.cmake" REQUIRED)

# VitaSDK's static SDL3 (lib/cmake/SDL3), which brings the Sce stubs it needs.
find_package(SDL3 REQUIRED CONFIG COMPONENTS SDL3-static)

# Warnings are errors, as in the portable check (cmake/portable.cmake): the output stays warning-free. No contraction
# into fused multiply-add (spec M9-D6 a): GCC contracts by default outside strict ISO mode.
add_compile_options(-Wall -Wextra -Werror -ffp-contract=off)
# GCC notes at every std::sort of 64-bit values that their passing changed in GCC 7.1 (-Wpsabi). Everything here is
# built by the one compiler; only C interfaces cross into VitaSDK's prebuilt libraries.
add_compile_options(-Wno-psabi)
# CMake 3.28 scans C++20 sources for module dependencies; the project has no modules.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

add_subdirectory(libs/xmem)
add_subdirectory(libs/xplat)
add_subdirectory(libs/rhi)
add_subdirectory(libs/xshader)
add_subdirectory(libs/xgraphics)
add_subdirectory(libs/xkrnl)
add_subdirectory(game)
add_subdirectory(host_native)   # native_runtime only: jsrf-native's Vita build comes with M15
add_subdirectory(apps/vita_smoke)
