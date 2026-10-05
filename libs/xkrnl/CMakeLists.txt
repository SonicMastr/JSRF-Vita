# The Xbox kernel (spec M2 §4): portable C++17 on top of xplat.
add_library(xkrnl STATIC
  src/arena.cpp
  src/av.cpp
  src/data_exports.cpp
  src/ex_pool.cpp
  src/ex_settings.cpp
  src/exports.cpp
  src/hal.cpp
  src/implementations.cpp
  src/io_directory.cpp
  src/io_file.cpp
  src/io_apc.cpp
  src/io_info.cpp
  src/io_namespace.cpp
  src/io_raw.cpp
  src/kernel.cpp
  src/ke_dispatcher.cpp
  src/ke_irql.cpp
  src/ke_time.cpp
  src/ke_timer_dpc.cpp
  src/log.cpp
  src/low_pool.cpp
  src/mm.cpp
  src/ob.cpp
  src/ps_thread.cpp
  src/rtl.cpp
  src/rtl_critical_section.cpp
  src/run_token.cpp
  src/stack_ranges.cpp
  src/state_storage.cpp
  src/thread_context.cpp
  src/virtual_clock.cpp
  src/xc_sha1.cpp
  src/xe_section.cpp)
target_include_directories(xkrnl PUBLIC include PRIVATE src)
target_compile_features(xkrnl PUBLIC cxx_std_17)
target_link_libraries(xkrnl PRIVATE xplat)

# The SEH forwards jump straight into ntdll (spec M2 §4.6), so they exist only for 32-bit Windows.
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
  target_sources(xkrnl PRIVATE src/x86/rtl_seh.cpp)
endif()
