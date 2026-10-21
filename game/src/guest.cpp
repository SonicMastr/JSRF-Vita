#include "game/guest.h"

#include <cstdint>
#include <cstring>

#include "game/kernel.h"

namespace game::guest {
namespace {

const Services* g_services = nullptr;

Returned simple(xmem::GuestAddr target, Convention convention, uint32_t ecx, uint32_t edx,
                std::initializer_list<uint32_t> args) {
    Call c;
    c.target = target;
    c.convention = convention;
    c.ecx = ecx;
    c.edx = edx;
    c.args = args.begin();
    c.count = uint32_t(args.size());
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
    return g_services->call(c);
}

xmem::GuestAddr virtual_target(xmem::GuestAddr self, uint32_t slot) {
    uint32_t vtable = 0, target = 0;
    std::memcpy(&vtable, xmem::host<uint8_t>(self), 4);
    std::memcpy(&target, xmem::host<uint8_t>(vtable + slot), 4);
    return target;
}

uint32_t thiscall(xmem::GuestAddr target, xmem::GuestAddr self, std::initializer_list<uint32_t> args) {
    return simple(target, Convention::Thiscall, self, 0, args).eax;
}

uint32_t call_stdcall(xmem::GuestAddr target, std::initializer_list<uint32_t> args) {
    return simple(target, Convention::Stdcall, 0, 0, args).eax;
}

uint32_t call_cdecl(xmem::GuestAddr target, std::initializer_list<uint32_t> args) {
    return simple(target, Convention::Cdecl, 0, 0, args).eax;
}

uint32_t call_fastcall(xmem::GuestAddr target, uint32_t ecx, uint32_t edx, std::initializer_list<uint32_t> args) {
    return simple(target, Convention::Fastcall, ecx, edx, args).eax;
}

}  // namespace game::guest
