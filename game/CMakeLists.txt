# The decompiled game code (spec M7-D1, M9). The core (`game`) is portable C++17 with no calling-convention keyword,
# no inline assembly and no intrinsics outside include/game/float4.h (spec M9 criterion 1), and every configuration
# builds it, the portable-only one included. The hybrid layer (hybrid/, `game_hybrid`) binds it to the original's
# conventions for the x86 host.
add_library(game STATIC src/rng.cpp src/x87.cpp src/kernel.cpp src/guest.cpp src/matrix/stack.cpp src/matrix/transform.cpp src/matrix/rotate.cpp src/matrix/derived.cpp
  src/math/vector.cpp src/math/scalar.cpp src/math/angle.cpp src/math/angle_table.cpp
  src/math/geometry.cpp
  src/xapi/heap_blocks.cpp src/xapi/heap_ranges.cpp src/xapi/heap_api.cpp
  src/xapi/heap_segments.cpp src/xapi/heap_core.cpp
  src/xapi/heap_realloc.cpp src/xapi/virtual_memory.cpp src/crt/malloc.cpp src/crt/atol.cpp
  src/progress/detail.cpp src/progress/flags.cpp src/progress/spots.cpp src/progress/values.cpp
  src/progress/records.cpp src/progress/save.cpp src/progress/lifecycle.cpp src/common/read_dword_at_0c.cpp src/common/key_search.cpp
  src/media/talk_event.cpp src/media/title.cpp src/media/logo.cpp src/media/mark.cpp src/media/relocate.cpp
  src/media/volume.cpp src/media/zones.cpp src/media/nibble_decoder.cpp src/common/read_dword_at_0.cpp src/common/list_at_0c.cpp
  src/graffiti/registry.cpp src/graffiti/counts.cpp src/graffiti/definition.cpp src/graffiti/spot_task.cpp
  src/graffiti/marks.cpp src/graffiti/queries.cpp src/graffiti/placement.cpp src/graffiti/spots.cpp
  src/graffiti/spot_group.cpp src/graffiti/spot_task_lifecycle.cpp src/media/talk_loaded.cpp
  src/text/printer_codes.cpp src/text/printer_colour.cpp src/text/printer_layout.cpp src/text/printer_measure.cpp
  src/text/checkpoints.cpp src/text/light.cpp src/common/dword_setters.cpp
  src/text/checkpoints_task.cpp src/text/light_task.cpp src/text/printer_text.cpp src/text/phased_draw_object.cpp
  src/progress/status.cpp
  src/task/task.cpp src/task/kill.cpp src/task/manager.cpp src/task/chain.cpp src/task/radix_pass.cpp
  src/task/sort_list.cpp
  src/collision/world.cpp src/collision/tree.cpp src/split/split.cpp src/random/random.cpp src/motion/frame.cpp src/digits/digits.cpp src/draw/draw_object.cpp
  src/draw/gamma.cpp src/draw/colour.cpp src/draw/draw_record.cpp
  src/objects/members.cpp src/objects/records.cpp src/objects/tracks.cpp src/objects/misc.cpp
  src/render/draw_calls.cpp src/render/transform.cpp src/render/stage.cpp
  src/render/vertex_constants.cpp src/render/frustum.cpp src/render/device_state.cpp src/render/keyframes.cpp
  src/render/object_calls.cpp
  src/stage/visibility.cpp src/stage/passes.cpp src/stage/misc.cpp src/stage/id_table.cpp src/stage/ground.cpp src/stage/scene.cpp src/stage/keyframes.cpp src/stage/anim_host.cpp src/stage/handle_table.cpp src/stage/mesh_draw.cpp src/stage/registry.cpp src/stage/device_slots.cpp
  src/model/tracks.cpp src/model/rotation.cpp src/model/euler.cpp src/model/blend.cpp src/model/timeline.cpp src/model/emitter_sort.cpp src/model/emitter_tick.cpp src/model/emitter_chain.cpp src/model/sprites.cpp src/model/billboards.cpp src/model/frame.cpp
  src/recomp/runtime.cpp)
