cmake_minimum_required(VERSION 3.28)
project(jsrf LANGUAGES C CXX)
include(cmake/vita_shader_seed.cmake)

# The portable-only build (spec M9-D8, cmake/portable.cmake): the libraries that must build for any ISA with any
# compiler (xmem, game, xshader, xgraphics) and their tests, for scripts/portable_check.sh. Everything below is the
# Windows build of the hybrid host and every library.
option(JSRF_PORTABLE_ONLY "Build only the portable libraries and their tests, with any compiler" OFF)
if(JSRF_PORTABLE_ONLY)
  include(cmake/portable.cmake)
  return()
endif()

# The PS Vita build (spec M13 §3, M15; scripts/vita_build.sh): cmake/toolchains/vita.cmake sets JSRF_VITA, and
# cmake/vita_build.cmake builds the platform libraries and the smoke app instead of the Windows host.
if(JSRF_VITA)
  include(cmake/vita_build.cmake)
  return()
endif()

# Windows builds use MSVC: the hybrid host depends on MSVC-specific features (inline __asm in host/patch/trap.cpp,
# MASM for host/reserve.asm, and the link.exe flags that pin the XBE address range in host/CMakeLists.txt). A POSIX
# desktop (Linux, spec M14 Task 13) builds every library, the native runtime and the tests that need no Windows, with
# GCC or Clang.
if(WIN32 AND NOT MSVC)
  message(FATAL_ERROR "jsrf builds with MSVC on Windows; use scripts/build.ps1")
endif()

# The preset says which architecture it expects; catch configuring in the wrong dev shell. Both the x86
# and x64 presets use the same "cl" compiler name, so only the dev shell (scripts/build.ps1) decides the
# target, and pointer size is the reliable way to detect a mismatch.
if(JSRF_EXPECT_ARCH STREQUAL "x86" AND NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
  message(FATAL_ERROR "preset expects x86 but the compiler targets x64 (wrong developer shell?)")
endif()
if(JSRF_EXPECT_ARCH STREQUAL "x64" AND NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "preset expects x64 but the compiler targets x86 (wrong developer shell?)")
endif()

if(MSVC)
  # jsrf.exe's fixed layout depends on no incremental-link thunks anywhere (spec §6.1, §12.2): incremental
  # linking puts an incremental-link thunk table at the start of .text, which would push the .text$00xbe
  # reservation array off VA 0x11000 (spec §12.2).
  set(CMAKE_EXE_LINKER_FLAGS_DEBUG "/DEBUG /INCREMENTAL:NO")
  set(CMAKE_EXE_LINKER_FLAGS_RELWITHDEBINFO "/DEBUG /INCREMENTAL:NO")
  # Static CRT (/MT, or /MTd in Debug): jsrf.exe and the tests carry the C++ runtime inside the exe instead of
  # depending on the Visual C++ redistributable DLLs.
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
# SDL3 (external/SDL, pinned at tag release-3.4.16; spec M2 §6). It is added before the project-wide warning
# options below on purpose: a subdirectory inherits the directory's compile options as they are when it is
# added, so SDL's own sources keep SDL's warning level instead of our /W4. It is added after
# CMAKE_MSVC_RUNTIME_LIBRARY so it uses the same static CRT as everything else. Only the static library is built.
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(external/SDL EXCLUDE_FROM_ALL SYSTEM)

if(MSVC)
  # C/C++ only: host/reserve.asm goes through ml.exe, which rejects these cl.exe options.
  add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:/W4;/permissive-;/utf-8;/Zc:__cplusplus;/external:W0>")
  # WIN32_LEAN_AND_MEAN trims <windows.h>; NOMINMAX stops it defining min/max macros that break std::min/max.
  add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX)
else()
  # As the portable check and the Vita build do (cmake/portable.cmake, cmake/vita_build.cmake): warnings are errors,
  # no contraction into fused multiply-add (spec M9-D6 a), no -Wpsabi notes, and no C++20 module scanning.
  add_compile_options(-Wall -Wextra -Werror -ffp-contract=off -Wno-psabi)
  set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
endif()

