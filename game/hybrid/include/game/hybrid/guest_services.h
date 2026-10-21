#pragma once
// The hybrid host's guest-call service (spec M20-D2): game::guest's table filled with a call through
// xkrnl::call_guest_regs, which runs the original x86 code at the target, or the replacement patched over it, on the
// guest stack (switching to it in deterministic mode, spec M4b-D13). The host calls install_guest_services() at boot,
// with the kernel services, before guest code runs.

namespace game::hybrid {

void install_guest_services();

}  // namespace game::hybrid
