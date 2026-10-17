# The Vita upload completion (libs/rhi/src/gles2/vita_upload_completion.cpp) built on a desktop against a vitaGL.h
# shim (shim/vitaGL.h) and a fake vitaGL (fake_vitagl.cpp), with the real direct uploader and texture store. Configure,
# build and run it on its own, like the other tests/cmake projects:
#   cmake -S tests/cmake/vita_upload_completion -B <build> -G Ninja && cmake --build <build> && ctest --test-dir <build>
cmake_minimum_required(VERSION 3.28)
project(vita_upload_completion_regression LANGUAGES CXX)
enable_testing()
get_filename_component(repo "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(rhi_source "${repo}/libs/rhi/src")
add_executable(vita_upload_completion_regression test_completion.cpp fake_vitagl.cpp
  "${rhi_source}/gles2/vita_upload_completion.cpp"
  "${rhi_source}/gles2/vita_compressed_uploader.cpp"
  "${rhi_source}/gles2/texture_store.cpp"
  "${rhi_source}/gles2/gl_formats.cpp"
  "${rhi_source}/gles2/opaque_alpha.cpp"
  "${rhi_source}/draw_types.cpp")
target_compile_features(vita_upload_completion_regression PRIVATE cxx_std_17)
# Only vita_upload_completion.cpp and fake_vitagl.cpp include <vitaGL.h>, which the shim provides.
target_include_directories(vita_upload_completion_regression PRIVATE
  "${CMAKE_CURRENT_LIST_DIR}" "${CMAKE_CURRENT_LIST_DIR}/shim" "${rhi_source}" "${repo}/libs/rhi/include"
  "${repo}/libs/xshader/include")
if(MSVC)
  target_compile_options(vita_upload_completion_regression PRIVATE /W4 /WX)
else()
  target_compile_options(vita_upload_completion_regression PRIVATE -Wall -Wextra -Werror -pedantic)
endif()
add_test(NAME vita_upload_completion COMMAND vita_upload_completion_regression)
