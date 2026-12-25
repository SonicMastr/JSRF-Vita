// Where the shader bank is: the file that --bank names, or the one in the program's own package (build/package.py), so
// that a program and its bank are always of one build.
#pragma once

#include <stdlib.h>

namespace jet2::gxm {

inline const char* bank_place() {
    const char* named = getenv("JET2_BANK");   // --bank (host/platform_main.cpp)
    return named ? named : "app0:bank.jet2gxm";
}

}  // namespace jet2::gxm
