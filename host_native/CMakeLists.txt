# The native host (spec M14-D9). Its runtime runs the translated game with no x86 code: the guest-call hook, each guest
# thread's registers and the table of host functions translated code reaches by address (spec M14-D6, D7, D8). It is
# portable C++ and builds on every target; jsrf-native, the executable, comes with M14 Task 12.
add_library(native_runtime STATIC runtime/guest_calls.cpp runtime/guest_memory.cpp runtime/kernel_imports.cpp runtime/overrides.cpp)
target_include_directories(native_runtime PUBLIC runtime)
target_compile_features(native_runtime PUBLIC cxx_std_17)
target_link_libraries(native_runtime PUBLIC game xkrnl)
target_link_libraries(native_runtime PRIVATE xplat)
