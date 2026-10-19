# Spec M18-D4.6 (plan Task T4.5): the Direct3D recorder's packet ring, handshake and priority boost, with their stress
# tests, under ThreadSanitizer. The C++17 standard library only, so Clang or GCC on Linux builds it; TSan sees the
# happens-before the release and acquire operations give, and reports any access the two threads race on. Configure,
# build and run it on its own, in WSL:
#   cmake -S tests/cmake/recorder_tsan -B <dir> -G Ninja -DCMAKE_CXX_COMPILER=clang++
#   cmake --build <dir> && ctest --test-dir <dir> --output-on-failure
cmake_minimum_required(VERSION 3.28)
project(recorder_tsan LANGUAGES CXX)
enable_testing()
get_filename_component(repo "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
find_package(Threads REQUIRED)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
add_executable(recorder_tsan
  "${repo}/tests/test_main.cpp"
  "${repo}/tests/xd3d8/test_packet_ring.cpp"
  "${repo}/tests/xd3d8/test_handshake.cpp"
  "${repo}/tests/xd3d8/test_priority_boost.cpp"
  "${repo}/libs/xd3d8/back/src/packet_ring.cpp"
  "${repo}/libs/xd3d8/back/src/handshake.cpp"
  "${repo}/libs/xd3d8/back/src/priority_boost.cpp")
target_compile_features(recorder_tsan PRIVATE cxx_std_17)
target_include_directories(recorder_tsan PRIVATE "${repo}/libs/xd3d8/back/include")
# The doctest checkout (external/doctest; a worktree may have it elsewhere).
set(JSRF_DOCTEST_DIR "${repo}/external/doctest" CACHE PATH "the folder that holds doctest/doctest.h")
target_include_directories(recorder_tsan SYSTEM PRIVATE "${JSRF_DOCTEST_DIR}")
target_compile_options(recorder_tsan PRIVATE -fsanitize=thread -g -O1 -Wall -Wextra -Werror)
target_link_options(recorder_tsan PRIVATE -fsanitize=thread)
# TSan does not model a standalone fence (GCC says so, -Wtsan): the handshake's seq_cst fences order its flags, which are
# atomics, so TSan sees no race on them either way; what it checks is every plain access, which the release stores and
# acquire loads of the ring's and the handshake's positions must order.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  target_compile_options(recorder_tsan PRIVATE -Wno-tsan)
endif()
target_link_libraries(recorder_tsan PRIVATE Threads::Threads)
# halt_on_error: the first race fails the run; the stress tests' threads must finish with nothing reported.
# TSan maps its shadow memory at fixed addresses, which a kernel with more address-space randomisation than it expects
# collides with ("FATAL: ThreadSanitizer: unexpected memory mapping", seen in WSL): setarch -R runs it without that.
find_program(JSRF_SETARCH setarch)
if(JSRF_SETARCH)
  add_test(NAME recorder_tsan COMMAND "${JSRF_SETARCH}" "${CMAKE_SYSTEM_PROCESSOR}" -R "$<TARGET_FILE:recorder_tsan>")
else()
  add_test(NAME recorder_tsan COMMAND recorder_tsan)
endif()
set_tests_properties(recorder_tsan PROPERTIES ENVIRONMENT "TSAN_OPTIONS=halt_on_error=1:second_deadlock_stack=1"
                     TIMEOUT 1200)
