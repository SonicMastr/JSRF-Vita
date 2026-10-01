add_executable(jsrf_tests test_main.cpp test_smoke.cpp)
target_link_libraries(jsrf_tests PRIVATE doctest)
target_compile_features(jsrf_tests PRIVATE cxx_std_20)
target_compile_definitions(jsrf_tests PRIVATE
  JSRF_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
  JSRF_EXPECTED_POINTER_SIZE=${CMAKE_SIZEOF_VOID_P})
add_test(NAME unit COMMAND jsrf_tests)

target_sources(jsrf_tests PRIVATE xkrnl/test_exports.cpp)
target_link_libraries(jsrf_tests PRIVATE xkrnl)

if(JSRF_BUILD_HOST)
  target_sources(jsrf_tests PRIVATE host/test_xbe.cpp)
  target_sources(jsrf_tests PRIVATE host/test_x86_patch.cpp)
  target_sources(jsrf_tests PRIVATE host/test_csv.cpp host/test_symbol_db.cpp)
  target_sources(jsrf_tests PRIVATE host/test_trap.cpp)
  target_sources(jsrf_tests PRIVATE host/test_fs_rewrite.cpp)
  target_sources(jsrf_tests PRIVATE host/test_xthread.cpp)
  target_sources(jsrf_tests PRIVATE host/test_log_cli.cpp host/test_crash.cpp)
  target_sources(jsrf_tests PRIVATE host/test_loader.cpp)
  target_sources(jsrf_tests PRIVATE host/test_patching.cpp)
  target_link_libraries(jsrf_tests PRIVATE jsrf_host_core)
  target_include_directories(jsrf_tests PRIVATE host)
endif()
