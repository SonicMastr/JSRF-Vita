#include "patch/policy.h"

namespace host::patch {

XdkOutcome decide_xdk(const symbols::XdkSym& x, const std::string& section, const Registry& registry) {
    if (!x.redirect) return XdkOutcome::Untouched;
    if (registry.xdk(x.name)) return XdkOutcome::Registered;
    if (x.library == "XAPILIB" && section != kXppSection) return XdkOutcome::Native;
    return XdkOutcome::Trapped;
}

std::vector<XdkDecision> plan_xdk(const symbols::SymbolDb& syms, const Registry& registry) {
    std::vector<XdkDecision> plan;
    plan.reserve(syms.xdk().size());
    for (const symbols::XdkSym& x : syms.xdk()) {
        const symbols::FunctionSym* f = syms.function_containing(x.address);
        plan.push_back({&x, decide_xdk(x, f ? f->section : std::string(), registry)});
    }
    return plan;
}

std::set<uint32_t> patched_functions(const std::vector<XdkDecision>& plan) {
    std::set<uint32_t> out;
    for (const XdkDecision& d : plan) {
        if (d.outcome == XdkOutcome::Registered || d.outcome == XdkOutcome::Trapped) out.insert(d.sym->address);
    }
    return out;
}

}  // namespace host::patch
