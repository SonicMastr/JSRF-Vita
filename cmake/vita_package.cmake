# M15-D1: wrap VitaSDK's vita_create_vpk so workspaces with spaces pack correctly.
function(jsrf_vita_create_vpk target titleid eboot)
  cmake_parse_arguments(package "" "VERSION;NAME" "FILE" ${ARGN})
  # The SDK macro persists its incoming flags on first use. Cache only caller flags before adding local resources,
  # or the first target's files become defaults for every later package (tests/cmake/vita_package).
  set(VITA_PACK_VPK_FLAGS "${VITA_PACK_VPK_FLAGS}" CACHE STRING "vita-pack-vpk flags")
  set(resources)
  list(LENGTH package_FILE remaining)
  while(remaining GREATER 0)
    if(remaining LESS 2)
      message(FATAL_ERROR "Each VPK FILE needs a source and a destination")
    endif()
    list(GET package_FILE 0 source)
    list(GET package_FILE 1 destination)
    get_filename_component(source "${source}" ABSOLUTE)
    list(APPEND resources "${source}")
    string(REPLACE "\\" "\\\\" resource "${source}=${destination}")
    string(REPLACE "\"" "\\\"" resource "${resource}")
    set(VITA_PACK_VPK_FLAGS "${VITA_PACK_VPK_FLAGS} -a \"${resource}\"")
    list(REMOVE_AT package_FILE 0 1)
    list(LENGTH package_FILE remaining)
  endwhile()
  # VitaSDK share/vita.cmake, vita_create_vpk: its FILE loop appends unquoted paths to a flags string, then
  # separate_arguments splits them. Supply quoted flags ourselves. The macro uses `resources` as its DEPENDS list,
  # so keep that list in this scope as well; no SDK installation is modified.
  vita_create_vpk(${target} ${titleid} ${eboot} VERSION "${package_VERSION}" NAME "${package_NAME}")
endfunction()
