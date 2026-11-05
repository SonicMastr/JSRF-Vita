#pragma once
// One XDK function a library replaces, named as in symbols/xdk.csv (spec M2 §3.3, plan ruling P1). The host registers
// each row; the registry checks `conv` against xdk.csv's callconv column before it patches the function.
#include "xkrnl/adapter.h"
#include "xkrnl/exports.h"

namespace xkrnl {

// Spec M26-D2: how a D3D row runs with the Direct3D front on its own core (--d3d-front deferred or thread).
enum class FrontClass : uint8_t {
    None,     // not a D3D row: `front` is null
    Sync,     // the log drained, then the row on the game thread
    Game,     // the row on the game thread at the call
    Logged,   // the row's guest writes at the call, the call itself into the log
};

// `native` is the function's adapter, which a native host calls from translated code in place of the function's
// translation (spec M14-D7, D11), `shape` what a call of it pops, which the native host checks against the original's
// RET n, and `direct` the function called from dwords (spec M20-D3).
struct XdkReplacement {
    const char* name;
    const void* function;
    CallConv conv;
    NativeEntry native = nullptr;
    CallShape shape{};
    // Spec M20-D3: the function called from dwords, which decompiled code reaches through the guest-call registry.
    WordInvoker direct = nullptr;
    // Spec M26-D2: the adapter the native host installs in place of `native` when the D3D front has its own core, and
    // what it does (null and None for every row that is not D3D's).
    NativeEntry front = nullptr;
    WordInvoker front_direct = nullptr;   // the same as a word invoker, for the guest-call registry
    FrontClass front_class = FrontClass::None;
};

// The row for `F` under convention `C`, with its adapter. On 32-bit x86 the adapter also checks that C is the
// convention F's type carries.
template <auto F, CallConv C>
XdkReplacement xdk_row(const char* name) {
    return XdkReplacement{name, reinterpret_cast<const void*>(F), C, adapter<F, C>(), call_shape<F, C>(),
                          word_invoker<F, C>()};
}

}  // namespace xkrnl
