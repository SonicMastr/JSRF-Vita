# Tests of scenes, targets and clears on the device (plan Task 29). The sources under test are in m17_core.cmake.
list(APPEND extra_test_sources
  "${CMAKE_CURRENT_LIST_DIR}/target_sizes_tests.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/target_surface_tests.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/scene_tests.cpp")
