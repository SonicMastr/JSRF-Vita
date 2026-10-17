# The libgxm recording shim (plan Task 25, spec M17): the M17 Vita core's libgxm, SceDisplay, sysmem and sysmodule calls,
# built on a desktop against headers that declare the SDK's subset (shim/psp2/) and a recorder that stands in for the
# libraries (gxm_shim*.cpp). Configure, build and run it on its own, like the other tests/cmake projects:
#   cmake -S tests/cmake/vita_gxm -B <build> -G Ninja && cmake --build <build> && ctest --test-dir <build>
# With VitaSDK installed (WSL), ctest also runs vita_gxm_sdk_agreement, which compares shim/psp2/ with the SDK's headers.
#
# Adding the code under test (plan Tasks 26-31):
#   1. Add its .cpp files to `renderer_sources` below (replacing empty_renderer.cpp when Task 26 lands), by absolute path,
#      for example "${repo}/libs/rhi/src/gxm/m17/vita/device_vita.cpp". They include <psp2/gxm.h> and the like, which
#      resolve to the shim, and call libgxm normally; the shim records every call.
#   2. Add the include directories those files need to `renderer_include_dirs`, and any portable library they use
#      (rhi_gxm_m17 sources, for example) the same way as sources. Keep the shim's directory first on the include path.
#   3. Write the task's tests with GXM_TEST (gxm_test.h) in run_tests.cpp, or in a new file listed in `extra_test_sources`.
#      A test starts with shim_reset(), drives the code, and asserts on shim_calls(), shim_violations() and the
#      simulated GPU (shim_complete_fragment, shim_fail). gxm_test_session.h brings up the objects around the code.
#   4. If the code uses a libgxm, SceDisplay or sysmem function the shim lacks, add it to shim_api.txt, run
#      generate_shim.py and check_sdk_agreement.py in WSL, and commit the regenerated files.
cmake_minimum_required(VERSION 3.28)
project(vita_gxm_shim LANGUAGES CXX)
enable_testing()
get_filename_component(repo "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

# ---- the code under test ----------------------------------------------------------------------------------------------
set(renderer_sources "${CMAKE_CURRENT_LIST_DIR}/empty_renderer.cpp")
set(renderer_include_dirs "${CMAKE_CURRENT_LIST_DIR}")
set(extra_test_sources)
include("${CMAKE_CURRENT_LIST_DIR}/m17_device.cmake")   # plan Tasks 26 and 27
include("${CMAKE_CURRENT_LIST_DIR}/scene_tests.cmake")   # plan Task 29
include("${CMAKE_CURRENT_LIST_DIR}/t30_draws.cmake")   # plan Task 30: the program cache and the draw emitter
list(REMOVE_DUPLICATES renderer_sources)   # tasks that share portable sources each list them

# ---- the shim ---------------------------------------------------------------------------------------------------------
set(shim_sources
  gxm_shim_core.cpp
  gxm_shim_gxm.cpp
  gxm_shim_memory.cpp
  gxm_shim_programs.cpp
  gxm_shim_texture.cpp
  gxm_shim_wrappers.cpp)

find_package(Threads REQUIRED)
add_executable(vita_gxm_shim_tests run_tests.cpp ${shim_sources} ${renderer_sources} ${extra_test_sources})
target_compile_features(vita_gxm_shim_tests PRIVATE cxx_std_17)
# The shim directory comes first: <psp2/gxm.h> and friends are the shim's, never a real SDK's.
target_include_directories(vita_gxm_shim_tests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/shim" ${renderer_include_dirs})
target_link_libraries(vita_gxm_shim_tests PRIVATE Threads::Threads)
if(MSVC)
  target_compile_options(vita_gxm_shim_tests PRIVATE /W4 /WX)
else()
  target_compile_options(vita_gxm_shim_tests PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME vita_gxm_shim COMMAND vita_gxm_shim_tests)

# ---- agreement with the installed VitaSDK ------------------------------------------------------------------------------
# Only where VitaSDK is installed (WSL, a Vita build machine); the desktop Windows build skips it.
find_program(vita_gxx arm-vita-eabi-g++ HINTS "$ENV{VITASDK}/bin" /usr/local/vitasdk/bin NO_DEFAULT_PATH)
find_package(Python3 COMPONENTS Interpreter QUIET)
if(vita_gxx AND Python3_Interpreter_FOUND)
  get_filename_component(vita_sdk_bin "${vita_gxx}" DIRECTORY)
  get_filename_component(vita_sdk "${vita_sdk_bin}" DIRECTORY)
  add_test(NAME vita_gxm_sdk_agreement
    COMMAND "${CMAKE_COMMAND}" -E env PYTHONDONTWRITEBYTECODE=1
            "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/check_sdk_agreement.py" --sdk "${vita_sdk}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}")
else()
  message(STATUS "VitaSDK not found: vita_gxm_sdk_agreement is not registered")
endif()
