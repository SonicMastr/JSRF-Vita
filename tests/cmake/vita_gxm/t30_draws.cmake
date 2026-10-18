# Tests of the patched-program cache and the draw emitter (plan Task 30). The sources under test are in m17_core.cmake.
list(APPEND extra_test_sources "${CMAKE_CURRENT_LIST_DIR}/draw_fixture.cpp" "${CMAKE_CURRENT_LIST_DIR}/test_draws.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/test_draws_emitter.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/test_draws_resources.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/test_draws_arena.cpp")
