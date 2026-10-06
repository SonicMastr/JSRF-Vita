#include "patch/policy.h"

namespace host::patch {

XdkOutcome decide_xdk(const symbols::XdkSym& x, const std::string& section, const Registry& registry) {
    if (!x.redirect) return XdkOutcome::Untouched;
    if (registry.xdk(x.name)) return XdkOutcome::Registered;
    if (x.library == "XAPILIB" && section != kXppSection) return XdkOutcome::Native;
    return XdkOutcome::Trapped;
}

bool runs_original(XdkOutcome outcome) {
    return outcome == XdkOutcome::Untouched || outcome == XdkOutcome::Native;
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

std::vector<std::string> unused_xdk_registrations(const std::vector<XdkDecision>& plan, const Registry& registry) {
    std::set<std::string> replaced;
    for (const XdkDecision& d : plan) {
        if (d.outcome == XdkOutcome::Registered) replaced.insert(d.sym->name);
    }
    std::vector<std::string> unused;
    for (const std::string& name : registry.xdk_names()) {
        if (!replaced.count(name)) unused.push_back(name);
    }
    return unused;
}

}  // namespace host::patch
