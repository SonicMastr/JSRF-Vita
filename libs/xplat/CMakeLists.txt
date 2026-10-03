# Platform layer (spec M2 §6): a C API over SDL3, plus per-OS files for what SDL3 cannot do.
add_library(xplat STATIC
  src/sdl/thread.cpp
  src/sdl/sync.cpp
  src/sdl/time.cpp
  src/sdl/file.cpp
  src/sdl/window.cpp)
if(WIN32)
  target_sources(xplat PRIVATE
    src/win32/thread_exit.cpp
    src/win32/file_size.cpp
    src/win32/link.cpp
    src/win32/vm.cpp)
else()
  target_sources(xplat PRIVATE src/posix/link.cpp)
endif()
target_include_directories(xplat PUBLIC include PRIVATE src)
target_compile_features(xplat PUBLIC cxx_std_17)
target_link_libraries(xplat PRIVATE SDL3::SDL3-static)
