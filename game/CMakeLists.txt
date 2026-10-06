# The decompiled game functions (spec M7-D1): C++17 on the game's own 32-bit structures. x86 only while the hybrid
# host is the only thing that runs them (the conventions in replacements.h are MSVC x86's).
add_library(game STATIC src/ab.cpp src/guest.cpp src/replacements.cpp src/rng.cpp)
target_include_directories(game PUBLIC include PRIVATE src)
target_compile_features(game PUBLIC cxx_std_17)
target_link_libraries(game PUBLIC xkrnl)   # xkrnl::GuestRegs, the registers an A/B comparison reads (game/ab.h)
