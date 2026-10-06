# Guest memory (spec M9-D2): the Xbox's 32-bit addresses translated to host pointers through one base. Header-only,
# dependency-free C++17, built by every configuration including the portable-only one (spec M9-D8).
add_library(xmem INTERFACE)
target_include_directories(xmem INTERFACE include)
target_compile_features(xmem INTERFACE cxx_std_17)
