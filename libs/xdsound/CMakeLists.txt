# DirectSound (spec M3a §4.4, M6): portable C++17 over xkrnl, with the mixer core and the outputs over xplat audio.
add_library(xdsound STATIC
  src/adpcm.cpp
  src/buffer.cpp
  src/buffer_api.cpp
  src/clock.cpp
  src/dsound.cpp
  src/mix_engine.cpp
  src/mixer.cpp
  src/outputs.cpp
  src/replacements.cpp
  src/spatial.cpp)
target_include_directories(xdsound PUBLIC include PRIVATE src)
target_compile_features(xdsound PUBLIC cxx_std_17)
target_link_libraries(xdsound PUBLIC xkrnl xplat)
