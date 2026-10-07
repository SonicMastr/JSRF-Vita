#include "patch/xdk_policy.h"

namespace host::patch {

XdkOutcome decide_xdk(const symbols::XdkSym& x, const std::string& section, bool registered) {
    if (!x.redirect) return XdkOutcome::Untouched;
    if (registered) return XdkOutcome::Registered;
    if (x.library == "XAPILIB" && section != kXppSection) return XdkOutcome::Native;
    return XdkOutcome::Trapped;
}

bool runs_original(XdkOutcome outcome) {
    return outcome == XdkOutcome::Untouched || outcome == XdkOutcome::Native;
}

}  // namespace host::patch
