# Tests of the GXM device fixtures' streaming frames on the whole renderer, with the Vita host's frame arenas mapped (spec
# M17-D5, D5a). The fixtures' code under test (apps/gxm_smoke/frame_arenas.cpp, streaming_frames.cpp) is in
# m17_core.cmake's list; renderer_fixture.cpp and the probe stand-in come from t31_renderer.cmake.
list(APPEND extra_test_sources "${CMAKE_CURRENT_LIST_DIR}/test_fixture_streaming.cpp")
