# The native host (spec M14-D9). Its runtime runs the translated game with no x86 code: the guest-call hook, each guest
# thread's registers and the table of host functions translated code reaches by address (spec M14-D6, D7, D8). It is
# portable C++ and builds on every target.
add_library(native_runtime STATIC runtime/guest_calls.cpp runtime/guest_memory.cpp runtime/kernel_imports.cpp
  runtime/overrides.cpp runtime/game_overrides.cpp runtime/game_services.cpp runtime/x87_profile.cpp
  runtime/guest_service.cpp)   # spec M20-D2: game::guest's service
target_sources(native_runtime PRIVATE runtime/model_walker_install.cpp)
target_sources(native_runtime PRIVATE runtime/draw_thread.cpp)   # spec M19: the serial draw thread
target_sources(native_runtime PRIVATE runtime/scratch_lock.cpp runtime/object_snapshot.cpp runtime/pose_snapshot.cpp runtime/snapshot_gate.cpp)  # spec M19-D4: the transform scratch's join
target_sources(native_runtime PRIVATE runtime/deferred_free.cpp) # spec M19-D4: the update's frees kept during a job
target_sources(native_runtime PRIVATE runtime/draw_overlap.cpp)  # spec M19-D2: --draw-thread overlap
target_sources(native_runtime PRIVATE runtime/early_visibility.cpp)   # spec M19-D17: the reverse classes' visibility calls made early
target_sources(native_runtime PRIVATE runtime/page_census.cpp)   # spec M19-D6: --overlap-page-census (a diagnostic)
target_sources(native_runtime PRIVATE runtime/material_record_install.cpp)
target_sources(native_runtime PRIVATE runtime/collision_gather.cpp runtime/collision_gather_install.cpp)
# M16's native collision gather was qualified and measured on the Vita compiled at -Os (private runs 283 and 342,
# docs/superpowers/notes/2026-10-15-m16-native-collision-cost.md), so it keeps that code generation. GCC and Clang
# only; MSVC keeps the configuration's flags.
set_source_files_properties(runtime/collision_gather.cpp PROPERTIES
  COMPILE_OPTIONS "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Os>")
target_sources(native_runtime PRIVATE runtime/attachment_install.cpp)
target_sources(native_runtime PRIVATE runtime/task_walk_install.cpp)
target_sources(native_runtime PRIVATE runtime/split_updates.cpp)   # spec M25: --split-updates
target_sources(native_runtime PRIVATE runtime/billboard_group_install.cpp)
# The bridges between translated code and host functions: the compile-time game-row bridges (runtime/typed_game_row.h,
# spec M18-D7 T5.1), one for each decompiled row, instantiated in game_overrides.cpp and in every hot path that
# binds helpers at compile time, and the generic ones and run_adapter in overrides.cpp. GCC's and Clang's vectorizers
# turn their register loads, argument loads and stack stores into vector loads, lane moves and stores of registers
# first spilled to the host stack: on the Cortex-A9 a vector load of what a core store just wrote, or a lane moved back
# to a core register, stalls the core until the NEON pipeline catches up, and on x86-64 a load of two dwords at once
# cannot be forwarded from the two stores that wrote them. The bridges only move dwords, so they compute the same
# without them; the hot paths' own bodies compile to the same instructions either way (GCC 15.2 for the Vita, -O3).
# GCC and Clang only.
# Every source that instantiates a bridge template takes the flags, attachment_install.cpp (which binds its helpers
# through run_unobserved_typed_game_row) included: an instantiation the compiler keeps out of line is one COMDAT copy
# that the linker picks from any of them, so a source without the flags could supply every source's copy.
set(JSRF_BRIDGE_OPTIONS
  "$<$<CXX_COMPILER_ID:GNU>:-fno-tree-vectorize>"
  "$<$<CXX_COMPILER_ID:Clang,AppleClang>:-fno-vectorize>"
  "$<$<CXX_COMPILER_ID:Clang,AppleClang>:-fno-slp-vectorize>")
