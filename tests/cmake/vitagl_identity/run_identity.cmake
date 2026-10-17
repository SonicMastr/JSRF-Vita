# One case of jsrf_vitagl_identity (libs/rhi/cmake/vitagl_identity.cmake), run as a script:
#   cmake -DREPO=<repo> -DARCHIVE=<stand-in archive> -DNM=<nm> -DWORK=<folder> -DRAZOR=ON|OFF -DGPU_TRACE=ON|OFF
#         -DSIDECAR=none|speedhack|plain|stale|other-patch -DLISTED=none|direct|cache -P run_identity.cmake
# It copies the archive into WORK, writes the sidecar SIDECAR names beside the copy, lists the copy's SHA-256 as
# LISTED says, and prints "identity direct=<0|1> cache=<0|1>". The test's regular expressions check the line and any
# warning or fatal error.
cmake_minimum_required(VERSION 3.28)   # the policies of the project that includes the module
include("${REPO}/libs/rhi/cmake/vitagl_identity.cmake")
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
set(archive "${WORK}/libvitaGL.a")
file(COPY_FILE "${ARCHIVE}" "${archive}")
file(SHA256 "${archive}" sha)

set(patches "${REPO}/tools/vitagl/ed51b21-makefile-strict.patch" "${REPO}/tools/vitagl/ed51b21-gpu_utils-const.patch")
set(patch_lines "")
foreach(patch IN LISTS patches)
  get_filename_component(name "${patch}" NAME)
  file(SHA256 "${patch}" patch_sha)
  if(SIDECAR STREQUAL "other-patch")
    set(patch_sha "0000000000000000000000000000000000000000000000000000000000000000")
  endif()
  string(APPEND patch_lines "patch=${name} ${patch_sha}\n")
endforeach()
set(recorded_sha "${sha}")
if(SIDECAR STREQUAL "stale")
  set(recorded_sha "1111111111111111111111111111111111111111111111111111111111111111")
endif()
set(flags "NO_DEBUG=1 USE_SCRATCH_MEMORY=1 TEXTURE_UPLOADS_SPEEDHACK=1")
if(SIDECAR STREQUAL "plain")
  set(flags "NO_DEBUG=1 USE_SCRATCH_MEMORY=1")
endif()
if(NOT SIDECAR STREQUAL "none")
  file(WRITE "${archive}.jsrf" "# test sidecar\nrevision=${JSRF_VITAGL_REVISION}\n${patch_lines}profile=production\n"
    "flags=${flags}\narchive_sha256=${recorded_sha}\n")
endif()

set(direct_shas "")
set(cache_shas "")
if(LISTED STREQUAL "direct")
  set(direct_shas "${sha}")
  set(cache_shas "${sha}")
elseif(LISTED STREQUAL "cache")
  set(cache_shas "${sha}")
endif()
jsrf_vitagl_identity(ARCHIVE "${archive}" NM "${NM}" RAZOR "${RAZOR}" GPU_TRACE "${GPU_TRACE}" PATCHES ${patches}
  DIRECT_SHAS ${direct_shas} CACHE_SHAS ${cache_shas}
  OUT_SHA out_sha OUT_DIRECT out_direct OUT_CACHE out_cache)
if(NOT out_sha STREQUAL sha)
  message(FATAL_ERROR "identity reported SHA-256 ${out_sha}, not ${sha}")
endif()
message(STATUS "identity direct=${out_direct} cache=${out_cache}")
