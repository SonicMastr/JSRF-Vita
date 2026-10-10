# The per-frame state hash (spec M4b-D8, plan ruling R7). A deterministic run hashes tens of MB every frame, so this
# library is optimised in every configuration, Debug included, the same way as libs/xshader: MSVC's Debug flags
# "/Ob0 /Od /RTC1" are removed in this directory only (CMAKE_CXX_FLAGS_DEBUG is per directory; /O2 cannot be combined
# with /RTC1, error D8016, and /O2 after /Od draws the D9025 warning), and /O2 is added for Debug.
# GCC and Clang take -O2 after the Debug -O0 without complaint.
if(MSVC)
  string(REGEX REPLACE "/RTC[1csu]*" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
  string(REPLACE "/Od" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
  string(REPLACE "/Ob0" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
endif()

add_library(jsrf_hasher STATIC hasher.cpp)
target_compile_features(jsrf_hasher PUBLIC cxx_std_20)
if(MSVC)
  target_compile_options(jsrf_hasher PRIVATE $<$<CONFIG:Debug>:/O2>)
else()
  target_compile_options(jsrf_hasher PRIVATE $<$<CONFIG:Debug>:-O2>)
endif()
