#pragma once
// The hybrid host's kernel services (spec M11-D2): game::kernel's table filled with xkrnl's implementations, the same
// functions the guest's kernel thunks reach, and with the game's own XAPI error stores. The host calls
// install_kernel_services() at boot, before any replacement is patched and before guest code runs.

namespace game::hybrid {

// `fatal` ends the process with the message (the host logs it and exits; it must not return).
void install_kernel_services(void (*fatal)(const char* message));

}  // namespace game::hybrid
