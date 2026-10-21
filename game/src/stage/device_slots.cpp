// The device slot helpers (device_slots.h).
#include "stage/device_slots.h"

#include "crt/malloc.h"
#include "game/global.h"
#include "game/guest.h"

namespace game::stage {
namespace {

uint32_t& count_of(uint32_t slot) {
    return *xmem::host<uint32_t>(kSlotCounts + slot * 4);
}

}  // namespace

// 0x0006EA90..0x0006EAD2.
uint32_t acquire_slot(uint32_t argument) {
    uint32_t free_slot = 0;
    while (free_slot < kSlotCount && count_of(free_slot) != 0) ++free_slot;
    if (free_slot >= kSlotCount) return 0xFFFFFFFFu;   // OR EAX,-1
    const GuestAddr wrapper = global<GuestAddr>(0x00251D6C);
    const uint32_t slot = guest::call_stdcall(guest::virtual_target(wrapper, 0x40), {wrapper, free_slot, argument, 0});
    if (int32_t(slot) < 0) return 0xFFFFFFFFu;
    ++count_of(slot);   // the device's result indexes the counts, with no bound
    return slot;
}

// 0x0006EAE0..0x0006EB1C.
void release_slot(uint32_t slot) {
    if (slot >= kSlotCount) return;
    if (count_of(slot) == 0) return;   // TEST EAX,EAX; JBE
    const uint32_t remaining = count_of(slot) - 1;
    count_of(slot) = remaining;
    if (int32_t(remaining) > 0) return;
    const GuestAddr wrapper = global<GuestAddr>(0x00251D6C);
    guest::call_stdcall(guest::virtual_target(wrapper, 0x44), {wrapper, slot});
    count_of(slot) = 0;
}

// 0x0006EBB0..0x0006EBD9.
GuestAddr aligned_malloc(uint32_t size) {
    const GuestAddr block = crt::malloc(size + 0x14);
    if (block == 0) return 0;
    const GuestAddr aligned = (block + 0x13) & ~0xFu;
    *xmem::host<GuestAddr>(aligned - 4) = block;
    return aligned;
}

// 0x0006EBE0..0x0006EBEE.
void aligned_free(GuestAddr block) {
    crt::free(*xmem::host<GuestAddr>(block - 4));
}

// 0x0006E970..0x0006EA35.
void relocate_block(GuestAddr header, GuestAddr base) {
    auto dword = [](GuestAddr address) -> uint32_t& { return *xmem::host<uint32_t>(address); };
    for (uint32_t i = 0; i < dword(header + 4); ++i) {   // the count read again after each record
        const GuestAddr record = base + i * 0x80;
        if (dword(record) != 0) {
            const GuestAddr target = dword(record) + base;
            dword(record) = target;
            const uint32_t first = dword(target), second = dword(target + 0x10);
            dword(target) = first + base;
            dword(target + 0x10) = second + base;
        }
        if (dword(record + 4) != 0) dword(record + 4) += base;
        if (dword(record + 0x60) != 0) dword(record + 0x60) += base;
        if (dword(record + 0x64) != 0) dword(record + 0x64) += base;
        if (dword(record + 0x70) == 0) continue;
        dword(record + 0x70) += base;
        for (uint32_t j = 0; j < dword(record + 0x74); ++j) {
            uint32_t& entry = dword(dword(record + 0x70) + j * 0x20 + 0x1C);
            if (entry == 0xFFFFFFFFu) entry = 0;
            else if (entry == 0xCDCDCDCDu) entry = 0;
            else if (entry != 0) entry += base;
        }
    }
}

// 0x0006E950..0x0006E96C.
GuestAddr destroy_1cc620(GuestAddr self, uint32_t flags) {
    *xmem::host<uint32_t>(self) = kClass1CC620Vtable;
    if (flags & 1) crt::free(self);
    return self;
}

}  // namespace game::stage