# The host loads a 32-bit Xbox executable at its original addresses, so it can only be built as 32-bit
# Windows code (spec §5.3, 6.1). On x64 only the platform-agnostic libraries and their tests are built.
set(JSRF_BUILD_HOST OFF)
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
  set(JSRF_BUILD_HOST ON)
endif()

add_library(doctest INTERFACE)
target_include_directories(doctest SYSTEM INTERFACE ${CMAKE_SOURCE_DIR}/external/doctest)

# `ctest` runs everything registered with add_test(), including the Python symbols validator below.
enable_testing()
add_subdirectory(libs/xmem)
add_subdirectory(libs/xplat)
add_subdirectory(libs/xkrnl)
add_subdirectory(libs/xapi)
add_subdirectory(libs/rhi)
add_subdirectory(libs/xshader)
add_subdirectory(libs/xgraphics)
add_subdirectory(libs/xd3d8)
add_subdirectory(libs/xdsound)
add_subdirectory(game)
add_subdirectory(host_common)   # the host code jsrf.exe and jsrf-native share (spec M14-D9), on every desktop build
add_subdirectory(host_native)   # the native host's runtime (spec M14-D9), on every target
add_subdirectory(apps/vita_smoke)   # the Vita smoke app, which also runs on the desktop (spec M13 §3)
add_subdirectory(apps/gxm_smoke)    # the GXM fixtures' portable checks and their key collector (spec M17-D15.3); the app is Vita-only
if(JSRF_BUILD_HOST)
  add_subdirectory(host)
endif()
# tests/ needs Python3_EXECUTABLE (integration_lockstep runs tools/lockstep_diff.py), and the Python ctests below need
# the interpreter too.
find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_subdirectory(tests)

# Checks the committed symbols/*.csv exports against the format rules and verified binary facts (spec §4, 12.1).
add_test(NAME validate_symbols
  COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/validate_symbols.py ${CMAKE_SOURCE_DIR}/symbols)
# tools/lockstep_diff.py (spec M4b §4.3): its unit tests, like the symbols validator a Python ctest.
add_test(NAME lockstep_diff COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/test_lockstep_diff.py)
add_test(NAME frame_windows COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/test_frame_windows.py)
# tools/shaderseed (the Vita's shader cache, prepared on the PC): its unit tests, on synthetic programs.
add_test(NAME shaderseed COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/shaderseed/test_shaderseed.py)
add_test(NAME gxm_shader_bank COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/gxm/test_shader_bank.py)
add_test(NAME gxm_vertex_bank COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/gxm/test_vertex_bank.py
  --tool $<TARGET_FILE:gxm_vertex_generator>)
add_test(NAME gxm_combiner_bank COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/gxm/test_combiner_bank.py
  --tool $<TARGET_FILE:gxm_combiner_generator>)
add_test(NAME razor_tools COMMAND Python3::Interpreter -m unittest discover
  -s ${CMAKE_SOURCE_DIR}/tools/razor)
# tools/bisect_replacements.py (spec M7 criterion 4): its unit tests, run against a stand-in for jsrf.exe.
add_test(NAME bisect_replacements COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/test_bisect_replacements.py)
# tools/decomp_progress.py (spec M9 criterion 6): its unit tests, which also read the repository's own table.
add_test(NAME decomp_progress COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/test_decomp_progress.py)
# tools/decomp_frontier.py (spec M12-D3): its unit tests, on synthetic symbol files.
add_test(NAME decomp_frontier COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/test_decomp_frontier.py)
# tools/recomp (spec M13): the static recompiler's unit tests, including that tests/recomp/generated/ is what the
# translator writes now. They need Python's capstone module (README, Prerequisites).
add_test(NAME recomp COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/recomp/test_recomp.py)
# The stale-translation guard (tools/recomp/format.cmake): a JSRF_RECOMP_DIR translation whose recomp_generated.h lacks
# the recompiler's format stamp, or carries another one, stops the configure.
add_test(NAME recomp_format_guard COMMAND ${CMAKE_COMMAND} -DREPO=${CMAKE_SOURCE_DIR}
  -DWORK=${CMAKE_BINARY_DIR}/recomp_format_guard -P ${CMAKE_SOURCE_DIR}/tests/recomp/format_guard.cmake)