target_include_directories(game PUBLIC include PRIVATE src)
target_compile_features(game PUBLIC cxx_std_17)
target_link_libraries(game PUBLIC xmem)
# M15-D12: a Vita build reproduces the SSE estimates of the PC that generated its hash reference.
set(JSRF_SSE_ESTIMATE_PROFILE "" CACHE FILEPATH "verified reference PC SSE estimate tables")
if(JSRF_SSE_ESTIMATE_PROFILE)
  if(NOT EXISTS "${JSRF_SSE_ESTIMATE_PROFILE}")
    message(FATAL_ERROR "SSE estimate profile does not exist: ${JSRF_SSE_ESTIMATE_PROFILE}")
  endif()
  target_compile_definitions(game PUBLIC "JSRF_SSE_ESTIMATE_PROFILE=\"${JSRF_SSE_ESTIMATE_PROFILE}\"")
endif()
# Spec M9-D6 a: every float operation rounds to float on its own, as the original's SSE code does.
# - MSVC x86: /fp:strict. Under /fp:precise, MSVC x86 may evaluate a float expression on the x87 at the control word's
#   53-bit precision without rounding in between: it compiled `a * b + c` to FLD, FMUL, FADD (found by
#   tests/game/test_float4.cpp in the release build). /fp:strict rounds each operation to float; through the x87 at
#   53 bits that is still the correctly rounded float result (53 >= 2 * 24 + 2).
# - MSVC x64: SSE only; /fp:precise does not contract (VS 2022 17.0 and later).
# - GCC and Clang: -ffp-contract=off, since GCC contracts a * b + c into a fused multiply-add by default outside strict
#   ISO mode.
# No fast-math anywhere. The options apply to the core, to game_hybrid and to the game tests, which compile the core's
# inline code (Float4); not to the host or the other libraries, whose float code does not reproduce the original's.
if(MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 4)
  set(game_fp_option /fp:strict)
elseif(MSVC)
  set(game_fp_option /fp:precise)
else()
  set(game_fp_option -ffp-contract=off)
endif()
# C and C++ only: MASM rejects these options.
set(JSRF_GAME_FP_OPTIONS "$<$<COMPILE_LANGUAGE:C,CXX>:${game_fp_option}>" CACHE INTERNAL
    "the floating-point options of the game code and its tests (spec M9-D6 a)")
target_compile_options(game PRIVATE ${JSRF_GAME_FP_OPTIONS})
# Spec M18-D8, the matrix fast path (include/game/float4.h): on 32-bit ARM, GCC's SLP vectorizer merges the four float
# stores of a computed matrix row into one NEON store of a register it assembles on the stack (four VSTRs to the stack,
# a 128-bit reload, the store), a store-to-load round trip on every row the Vita's rotations and translations store.
# Without it those stores are four VSTRs to the matrix (checked in the disassembly of arm-vita-eabi-g++ 15 at -O3).
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^arm")
  set_source_files_properties(src/matrix/transform.cpp src/matrix/rotate.cpp PROPERTIES COMPILE_OPTIONS
                              -fno-tree-slp-vectorize)
endif()

