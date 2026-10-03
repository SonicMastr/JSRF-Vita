#pragma once
// One XDK function a library replaces, named as in symbols/xdk.csv (spec M2 §3.3, plan ruling P1). The host registers
// each row; the registry checks `conv` against xdk.csv's callconv column before it patches the function.
#include "xkrnl/exports.h"

namespace xkrnl {

struct XdkReplacement {
    const char* name;
    const void* function;
    CallConv conv;
};

}  // namespace xkrnl
