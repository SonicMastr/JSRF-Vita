// Two virtual-dispatch loops of the render library's object classes (render.h): 0x0016B720 and 0x00169F50. Disassembly
// 0x0016B720-0x0016B7A1 and 0x00169F50-0x00169F91. Each virtual call reads the vtable at the call, after the previous
// call has returned, as the original does.
#include "game/global.h"
#include "game/guest.h"
#include "render/render.h"

namespace game::render {

namespace {

constexpr uint32_t kNotInitialized = 0x800401F0;   // CO_E_NOTINITIALIZED

// MOV EAX,[ESI]; PUSH args; CALL [EAX+slot]: the object is the first stack argument.
uint32_t call_slot(xmem::GuestAddr self, uint32_t slot, uint32_t first, uint32_t count) {
    const uint32_t args[2] = {self, first};
    guest::Call c;
    c.target = guest::virtual_target(self, slot);
    c.convention = guest::Convention::Stdcall;
    c.args = args;
    c.count = count;
    return guest::call(c).eax;
}

}  // namespace

uint32_t run_pending_calls(xmem::GuestAddr self) {
    if (global<uint32_t>(self + 0xC) == 0) return kNotInitialized;
    uint32_t result = 0;
    // 0x0016B72C-0x0016B73D: slot 0x1C with the address of +0x34, when +0x38 is set; the result is not kept.
    if (global<uint32_t>(self + 0x38) != 0) call_slot(self, 0x1C, self + 0x34, 2);
    // 0x0016B740-0x0016B756 and 0x0016B758-0x0016B76E: a word with its top bit set requests slot 0x28 / 0x2C with the
    // word's low 31 bits.
    const int32_t first = global<int32_t>(self + 0x24C);
    if (first < 0) result = call_slot(self, 0x28, uint32_t(first) & 0x7FFFFFFFu, 2);
    const int32_t second = global<int32_t>(self + 0x250);
    if (second < 0) result = call_slot(self, 0x2C, uint32_t(second) & 0x7FFFFFFFu, 2);
    // 0x0016B770-0x0016B78F: bit 0 of the byte +0x284, then the word +0x254: slot 0x5C returns the result.
    if ((global<uint8_t>(self + 0x284) & 1) != 0) {
        const int32_t third = global<int32_t>(self + 0x254);
        if (third < 0) return call_slot(self, 0x5C, uint32_t(third) & 0x7FFFFFFFu, 2);
    }
    return result;
}

uint32_t call_each_member(xmem::GuestAddr self) {
    if (global<uint32_t>(self + 0xC) == 0) return kNotInitialized;
    uint32_t result = 0;
    // 0x00169F5C-0x00169F84: the end is read before the loop and again after every member.
    xmem::GuestAddr cursor = global<xmem::GuestAddr>(self + 0x14);
    xmem::GuestAddr end = global<xmem::GuestAddr>(self + 0x18);
    while (cursor != end) {
        const xmem::GuestAddr member = global<xmem::GuestAddr>(cursor);
        if (member != 0) result = call_slot(member, 0x20, 0, 1);
        end = global<xmem::GuestAddr>(self + 0x18);
        cursor += 4;
    }
    return result;
}

}  // namespace game::render
