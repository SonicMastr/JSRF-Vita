# Spec M18-D5 (plan Tasks T3.1, T3.3): the PS Vita's thread placement against a shim of the SDK's thread calls, on a
# desktop. Configure, build and run it on its own (AGENTS "Building and testing"):
#   cmake -S tests/cmake/vita_threads -B <dir> && cmake --build <dir> && ctest --test-dir <dir>
cmake_minimum_required(VERSION 3.28)
project(vita_threads_regression LANGUAGES CXX)
enable_testing()
get_filename_component(repo "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
find_package(Threads REQUIRED)

# xplat_thread_create_placed, join, detach and the priority calls (libs/xplat/src/vita/thread_placed.cpp), with the
# census registry they register in.
add_executable(vita_threads_regression test_threads.cpp
  "${repo}/libs/xplat/src/vita/thread_placed.cpp"
  "${repo}/libs/xplat/src/common/thread_registry.cpp")
target_compile_features(vita_threads_regression PRIVATE cxx_std_17)
target_include_directories(vita_threads_regression PRIVATE
  "${CMAKE_CURRENT_LIST_DIR}/shim" "${repo}/libs/xplat/include" "${repo}/libs/xplat/src")
target_link_libraries(vita_threads_regression PRIVATE Threads::Threads)
if(MSVC)
  target_compile_options(vita_threads_regression PRIVATE /W4 /WX)
else()
  target_compile_options(vita_threads_regression PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME vita_threads_placement COMMAND vita_threads_regression)

# The render thread main creates on the Vita (host_native/vita/render_thread.cpp), with the layout table it takes its
# placement from (host_common/thread_layout.cpp); xplat's thread calls, boot and xkrnl's policy are the test's.
add_executable(vita_render_thread_regression test_render_thread.cpp
  "${repo}/host_native/vita/render_thread.cpp"
  "${repo}/host_common/thread_layout.cpp")
target_compile_features(vita_render_thread_regression PRIVATE cxx_std_20)
target_include_directories(vita_render_thread_regression PRIVATE
  "${repo}/host_common" "${repo}/host_native" "${repo}/libs/xplat/include" "${repo}/libs/xkrnl/include"
  "${repo}/libs/xmem/include")
target_link_libraries(vita_render_thread_regression PRIVATE Threads::Threads)
if(MSVC)
  target_compile_options(vita_render_thread_regression PRIVATE /W4 /WX)
else()
  target_compile_options(vita_render_thread_regression PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME vita_render_thread COMMAND vita_render_thread_regression)
