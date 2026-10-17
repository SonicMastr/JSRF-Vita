# Tests of the renderer that ties the Vita core together (plan Task 31). The renderer is in m17_core.cmake's list; the
# probe report stand-in replaces rhi::detail::report_probe, which needs SDL to save the image.
list(APPEND extra_test_sources "${CMAKE_CURRENT_LIST_DIR}/probe_report_stand_in.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/renderer_fixture.cpp" "${CMAKE_CURRENT_LIST_DIR}/test_renderer.cpp")
