# Recognises the vitaGL archive the Vita build links (libs/rhi/CMakeLists.txt; M16), from its SHA-256, the sidecar
# scripts/build_vitagl.sh writes beside it (<archive>.jsrf), and the symbols it imports. Usable from a project and from
# a cmake -P script (tests/cmake/vitagl_identity).
#
#   jsrf_vitagl_identity(ARCHIVE <path> NM <nm> RAZOR <ON|OFF> GPU_TRACE <ON|OFF> PATCHES <patch files...>
#                        DIRECT_SHAS <sha256...> CACHE_SHAS <sha256...>
#                        OUT_SHA <var> OUT_DIRECT <var> OUT_CACHE <var>)
#
# OUT_SHA: the archive's SHA-256.
# OUT_DIRECT (1 or 0): its compressed uploads read the caller's bytes after the call (TEXTURE_UPLOADS_SPEEDHACK=1), so
#   the build needs the direct uploader (gles2/vita_compressed_uploader.h). Set for an archive listed in DIRECT_SHAS, or
#   one whose sidecar describes it and records that flag.
# OUT_CACHE (1 or 0): its program serialization is the one the shader cache parses (program_cache.h). Set for an archive
#   listed in CACHE_SHAS, or one whose sidecar describes it, names the pinned revision and records exactly the
#   committed PATCHES: the serializer at that revision is byte-identical across the build flags (ruling R3 of the M16
#   fold; 2026-10-13-m16-vitagl-only.md), and each record's driver string holds the archive's SHA-256.
# Stops configuration when the archive imports Razor symbols and RAZOR is OFF (it would not link), and checks the
# profiling imports a Razor build needs. Warns when the archive is unknown: listed nowhere and without a sidecar.

# The vitaGL revision scripts/build_vitagl.sh builds.
set(JSRF_VITAGL_REVISION "ed51b21c2882724e81ec77dc053a7927266922c6")

# Reads <archive>.jsrf into <prefix>_VALID (it describes this archive), <prefix>_FLAGS, <prefix>_REVISION and
# <prefix>_PATCHES (a list of "<file name> <sha256>").
function(jsrf_vitagl_read_sidecar archive sha prefix)
  set(valid 0)
  set(flags "")
  set(revision "")
  set(patches "")
  if(EXISTS "${archive}.jsrf")
    file(STRINGS "${archive}.jsrf" lines)
    set(recorded_sha "")
    foreach(line IN LISTS lines)
      if(line MATCHES "^archive_sha256=([0-9a-f]+)$")
        set(recorded_sha "${CMAKE_MATCH_1}")
      elseif(line MATCHES "^flags=(.*)$")
        set(flags "${CMAKE_MATCH_1}")
      elseif(line MATCHES "^revision=([0-9a-f]+)$")
        set(revision "${CMAKE_MATCH_1}")
      elseif(line MATCHES "^patch=(.+)$")
        list(APPEND patches "${CMAKE_MATCH_1}")
      endif()
    endforeach()
    if(recorded_sha STREQUAL sha)
      set(valid 1)
    else()
      message(WARNING "${archive}.jsrf describes another archive (${recorded_sha}); ignoring it. Rebuild the "
        "archive with scripts/build_vitagl.sh.")
    endif()
  endif()
  set(${prefix}_VALID ${valid} PARENT_SCOPE)
  set(${prefix}_FLAGS "${flags}" PARENT_SCOPE)
  set(${prefix}_REVISION "${revision}" PARENT_SCOPE)
  set(${prefix}_PATCHES "${patches}" PARENT_SCOPE)
endfunction()

