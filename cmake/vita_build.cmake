# The PS Vita build (spec M13 §3, M15), configured by cmake/toolchains/vita.cmake: the libraries the port runs on that
# have nothing to do with guest memory, and the smoke app with its VPK. No game code yet: the recompiled game (spec
# M13) joins once it exists.
#   xmem, xshader, xgraphics   portable C++17, as in the portable check (cmake/portable.cmake)
#   xplat                      SDL3's Vita port, plus src/vita/ (libs/xplat/CMakeLists.txt)
#   rhi                        with the GLES2 backend on vitaGL (no SDL GPU backend)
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
add_subdirectory(apps/vita_smoke)
