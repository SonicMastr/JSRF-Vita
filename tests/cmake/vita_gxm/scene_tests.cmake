# Plan Task 29 (scenes, targets and clears on the device): the sources under test, the portable core they use, and the
# test files. Included by CMakeLists.txt, which removes duplicates after every task's include.
set(m17_src "${repo}/libs/rhi/src")
list(APPEND renderer_sources
  # the code under test
  "${m17_src}/gxm/m17/vita/target_sizes.cpp"
  "${m17_src}/gxm/m17/vita/render_targets_vita.cpp"
  "${m17_src}/gxm/m17/vita/scene_vita.cpp"
  "${m17_src}/gxm/m17/vita/texture_arena_vita.cpp"
  # the portable core it builds on (the pass planner, the state shadow, ExtentAllocator and the arena's NotificationSource)
  "${m17_src}/gxm/m17/pass_plan.cpp"
  "${m17_src}/gxm/m17/state_shadow.cpp"
  "${m17_src}/gxm/m17/plan_types.cpp"
  "${m17_src}/gxm/m17/texture_arena.cpp"
  "${m17_src}/gxm/m17/texture_layout.cpp"
  "${m17_src}/gxm/m17/statistics.cpp"
  "${m17_src}/gxm/raster_state.cpp"
  "${m17_src}/gxm/blend_keys.cpp"
  "${m17_src}/pass_clear.cpp"
  "${m17_src}/frame_list.cpp"
  "${m17_src}/arena_runs.cpp"
  "${m17_src}/draw_types.cpp"
  "${m17_src}/texture_table.cpp"
  "${m17_src}/opaque_alpha.cpp"
  "${m17_src}/validate.cpp")
list(APPEND renderer_include_dirs "${repo}/libs/rhi/include" "${m17_src}" "${repo}/libs/xshader/include")
list(APPEND extra_test_sources
  "${CMAKE_CURRENT_LIST_DIR}/target_sizes_tests.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/target_surface_tests.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/scene_tests.cpp")
