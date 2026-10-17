# The PS Vita build (spec M13 §3, M15), configured by cmake/toolchains/vita.cmake: the libraries the port runs on, the
# native host's core, and the smoke app with its VPK.
#   xmem, xshader, xgraphics   portable C++17, as in the portable check (cmake/portable.cmake)
#   xplat                      SDL3's Vita port, plus src/vita/ (libs/xplat/CMakeLists.txt)
#   rhi                        with the GLES2 backend on vitaGL (no SDL GPU backend)
#   xkrnl, game, native_runtime   jsrf-native's core (spec M14 Task 13): the kernel, the decompiled game code (and its
#                              translation, game_recomp, with -DJSRF_RECOMP_DIR) and the native host's runtime
#   xapi, xd3d8, xdsound, host_common   the libraries over guest memory and shared host services (M15-D1, D3)
#   apps/vita_smoke            jsrf_smoke.vpk, title ID JSRF00001
include("${VITASDK}/share/vita.cmake" REQUIRED)
include("${CMAKE_CURRENT_LIST_DIR}/vita_package.cmake")
option(JSRF_VITA_RAZOR "Build optimized devkit Razor CPU/GPU capture support" OFF)
option(JSRF_VITA_RAZOR_GPU_TRACE "Use vitaGL GPU profiling without CPU tracing" OFF)
option(JSRF_VITA_RAZOR_SCOPES "Emit automatic CPU operation markers; frame sync and captures remain available" ON)
set(JSRF_RAZOR_GPU_CAPTURE_FRAME 0 CACHE STRING "Request SGX after this many successful host frames; zero disables")
if(NOT JSRF_RAZOR_GPU_CAPTURE_FRAME MATCHES "^(0|[1-9][0-9]*)$" OR JSRF_RAZOR_GPU_CAPTURE_FRAME GREATER 1000000)
  message(FATAL_ERROR "JSRF_RAZOR_GPU_CAPTURE_FRAME must be an integer from 0 to 1000000")
endif()
if(JSRF_RAZOR_GPU_CAPTURE_FRAME GREATER 0 AND NOT JSRF_VITA_RAZOR_GPU_TRACE)
  message(FATAL_ERROR "Automatic SGX capture requires a separate GPU-only Razor build")
endif()
if(JSRF_VITA_RAZOR_GPU_TRACE AND NOT JSRF_VITA_RAZOR)
  message(FATAL_ERROR "JSRF_VITA_RAZOR_GPU_TRACE requires JSRF_VITA_RAZOR=ON")
endif()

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
add_subdirectory(libs/xapi)
add_subdirectory(libs/xd3d8)
add_subdirectory(libs/xdsound)
add_subdirectory(game)
add_subdirectory(host_common)
add_subdirectory(host_native)   # native_runtime; the Vita executable is the next M15 step
add_subdirectory(apps/vita_smoke)
add_subdirectory(apps/gxm_smoke)
