# How the Vita build recognises its vitaGL archive (libs/rhi/cmake/vitagl_identity.cmake): listed SHA-256s, the sidecar
# scripts/build_vitagl.sh writes, and the archive's Razor imports. The archives are host-built stand-ins (archives.c),
# so the host nm reads them. Configure, build and run it on its own, like the other tests/cmake projects:
#   cmake -S tests/cmake/vitagl_identity -B <build> -G Ninja && cmake --build <build> && ctest --test-dir <build>
cmake_minimum_required(VERSION 3.28)
project(vitagl_identity_regression LANGUAGES C)
enable_testing()
get_filename_component(repo "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
if(NOT CMAKE_NM)
  message(FATAL_ERROR "this test needs nm")
endif()
foreach(profile IN ITEMS 0 1 2)
  add_library(stand_in_${profile} STATIC archives.c)
  target_compile_definitions(stand_in_${profile} PRIVATE PROFILE=${profile})
endforeach()

# vitagl_case(<name> <archive profile> <razor> <gpu trace> <sidecar> <listed> <pass regex> [<fail regex>])
function(vitagl_case name profile razor gpu_trace sidecar listed pass)
  add_test(NAME vitagl_identity_${name} COMMAND "${CMAKE_COMMAND}" "-DREPO=${repo}"
    "-DARCHIVE=$<TARGET_FILE:stand_in_${profile}>" "-DNM=${CMAKE_NM}" "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/${name}"
    "-DRAZOR=${razor}" "-DGPU_TRACE=${gpu_trace}" "-DSIDECAR=${sidecar}" "-DLISTED=${listed}"
    -P "${CMAKE_CURRENT_LIST_DIR}/run_identity.cmake")
  set_tests_properties(vitagl_identity_${name} PROPERTIES PASS_REGULAR_EXPRESSION "${pass}")
  if(ARGC GREATER 7)
    set_tests_properties(vitagl_identity_${name} PROPERTIES FAIL_REGULAR_EXPRESSION "${ARGV7}")
  endif()
endfunction()

# A listed speedhack archive takes direct uploads and the shader cache, without a sidecar or a warning.
vitagl_case(listed_sha 0 OFF OFF none direct "identity direct=1 cache=1" "Warning")
# A listed cache-only archive (VitaSDK's) keeps the stock upload path, quietly.
vitagl_case(listed_cache 0 OFF OFF none cache "identity direct=0 cache=1" "Warning")
# build_vitagl.sh's production archive: its sidecar records the flag, the pinned revision and the committed patches.
vitagl_case(sidecar_speedhack 0 OFF OFF speedhack none "identity direct=1 cache=1" "Warning")
# A sidecar without the flag: the stock path, with the cache.
vitagl_case(sidecar_plain 0 OFF OFF plain none "identity direct=0 cache=1" "Warning")
# Patches other than the committed ones: the uploads still follow the recorded flag, but the cache is not trusted.
vitagl_case(sidecar_other_patch 0 OFF OFF other-patch none "identity direct=1 cache=0" "Warning")
# A sidecar for another archive is ignored with a warning, and the archive is then unknown.
vitagl_case(sidecar_stale 0 OFF OFF stale none "describes another archive.*identity direct=0 cache=0")
# An unknown archive without a sidecar stays on the stock path and says how to build a speedhack archive.
vitagl_case(unknown 0 OFF OFF none none "build_vitagl\\.sh.*identity direct=0 cache=0")
# A profiling archive cannot link without Razor: stop, and say what to do.
vitagl_case(razor_archive_without_razor 1 OFF OFF speedhack none "profiling archive.*JSRF_VITA_RAZOR=ON")
# Razor CPU and GPU builds with their archives.
vitagl_case(razor_cpu 1 ON OFF speedhack none "identity direct=1 cache=1" "Warning")
vitagl_case(razor_gpu 2 ON ON speedhack none "identity direct=1 cache=1" "Warning")
# Razor with an archive that lacks the profiling imports, or the wrong tracer for the capture kind.
vitagl_case(razor_without_devkit 0 ON OFF speedhack none "HAVE_DEVKIT=1")
vitagl_case(razor_cpu_without_tracer 2 ON OFF speedhack none "HAVE_CPU_TRACER=1")
vitagl_case(razor_gpu_with_tracer 1 ON ON speedhack none "without HAVE_CPU_TRACER=1")
