# The stale-translation guard. tools/recomp/recomp.py stamps the format of what it writes into recomp_generated.h
# (#define JSRF_RECOMP_FORMAT <n>, its TRANSLATION_FORMAT). A translation written earlier and built from
# JSRF_RECOMP_DIR (the WSL and Vita builds) still compiles when an older recompiler wrote it, but can lack what the
# runtime now relies on: without spec M16-D9's loop barriers, a call-free spin on a guest flag never ends. So a
# missing or different stamp stops the configure.
#
# game/CMakeLists.txt include()s this file and calls jsrf_check_recomp_format(<translation folder>). It also runs as a
# script, which tests/recomp/format_guard.cmake uses:
#
#   cmake -DJSRF_RECOMP_DIR=<translation folder> -P tools/recomp/format.cmake
function(jsrf_check_recomp_format dir)
  # The number this checkout's recompiler writes, from recomp.py's own line (tools/recomp/test_recomp.py keeps its
  # shape).
  set(recompiler "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/recomp.py")
  file(STRINGS "${recompiler}" line REGEX "^TRANSLATION_FORMAT = [0-9]+$")
  if(NOT line MATCHES "^TRANSLATION_FORMAT = ([0-9]+)$")
    message(FATAL_ERROR "${recompiler} has no TRANSLATION_FORMAT line")
  endif()
  set(expected "${CMAKE_MATCH_1}")

  file(STRINGS "${dir}/recomp_generated.h" stamp REGEX "^#define JSRF_RECOMP_FORMAT [0-9]+$" LIMIT_COUNT 1)
  if(NOT stamp MATCHES "^#define JSRF_RECOMP_FORMAT ([0-9]+)$")
    message(FATAL_ERROR "JSRF_RECOMP_DIR ${dir}: the translation predates the current recompiler; re-run tools/recomp "
      "(its recomp_generated.h has no JSRF_RECOMP_FORMAT; this checkout's recompiler writes format ${expected})")
  endif()
  set(found "${CMAKE_MATCH_1}")
  if(found LESS expected)
    message(FATAL_ERROR "JSRF_RECOMP_DIR ${dir}: the translation predates the current recompiler; re-run tools/recomp "
      "(it is format ${found}; this checkout's recompiler writes format ${expected})")
  elseif(found GREATER expected)
    message(FATAL_ERROR "JSRF_RECOMP_DIR ${dir}: the translation comes from a newer recompiler than this checkout's "
      "(it is format ${found}; this checkout's recompiler writes format ${expected}); re-run tools/recomp/recomp.py "
      "from this checkout")
  endif()
endfunction()

if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  if(NOT JSRF_RECOMP_DIR)
    message(FATAL_ERROR "usage: cmake -DJSRF_RECOMP_DIR=<translation folder> -P format.cmake")
  endif()
  jsrf_check_recomp_format("${JSRF_RECOMP_DIR}")
endif()
