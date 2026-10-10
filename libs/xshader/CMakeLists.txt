# NV2A vertex programs (spec M3b §4.5; umbrella spec §9.3): the microcode decoder and the CPU interpreter. Portable
# C++17 with no dependencies; built by every preset (x86 and x64).
#
# Spec M3b-R1 and §4.5 "Cost": the interpreter runs every vertex of the title's programmable draws (about 29k a frame),
# so this library is optimised in every configuration, Debug included. MSVC's Debug flags are "/Ob0 /Od /RTC1"
# (CMAKE_CXX_FLAGS_DEBUG): /O2 cannot be combined with /RTC1 (error D8016), and /O2 after /Od or /Ob0 draws D9025
# "overriding" command-line warnings, which would break the warning-free build. CMAKE_CXX_FLAGS_DEBUG is a
# per-directory variable (each target uses the value its directory holds), so removing the three flags here changes
# only this directory's target; every other target keeps its Debug flags. RelWithDebInfo already has /O2.
string(REGEX REPLACE "/RTC[1csu]*" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
string(REPLACE "/Od" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
string(REPLACE "/Ob0" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")

add_library(xshader STATIC
  src/decode.cpp
  src/interpreter.cpp
  src/batch.cpp
  src/native_vertex.cpp
  src/glsl_vertex.cpp
  src/vertex_domain.cpp
  src/combiner.cpp)
target_include_directories(xshader PUBLIC include PRIVATE src)
target_compile_features(xshader PUBLIC cxx_std_17)
if(NOT CMAKE_CROSSCOMPILING)
  add_executable(native_vertex_generator EXCLUDE_FROM_ALL ../../tools/native_vertex/generate.cpp)
  target_link_libraries(native_vertex_generator PRIVATE xshader)
  add_executable(native_vertex_fixture_generator ../../tests/xshader/generate_native_fixtures.cpp)
  target_link_libraries(native_vertex_fixture_generator PRIVATE xshader)
endif()
set(JSRF_NATIVE_VERTEX_SOURCE "" CACHE FILEPATH "Private AOT NV2A kernels generated from the user's XBE")
if(JSRF_NATIVE_VERTEX_SOURCE)
  target_sources(xshader PRIVATE "${JSRF_NATIVE_VERTEX_SOURCE}")
else()
  target_sources(xshader PRIVATE src/native_vertex_empty.cpp)
endif()
# /O2 implies /Ob2 (inlining), which the interpreter's small helpers need. GCC and Clang (the portable-only build,
# spec M9-D8) get -O2 the same way.
target_compile_options(xshader PRIVATE
  $<$<AND:$<CONFIG:Debug>,$<CXX_COMPILER_ID:MSVC>>:/O2>
  $<$<AND:$<CONFIG:Debug>,$<NOT:$<CXX_COMPILER_ID:MSVC>>>:-O2>)
