# The Xbox kernel (spec M2 §4): portable C++17 on top of xplat.
add_library(xkrnl STATIC
  src/data_exports.cpp
  src/ex_pool.cpp
  src/exports.cpp
  src/implementations.cpp
  src/io_directory.cpp
  src/io_file.cpp
  src/io_info.cpp
  src/io_namespace.cpp
  src/io_raw.cpp
  src/kernel.cpp
  src/ke_dispatcher.cpp
  src/ke_irql.cpp
  src/ke_time.cpp
  src/ke_timer_dpc.cpp
  src/low_pool.cpp
  src/mm.cpp
  src/ob.cpp
  src/ps_thread.cpp
  src/thread_context.cpp)
target_include_directories(xkrnl PUBLIC include PRIVATE src)
target_compile_features(xkrnl PUBLIC cxx_std_17)
target_link_libraries(xkrnl PRIVATE xplat)
