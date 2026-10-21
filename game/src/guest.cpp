#include "game/guest.h"

#include <cstdint>
#include <cstring>

#include "game/kernel.h"

namespace game::guest {
namespace {

const Services* g_services = nullptr;

Returned simple(xmem::GuestAddr target, Convention convention, uint32_t ecx, uint32_t edx,
                std::initializer_list<uint32_t> args, std::initializer_list<Scratch> scratch) {
    Call c;
    c.target = target;
    c.convention = convention;
    c.ecx = ecx;
    c.edx = edx;
    c.args = args.begin();
    c.count = uint32_t(args.size());
    c.scratch = scratch.begin();
    c.scratch_count = uint32_t(scratch.size());
    return call(c);
}

}  // namespace

void set_services(const Services* services) {
    g_services = services;
}

const Services* services() {
    return g_services;
}

Returned call(const Call& c) {
    if (!g_services || !g_services->call)
        game::unreachable("guest call service is not installed (spec M20-D2)");
    if (c.scratch_count == 0) return g_services->call(c);

    // Out-parameter buffers: reserve each one in guest memory, put the caller's bytes in, point the argument at it,
    // call, and copy the callee's bytes back. Plain locals and no destructors: on the hybrid host a function that
    // holds an object with one registers an exception record at fs:[0], which the game's own code reads (AGENTS
    // "Recompiling game code", "No exception records near guest code").
    if (!g_services->scratch_reserve || !g_services->scratch_release)
        game::unreachable("guest call service has no scratch blocks (spec M20-D2)");
    if (c.count > kMaxCallArgs || c.scratch_count > kMaxCallScratch)
        game::unreachable("guest call with too many arguments or scratch buffers (spec M20-D2)");
    uint32_t patched[kMaxCallArgs];
    std::memcpy(patched, c.args, c.count * sizeof(uint32_t));
    xmem::GuestAddr block[kMaxCallScratch];
    uint32_t cookie[kMaxCallScratch];
    for (uint32_t i = 0; i < c.scratch_count; ++i) {
        const Scratch& s = c.scratch[i];
        if (s.arg >= c.count) game::unreachable("guest call scratch names an argument it does not have");
        block[i] = g_services->scratch_reserve(s.bytes, &cookie[i]);
        std::memcpy(xmem::host<uint8_t>(block[i]), s.data, s.bytes);
        patched[s.arg] = block[i];
    }
    Call inner = c;
    inner.args = patched;
    inner.scratch = nullptr;
    inner.scratch_count = 0;
    const Returned r = g_services->call(inner);
    for (uint32_t i = c.scratch_count; i-- > 0;) {
        std::memcpy(c.scratch[i].data, xmem::host<uint8_t>(block[i]), c.scratch[i].bytes);
        g_services->scratch_release(cookie[i]);
    }
    return r;
}

xmem::GuestAddr virtual_target(xmem::GuestAddr self, uint32_t slot) {
    uint32_t vtable = 0, target = 0;
    std::memcpy(&vtable, xmem::host<uint8_t>(self), 4);
    std::memcpy(&target, xmem::host<uint8_t>(vtable + slot), 4);
    return target;
}

uint32_t thiscall(xmem::GuestAddr target, xmem::GuestAddr self, std::initializer_list<uint32_t> args,
                  std::initializer_list<Scratch> scratch) {
    return simple(target, Convention::Thiscall, self, 0, args, scratch).eax;
}

uint32_t call_stdcall(xmem::GuestAddr target, std::initializer_list<uint32_t> args,
                      std::initializer_list<Scratch> scratch) {
    return simple(target, Convention::Stdcall, 0, 0, args, scratch).eax;
}

uint32_t call_cdecl(xmem::GuestAddr target, std::initializer_list<uint32_t> args,
                    std::initializer_list<Scratch> scratch) {
    return simple(target, Convention::Cdecl, 0, 0, args, scratch).eax;
}

uint32_t call_fastcall(xmem::GuestAddr target, uint32_t ecx, uint32_t edx, std::initializer_list<uint32_t> args,
                       std::initializer_list<Scratch> scratch) {
    return simple(target, Convention::Fastcall, ecx, edx, args, scratch).eax;
}

}  // namespace game::guest