function(jsrf_vitagl_identity)
  cmake_parse_arguments(PARSE_ARGV 0 arg "" "ARCHIVE;NM;RAZOR;GPU_TRACE;OUT_SHA;OUT_DIRECT;OUT_CACHE"
    "PATCHES;DIRECT_SHAS;CACHE_SHAS")
  file(SHA256 "${arg_ARCHIVE}" sha)
  jsrf_vitagl_read_sidecar("${arg_ARCHIVE}" "${sha}" sidecar)

  # The committed patches, as the sidecar records them.
  set(expected_patches "")
  foreach(patch IN LISTS arg_PATCHES)
    get_filename_component(name "${patch}" NAME)
    file(SHA256 "${patch}" patch_sha)
    list(APPEND expected_patches "${name} ${patch_sha}")
  endforeach()

  set(direct 0)
  set(cache 0)
  if(sha IN_LIST arg_DIRECT_SHAS)
    set(direct 1)
  endif()
  if(sha IN_LIST arg_CACHE_SHAS)
    set(cache 1)
  endif()
  if(sidecar_VALID)
    string(REPLACE " " ";" flag_list "${sidecar_FLAGS}")
    if("TEXTURE_UPLOADS_SPEEDHACK=1" IN_LIST flag_list)
      set(direct 1)
    endif()
    if(sidecar_REVISION STREQUAL JSRF_VITAGL_REVISION AND sidecar_PATCHES STREQUAL expected_patches)
      set(cache 1)
    endif()
  endif()
  if(NOT direct AND NOT cache AND NOT sidecar_VALID)
    message(WARNING "vitaGL archive ${arg_ARCHIVE} (${sha}) is unknown and has no sidecar: it takes the stock upload "
      "path, which hands vitaGL the frame's bytes. An archive built with TEXTURE_UPLOADS_SPEEDHACK=1 would read them "
      "after the call returns, so build such an archive with scripts/build_vitagl.sh (which writes the sidecar), or "
      "list its SHA-256 in libs/rhi/CMakeLists.txt.")
  endif()

  # What the archive imports: Razor and its profiling hooks come with HAVE_DEVKIT/HAVE_RAZOR (heartbeats, capture
  # salvage) and HAVE_CPU_TRACER (CPU frame sync), and only link with the Razor stubs a Razor build adds.
  execute_process(COMMAND "${arg_NM}" -u "${arg_ARCHIVE}" RESULT_VARIABLE nm_result OUTPUT_VARIABLE imports
    ERROR_VARIABLE nm_error)
  if(NOT nm_result EQUAL 0)
    message(FATAL_ERROR "cannot list the imports of vitaGL archive ${arg_ARCHIVE}: ${nm_error}")
  endif()
  if(NOT arg_RAZOR AND imports MATCHES "sceRazor")
    message(FATAL_ERROR "vitaGL archive ${arg_ARCHIVE} is a profiling archive (it imports Razor); set "
      "JSRF_VITA_RAZOR=ON or build profile `production` with scripts/build_vitagl.sh")
  endif()
  if(arg_RAZOR)
    if(NOT imports MATCHES "sceRazorGpuCaptureEnableSalvage" OR NOT imports MATCHES "sceGxmPadHeartbeat")
      message(FATAL_ERROR "Razor requires vitaGL built with HAVE_DEVKIT=1 (includes HAVE_RAZOR); set "
        "JSRF_VITAGL_LIBRARY to that archive (scripts/build_vitagl.sh razor-cpu or razor-gpu)")
    endif()
    if(NOT arg_GPU_TRACE AND NOT imports MATCHES "sceRazorCpuSync")
      message(FATAL_ERROR "CPU capture requires vitaGL HAVE_CPU_TRACER=1 (scripts/build_vitagl.sh razor-cpu); GPU "
        "timing builds should omit that flag")
    endif()
    if(arg_GPU_TRACE AND imports MATCHES "sceRazorCpuSync")
      message(FATAL_ERROR "Use a separate vitaGL GPU profiling archive without HAVE_CPU_TRACER=1 "
        "(scripts/build_vitagl.sh razor-gpu)")
    endif()
  endif()

  set(${arg_OUT_SHA} "${sha}" PARENT_SCOPE)
  set(${arg_OUT_DIRECT} ${direct} PARENT_SCOPE)
  set(${arg_OUT_CACHE} ${cache} PARENT_SCOPE)
endfunction()
