# The game core's tests. They compile the core's inline code (Float4) and their own float expectations with the core's
# floating-point options (spec M9-D6 a, game/CMakeLists.txt).
set(JSRF_GAME_TESTS
  game/test_rng.cpp game/test_float4.cpp game/test_convert.cpp game/test_x87.cpp
  game/test_matrix_stack.cpp game/test_matrix_transform.cpp game/test_matrix_rotate.cpp game/test_matrix_derived.cpp
  game/test_matrix_batch.cpp game/test_matrix_fast_path.cpp
  game/test_math_vector.cpp game/test_math_scalar.cpp game/test_math_angle.cpp game/test_math_angle_table.cpp
  game/test_math_geometry.cpp
  game/test_objects_members.cpp game/test_objects_misc.cpp
  game/test_kernel.cpp game/test_guest.cpp game/test_draw_record.cpp game/test_heap_blocks.cpp game/test_heap_segments.cpp
  game/test_heap_core.cpp game/test_heap_realloc.cpp game/test_crt_malloc.cpp game/test_crt_atol.cpp
  game/test_progress_flags.cpp game/test_progress_spots.cpp game/test_progress_values.cpp
  game/test_progress_records.cpp game/test_progress_save.cpp game/test_progress_lifecycle.cpp
  game/test_media_talk.cpp game/test_media_types.cpp game/test_media_zones.cpp game/test_nibble_decoder.cpp
  game/test_graffiti_registry.cpp game/test_graffiti_counts.cpp game/test_graffiti_spot.cpp
  game/test_graffiti_queries.cpp game/test_graffiti_placement.cpp game/test_graffiti_lifecycle.cpp
  game/test_graffiti_tasks.cpp game/test_media_talk_loaded.cpp
  game/test_text_codes.cpp game/test_text_layout.cpp game/test_text_measure.cpp game/test_text_light.cpp
  game/test_text_checkpoints.cpp game/test_common_dword_setters.cpp
  game/test_task_find.cpp game/test_text_in_game.cpp
  game/test_task_tree.cpp game/test_task_manager.cpp game/test_task_sort_list.cpp
  game/test_collision_world.cpp game/test_collision_tree.cpp game/test_split.cpp
  game/test_render_draws.cpp game/test_render_transform.cpp game/test_render_stage.cpp game/test_render_chain.cpp
  game/test_random_generator.cpp game/test_motion_frame.cpp game/test_key_search.cpp game/test_digits_write.cpp game/test_draw_object.cpp game/test_model_tracks.cpp game/test_model_rotation.cpp game/test_model_euler.cpp game/test_model_blend.cpp game/test_model_timeline.cpp game/test_model_emitter.cpp game/test_model_chain.cpp game/test_model_sprites.cpp game/test_model_billboards.cpp game/test_model_frame.cpp
  game/test_gamma_ramp.cpp game/test_colour_pack.cpp
  game/test_progress_status.cpp game/test_text_print.cpp game/test_text_checkpoints_task.cpp
  game/test_text_light_task.cpp game/test_recomp_fixtures.cpp game/test_recomp_dispatch.cpp
  game/test_recomp_divide.cpp game/test_stage_visibility.cpp game/test_stage_passes.cpp game/test_stage_misc.cpp game/test_stage_id_table.cpp
  game/test_stage_ground.cpp game/test_stage_scene.cpp game/test_stage_keyframes.cpp game/test_stage_anim_host.cpp game/test_stage_mesh.cpp game/test_stage_registry.cpp game/test_stage_device_slots.cpp)
set_source_files_properties(${JSRF_GAME_TESTS} PROPERTIES COMPILE_OPTIONS "${JSRF_GAME_FP_OPTIONS}")
# The recompiler's fixtures (spec M13 §2.1 criterion 4): tools/recomp's translation of the hand-assembled test programs
# in tests/recomp/fixtures.py, committed in tests/recomp/generated/ (they are not game code). Like game_recomp, the
# generated code compiles without warnings (M13-D10, game/CMakeLists.txt). It keeps this directory's optimization flags:
# MSVC's Debug /RTC1 cannot be combined with /O2.
add_library(recomp_fixtures STATIC recomp/generated/recomp_00.cpp recomp/generated/recomp_dispatch.cpp)
target_include_directories(recomp_fixtures PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/recomp/generated)
target_link_libraries(recomp_fixtures PUBLIC game)
target_compile_options(recomp_fixtures PRIVATE ${JSRF_GAME_FP_OPTIONS})
jsrf_generated_code(recomp_fixtures)
# The same translation built as a native build builds the game's, over DirectMemory (spec M16-D9), with the same
# cases. A program of its own: both libraries define the same functions.
add_library(recomp_fixtures_direct STATIC recomp/generated/recomp_00.cpp recomp/generated/recomp_dispatch.cpp)
target_include_directories(recomp_fixtures_direct PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/recomp/generated)
target_link_libraries(recomp_fixtures_direct PUBLIC game)
target_compile_definitions(recomp_fixtures_direct PUBLIC JSRF_RECOMP_DIRECT_MEMORY)
target_compile_options(recomp_fixtures_direct PRIVATE ${JSRF_GAME_FP_OPTIONS})
jsrf_generated_code(recomp_fixtures_direct)
function(jsrf_recomp_direct_tests kind)
  if(kind STREQUAL "OBJECT")
    add_library(jsrf_recomp_direct_tests OBJECT test_main.cpp game/test_recomp_fixtures.cpp)
  else()
    add_executable(jsrf_recomp_direct_tests test_main.cpp game/test_recomp_fixtures.cpp)
    add_test(NAME recomp_direct COMMAND jsrf_recomp_direct_tests)
  endif()
  target_link_libraries(jsrf_recomp_direct_tests PRIVATE doctest xmem game recomp_fixtures_direct)
  target_compile_features(jsrf_recomp_direct_tests PRIVATE cxx_std_20)
  target_include_directories(jsrf_recomp_direct_tests PRIVATE ${CMAKE_SOURCE_DIR}/game/src)
