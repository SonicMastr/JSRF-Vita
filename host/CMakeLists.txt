add_library(jsrf_host_core STATIC util/file.cpp xbe/xbe.cpp)
target_include_directories(jsrf_host_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(jsrf_host_core PUBLIC cxx_std_20)
target_link_libraries(jsrf_host_core PUBLIC xkrnl)

add_executable(jsrf main.cpp)
target_link_libraries(jsrf PRIVATE jsrf_host_core)
add_test(NAME host_runs COMMAND jsrf)
target_sources(jsrf_host_core PRIVATE patch/x86.cpp patch/exec_arena.cpp)
