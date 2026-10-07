#pragma once
// One XDK function a library replaces, named as in symbols/xdk.csv (spec M2 §3.3, plan ruling P1). The host registers
// each row; the registry checks `conv` against xdk.csv's callconv column before it patches the function.
#include "xkrnl/adapter.h"
#include "xkrnl/exports.h"

namespace xkrnl {

// `native` is the function's adapter, which a native host calls from translated code in place of the function's
// translation (spec M14-D7, D11), and `shape` what a call of it pops, which the native host checks against the
// original's RET n.
struct XdkReplacement {
    const char* name;
    const void* function;
    CallConv conv;
    NativeEntry native = nullptr;
    CallShape shape{};
};

// The row for `F` under convention `C`, with its adapter. On 32-bit x86 the adapter also checks that C is the
// convention F's type carries.
template <auto F, CallConv C>
XdkReplacement xdk_row(const char* name) {
    return XdkReplacement{name, reinterpret_cast<const void*>(F), C, adapter<F, C>(), call_shape<F, C>()};
}

}  // namespace xkrnl
