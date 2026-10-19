# Platform layer (spec M2 §6): a C API over SDL3, plus per-OS files for what SDL3 cannot do. src/common holds the pure
# parts the PS Vita needs (spec M13 §3), built everywhere so they are tested on every host.
add_library(xplat STATIC
  src/sdl/thread.cpp
  src/sdl/sync.cpp
  src/sdl/time.cpp
  src/sdl/file.cpp
  src/sdl/host_path.cpp
  src/sdl/input.cpp
  src/sdl/input_map.cpp
  src/sdl/audio.cpp
  src/common/vm_book.cpp
  src/common/vita_path.cpp
  src/common/vita_pad.cpp
  src/common/thread_registry.cpp
  src/common/underrun_counter.cpp
  src/common/printf_c99.cpp)
if(WIN32)
  target_sources(xplat PRIVATE
    src/sdl/window.cpp
    src/win32/thread_exit.cpp
    src/win32/file_size.cpp
    src/win32/link.cpp
    src/win32/vm.cpp
    src/win32/timers.cpp
    src/win32/cpu_relax.cpp
    src/win32/thread_sample.cpp
    src/win32/stack_range.cpp
    src/win32/thread_priority.cpp
    src/common/census_none.cpp)
elseif(VITA)
  # The PS Vita (spec M13 §3, M15): no SDL video (the GLES2 backend owns the display through vitaGL), virtual memory
  # as bookkeeping over memory blocks, and the kernel's thread calls. The POSIX files that need nothing from the OS
  # serve as they are.
  target_sources(xplat PRIVATE
    src/vita/window.cpp
    src/vita/pad.cpp
    src/vita/vm.cpp
    src/vita/thread_exit.cpp
    src/vita/file_size.cpp
    src/vita/stack_range.cpp
    src/vita/sleep.cpp
    src/vita/census.cpp
    src/vita/thread_placed.cpp
    src/vita/printf_wrap.cpp
    src/posix/timers.cpp
    src/posix/cpu_relax.cpp
    src/posix/thread_sample.cpp)
else()
  # Linux and other POSIX hosts (spec M14-D9: jsrf-native).
  target_sources(xplat PRIVATE
    src/sdl/window.cpp
    src/posix/vm.cpp
    src/posix/thread_exit.cpp
    src/posix/file_size.cpp
    src/posix/link.cpp
    src/posix/timers.cpp
    src/posix/cpu_relax.cpp
    src/posix/thread_sample.cpp
    src/posix/stack_range.cpp
    src/posix/thread_priority.cpp
    src/common/census_none.cpp)
endif()
target_include_directories(xplat PUBLIC include PRIVATE src)
target_compile_features(xplat PUBLIC cxx_std_17)
target_link_libraries(xplat PRIVATE SDL3::SDL3-static)
if(WIN32)
  target_link_libraries(xplat PRIVATE winmm)   # timeBeginPeriod (src/win32/timers.cpp)
elseif(VITA)
  # SceLibKernel: the census's sceKernelGetThreadInfo and sceKernelGetSystemInfo (src/vita/census.cpp).
  target_link_libraries(xplat PRIVATE SceCtrl_stub SceTouch_stub SceLibKernel_stub)
  # VitaSDK's newlib formats without C99's length modifiers ("%zu" printed "zu" and shifted the later arguments). Every
  # executable that links xplat sends newlib's three formatters through src/vita/printf_wrap.cpp, which rewrites the
  # format (src/common/printf_c99.h). The -u options name the wrappers from the start: the calls to them come from libc,
  # whose archive the linker reaches after xplat's, so it would not come back for them. INTERFACE: the options belong on
  # the executables' link lines (and reach them through static libraries' private links too, CMP0099).
  target_link_options(xplat INTERFACE
    "LINKER:--wrap=_svfprintf_r" "LINKER:--wrap=_vfprintf_r" "LINKER:--wrap=vfprintf"
    "LINKER:-u,__wrap__svfprintf_r" "LINKER:-u,__wrap__vfprintf_r" "LINKER:-u,__wrap_vfprintf")
  if(JSRF_VITA_RAZOR)
    target_sources(xplat PRIVATE src/vita/profile.cpp)
    target_compile_definitions(xplat PUBLIC JSRF_ENABLE_RAZOR=1
      JSRF_RAZOR_SCOPES=$<BOOL:${JSRF_VITA_RAZOR_SCOPES}>)
    if(JSRF_VITA_RAZOR_GPU_TRACE)
      # All callers must agree that GPU mode emits no automatic CPU scopes.
      target_compile_definitions(xplat PUBLIC JSRF_RAZOR_GPU_TRACE=1)
    endif()
    target_link_libraries(xplat PRIVATE ScePerf_stub SceSysmodule_stub)
  endif()
  # GCC's emulated TLS and libstdc++ locks reference pthread weakly. Without
  # strong definitions, __gthread_active_p returns false and TLS becomes shared
  # even on SDL-created threads (device failure; M15 device-validation note).
  # A normal -lpthread cannot pull archive members for those weak references.
  target_link_libraries(xplat PUBLIC -Wl,--whole-archive pthread -Wl,--no-whole-archive)
endif()
