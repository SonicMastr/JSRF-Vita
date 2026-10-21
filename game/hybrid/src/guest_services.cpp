#include "game/hybrid/guest_services.h"

#include <xkrnl/kernel.h>

#include <cstdint>

#include "game/guest.h"

namespace game::hybrid {
namespace {

guest::Returned call(const guest::Call& k) {
    xkrnl::GuestRegs in;
    in.ecx = k.ecx;
    in.edx = k.edx;
    in.float_return = k.result == guest::ResultKind::Float ? 1 : 0;
    // The guest address is the code's address on the hybrid host: the XBE is loaded at its own base (spec §3.2).
    const void* target = reinterpret_cast<const void*>(uintptr_t(k.target));
    const xkrnl::GuestRegs out = xkrnl::call_guest_regs(target, k.args, k.count, in);
    return guest::Returned{out.eax, out.edx, out.st0};
}

const guest::Services kServices{&call};

}  // namespace

void install_guest_services() {
    guest::set_services(&kServices);
}

}  // namespace game::hybrid
