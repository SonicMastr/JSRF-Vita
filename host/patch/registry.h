#pragma once
// The replacement registry (spec M2 §3.3): host functions that stand in for kernel exports or XDK functions.
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include <xkrnl/exports.h>

namespace host::patch {

struct Replacement {
    std::string name;      // the export name (kernel) or the xdk.csv name (XDK), for logs and errors
    uint32_t target = 0;   // address of the host implementation
    xkrnl::CallConv conv = xkrnl::CallConv::None;
};

// "stdcall", "fastcall" or "cdecl": the spelling xdk.csv's callconv column uses for these conventions
// (tools/ghidra/ExportSymbols.java, callconv(), which also emits "thiscall" and "unknown"). "none" is returned only
// for CallConv::None, which never matches a CSV row.
const char* callconv_name(xkrnl::CallConv conv);

class Registry {
public:
    // Fails if the ordinal is not a function JSRF imports, is already registered, or `conv` differs from the
    // export table's convention for it (libs/xkrnl/src/exports.cpp).
    bool add_kernel(uint32_t ordinal, const void* function, xkrnl::CallConv conv, std::string& err);
    // Fails if the name is already registered. The convention is checked against xdk.csv when the patch is
    // applied (apply_xdk_plan), because only symbols/ records the one verified in Ghidra.
    bool add_xdk(const std::string& name, const void* function, xkrnl::CallConv conv, std::string& err);

    const Replacement* kernel(uint32_t ordinal) const;
    const Replacement* xdk(const std::string& name) const;
    size_t kernel_size() const { return kernel_.size(); }
    size_t xdk_size() const { return xdk_.size(); }
    // Every registered XDK function name, sorted.
    std::vector<std::string> xdk_names() const;
    // Deterministic mode (spec M4b-D13): replaces each target with route(target), the address of a stub that moves the
    // call onto the host stack. Kernel ordinals in `keep` stay direct (the SEH tail jumps, which must see the guest's
    // own stack). Call before any patch is applied.
    template <typename Route>
    void route_targets(Route route, const std::vector<uint32_t>& keep) {
        for (auto& [ordinal, r] : kernel_) {
            bool kept = false;
            for (uint32_t k : keep) kept = kept || k == ordinal;
            if (!kept) r.target = route(r.target);
        }
        for (auto& [name, r] : xdk_) r.target = route(r.target);
    }

private:
    std::map<uint32_t, Replacement> kernel_;
    std::map<std::string, Replacement> xdk_;
};

}  // namespace host::patch
