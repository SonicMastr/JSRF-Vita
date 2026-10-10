# Configure in a fresh spaced build directory with -DVITASDK=/usr/local/vitasdk, then build.
# Uses the installed SDK macro, not a mock: two packages must keep their resources/dependencies separate.
cmake_minimum_required(VERSION 3.28)
project(vita_package_regression LANGUAGES NONE)
if(NOT VITASDK)
  message(FATAL_ERROR "Pass VITASDK, the SDK installation to check")
endif()
include("${VITASDK}/share/vita.cmake")
find_program(VITA_MKSFOEX vita-mksfoex HINTS "${VITASDK}/bin" REQUIRED)
find_program(VITA_PACK_VPK vita-pack-vpk HINTS "${VITASDK}/bin" REQUIRED)
include("${CMAKE_CURRENT_LIST_DIR}/../../../cmake/vita_package.cmake")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/synthetic.self" "synthetic test executable\n")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/first resource.txt" "first resource\n")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/second resource.txt" "second resource\n")
jsrf_vita_create_vpk(first.vpk JSRFTST01 "${CMAKE_CURRENT_BINARY_DIR}/synthetic.self"
  VERSION "01.00" NAME "First package" FILE "${CMAKE_CURRENT_BINARY_DIR}/first resource.txt" data/first.txt)
jsrf_vita_create_vpk(second.vpk JSRFTST02 "${CMAKE_CURRENT_BINARY_DIR}/synthetic.self"
  VERSION "01.00" NAME "Second package" FILE "${CMAKE_CURRENT_BINARY_DIR}/second resource.txt" data/second.txt)
get_property(cached_flags CACHE VITA_PACK_VPK_FLAGS PROPERTY VALUE)
if(cached_flags MATCHES "first resource|second resource|data/first|data/second")
  message(FATAL_ERROR "Package-local resources leaked into persistent flags: ${cached_flags}")
endif()
find_package(Python3 COMPONENTS Interpreter REQUIRED)
enable_testing()
add_test(NAME separate_package_contents COMMAND Python3::Interpreter
  "${CMAKE_CURRENT_LIST_DIR}/verify.py" "${CMAKE_CURRENT_BINARY_DIR}")
