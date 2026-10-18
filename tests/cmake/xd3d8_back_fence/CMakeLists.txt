# The include fence of xd3d8_back (spec M18-D4.1, plan Task T2.1): libs/xd3d8/back/src/include_fence.cpp must compile
# with the back's own include path, and must stop the build, with its message, when any header that would give the back
# guest memory, the kernel or the front's state is reachable. The repository's tests/CMakeLists.txt builds each target
# here through ctest --build-and-test (the ctests xd3d8_back_fence_*); on its own:
#   cmake -S tests/cmake/xd3d8_back_fence -B <build> -G Ninja && cmake --build <build> --target fence_<case>
cmake_minimum_required(VERSION 3.28)
project(xd3d8_back_fence LANGUAGES CXX)
get_filename_component(repo "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(fence "${repo}/libs/xd3d8/back/src/include_fence.cpp")
# The back's include path: its own headers and those of the libraries it may use.
set(back_include
  "${repo}/libs/xd3d8/back/include" "${repo}/libs/xd3d8/back/src" "${repo}/libs/rhi/include"
  "${repo}/libs/xshader/include" "${repo}/libs/xplat/include")

# fence_<case>(<planted directory>...): the fence compiled with the back's path plus the planted directories. "clean"
# plants nothing and must build; every other case must fail with the fence's #error.
function(fence_case name)
  add_library(fence_${name} OBJECT EXCLUDE_FROM_ALL "${fence}")
  target_include_directories(fence_${name} PRIVATE ${back_include} ${ARGN})
  target_compile_features(fence_${name} PRIVATE cxx_std_17)
endfunction()

fence_case(clean)
fence_case(xmem "${repo}/libs/xmem/include")              # guest memory
fence_case(xkrnl "${repo}/libs/xkrnl/include")            # the kernel and its log
fence_case(front_include "${repo}/libs/xd3d8/include")    # the front's entry points, over guest memory
fence_case(front_src "${repo}/libs/xd3d8/src")            # the shadows and the device
