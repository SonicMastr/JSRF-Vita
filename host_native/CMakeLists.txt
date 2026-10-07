# The native host (spec M14-D9). Its runtime runs the translated game with no x86 code: the guest-call hook, each guest
# thread's registers and the table of host functions translated code reaches by address (spec M14-D6, D7, D8). It is
# portable C++ and builds on every target.
add_library(native_runtime STATIC runtime/guest_calls.cpp runtime/guest_memory.cpp runtime/kernel_imports.cpp
  runtime/overrides.cpp runtime/game_overrides.cpp runtime/game_services.cpp)
target_include_directories(native_runtime PUBLIC runtime)
# The decompiled functions' overrides (runtime/game_overrides.cpp, spec M14-D11) name the core's functions, whose
# headers are private to it (game/src), from the override lists the hybrid host shares (game/overrides/).
target_include_directories(native_runtime PRIVATE ${CMAKE_SOURCE_DIR}/game/src ${CMAKE_SOURCE_DIR}/game)
target_compile_options(native_runtime PRIVATE ${JSRF_GAME_FP_OPTIONS})   # the game's inline code: spec M9-D6 a
target_compile_features(native_runtime PUBLIC cxx_std_17)
target_link_libraries(native_runtime PUBLIC game xkrnl)
target_link_libraries(native_runtime PRIVATE xplat)

# jsrf-native, the executable (spec M14-D9): on every desktop host but 32-bit Windows, where jsrf.exe runs the game
# and the translation is built for the hybrid host's calls (game/CMakeLists.txt, JSRF_RECOMP_HYBRID).
if(NOT JSRF_BUILD_HOST AND NOT JSRF_VITA)
  add_executable(jsrf-native main.cpp boot.cpp)
  target_link_libraries(jsrf-native PRIVATE native_runtime jsrf_host_common xd3d8 xdsound xapi rhi xplat)
  if(TARGET game_recomp)
    target_link_libraries(jsrf-native PRIVATE game_recomp)
    target_compile_definitions(jsrf-native PRIVATE JSRF_HAVE_RECOMP)
  endif()
  # The host reads symbols/ next to its executable, as jsrf.exe does.
  add_custom_target(jsrf_native_symbols ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/symbols $<TARGET_FILE_DIR:jsrf-native>/symbols)
  add_dependencies(jsrf-native jsrf_native_symbols)
endif()
