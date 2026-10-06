# Platform layer (spec M2 §6): a C API over SDL3, plus per-OS files for what SDL3 cannot do.
add_library(xplat STATIC
  src/sdl/thread.cpp
  src/sdl/sync.cpp
  src/sdl/time.cpp
  src/sdl/file.cpp
  src/sdl/window.cpp
  src/sdl/input.cpp
  src/sdl/input_map.cpp
  src/sdl/audio.cpp)
if(WIN32)
  target_sources(xplat PRIVATE
    src/win32/thread_exit.cpp
    src/win32/file_size.cpp
    src/win32/link.cpp
    src/win32/vm.cpp
    src/win32/timers.cpp
    src/win32/cpu_relax.cpp
    src/win32/thread_sample.cpp
    src/win32/stack_range.cpp)
else()
  target_sources(xplat PRIVATE src/posix/link.cpp src/posix/timers.cpp src/posix/cpu_relax.cpp src/posix/thread_sample.cpp src/posix/stack_range.cpp)
endif()
target_include_directories(xplat PUBLIC include PRIVATE src)
target_compile_features(xplat PUBLIC cxx_std_17)
target_link_libraries(xplat PRIVATE SDL3::SDL3-static)
if(WIN32)
  target_link_libraries(xplat PRIVATE winmm)   # timeBeginPeriod (src/win32/timers.cpp)
endif()
