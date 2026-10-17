# The M17 Vita core's device and display code under test (plan Tasks 26 and 27), and its shim tests. Included by
# CMakeLists.txt, which has set `repo`, `renderer_sources`, `renderer_include_dirs` and `extra_test_sources`.
set(m17 "${repo}/libs/rhi/src/gxm/m17")
list(APPEND renderer_sources
  "${m17}/vita/device_vita.cpp" "${m17}/vita/display_vita.cpp" "${m17}/vita/razor_vita.cpp"
  "${m17}/budget.cpp" "${m17}/present_plan.cpp" "${m17}/static_data.cpp")
list(APPEND renderer_include_dirs "${repo}/libs/rhi/src" "${repo}/libs/rhi/include")
list(APPEND extra_test_sources test_device.cpp test_display.cpp)
