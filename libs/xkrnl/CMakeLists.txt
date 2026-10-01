add_library(xkrnl STATIC src/exports.cpp)
target_include_directories(xkrnl PUBLIC include)
target_compile_features(xkrnl PUBLIC cxx_std_17)
