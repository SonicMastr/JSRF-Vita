# The host code both hosts share (spec M14-D9): jsrf.exe (host/, the hybrid host) and jsrf-native (host_native/) link
# it. It holds the command line, the log, the render loop and its frame stats, the input sources, the lockstep hashing,
# hash log, pokes and frame dumps, the XBE parser, the symbol tables, the boot steps both hosts take alike
# (run_setup.h), and the draw-tick hook's measurement options (pacing/, spec M16-D12). Nothing in it patches or
# runs x86 code, so it builds on every desktop preset and on Vita. The few OS services it needs are behind platform.h,
# one source file per OS.
add_subdirectory(lockstep/hasher)   # jsrf_hasher: optimised in every configuration (spec M4b-D8, ruling R7)

add_library(jsrf_host_common STATIC
  cli.cpp log.cpp frame_stats.cpp render_loop.cpp render_stall.cpp run_setup.cpp
  util/file.cpp xbe/xbe.cpp symbols/csv.cpp symbols/symbol_db.cpp
  input/script.cpp input/script_input.cpp input/recording_input.cpp input/live_input.cpp
  lockstep/regions.cpp lockstep/header.cpp lockstep/host_build.cpp lockstep/hash_log.cpp lockstep/poke.cpp
  lockstep/zcache.cpp lockstep/frame_dump.cpp lockstep/frame_lockstep.cpp lockstep/watchdog.cpp
  lockstep/cri_glue.cpp patch/xdk_policy.cpp patch/row_choice.cpp pacing/draw_tick.cpp pacing/catch_up.cpp)
# M18's instruments (spec M18-D1): the measurement windows, the game tick reader and the thread census.
target_sources(jsrf_host_common PRIVATE measure_windows.cpp pacing/game_tick.cpp thread_census.cpp run_measurements.cpp
  pacing/phase_timers.cpp pacing/stall_watch.cpp audio_stats.cpp scene_signature.cpp thread_layout.cpp)
# The M17 bank collector (--gxm-identities, plan Task 22): it runs the gxm renderer's portable key derivation, whose
# headers are in rhi's private source folder, so that folder is on the include path of this target and its users.
target_sources(jsrf_host_common PRIVATE gxm_identities.cpp)
# M17 FrameList record and replay (--record-frames, --replay-dir; plan Task 32): the file format and the recorder.
target_sources(jsrf_host_common PRIVATE frame_record.cpp frame_recorder.cpp frame_digest.cpp)
target_include_directories(jsrf_host_common PUBLIC ${CMAKE_SOURCE_DIR}/libs/rhi/src)
if(WIN32)
  target_sources(jsrf_host_common PRIVATE win32/platform.cpp)
elseif(VITA)
  target_sources(jsrf_host_common PRIVATE vita/platform.cpp)
  target_include_directories(jsrf_host_common PRIVATE ${CMAKE_SOURCE_DIR}/libs/xplat/src)
  target_link_libraries(jsrf_host_common PRIVATE SceLibKernel_stub SceIofilemgr_stub)
  # M17-D22: --renderer gxm parses only where libgxm exists. Desktop builds leave it undefined, and the parser refuses
  # the option there ("--renderer gxm is PS Vita only").
  target_compile_definitions(jsrf_host_common PRIVATE JSRF_RHI_GXM_AVAILABLE)
else()
  target_sources(jsrf_host_common PRIVATE posix/platform.cpp)
endif()
target_include_directories(jsrf_host_common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(jsrf_host_common PUBLIC cxx_std_20)
target_link_libraries(jsrf_host_common PUBLIC xkrnl xapi xd3d8 xdsound rhi xplat jsrf_hasher)
