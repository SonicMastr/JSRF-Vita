#include "patch/registry.h"

namespace host::patch {

const char* callconv_name(xkrnl::CallConv conv) {
    switch (conv) {
        case xkrnl::CallConv::Stdcall: return "stdcall";
        case xkrnl::CallConv::Fastcall: return "fastcall";
        case xkrnl::CallConv::Cdecl: return "cdecl";
        case xkrnl::CallConv::Thiscall: return "thiscall";
        case xkrnl::CallConv::None: return "none";
    }
    return "none";
}

bool Registry::add_kernel(uint32_t ordinal, const void* function, xkrnl::CallConv conv, std::string& err) {
    const xkrnl::KernelExport* e = xkrnl::find_kernel_export(ordinal);
    if (!e || e->kind != xkrnl::ExportKind::Function) {
        err = "kernel ordinal " + std::to_string(ordinal) + " is not a function JSRF imports";
        return false;
    }
    if (kernel_.count(ordinal)) {
        err = std::string("kernel function ") + e->name + " is already registered";
        return false;
    }
    // The thunk slot is called with the export's convention, so the implementation must use the same one.
    if (conv != e->conv) {
        err = std::string("kernel function ") + e->name + " is " + callconv_name(e->conv) + ", the implementation is " +
              callconv_name(conv);
        return false;
    }
    kernel_[ordinal] = Replacement{e->name, uint32_t(reinterpret_cast<uintptr_t>(function)), conv};
    return true;
}

bool Registry::add_xdk(const std::string& name, const void* function, xkrnl::CallConv conv, std::string& err) {
    if (xdk_.count(name)) {
        err = "XDK function " + name + " is already registered";
        return false;
    }
    xdk_[name] = Replacement{name, uint32_t(reinterpret_cast<uintptr_t>(function)), conv};
    return true;
}

std::vector<std::string> Registry::xdk_names() const {
    std::vector<std::string> names;
    names.reserve(xdk_.size());
    for (const auto& entry : xdk_) names.push_back(entry.first);   // std::map iterates in sorted order
    return names;
}

const Replacement* Registry::kernel(uint32_t ordinal) const {
    const auto it = kernel_.find(ordinal);
    return it == kernel_.end() ? nullptr : &it->second;
}

const Replacement* Registry::xdk(const std::string& name) const {
    const auto it = xdk_.find(name);
    return it == xdk_.end() ? nullptr : &it->second;
}

}  // namespace host::patch