# Spec M11-D9: the decompiled code is optimized in every configuration, Debug included. It replaces the original's
# optimized code on the game's real-time path; unoptimized, the M9-M10 rows ran the title's attract demo at 52-58 fps
# on the debug build (the pacing floor is 56.94; with the originals, 58-60). The flags variable is read from the
# directory that creates a target, so this changes only `game` and `game_hybrid` (in game/hybrid, which inherits it).
# MSVC's Debug defaults /Od and /Ob0 would conflict with /O2 (warning D9025), and /RTC1 cannot be combined with it
# (error D8016). Debug information is unaffected (CMAKE_MSVC_DEBUG_INFORMATION_FORMAT, policy CMP0141).
if(MSVC)
  foreach(flag /Od /Ob0 /RTC1)
    string(REPLACE "${flag}" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
  endforeach()
  string(APPEND CMAKE_CXX_FLAGS_DEBUG " /O2")
else()
  string(APPEND CMAKE_CXX_FLAGS_DEBUG " -O2")
endif()

if(JSRF_BUILD_HOST)
  add_subdirectory(hybrid)
endif()

# A host-only microbenchmark of the recompiled code's indirect-call lookup and call over the real table
# (tools/dispatch_bench), built only on request (`--target dispatch_bench`): it is not a test, and reads a translation a
# build with -Xbe wrote. It is defined here so that it is optimized as `game` is (above), which a timing needs.
if(NOT CMAKE_CROSSCOMPILING)
  add_executable(dispatch_bench EXCLUDE_FROM_ALL ../tools/dispatch_bench/dispatch_bench.cpp)
  target_link_libraries(dispatch_bench PRIVATE game)
  target_compile_options(dispatch_bench PRIVATE ${JSRF_GAME_FP_OPTIONS})
endif()

# Code tools/recomp generated (spec M13-D10) compiles with warnings off: the project's /W4 is replaced on the target,
# since adding /W0 after it makes cl warn that one overrides the other (D9025). Guest memory is reached at every type,
# so GCC and Clang must not assume strict aliasing.
function(jsrf_generated_code target)
  if(MSVC)
    get_target_property(options ${target} COMPILE_OPTIONS)
    string(REPLACE "/W4" "/W0" options "${options}")
    set_target_properties(${target} PROPERTIES COMPILE_OPTIONS "${options}")
  else()
    target_compile_options(${target} PRIVATE -w -fno-strict-aliasing)
  endif()
endfunction()

# The translation of the user's own XBE (spec M13): every function of it, the CRT's and the XDK's too (a library
# function the hybrid host replaces is left to its replacement there). tools/recomp/recomp.py writes it into the build tree when the build
# knows where default.xbe is (build.ps1 -Xbe sets JSRF_XBE). It is a mechanical translation of the game's code, so it
# lives only in the build tree and is never committed (AGENTS rule 3). Without an XBE there is no game_recomp.
# JSRF_RECOMP_DIR instead names a translation already written (recomp.py's --out folder, outside the repository), for
# builds whose machine has no Python capstone module: the WSL compilers and the Vita's (scripts/portable_check.sh).
set(JSRF_XBE "$ENV{JSRF_XBE}" CACHE FILEPATH "the user's default.xbe, for the tests and the recompiler (spec M13)")
set(JSRF_RECOMP_DIR "" CACHE PATH "an existing translation of the XBE to build instead of translating JSRF_XBE")
set(JSRF_RECOMP_SHARDS 32)
# Spec M18-D6's function ordering: a file of hot function addresses (tools/recomp/hot_list.py writes one from Razor
# PC-sample captures) that recomp.py writes as JSRF_RC_HOT, placed first in .text. It comes from runs of the user's
# game, so it stays outside the repository (AGENTS rule 3), like a profile.
set(JSRF_RECOMP_HOT_LIST "" CACHE FILEPATH "hot translated functions to place first (spec M18-D6), outside the repository")
option(JSRF_RECOMP_HOT_O2 "compile the hot-listed translated functions at -O2 (spec M18-D6, a measured arm)" OFF)
set(recomp_hot_arguments "")
set(recomp_hot_depends "")
if(JSRF_RECOMP_HOT_LIST)
  get_filename_component(hot_list "${JSRF_RECOMP_HOT_LIST}" ABSOLUTE)
  file(RELATIVE_PATH hot_inside "${CMAKE_SOURCE_DIR}" "${hot_list}")
  if(NOT hot_inside MATCHES "^\\.\\./" AND NOT IS_ABSOLUTE "${hot_inside}")
    message(FATAL_ERROR "JSRF_RECOMP_HOT_LIST ${hot_list} lies inside the repository; keep it outside (AGENTS rule 3)")
  endif()
  if(NOT EXISTS "${hot_list}")
    message(FATAL_ERROR "JSRF_RECOMP_HOT_LIST ${hot_list} does not exist")
  endif()
  set(recomp_hot_arguments --hot-list "${hot_list}")
  set(recomp_hot_depends "${hot_list}")
endif()
option(JSRF_RECOMP_TRACK_WRITES
  "build a native translation over TrackedMemory, for a qualification build that installs game::recomp::g_write_hook" OFF)
# Spec M19-D6's page census (host_native/runtime/page_census.h): also hook every guest load (game::recomp::g_load_hook).
# A diagnostic: a loads-tracked build is several times slower, and it needs the writes tracked too.
option(JSRF_RECOMP_TRACK_LOADS
  "build the translation over TrackedMemory with a load hook as well, for the overlap page census (needs JSRF_RECOMP_TRACK_WRITES)" OFF)
if(JSRF_RECOMP_TRACK_LOADS)
  if(NOT JSRF_RECOMP_TRACK_WRITES)
    message(FATAL_ERROR "JSRF_RECOMP_TRACK_LOADS needs JSRF_RECOMP_TRACK_WRITES")
  endif()
  target_compile_definitions(game PUBLIC JSRF_RECOMP_TRACK_LOADS=1)
endif()
set(recomp_sources "")
if(JSRF_RECOMP_DIR)
  set(recomp_dir "${JSRF_RECOMP_DIR}")
  file(GLOB recomp_sources "${recomp_dir}/recomp_*.cpp")
  if(NOT EXISTS "${recomp_dir}/recomp_generated.h" OR NOT recomp_sources)
    message(FATAL_ERROR "JSRF_RECOMP_DIR ${recomp_dir} holds no translation (recomp_generated.h, recomp_*.cpp)")
  endif()
  # A translation written before the recompiler last changed its output would still compile, so its format stamp
  # must be the one this checkout's recompiler writes (tools/recomp/format.cmake).
  include("${CMAKE_SOURCE_DIR}/tools/recomp/format.cmake")
  jsrf_check_recomp_format("${recomp_dir}")
elseif(JSRF_XBE AND EXISTS "${JSRF_XBE}")
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  set(recomp_dir "${CMAKE_BINARY_DIR}/recomp")
  set(recomp_outputs "${recomp_dir}/recomp_generated.h" "${recomp_dir}/recomp_dispatch.cpp"
      "${recomp_dir}/recomp_manifest.txt")
  set(recomp_sources "${recomp_dir}/recomp_dispatch.cpp")
  math(EXPR last_shard "${JSRF_RECOMP_SHARDS} - 1")
  foreach(i RANGE ${last_shard})
    string(LENGTH "${i}" digits)
    set(shard "${i}")
    if(digits EQUAL 1)
      set(shard "0${i}")
    endif()
    list(APPEND recomp_outputs "${recomp_dir}/recomp_${shard}.cpp")
    list(APPEND recomp_sources "${recomp_dir}/recomp_${shard}.cpp")
  endforeach()
  file(GLOB recomp_tool "${CMAKE_SOURCE_DIR}/tools/recomp/*.py")
  add_custom_command(OUTPUT ${recomp_outputs}
    COMMAND Python3::Interpreter "${CMAKE_SOURCE_DIR}/tools/recomp/recomp.py" --xbe "${JSRF_XBE}"
            --symbols "${CMAKE_SOURCE_DIR}/symbols" --out "${recomp_dir}" --shards ${JSRF_RECOMP_SHARDS}
            --origins game,crt,xdk ${recomp_hot_arguments}
    DEPENDS ${recomp_tool} ${recomp_hot_depends} "${CMAKE_SOURCE_DIR}/symbols/functions.csv"
            "${CMAKE_SOURCE_DIR}/symbols/discovered_functions.csv" "${CMAKE_SOURCE_DIR}/symbols/calls.csv"
            "${JSRF_XBE}"
    COMMENT "Translating the XBE's game code to C++ (tools/recomp, spec M13)"
    VERBATIM)
endif()
if(recomp_sources)
  add_library(game_recomp STATIC ${recomp_sources})
  target_include_directories(game_recomp PRIVATE "${recomp_dir}")
  target_link_libraries(game_recomp PUBLIC game)
  target_compile_options(game_recomp PRIVATE ${JSRF_GAME_FP_OPTIONS})
  if(JSRF_RECOMP_HOT_O2)
    target_compile_definitions(game_recomp PRIVATE JSRF_RC_HOT_O2=1)
  endif()
  # Spec M13-D10: the generated code is optimized in every configuration, as the rest of this directory is (above),
  # and compiles without warnings: it is mechanical, reads registers it just wrote, and leaves labels no jump uses.
  jsrf_generated_code(game_recomp)
  if(JSRF_VITA)
    # The Vita compiles the whole translation for size: -Os comes after the build type's -O3 and GCC takes the last
    # -O. The Cortex-A9's instruction cache and the Vita's code memory favour the smaller code: at -O2 the
    # translation's text was about 12.5 MB against about 9.8 MB at -Os, and the measured game thread ran 47.269 ms
    # a frame against 44.836 ms at -Os (docs/superpowers/notes/2026-10-16-m16-full-speed-facts.md, "Measured
    # changes"). tests/cmake/vita_recomp_flags checks the flags.
    target_compile_options(game_recomp PRIVATE -Os)
  endif()
  if(MSVC)
    target_compile_options(game_recomp PRIVATE /bigobj)
  endif()
  if(JSRF_BUILD_HOST)
    # On the hybrid host every call goes to whatever is at the address (spec M13-D11).
    target_compile_definitions(game_recomp PRIVATE JSRF_RECOMP_HYBRID)
  elseif(NOT JSRF_RECOMP_TRACK_WRITES)
    # A native build never installs a write hook, so its translation holds the guest base in a register and reaches
    # memory directly (game/recomp/cpu.h DirectMemory, spec M16-D9).
    target_compile_definitions(game_recomp PRIVATE JSRF_RECOMP_DIRECT_MEMORY)
  endif()
endif()
