# The M17 build identity stamp (libs/rhi/cmake/gxm_build_identity.cmake, spec M17-D10): a SHA-256 over the sources that
# shape emitted Cg, stamped with the bank format, the fast-vertex-lowering value and the Cg options mask. The cases run
# the module as a script on a private copy of the listed sources, so they never touch the repository. Configure, build
# and run it on its own, like the other tests/cmake projects:
#   cmake -S tests/cmake/gxm_build_identity -B <build> -G Ninja && ctest --test-dir <build>
cmake_minimum_required(VERSION 3.28)
project(gxm_build_identity_regression LANGUAGES NONE)
enable_testing()
get_filename_component(repo "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

# identity_case(<name> <pass regex> [<fail regex>])
function(identity_case name pass)
  add_test(NAME gxm_build_identity_${name} COMMAND "${CMAKE_COMMAND}" "-DREPO=${repo}" "-DCASE=${name}"
    "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/${name}" -P "${CMAKE_CURRENT_LIST_DIR}/run_identity.cmake")
  set_tests_properties(gxm_build_identity_${name} PROPERTIES PASS_REGULAR_EXPRESSION "${pass}")
  if(ARGC GREATER 2)
    set_tests_properties(gxm_build_identity_${name} PROPERTIES FAIL_REGULAR_EXPRESSION "${ARGV2}")
  endif()
endfunction()

# Configuring twice gives the same digest and the same header bytes.
identity_case(stable "stable digest=[0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f]" "CMake Error")
# Touching any one listed emitter file changes the digest, and restoring it brings the digest back.
identity_case(touch "touch ok files=[1-9][0-9]*" "CMake Error")
# The header holds the bank format, the fast-vertex-lowering value and the Cg options mask.
identity_case(header "header ok bank=2 lowering=0/1 mask=0/6" "CMake Error")
# The NV2A decoder and the draw types' numbering shape every NV2A program's Cg and every key's meaning, so they are listed.
identity_case(decoder "decoder ok" "CMake Error")
# A listed source that does not exist stops the configure, naming the file.
identity_case(missing "listed emitter source is missing")