endfunction()
# The portable libraries' tests (spec M9-D8): xmem's guest addresses (M9-D2), the game core (M9 criterion 1; its
# headers in game/src are private to the library, hence the include folder), xgraphics' Morton swizzle and pixel
# expansion (M3b §4.1), xshader's NV2A vertex-program decoder, interpreter and combiner reference (M3b §4.5, M5) and
# rhi's index bounds check (libs/rhi/src/index_bounds.h).
# Every configuration builds and runs them: in jsrf_tests below, and alone in the portable-only build.
set(JSRF_PORTABLE_TESTS
  xmem/test_guest.cpp
  xmem/test_thread_tag.cpp
  ${JSRF_GAME_TESTS}
  xgraphics/test_swizzle.cpp xgraphics/test_pixels.cpp
  xshader/test_decode.cpp xshader/test_interpreter.cpp xshader/test_batch.cpp xshader/test_combiner.cpp
  xshader/test_glsl_vertex.cpp
  rhi/test_index_bounds.cpp
  xd3d8/test_packet_ring.cpp xd3d8/test_handshake.cpp xd3d8/test_priority_boost.cpp xd3d8/test_capture_copy.cpp
  xd3d8/test_index_range.cpp)
list(APPEND JSRF_PORTABLE_TESTS xshader/test_native_vertex.cpp xshader/generated_native.cpp)
if(TARGET native_vertex_fixture_generator)
  add_test(NAME native_vertex_generation COMMAND ${CMAKE_COMMAND}
    "-DGENERATOR=$<TARGET_FILE:native_vertex_fixture_generator>"
    "-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/native_fixtures_check.cpp"
    "-DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/xshader/generated_native.cpp"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/xshader/check_native_generation.cmake")
endif()
set(JSRF_PORTABLE_TEST_LIBRARIES xmem game recomp_fixtures xgraphics xshader)
# The recorder's ring, handshake and boost (spec M18-D4.6): xd3d8_sync alone in the portable build
# (cmake/portable.cmake), within xd3d8_back in the full one.
if(TARGET xd3d8_sync)
  list(APPEND JSRF_PORTABLE_TEST_LIBRARIES xd3d8_sync)
else()
  list(APPEND JSRF_PORTABLE_TEST_LIBRARIES xd3d8_back)
endif()

# Settings both test programs share.
function(jsrf_test_program target)
  target_link_libraries(${target} PRIVATE doctest)
  target_compile_features(${target} PRIVATE cxx_std_20)
  target_compile_definitions(${target} PRIVATE
    JSRF_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    JSRF_EXPECTED_POINTER_SIZE=${CMAKE_SIZEOF_VOID_P})
  target_sources(${target} PRIVATE ${JSRF_PORTABLE_TESTS})
  target_link_libraries(${target} PRIVATE ${JSRF_PORTABLE_TEST_LIBRARIES})
  target_include_directories(${target} PRIVATE ${CMAKE_SOURCE_DIR}/game/src)
  # rhi's header-only index bounds check (index_bounds.h, M16 index validation) is portable code with a NEON path, so
  # its test runs with the other portable tests: under qemu on AArch64 and compiled for the Vita's ARMv7.
  target_include_directories(${target} PRIVATE ${CMAKE_SOURCE_DIR}/libs/rhi/src)
endfunction()

if(JSRF_PORTABLE_ONLY)
  if(JSRF_PORTABLE_COMPILE_ONLY)
    add_library(jsrf_portable_tests OBJECT test_main.cpp test_smoke.cpp)
    jsrf_recomp_direct_tests(OBJECT)
  else()
    add_executable(jsrf_portable_tests test_main.cpp test_smoke.cpp)
    add_test(NAME portable COMMAND jsrf_portable_tests)
    jsrf_recomp_direct_tests(EXECUTABLE)
  endif()
  jsrf_test_program(jsrf_portable_tests)
  return()
endif()
jsrf_recomp_direct_tests(EXECUTABLE)

add_executable(jsrf_tests test_main.cpp test_smoke.cpp)
jsrf_test_program(jsrf_tests)
add_test(NAME unit COMMAND jsrf_tests)
# Spec M18-D4.1: the include fence of xd3d8_back (libs/xd3d8/back/src/include_fence.cpp) builds with the back's own include
# path, and stops the build with its message when guest memory (xmem), the kernel (xkrnl) or the front's headers are
# reachable (tests/cmake/xd3d8_back_fence). `ctest -R xd3d8_back_fence` runs every case.
foreach(fence_case clean xmem xkrnl front_include front_src)
  add_test(NAME xd3d8_back_fence_${fence_case}
    COMMAND ${CMAKE_CTEST_COMMAND} --build-and-test "${CMAKE_SOURCE_DIR}/tests/cmake/xd3d8_back_fence"
            "${CMAKE_BINARY_DIR}/xd3d8_back_fence/${fence_case}" --build-generator "${CMAKE_GENERATOR}"
            --build-makeprogram "${CMAKE_MAKE_PROGRAM}" --build-target fence_${fence_case}
            --build-options "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}")
  if(NOT fence_case STREQUAL "clean")
    set_tests_properties(xd3d8_back_fence_${fence_case} PROPERTIES
      PASS_REGULAR_EXPRESSION "xd3d8_back must not see guest memory, the kernel or the shadows")
  endif()
endforeach()
# A hang (for example a guest thread left blocked, which ~Kernel waits for) must fail the test, not stall the run.
set_tests_properties(unit PROPERTIES TIMEOUT 600)

target_sources(jsrf_tests PRIVATE xkrnl/test_exports.cpp)
target_link_libraries(jsrf_tests PRIVATE xkrnl)
target_sources(jsrf_tests PRIVATE xkrnl/test_host_stacks.cpp)

target_sources(jsrf_tests PRIVATE xplat/test_xplat.cpp xplat/test_timers.cpp xplat/test_audio.cpp
  xplat/test_vm_book.cpp xplat/test_vita_path.cpp xplat/test_vita_pad.cpp xplat/test_stack_usage.cpp
  xplat/test_thread_placement.cpp
  xplat/test_printf_c99.cpp)
target_link_libraries(jsrf_tests PRIVATE xplat)

# The window tests push SDL events directly, so they link SDL itself as well as xplat.
target_sources(jsrf_tests PRIVATE xplat/test_window.cpp)
target_link_libraries(jsrf_tests PRIVATE SDL3::SDL3-static)

# xplat input (spec M4a §4.1): the pure pad and key map (libs/xplat/src/sdl/input_map.h, hence the include folder) and
# the SDL path with a virtual gamepad and pushed key events. Every include from it is prefixed (sdl/...).
target_sources(jsrf_tests PRIVATE xplat/test_pad_input.cpp)
target_include_directories(jsrf_tests PRIVATE ${CMAKE_SOURCE_DIR}/libs/xplat/src)

# Kernel tests may look at internal state (libs/xkrnl/src) to check what the guest would see.
target_sources(jsrf_tests PRIVATE xkrnl/test_adapter.cpp xkrnl/test_low_pool.cpp xkrnl/test_pool_layout.cpp xkrnl/test_routines.cpp xkrnl/test_thread_context.cpp xkrnl/test_kernel_lifetime.cpp xkrnl/test_implementations.cpp
  xkrnl/test_types.cpp xkrnl/test_ob.cpp xkrnl/test_dispatcher.cpp xkrnl/test_irql.cpp xkrnl/test_threads.cpp
  xkrnl/test_memory.cpp xkrnl/test_namespace.cpp xkrnl/test_files.cpp xkrnl/test_directory.cpp xkrnl/test_raw_disk.cpp
  xkrnl/test_time.cpp xkrnl/test_timer_dpc.cpp xkrnl/test_settings_hal.cpp xkrnl/test_rtl.cpp xkrnl/test_sha1.cpp xkrnl/test_xe_section.cpp xkrnl/test_av.cpp
  xkrnl/test_public_log.cpp xkrnl/test_io_apc.cpp xkrnl/test_arena.cpp xkrnl/test_virtual_clock.cpp xkrnl/test_run_token.cpp xkrnl/test_stack_ranges.cpp xkrnl/test_state_storage.cpp xkrnl/test_stack_switch.cpp
  xkrnl/test_guest_block.cpp xkrnl/test_thread_layout.cpp)
target_include_directories(jsrf_tests PRIVATE ${CMAKE_SOURCE_DIR}/libs/xkrnl/src)
# The libraries' guest-memory fixture (spec M14 plan Task 2).
target_include_directories(jsrf_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)

target_sources(jsrf_tests PRIVATE xapi/test_xpp.cpp xapi/test_time.cpp xapi/test_xinput.cpp)
target_link_libraries(jsrf_tests PRIVATE xapi)

# The native host's runtime (spec M14-D6, D8) over the recompiler's fixture translation.
target_sources(jsrf_tests PRIVATE native/test_guest_calls.cpp native/test_guest_service.cpp native/test_adapter_tables.cpp native/test_kernel_imports.cpp native/test_guest_memory.cpp native/test_x87_profile.cpp native/test_stack_residue.cpp)
target_sources(jsrf_tests PRIVATE native/test_typed_game_row.cpp)
target_sources(jsrf_tests PRIVATE native/test_model_walker_install.cpp native/test_model_walker.cpp)
target_sources(jsrf_tests PRIVATE native/test_material_record_install.cpp)
target_sources(jsrf_tests PRIVATE native/test_collision_gather.cpp)
target_sources(jsrf_tests PRIVATE native/test_draw_thread.cpp native/test_scratch_lock.cpp native/test_deferred_free.cpp
                                  native/test_draw_overlap.cpp native/test_object_snapshot.cpp native/test_pose_snapshot.cpp
                                  native/test_early_visibility.cpp)   # spec M19-D17
target_sources(jsrf_tests PRIVATE native/test_page_census.cpp)   # spec M19-D6: the overlap page census
target_sources(jsrf_tests PRIVATE native/test_attachment_install.cpp)
target_sources(jsrf_tests PRIVATE native/test_task_walk.cpp native/test_task_walk_install.cpp)
target_sources(jsrf_tests PRIVATE native/test_split_updates.cpp)   # spec M25-D3, D4
target_sources(jsrf_tests PRIVATE native/test_billboard_group.cpp native/test_billboard_group_install.cpp)
target_link_libraries(jsrf_tests PRIVATE native_runtime recomp_fixtures)

target_sources(jsrf_tests PRIVATE rhi/test_frame_list.cpp rhi/test_resident_ranges.cpp rhi/test_frame_arena_block.cpp rhi/test_frame_queue.cpp rhi/test_arena_bounds.cpp rhi/test_null_backend.cpp
  rhi/test_frame_commands.cpp rhi/test_vertex_reuse.cpp rhi/test_diffuse_alpha.cpp rhi/test_validate_draws.cpp rhi/test_null_backend_textures.cpp rhi/test_probe.cpp
  rhi/test_render_targets.cpp
  rhi/test_draw_types.cpp
  rhi/test_compressed_uploads.cpp
  rhi/test_program_cache.cpp
  rhi/test_host0_cache_seed.cpp
  rhi/test_shader_identity_log.cpp
  rhi/test_shader_plan.cpp
  rhi/test_cached_programs.cpp
  rhi/test_combiner_source.cpp
  rhi/test_direct_reads.cpp
  rhi/test_combiner_source_gpu.cpp
  rhi/test_stage_source.cpp
  rhi/test_opaque_alpha.cpp
  rhi/test_stage_source_gpu.cpp
  rhi/test_glsl_vertex_gpu.cpp
  rhi/test_vertex_payload.cpp rhi/test_vertex_draw_pool.cpp
  rhi/test_vertex_bounds.cpp
  rhi/test_native_vertex_backend.cpp
  rhi/test_gles2_inputs.cpp rhi/test_gles2_mapping.cpp rhi/test_gles2_driver.cpp rhi/test_smoke_scene.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_draw_uniforms.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_read_color_image.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_stream_slots.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_diagnostic.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_frame_census.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_blend_keys.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_texture_heap.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_vertex_bank.cpp rhi/test_gxm_combiner_bank.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_glsl_digests.cpp)
# M17 native GXM renderer, portable core (libs/rhi/src/gxm/m17/)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_frame_walk.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_slot_ring.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_geometry_plan.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_state_shadow.cpp rhi/test_gxm_pass_plan.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_texture_layout.cpp rhi/test_gxm_sampler_words.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_texture_arena.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_budget.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_present_plan.cpp rhi/test_gxm_static_data.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_build_identity.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_program_keys.cpp rhi/test_gxm_key_table.cpp rhi/test_gxm_bank_format.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_uniform_plan.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_miss_policy.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_psp2cgc_support.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_native_cg_fragment.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_fixed_vertex_cg.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_nv2a_vertex_cg.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_nv2a_branch_free.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_synthetic_programs.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_key_decode.cpp)
target_sources(jsrf_tests PRIVATE rhi/test_gxm_vertex_inputs.cpp)
target_sources(jsrf_tests PRIVATE host_common/test_gxm_identities.cpp)
# The GXM device fixtures' key collector (apps/gxm_smoke, spec M17-D15.3): it runs the fixtures' frames on the bank collector.
if(TARGET gxm_smoke_collector)
  # ... and its camera-plane family on the desktop GLES2 backend (spec M17-D4): the family's reference against a GPU that
  # clips in homogeneous space.
  target_sources(jsrf_tests PRIVATE host_common/test_gxm_smoke_collect.cpp rhi/test_camera_plane_gles2.cpp)
  # ... and the frame arenas the device app records every frame into, as the game's frames reach the renderer (M17-D5a).
  target_sources(jsrf_tests PRIVATE host_common/test_gxm_smoke_arenas.cpp)
  target_link_libraries(jsrf_tests PRIVATE gxm_smoke_collector)
endif()
# The M17 bank builder (tools/gxmbank, plan Task 24): its unit tests and, with JSRF_PSP2CGC set, the real compiler.
if(TARGET gxm_emit_tool)
  add_test(NAME gxmbank COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/gxmbank/test_gxmbank.py
    --emit-tool $<TARGET_FILE:gxm_emit_tool>)
endif()
target_link_libraries(jsrf_tests PRIVATE rhi jsrf_smoke_scene)
# The SDL GPU backend (Direct3D 12, DXBC programs) exists on Windows only (libs/rhi/CMakeLists.txt).
if(WIN32)
  target_sources(jsrf_tests PRIVATE rhi/test_sdlgpu.cpp rhi/test_fixed_programs.cpp rhi/test_sdlgpu_mapping.cpp)
endif()
# rhi tests also reach the backend internals (libs/rhi/src): the fixed programs' blobs and key blocks, the SDL GPU
# mappings and the GLES2 backend's (gles2/...). Every such include is prefixed (sdlgpu/..., gles2/...) or names a file
# only rhi has, so it cannot pick up a same-named xd3d8 or xkrnl file.
target_include_directories(jsrf_tests PRIVATE ${CMAKE_SOURCE_DIR}/libs/rhi/src)

# xd3d8 tests look at internal state (libs/xd3d8/src) the way the kernel tests do.
target_sources(jsrf_tests PRIVATE xd3d8/test_types.cpp xd3d8/test_vblank.cpp xd3d8/test_device.cpp
  xd3d8/test_present.cpp xd3d8/test_replacements.cpp xd3d8/test_resources.cpp xd3d8/test_targets.cpp xd3d8/test_render_targets.cpp
  xd3d8/test_state.cpp xd3d8/test_shaders.cpp xd3d8/test_draws.cpp
  xd3d8/test_default_state.cpp xd3d8/test_draw_state.cpp xd3d8/test_frame_builder.cpp xd3d8/test_texture_cache.cpp
  xd3d8/test_vertex_path.cpp xd3d8/test_draw_recording.cpp xd3d8/test_resident_buffers.cpp xd3d8/test_address_map.cpp xd3d8/test_draw_snapshot.cpp xd3d8/test_change_census.cpp
  xd3d8/test_declaration.cpp xd3d8/test_vertex_program.cpp xd3d8/test_fixed_function.cpp xd3d8/test_vertex_workers.cpp
  xd3d8/test_shadow_volumes.cpp)
target_link_libraries(jsrf_tests PRIVATE xd3d8)
target_include_directories(jsrf_tests PRIVATE ${CMAKE_SOURCE_DIR}/libs/xd3d8/src)

# xdsound tests reach the buffer internals and the replaceable clock (libs/xdsound/src).
target_sources(jsrf_tests PRIVATE xdsound/test_adpcm.cpp xdsound/test_api_table.cpp xdsound/test_cursor.cpp xdsound/test_mix_engine.cpp xdsound/test_mixer.cpp xdsound/test_spatial.cpp xdsound/test_dsound.cpp xdsound/test_replacements.cpp xdsound/test_threads.cpp)
# The counting global operator new and delete (support/allocation_count.h), for tests that show a path allocates nothing.
target_sources(jsrf_tests PRIVATE support/allocation_count.cpp)
target_link_libraries(jsrf_tests PRIVATE xdsound)
target_include_directories(jsrf_tests PRIVATE ${CMAKE_SOURCE_DIR}/libs/xdsound/src)

# The host code both hosts share (host_common/, spec M14-D9), on x86 and x64. tests/host_common also holds
# xbe_builder.h, which the hybrid host's loader tests use too.
target_sources(jsrf_tests PRIVATE host_common/test_xbe.cpp host_common/test_csv.cpp host_common/test_symbol_db.cpp
  host_common/test_log_cli.cpp host_common/test_cli_gxm_forced.cpp host_common/test_option_file.cpp host_common/test_render_loop.cpp host_common/test_render_stall.cpp host_common/test_frame_stats.cpp
  host_common/test_input_script.cpp host_common/test_input_sources.cpp
  host_common/test_lockstep_watchdog.cpp host_common/test_lockstep_hash.cpp host_common/test_lockstep_log.cpp
  host_common/test_frame_lockstep.cpp host_common/test_cri_glue.cpp host_common/test_draw_tick.cpp host_common/test_catch_up.cpp
  host_common/test_frame_record.cpp host_common/test_frame_arenas.cpp support/test_temp_path.cpp
  ${CMAKE_SOURCE_DIR}/host_native/frame_replay.cpp)
# M18's instruments (spec M18-D1, D10).
target_sources(jsrf_tests PRIVATE host_common/test_measure_windows.cpp host_common/test_thread_census.cpp
  host_common/test_cli_m18.cpp xplat/test_thread_registry.cpp rhi/test_gxm_gpu_limit.cpp rhi/test_gxm_gpu_live.cpp rhi/test_gxm_resident_mirror.cpp
  host_common/test_phase_timers.cpp host_common/test_stall_watch.cpp xd3d8/test_discard.cpp xkrnl/test_latency.cpp host_common/test_audio_stats.cpp
  host_common/test_scene_signature.cpp xd3d8/test_draw_totals.cpp host_common/test_frame_digest.cpp
  xd3d8/test_shadow_view.cpp xd3d8/test_back_state.cpp xd3d8/test_packets.cpp
  xd3d8/test_draw_plan.cpp xd3d8/test_back_messages.cpp xd3d8/test_recorder_modes.cpp xd3d8/test_row_classes.cpp xd3d8/test_front_log.cpp
  host_common/test_thread_layout.cpp xd3d8/test_back_memory.cpp)
target_link_libraries(jsrf_tests PRIVATE jsrf_host_common)
target_include_directories(jsrf_tests PRIVATE host_common)

if(JSRF_BUILD_HOST)
  # The hybrid layer (spec M7, M9-D3): the replacement table, the A/B entries and game::orig, x86 only.
  target_sources(jsrf_tests PRIVATE game_hybrid/test_replacements.cpp game_hybrid/test_orig.cpp game_hybrid/test_guest_services.cpp game_hybrid/test_ab.cpp
    game_hybrid/test_bindings.cpp game_hybrid/test_footprints.cpp game_hybrid/test_nibble_footprint.cpp game_hybrid/test_x87_exact.cpp
    game_hybrid/test_kernel_services.cpp game_hybrid/test_graffiti_footprints.cpp
    game_hybrid/test_graffiti_placement_footprints.cpp
    game_hybrid/test_footprints_text.cpp game_hybrid/test_footprints_support.cpp
    game_hybrid/test_footprints_text_tasks.cpp game_hybrid/test_recomp_hooks.cpp
    game_hybrid/test_x87_store_hardware.cpp)
  target_link_libraries(jsrf_tests PRIVATE game_hybrid)
  # The footprint templates (spec M12-D6) live in the hybrid's private footprints.h.
  target_include_directories(jsrf_tests PRIVATE ${CMAKE_SOURCE_DIR}/game/hybrid/src)
  # RtlRaiseException is x86-only (it jumps into ntdll), and this file includes <windows.h>.
  target_sources(jsrf_tests PRIVATE xkrnl/test_rtl_seh.cpp)
  target_sources(jsrf_tests PRIVATE host/test_x86_patch.cpp host/test_game_replacements.cpp
    host/test_register_keeper.cpp host/test_recompiled.cpp host/test_recompiled_ab_log.cpp
    host/test_ab_harness.cpp
    host/test_stall_watchdog.cpp)
  target_sources(jsrf_tests PRIVATE host/test_trap.cpp)
  target_sources(jsrf_tests PRIVATE host/test_fs_rewrite.cpp)
  target_sources(jsrf_tests PRIVATE host/test_kernel_fs.cpp)
  target_sources(jsrf_tests PRIVATE host/test_crash.cpp)
  target_sources(jsrf_tests PRIVATE host/test_loader.cpp)
  target_sources(jsrf_tests PRIVATE host/test_patching.cpp host/test_host_runtime.cpp)
  target_sources(jsrf_tests PRIVATE host/test_xbe_header.cpp)
  target_sources(jsrf_tests PRIVATE host/test_registry_policy.cpp)
  target_sources(jsrf_tests PRIVATE host/test_game_patches.cpp)
  target_sources(jsrf_tests PRIVATE host/test_guest_arena.cpp)
  target_link_libraries(jsrf_tests PRIVATE jsrf_host_core)
  target_include_directories(jsrf_tests PRIVATE host)
endif()

if(JSRF_BUILD_HOST)
  # Spec M2 §7: a tiny program that crashes on a guest thread, run by the integration tests.
  add_executable(jsrf_crash_probe probes/guest_thread_crash.cpp)
  target_link_libraries(jsrf_crash_probe PRIVATE jsrf_host_core)
  target_include_directories(jsrf_crash_probe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
  target_compile_features(jsrf_crash_probe PRIVATE cxx_std_20)

  # Spec M2 §3.1: a guest-requested exit with another guest thread still logging.
  add_executable(jsrf_exit_probe probes/guest_exit.cpp)
  target_link_libraries(jsrf_exit_probe PRIVATE jsrf_host_core)
  target_include_directories(jsrf_exit_probe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
  target_compile_features(jsrf_exit_probe PRIVATE cxx_std_20)


  add_executable(jsrf_integration_tests test_main.cpp integration/test_boot.cpp integration/test_input.cpp
    integration/test_lockstep.cpp integration/test_render.cpp integration/test_audio.cpp integration/test_diff.cpp
    integration/test_save.cpp integration/test_recomp.cpp integration/test_native.cpp)
  # jsrf_host_core: the input tests read new_game.txt and recordings with the host's own parser
  # (host_common/input/script.h).
  target_link_libraries(jsrf_integration_tests PRIVATE doctest jsrf_host_core)
  target_compile_features(jsrf_integration_tests PRIVATE cxx_std_20)
  target_compile_definitions(jsrf_integration_tests PRIVATE
    JSRF_SOURCE_DIR="${CMAKE_SOURCE_DIR}" JSRF_HOST_EXE="$<TARGET_FILE:jsrf>"
    JSRF_CRASH_PROBE_EXE="$<TARGET_FILE:jsrf_crash_probe>" JSRF_EXIT_PROBE_EXE="$<TARGET_FILE:jsrf_exit_probe>"
    JSRF_PYTHON="${Python3_EXECUTABLE}")
  add_dependencies(jsrf_integration_tests jsrf jsrf_crash_probe jsrf_exit_probe)
  # The M4a input boots (test cases named "input: ...") are their own test, integration_input, so this one keeps the
  # M3b length and timeout below (plan ruling R11).
  add_test(NAME integration COMMAND jsrf_integration_tests --test-case-exclude=input:*,lockstep:*,render:*,audio:*,diff:*,save:*,recomp:*,native:*)
  # A stalled boot fails instead of hanging the run. The title-path test makes 5 boots of kRunForSeconds (60, in
  # integration/test_boot.cpp) plus up to 60 s of slack each: 5 * (60 + 60) = 600 s. The other cases need under 120 s
  # together (a boot that is refused, two probes), so 600 + 120 = 720 s, rounded up to 750.
  # RESOURCE_LOCK: both tests boot the real game and measure pacing, so ctest must never run them at the same time
  # (even under ctest -j).
  set_tests_properties(integration PROPERTIES TIMEOUT 750 RESOURCE_LOCK jsrf_boot)
  add_test(NAME integration_input COMMAND jsrf_integration_tests --test-case=input:*)
  # Seven boots of kRunForSeconds (75, in integration/test_input.cpp: five script runs, a recording run and its
  # replay), each with up to 60 s of slack and run()'s extra wait of 5 s for a killed process to go away:
  # 7 * (75 + 60 + 5) = 980 s, rounded up to 1000.
  set_tests_properties(integration_input PROPERTIES TIMEOUT 1000 RESOURCE_LOCK jsrf_boot)
  # Spec M4b §5: deterministic runs of the real game (criteria 1, 2, 3, 5). Its own test because of its length. TIMEOUT:
  # a warm-up boot (kWarmupSeconds 60 + 60 s slack), six deterministic unpaced boots (A, B, C, the recording run, the
  # replay and the poke run; kDeterministicBootSeconds 270 each, twice the slowest measured debug run of 125 s) and one
  # paced 60 s boot (+ 60 s slack), each with run()'s 5 s extra wait (integration/test_lockstep.cpp; plan Task 8 Step 1
  # has the arithmetic): (60 + 60 + 5) + 6 * (270 + 5) + (60 + 60 + 5) = 1900. The real total is about 15 minutes.
  add_test(NAME integration_lockstep COMMAND jsrf_integration_tests --test-case=lockstep:*)
  set_tests_properties(integration_lockstep PROPERTIES TIMEOUT 1900 RESOURCE_LOCK jsrf_boot)
  # Spec M5 §1 criterion 5: golden frames of a deterministic run (integration/test_render.cpp). TIMEOUT: a warm-up boot
  # (kWarmupSeconds 60 + 60 s slack + 5 s) and one deterministic unpaced boot (kDeterministicBootSeconds 270 + 5 s):
  # 125 + 275 = 400.
  add_test(NAME integration_render COMMAND jsrf_integration_tests --test-case=render:*)
  set_tests_properties(integration_render PROPERTIES TIMEOUT 400 RESOURCE_LOCK jsrf_boot)
  # Spec M6 §1 criterion 4: golden audio (integration/test_audio.cpp). TIMEOUT as for integration_render: a warm-up boot
  # (125 s with slack) and one deterministic unpaced boot (275 s).
  add_test(NAME integration_audio COMMAND jsrf_integration_tests --test-case=audio:*)
  set_tests_properties(integration_audio PROPERTIES TIMEOUT 400 RESOURCE_LOCK jsrf_boot)
  # Spec M7 §1 criteria 2 and 5: the real replacements and the planted bad one under A/B and bisection
  # (integration/test_diff.cpp). TIMEOUT: a warm-up boot (125 s with slack); three boots with --stack-scrub (pristine,
  # real, the real A/B; each held to kScrubbedBootSeconds, 575 s with run()'s extra wait); the planted A/B
  # (kDeterministicBootSeconds, 275 s); and the bisection's four scrubbed runs of 60 virtual seconds, which the tool
  # does not time out itself, at most 275 s each (half the pristine run's 269 s, doubled): 125 + 3 * 575 + 275 +
  # 4 * 275 = 3225, rounded up to 3300. The real total was 17 minutes on the debug build (1021 s, 2026-10-06).
  add_test(NAME integration_diff COMMAND jsrf_integration_tests --test-case=diff:*)
  set_tests_properties(integration_diff PROPERTIES TIMEOUT 3300 RESOURCE_LOCK jsrf_boot)
  # Spec M8 §1 criterion 1: a save written by one run loads in another (integration/test_save.cpp). TIMEOUT: a warm-up
  # boot (125 s with slack) and two deterministic unpaced boots (275 s each with run()'s extra wait): 675, rounded up
  # to 700.
  add_test(NAME integration_save COMMAND jsrf_integration_tests --test-case=save:*)
  set_tests_properties(integration_save PROPERTIES TIMEOUT 700 RESOURCE_LOCK jsrf_boot)
  # Spec M13 criterion 3: the recompiled code on the hybrid host (integration/test_recomp.cpp; skipped by a jsrf.exe
  # built without -Xbe). TIMEOUT: a warm-up boot (125 s with slack) and three scrubbed runs (pristine, recompiled, and
  # the A/B run of 60 virtual seconds), each held to kScrubbedBootSeconds plus run()'s extra wait (575 s):
  # 125 + 3 * 575 = 1850, rounded up to 1900.
  add_test(NAME integration_recomp COMMAND jsrf_integration_tests --test-case=recomp:*)
  set_tests_properties(integration_recomp PROPERTIES TIMEOUT 1900 RESOURCE_LOCK jsrf_boot)
  # Spec M14-D10, D11: jsrf-native (an x64 build's, integration/test_native.cpp; skipped without one) matches the
  # hybrid host's --recompiled all run, with no decompiled function on and with every one on. TIMEOUT: a warm-up boot
  # (125 s with slack) and four deterministic unpaced runs of 60 virtual seconds held to kDeterministicBootSeconds plus
  # run()'s extra wait (275 s each): 1225, rounded up to 1300. The real total is about 4 minutes on the debug builds.
  add_test(NAME integration_native COMMAND jsrf_integration_tests --test-case=native:*)
  # The new-game pairings and spec M18's two routes took 1,253 s in all on the debug builds (2026-10-18; the stage
  # route, dogenzaka_stage.txt, about 900 s of it on a busy machine); the recorder thread's runs (spec M18-D9) add a
  # few minutes.
  set_tests_properties(integration_native PROPERTIES TIMEOUT 4200 RESOURCE_LOCK jsrf_boot)
  # Spec M19-D3, stage 1: jsrf-native with --draw-thread serial against the hybrid host's --recompiled all run on
  # new_game.txt, frame for frame. A warm-up boot and two deterministic runs of 60 virtual seconds: 125 + 2 x 275.
  add_test(NAME integration_draw_thread COMMAND jsrf_integration_tests "--test-case=draw thread:*")
  set_tests_properties(integration_draw_thread PROPERTIES TIMEOUT 900 RESOURCE_LOCK jsrf_boot)
  # Spec M25-D4: jsrf-native with --split-updates on against its own run with it off, on fast_route213.txt (the heavy
  # scene's runs of the split class), frame for frame. A warm-up boot and two deterministic runs of 60 virtual seconds:
  # 125 + 2 x 275.
  add_test(NAME integration_split_updates COMMAND jsrf_integration_tests "--test-case=split updates:*")
  set_tests_properties(integration_split_updates PROPERTIES TIMEOUT 900 RESOURCE_LOCK jsrf_boot)
  add_test(NAME integration_front_deferred COMMAND jsrf_integration_tests "--test-case=d3d front:*")
  set_tests_properties(integration_front_deferred PROPERTIES TIMEOUT 1500 RESOURCE_LOCK jsrf_boot)
endif()

if(JSRF_BUILD_HOST)
  # Spec M2 §3.2 spike, kept as a permanent test: a process linked like jsrf.exe (same base and SEH flags)
  # turns its own PE header page into the XBE/PE hybrid header, then checks SEH, minidumps, TLS and module queries.
  add_executable(jsrf_header_spike spike/header_overwrite.cpp)
  target_link_libraries(jsrf_header_spike PRIVATE jsrf_host_core)
  target_include_directories(jsrf_header_spike PRIVATE host_common)
  target_compile_features(jsrf_header_spike PRIVATE cxx_std_20)
  target_link_options(jsrf_header_spike PRIVATE
    /BASE:0x10000 /FIXED /DYNAMICBASE:NO /LARGEADDRESSAWARE /SAFESEH:NO /INCREMENTAL:NO)
  add_test(NAME header_overwrite COMMAND jsrf_header_spike)
endif()
