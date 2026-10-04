# NV2A vertex programs (spec M3b §4.5; umbrella spec §9.3): the microcode decoder and the CPU interpreter. Portable
# C++17 with no dependencies; built by every preset (x86 and x64).
add_library(xshader STATIC
  src/decode.cpp)
target_include_directories(xshader PUBLIC include PRIVATE src)
target_compile_features(xshader PUBLIC cxx_std_17)
