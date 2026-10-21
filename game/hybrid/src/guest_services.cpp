#include "game/hybrid/guest_services.h"

#include <xkrnl/kernel.h>

#include <cstdint>

#include "game/guest.h"
#include "game/kernel.h"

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

// Scratch blocks (guest::Scratch): the hybrid host's guest address is the host address (the XBE is loaded at its own
// base, so xmem's base is 0 and a 32-bit process holds every pointer as a guest address), so a block can be any host
// memory. Each thread keeps a small stack of them; the cookie is the use before the block.
constexpr uint32_t kScratchBytes = 1024;
alignas(16) thread_local uint8_t t_scratch[kScratchBytes];
thread_local uint32_t t_scratch_used = 0;

xmem::GuestAddr scratch_reserve(uint32_t bytes, uint32_t* cookie) {
    *cookie = t_scratch_used;
    const uint32_t start = (t_scratch_used + 15) & ~15u;
    if (start + bytes > kScratchBytes) game::unreachable("scratch blocks of a guest call overflow their stack");
    t_scratch_used = start + bytes;
    return xmem::GuestAddr(reinterpret_cast<uintptr_t>(t_scratch + start));
}

void scratch_release(uint32_t cookie) {
    t_scratch_used = cookie;
}

const guest::Services kServices{&call, &scratch_reserve, &scratch_release};

}  // namespace

void install_guest_services() {
    guest::set_services(&kServices);
}

}  // namespace game::hybrid
