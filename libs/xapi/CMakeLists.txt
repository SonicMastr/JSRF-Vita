# XAPI replacements (spec M2 §5, M4a §4.1): the XPP input and memory-unit functions, and QueryPerformanceCounter; the
# rest of XAPI runs natively (M2-D1).
add_library(xapi STATIC src/time.cpp src/xpp.cpp src/input.cpp)
target_include_directories(xapi PUBLIC include)
target_compile_features(xapi PUBLIC cxx_std_17)
target_link_libraries(xapi PUBLIC xkrnl)
target_link_libraries(xapi PRIVATE xplat)
