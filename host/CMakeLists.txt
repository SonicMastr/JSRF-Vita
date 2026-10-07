enable_language(ASM_MASM)  # reserve.asm (host is x86-only, so this selects ml.exe)
set(CMAKE_ASM_MASM_FLAGS "${CMAKE_ASM_MASM_FLAGS} /nologo /quiet")
add_subdirectory(lockstep/hasher)   # jsrf_hasher: optimised in every configuration (spec M4b-D8, ruling R7)
add_library(jsrf_host_core STATIC util/file.cpp xbe/xbe.cpp)
target_include_directories(jsrf_host_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(jsrf_host_core PUBLIC cxx_std_20)
target_link_libraries(jsrf_host_core PUBLIC xkrnl xapi xd3d8 xdsound rhi jsrf_hasher game_hybrid)

add_executable(jsrf main.cpp reserve.asm)
target_link_libraries(jsrf PRIVATE jsrf_host_core)
# The translation of the user's XBE (spec M13-D1), when the build has one: main() registers it, and --recompiled runs it.
if(TARGET game_recomp)
  target_link_libraries(jsrf PRIVATE game_recomp)
  target_compile_definitions(jsrf PRIVATE JSRF_HAVE_RECOMP)
endif()
# Layout flags (spec §6.1): base the exe at 0x10000 with no relocation so the XBE range 0x11000+ is
# reserved by the Windows loader; /SECTION:.text,ERW makes the reservation array writable+executable, and
# /SECTION:.arena,ERW the guest block (the arena and the kernel-state slot, spec M14-D1).
target_link_options(jsrf PRIVATE
  /BASE:0x10000 /FIXED /DYNAMICBASE:NO /LARGEADDRESSAWARE /SAFESEH:NO /INCREMENTAL:NO /SECTION:.text,ERW
  /SECTION:.arena,ERW)
# The host reads symbols/ next to jsrf.exe. A custom target (not a POST_BUILD step of jsrf) copies them, so an edit to
# symbols/*.csv alone reaches the build directory without relinking jsrf; a stale copy would hide the edit.
add_custom_target(jsrf_symbols ALL
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/symbols $<TARGET_FILE_DIR:jsrf>/symbols)
add_dependencies(jsrf jsrf_symbols)
add_test(NAME layout_check COMMAND jsrf --check-layout)
target_sources(jsrf_host_core PRIVATE patch/x86.cpp patch/exec_arena.cpp)
target_sources(jsrf_host_core PRIVATE symbols/csv.cpp symbols/symbol_db.cpp)
target_sources(jsrf_host_core PRIVATE patch/trap.cpp)
target_sources(jsrf_host_core PRIVATE patch/fs_rewrite.cpp runtime/fs_tls.cpp)
target_sources(jsrf_host_core PRIVATE log.cpp cli.cpp win32/platform.cpp runtime/crash.cpp runtime/stall_watchdog.cpp)
target_link_libraries(jsrf_host_core PUBLIC Dbghelp)
target_sources(jsrf_host_core PRIVATE loader/address_space.cpp loader/loader.cpp)
target_sources(jsrf_host_core PRIVATE loader/kernel_thunks.cpp patch/redirect.cpp)
target_sources(jsrf_host_core PRIVATE runtime/host_runtime.cpp)
target_sources(jsrf_host_core PRIVATE boot.cpp guest_arena.cpp)
target_sources(jsrf_host_core PRIVATE loader/xbe_header.cpp)
target_sources(jsrf_host_core PRIVATE patch/registry.cpp patch/policy.cpp patch/game_replacements.cpp
  patch/ab_harness.cpp patch/register_keeper.cpp patch/recompiled.cpp
  patch/recompiled_ab.cpp patch/recompiled_ab_log.cpp)
target_sources(jsrf_host_core PRIVATE runtime/guest_exit.cpp)
target_sources(jsrf_host_core PRIVATE render_loop.cpp frame_stats.cpp)
target_sources(jsrf_host_core PRIVATE lockstep/cri_glue.cpp lockstep/game_patches.cpp lockstep/watchdog.cpp)
target_sources(jsrf_host_core PRIVATE lockstep/regions.cpp lockstep/header.cpp lockstep/hash_log.cpp lockstep/poke.cpp
  lockstep/zcache.cpp lockstep/frame_dump.cpp lockstep/frame_lockstep.cpp lockstep/host_build.cpp)
target_sources(jsrf_host_core PRIVATE input/script.cpp input/script_input.cpp input/recording_input.cpp
  input/live_input.cpp)
