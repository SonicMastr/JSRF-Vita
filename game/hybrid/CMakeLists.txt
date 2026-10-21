# What only the hybrid host needs (spec M9-D3): the replacement table, the convention bindings, the A/B entries and
# game::orig. The conventions in these headers are MSVC x86's, so this builds for x86 Windows only.
add_library(game_hybrid STATIC src/ab.cpp src/replacements.cpp src/footprints.cpp src/x87_exact.cpp
  src/kernel_services.cpp src/guest_services.cpp src/rows/rng.cpp src/rows/matrix.cpp src/rows/math.cpp src/rows/xapi.cpp src/rows/crt.cpp
  src/rows/progress.cpp src/rows/media.cpp src/rows/graffiti.cpp src/footprints_graffiti.cpp
  src/rows/task.cpp src/rows/text.cpp src/footprints_text.cpp
  src/footprints_support.cpp src/rows/collision.cpp src/rows/draw.cpp src/rows/motion.cpp
  src/rows/random.cpp src/rows/digits.cpp src/rows/objects.cpp src/footprints_objects.cpp src/rows/render.cpp
  src/rows/stage.cpp src/footprints_stage.cpp src/rows/model.cpp src/footprints_model.cpp src/recomp_rows.cpp)
# The table names the core's functions, whose headers are private to the core (game/src); the area tables under
# src/rows/ include the hybrid's own private headers (rows/rows.h, footprints.h) from src/, and their rows from the
# override lists both hosts share (game/overrides/<area>.inc, spec M14-D11).
target_include_directories(game_hybrid PUBLIC include PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src
                           ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_compile_features(game_hybrid PUBLIC cxx_std_17)
# xkrnl::GuestRegs and call_guest_regs: the registers an A/B comparison reads (game/hybrid/ab.h), and game::orig.
target_link_libraries(game_hybrid PUBLIC game xkrnl)
target_compile_options(game_hybrid PRIVATE ${JSRF_GAME_FP_OPTIONS})   # spec M9-D6 a (game/CMakeLists.txt)