set_source_files_properties(runtime/game_overrides.cpp runtime/overrides.cpp runtime/model_walker_install.cpp
  runtime/material_record_install.cpp runtime/task_walk_install.cpp runtime/billboard_group_install.cpp
  PROPERTIES COMPILE_OPTIONS "${JSRF_BRIDGE_OPTIONS}")
# The native attachment simulation (its body is inlined into attachment_install.cpp) was qualified and measured on the
# Vita compiled at -Os with -fno-strict-aliasing (private run 369, docs/superpowers/notes/
# 2026-10-15-m16-attachment-simulation.md), so it keeps those flags, with the bridges' (above): at -Os GCC 15.2
# vectorizes none of it, and the Vita object's code is the same with or without them. GCC and Clang only.
set_source_files_properties(runtime/attachment_install.cpp PROPERTIES
  COMPILE_OPTIONS "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Os>;$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-fno-strict-aliasing>;${JSRF_BRIDGE_OPTIONS}")
target_include_directories(native_runtime PUBLIC runtime)
# The decompiled functions' overrides (runtime/game_overrides.cpp, spec M14-D11) name the core's functions, whose
# headers are private to it (game/src), from the override lists the hybrid host shares (game/overrides/).
target_include_directories(native_runtime PRIVATE ${CMAKE_SOURCE_DIR}/game/src ${CMAKE_SOURCE_DIR}/game)
target_compile_options(native_runtime PRIVATE ${JSRF_GAME_FP_OPTIONS})   # the game's inline code: spec M9-D6 a
target_compile_features(native_runtime PUBLIC cxx_std_17)
target_link_libraries(native_runtime PUBLIC game xkrnl)
target_link_libraries(native_runtime PRIVATE xplat)

# A host-only microbenchmark of a decompiled function's call from translated code (tools/bridge_bench, spec M18-D7
# T5.1): the generic bridge against the compile-time one. Built only on request (`--target bridge_bench`); not a test.
add_executable(bridge_bench EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tools/bridge_bench/bridge_bench.cpp)
target_link_libraries(bridge_bench PRIVATE native_runtime)
target_include_directories(bridge_bench PRIVATE ${CMAKE_SOURCE_DIR}/game/src)
target_compile_options(bridge_bench PRIVATE ${JSRF_GAME_FP_OPTIONS} ${JSRF_BRIDGE_OPTIONS})

