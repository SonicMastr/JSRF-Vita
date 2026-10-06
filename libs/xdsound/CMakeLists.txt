# Silent DirectSound (spec M3a §4.4): portable C++17 over xkrnl.
add_library(xdsound STATIC src/adpcm.cpp src/clock.cpp src/buffer.cpp src/buffer_api.cpp src/dsound.cpp src/mixer.cpp src/spatial.cpp
  src/replacements.cpp)
target_include_directories(xdsound PUBLIC include PRIVATE src)
target_compile_features(xdsound PUBLIC cxx_std_17)
target_link_libraries(xdsound PUBLIC xkrnl)
