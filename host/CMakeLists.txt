add_executable(jsrf main.cpp)
target_compile_features(jsrf PRIVATE cxx_std_20)
add_test(NAME host_runs COMMAND jsrf)