# jsrf-native, the executable (spec M14-D9): on every desktop host but 32-bit Windows, where jsrf.exe runs the game
# and the translation is built for the hybrid host's calls (game/CMakeLists.txt, JSRF_RECOMP_HYBRID).
if(NOT JSRF_BUILD_HOST AND (NOT JSRF_VITA OR TARGET game_recomp))
  add_executable(jsrf-native main.cpp boot.cpp vita_capture_control.cpp frame_replay.cpp)
  target_link_libraries(jsrf-native PRIVATE native_runtime jsrf_host_common xd3d8 xdsound xapi rhi xplat)
  if(TARGET game_recomp)
    target_link_libraries(jsrf-native PRIVATE game_recomp)
    target_compile_definitions(jsrf-native PRIVATE JSRF_HAVE_RECOMP)
  endif()
  # The host reads symbols/ next to its executable, as jsrf.exe does.
  add_custom_target(jsrf_native_symbols ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/symbols $<TARGET_FILE_DIR:jsrf-native>/symbols)
  add_dependencies(jsrf-native jsrf_native_symbols)
  if(VITA)
    target_sources(jsrf-native PRIVATE vita/budget.cpp vita/frame_arenas.cpp vita/record_file.cpp vita/render_thread.cpp)
    target_compile_definitions(jsrf-native PRIVATE JSRF_RAZOR_GPU_CAPTURE_FRAME=${JSRF_RAZOR_GPU_CAPTURE_FRAME})
    target_link_libraries(jsrf-native PRIVATE SceProcessmgr_stub ScePower_stub)
    # vita-elf-create appends the module's SCE data (its import and export tables, about 5 KiB) to the end of the text
    # segment, so the data segment must start at least that far after the text. VitaSDK's linker script starts it one
    # MAXPAGESIZE step on, rounded up to 64 KiB: with the default 4 KiB page a text segment that ends within 5 KiB of a
    # 64 KiB boundary fails ("Cannot allocate ... bytes for SCE data at end of segment 0; segment 1 overlaps"), as the
    # M18 T0a build did with 0x1204 bytes left. A 64 KiB max page size puts the data segment at least 64 KiB after the
    # text, whatever the text's size; the data segment is 64 KiB-aligned in either case.
    target_link_options(jsrf-native PRIVATE -Wl,-z,max-page-size=0x10000)
    # UNSAFE for vitaGL's contiguous memory and DMA, as in the smoke app (M15-D1).
    vita_create_self(jsrf.self jsrf-native UNSAFE)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    if(JSRF_VITA_RAZOR)
      add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/jsrf_razor.self
        COMMAND ${VITA_MAKE_FSELF} ${CMAKE_CURRENT_BINARY_DIR}/jsrf-native.velf
          ${CMAKE_CURRENT_BINARY_DIR}/jsrf_razor_stock.self
        COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/razor/razor_self.py
          ${CMAKE_CURRENT_BINARY_DIR}/jsrf-native.velf ${CMAKE_CURRENT_BINARY_DIR}/jsrf_razor_stock.self
          ${CMAKE_CURRENT_BINARY_DIR}/jsrf_razor.self
        DEPENDS jsrf-native-velf ${CMAKE_CURRENT_BINARY_DIR}/jsrf-native.velf
          ${CMAKE_SOURCE_DIR}/tools/razor/razor_self.py
        COMMENT "Retaining the optimized native host's Razor symbol view" VERBATIM)
      add_custom_target(jsrf_razor_self ALL DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/jsrf_razor.self)
    endif()
    set(native_art ${CMAKE_CURRENT_BINARY_DIR}/livearea)
    add_custom_command(
      OUTPUT ${native_art}/icon0.png ${native_art}/bg.png ${native_art}/startup.png
      COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/apps/vita_smoke/livearea/make_placeholder_art.py ${native_art} "JSRF native"
      DEPENDS ${CMAKE_SOURCE_DIR}/apps/vita_smoke/livearea/make_placeholder_art.py
      COMMENT "Writing the native host's placeholder LiveArea images"
      VERBATIM)
    file(GLOB symbol_files CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/symbols/*.csv)
    set(symbol_resources)
    foreach(symbol IN LISTS symbol_files)
      get_filename_component(name ${symbol} NAME)
      list(APPEND symbol_resources FILE ${symbol} symbols/${name})
    endforeach()
    jsrf_vita_create_vpk(jsrf.vpk JSRF00002 jsrf.self
      VERSION 01.00 NAME "JSRF native"
      FILE ${native_art}/icon0.png sce_sys/icon0.png
      FILE ${native_art}/bg.png sce_sys/livearea/contents/bg.png
      FILE ${native_art}/startup.png sce_sys/livearea/contents/startup.png
      FILE ${CMAKE_SOURCE_DIR}/apps/vita_smoke/livearea/template.xml sce_sys/livearea/contents/template.xml
      ${symbol_resources})
    if(JSRF_VITA_RAZOR)
      jsrf_vita_create_vpk(jsrf_razor.vpk JSRF00002 jsrf_razor.self
        VERSION 01.00 NAME "JSRF Razor"
        FILE ${native_art}/icon0.png sce_sys/icon0.png
        FILE ${native_art}/bg.png sce_sys/livearea/contents/bg.png
        FILE ${native_art}/startup.png sce_sys/livearea/contents/startup.png
        FILE ${CMAKE_SOURCE_DIR}/apps/vita_smoke/livearea/template.xml sce_sys/livearea/contents/template.xml
        ${symbol_resources})
    endif()
  endif()
endif()
