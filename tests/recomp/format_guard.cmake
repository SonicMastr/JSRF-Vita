# The stale-translation guard (tools/recomp/format.cmake), run as the recomp_format_guard ctest:
#
#   cmake -DREPO=<repository> -DWORK=<scratch folder> -P tests/recomp/format_guard.cmake
#
# It runs the guard as a script on the committed fixture translation, which must pass, and on copies of its
# recomp_generated.h with the format stamp removed, older and newer, which must each stop the build with the message
# that names the cause. The copies go to WORK, in the build tree.
if(NOT REPO OR NOT WORK)
  message(FATAL_ERROR "usage: cmake -DREPO=<repository> -DWORK=<scratch folder> -P format_guard.cmake")
endif()
set(guard "${REPO}/tools/recomp/format.cmake")
set(committed "${REPO}/tests/recomp/generated")

# The number the committed translation carries, which the recompiler's own test keeps equal to recomp.py's.
file(STRINGS "${committed}/recomp_generated.h" stamp REGEX "^#define JSRF_RECOMP_FORMAT [0-9]+$")
if(NOT stamp MATCHES "^#define JSRF_RECOMP_FORMAT ([0-9]+)$")
  message(FATAL_ERROR "${committed}/recomp_generated.h has no JSRF_RECOMP_FORMAT line; regenerate it")
endif()
set(current "${CMAKE_MATCH_1}")
math(EXPR older "${current} - 1")
math(EXPR newer "${current} + 1")

# check(<case> <folder> <expected exit: 0 or 1> <text the output must hold, or "">)
function(check name dir expect_failure text)
  execute_process(COMMAND "${CMAKE_COMMAND}" "-DJSRF_RECOMP_DIR=${dir}" -P "${guard}"
    RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(expect_failure AND result EQUAL 0)
    message(FATAL_ERROR "${name}: the guard accepted ${dir}")
  endif()
  if(NOT expect_failure AND NOT result EQUAL 0)
    message(FATAL_ERROR "${name}: the guard refused ${dir}:\n${out}${err}")
  endif()
  # CMake wraps a message's long lines; join them before looking for the text.
  string(REGEX REPLACE "[ \n]+" " " said "${out}${err}")
  if(text AND NOT said MATCHES "${text}")
    message(FATAL_ERROR "${name}: the guard's message lacks \"${text}\":\n${out}${err}")
  endif()
  message(STATUS "${name}: ok")
endfunction()

# A copy of the committed header in WORK/<name>/ whose stamp line is replaced by `line` ("" removes it).
function(header_copy name line)
  file(READ "${committed}/recomp_generated.h" text)
  string(REGEX REPLACE "\n#define JSRF_RECOMP_FORMAT [0-9]+\n" "\n${line}" text "${text}")
  file(MAKE_DIRECTORY "${WORK}/${name}")
  file(WRITE "${WORK}/${name}/recomp_generated.h" "${text}")
endfunction()

check("current translation" "${committed}" FALSE "")
header_copy(unstamped "")
check("no stamp" "${WORK}/unstamped" TRUE "translation predates the current recompiler; re-run tools/recomp")
header_copy(older "#define JSRF_RECOMP_FORMAT ${older}\n")
check("older stamp" "${WORK}/older" TRUE "translation predates the current recompiler; re-run tools/recomp")
header_copy(newer "#define JSRF_RECOMP_FORMAT ${newer}\n")
check("newer stamp" "${WORK}/newer" TRUE "newer recompiler than this checkout's")
