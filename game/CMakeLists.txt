# The decompiled game code (spec M7-D1, M9). The core (`game`) is portable C++17 with no calling-convention keyword,
# no inline assembly and no intrinsics outside include/game/float4.h (spec M9 criterion 1), and every configuration
# builds it, the portable-only one included. The hybrid layer (hybrid/, `game_hybrid`) binds it to the original's
# conventions for the x86 host.
add_library(game STATIC src/rng.cpp src/x87.cpp src/kernel.cpp src/matrix/stack.cpp src/matrix/transform.cpp src/matrix/rotate.cpp src/matrix/derived.cpp
  src/math/vector.cpp src/math/scalar.cpp src/math/angle.cpp src/math/angle_table.cpp
  src/math/geometry.cpp
  src/xapi/heap_blocks.cpp src/xapi/heap_ranges.cpp src/xapi/heap_api.cpp
  src/xapi/heap_segments.cpp src/xapi/heap_core.cpp
  src/xapi/heap_realloc.cpp src/xapi/virtual_memory.cpp src/crt/malloc.cpp src/crt/atol.cpp
  src/progress/detail.cpp src/progress/flags.cpp src/progress/spots.cpp src/progress/values.cpp
  src/progress/records.cpp src/progress/save.cpp src/progress/lifecycle.cpp src/common/read_dword_at_0c.cpp
  src/media/talk_event.cpp src/media/title.cpp src/media/logo.cpp src/media/mark.cpp src/media/relocate.cpp
  src/media/volume.cpp src/media/zones.cpp src/common/read_dword_at_0.cpp src/common/list_at_0c.cpp
  src/graffiti/registry.cpp src/graffiti/counts.cpp src/graffiti/definition.cpp src/graffiti/spot_task.cpp
  src/graffiti/marks.cpp src/graffiti/queries.cpp src/graffiti/placement.cpp src/graffiti/spots.cpp
  src/graffiti/spot_group.cpp src/graffiti/spot_task_lifecycle.cpp src/media/talk_loaded.cpp
  src/text/printer_codes.cpp src/text/printer_colour.cpp src/text/printer_layout.cpp src/text/printer_measure.cpp
  src/text/checkpoints.cpp src/text/light.cpp src/common/dword_setters.cpp
  src/text/checkpoints_task.cpp src/text/light_task.cpp src/text/printer_text.cpp src/text/phased_draw_object.cpp
  src/progress/status.cpp
  src/task/task.cpp src/task/kill.cpp src/task/manager.cpp src/task/chain.cpp
  src/collision/world.cpp src/random/random.cpp src/motion/frame.cpp src/digits/digits.cpp src/draw/draw_object.cpp)
target_include_directories(game PUBLIC include PRIVATE src)
target_compile_features(game PUBLIC cxx_std_17)
target_link_libraries(game PUBLIC xmem)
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
