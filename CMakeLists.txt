cmake_minimum_required(VERSION 3.28)
project(jsrf LANGUAGES C CXX)

if(NOT MSVC)
  message(FATAL_ERROR "jsrf currently builds with MSVC only; use scripts/build.ps1")
endif()

# The preset says which architecture it expects; catch configuring in the wrong dev shell.
if(JSRF_EXPECT_ARCH STREQUAL "x86" AND NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
  message(FATAL_ERROR "preset expects x86 but the compiler targets x64 (wrong developer shell?)")
endif()
if(JSRF_EXPECT_ARCH STREQUAL "x64" AND NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "preset expects x64 but the compiler targets x86 (wrong developer shell?)")
endif()

# jsrf.exe's fixed layout depends on no incremental-link thunks anywhere.
set(CMAKE_EXE_LINKER_FLAGS_DEBUG "/DEBUG /INCREMENTAL:NO")
set(CMAKE_EXE_LINKER_FLAGS_RELWITHDEBINFO "/DEBUG /INCREMENTAL:NO")
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
# C/C++ only: host/reserve.asm goes through ml.exe, which rejects these cl.exe options.
add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:/W4;/permissive-;/utf-8;/Zc:__cplusplus;/external:W0>")
add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX)

set(JSRF_BUILD_HOST OFF)
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
  set(JSRF_BUILD_HOST ON)
endif()

add_library(doctest INTERFACE)
target_include_directories(doctest SYSTEM INTERFACE ${CMAKE_SOURCE_DIR}/external/doctest)

enable_testing()
add_subdirectory(libs/xkrnl)
if(JSRF_BUILD_HOST)
  add_subdirectory(host)
endif()
add_subdirectory(tests)

find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_test(NAME validate_symbols
  COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/validate_symbols.py ${CMAKE_SOURCE_DIR}/symbols)
