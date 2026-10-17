# The Vita build's configuration (spec M16): the translation compiles at -Os after the build type's -O3, and the GLES2
# state cache and the bounded NV2A vertex lowering are on by default. The test configures the repository with
# cmake/toolchains/vita.cmake and the committed fixture translation (tests/recomp/generated) as JSRF_RECOMP_DIR, in a
# fresh spaced folder of this build tree, and reads the generated build.ninja; nothing is compiled. Run it in WSL (or
# any Linux) with VitaSDK installed:
#
#   cmake -S tests/cmake/vita_recomp_flags -B <build> -G Ninja [-DVITASDK=/usr/local/vitasdk]
#   ctest --test-dir <build> --output-on-failure
cmake_minimum_required(VERSION 3.28)
project(vita_recomp_flags_regression LANGUAGES NONE)
enable_testing()
get_filename_component(repo "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
if(NOT VITASDK)
  if(DEFINED ENV{VITASDK})
    set(VITASDK "$ENV{VITASDK}")
  else()
    set(VITASDK /usr/local/vitasdk)
  endif()
endif()
if(NOT EXISTS "${VITASDK}/share/vita.toolchain.cmake")
  message(FATAL_ERROR "No VitaSDK at ${VITASDK}; pass -DVITASDK=<the SDK installation>")
endif()
find_package(Python3 COMPONENTS Interpreter REQUIRED)
find_program(NINJA ninja REQUIRED)
add_test(NAME vita_recomp_flags COMMAND Python3::Interpreter "${CMAKE_CURRENT_LIST_DIR}/check.py"
  --cmake "${CMAKE_COMMAND}" --ninja "${NINJA}" --repo "${repo}" --vitasdk "${VITASDK}"
  --tree "${CMAKE_CURRENT_BINARY_DIR}/vita tree")
