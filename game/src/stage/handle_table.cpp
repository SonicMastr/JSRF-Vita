// The handle table (handle_table.h).
#include "stage/handle_table.h"

#include <cstring>

#include "crt/malloc.h"
#include "game/global.h"
#include "game/guest.h"
#include "xapi/virtual_memory.h"

namespace game::stage {
namespace {

constexpr GuestAddr kDeviceWrapperPointer = 0x00251D6C;

GuestAddr entry_address(uint32_t index) {
    return kEntryTable + index * kEntryBytes;
}

uint32_t entry_dword(uint32_t index, uint32_t offset) {
    return *xmem::host<uint32_t>(entry_address(index) + offset);
}

// A call of the device wrapper's slot `slot` (stdcall, the wrapper first), the wrapper read again for each.
void call_device(uint32_t slot, std::initializer_list<uint32_t> arguments) {
    const GuestAddr wrapper = global<GuestAddr>(kDeviceWrapperPointer);
    uint32_t words[8];
    uint32_t count = 0;
    words[count++] = wrapper;
    for (uint32_t a : arguments) words[count++] = a;
    guest::Call call;
    call.target = guest::virtual_target(wrapper, slot);
    call.convention = guest::Convention::Stdcall;
    call.args = words;
    call.count = count;
    guest::call(call);
}

}  // namespace

// 0x000694C0..0x000696A7.
HandleTable* build_handle_table(HandleTable* self) {
    // 0x000694C3..0x000694F4: VirtualAlloc(0, 0x17C, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE) (0x00145A2F), zeroed.
    self->block_bytes = kBlockBytes;
    const GuestAddr block = xapi::virtual_alloc(0, kBlockBytes, 0x3000, 4);
    self->block = block;
    std::memset(xmem::host<uint8_t>(block), 0, self->block_bytes);
    // 0x000694F6..0x00069539: the block is the entries' +0x14 dwords, in order.
    for (uint32_t e = 0; e < kEntryCount; ++e)
        *xmem::host<uint32_t>(self->block + e * 4) = entry_dword(e, kEntryValueOffset);
    // 0x0006953B..0x0006955B: count the entries whose first dword is 0, and give every entry its index at +0x18.
    uint32_t zero_entries = 0;
    for (uint32_t e = 0; e < kEntryCount; ++e) {
        if (entry_dword(e, 0) == 0) ++zero_entries;
        *xmem::host<uint32_t>(entry_address(e) + kEntryIndexOffset) = e;
    }
    // 0x0006955D..0x00069579: two arrays of that many dwords (the first at +0x14, the second at +0x18).
    self->start_count = zero_entries;
    self->starts = crt::malloc(zero_entries * 4);
    self->run_lengths = crt::malloc(zero_entries * 4);
    // 0x0006957C..0x000695E9: the addresses of the entries whose first dword is 0.
    uint32_t stored = 0;
    for (uint32_t e = 0; e < kEntryCount; ++e) {
        if (entry_dword(e, 0) == 0) *xmem::host<uint32_t>(self->starts + 4 * stored++) = entry_address(e);
    }
    // 0x000695EB..0x0006968E: the length of each run: the entries are counted, and at each zero entry but the first the
    // count so far is stored and restarted; the last count is stored after the loop. (The array has room for one length
    // per zero entry, so a table whose first entry is not zero writes one past it, as the original does.)
    uint32_t count = 0, runs = 0;
    for (uint32_t e = 0; e < kEntryCount; ++e) {
        if (entry_dword(e, 0) == 0 && e != 0) {
            *xmem::host<uint32_t>(self->run_lengths + 4 * runs++) = count;
            count = 0;
        }
        ++count;
    }
    *xmem::host<uint32_t>(self->run_lengths + 4 * runs) = count;
    self->dword_0x08 = 0;
    self->dword_0x0C = 0;
    return self;
}

// 0x000696B0..0x00069A25.
void resolve_handles(HandleTable* self) {
    const GuestAddr base = xmem::guest(self);
    GuestAddr slot_x = base + 0x450;   // [ESP+0x10], four bytes a round
    GuestAddr slot_y = base + 0x3C0;   // EBX, four bytes a step
    uint32_t offset_y = 0;             // EDI, four bytes a step
    uint32_t offset_x = 0;             // ESI, four bytes a round
    // 0x000696D0..0x0006980A: four rounds of nine steps (each three calls of slot 0xDC) and four closing calls.
    while (offset_y < 0x90) {
        for (uint32_t step = 0; step < 9; ++step) {
            call_device(0xDC, {global<uint32_t>(0x0020C39C + offset_x), global<uint32_t>(0x0020C598 + offset_y), 1, slot_y - 0xE8});
            call_device(0xDC, {global<uint32_t>(0x0020C3BC + offset_x), global<uint32_t>(0x0020C508 + offset_y), 1, slot_y});
            call_device(0xDC, {global<uint32_t>(0x0020C3CC + offset_x), global<uint32_t>(0x0020C478 + offset_y), 1, slot_y + 0xA0});
            slot_y += 4;
            offset_y += 4;
        }
        call_device(0xDC, {global<uint32_t>(0x0020C39C + offset_x), global<uint32_t>(0x0020C468 + offset_x), 1, slot_x - 0xE8});
        call_device(0xDC, {global<uint32_t>(0x0020C3BC + offset_x), global<uint32_t>(0x0020C458 + offset_x), 1, slot_x});
        call_device(0xDC, {global<uint32_t>(0x0020C3CC + offset_x), global<uint32_t>(0x0020C458 + offset_x), 1, slot_x + 0xA0});
        call_device(0xDC, {0x1116, global<uint32_t>(0x0020C448 + offset_x), 1, slot_x + 0xB0});
        slot_x += 4;
        offset_x += 4;
    }
    // 0x00069810..0x00069874: two rounds of nine calls into +0x378.
    GuestAddr table_b = 0x0020C400, table_a = 0x0020C3AC, destination = base + 0x378;
    for (uint32_t round = 0; round < 2; ++round) {
        for (uint32_t step = 0; step < 9; ++step) {
            call_device(0xDC, {global<uint32_t>(table_a), global<uint32_t>(table_b), 1, destination});
            destination += 4;
            table_b += 4;
        }
        table_a += 4;
    }
    // 0x00069876..0x000698A6: nine calls of id 0x112 into +0x520.
    for (uint32_t i = 0; i < 9; ++i)
        call_device(0xDC, {0x112, global<uint32_t>(0x0020C3DC + i * 4), 1, base + 0x520 + i * 4});
    // 0x000698A8..0x00069A1E: two more of slot 0xDC and eleven of slot 0xE0.
    call_device(0xDC, {0x1206, 0x00201B00, 1, base + 0x544});
    call_device(0xDC, {0x112, 0x0020B7E0, 1, base + 0x548});
    static constexpr uint32_t kSlotE0Ids[11] = {0x0020B8F8, 0x0020B9F0, 0x0020BAE8, 0x0020BBE0, 0x0020BCD8, 0x0020BDD0,
                                                0x0020BEC8, 0x0020BFC0, 0x0020C0B8, 0x0020C1B0, 0x0020C2A8};
    for (uint32_t i = 0; i < 11; ++i) call_device(0xE0, {kSlotE0Ids[i], 1, base + 0x54C + i * 4});
}

}  // namespace game::stage
