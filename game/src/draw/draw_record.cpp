// The renderer's record draw, 0x00159650 (draw.h). Ghidra/disassembly 0x00159650..0x001596AC.
#include "draw/draw.h"

#include "game/global.h"
#include "game/guest.h"

namespace game::draw {

uint32_t draw_record(xmem::GuestAddr /*self*/, xmem::GuestAddr record, uint32_t a, uint32_t b) {
    // 0x00159650..0x0015965D: MOV EAX,[0x00265110]; MOV ECX,[EAX]; PUSH -1; PUSH 6; PUSH EAX; CALL [ECX+0x6C].
    const xmem::GuestAddr device = global<xmem::GuestAddr>(kRenderDevice);
    guest::call_stdcall(guest::virtual_target(device, 0x6C), {device, 6, 0xFFFFFFFFu});
    // 0x00159660..0x00159668: the record's flag (TEST BYTE [EAX+0x10],1) and object, read after that call and before
    // the object's.
    const bool alternate = (*xmem::host<uint8_t>(record + 0x10) & 1) != 0;
    const xmem::GuestAddr object = *xmem::host<xmem::GuestAddr>(record);
    // 0x0015966D..0x00159677 (and 0x0015968E..0x00159698): +0x24, then +0x20 with 0; each reads the vtable again.
    guest::call_stdcall(guest::virtual_target(object, 0x24), {object});
    guest::call_stdcall(guest::virtual_target(object, 0x20), {object, 0});
    // 0x0015967A..0x00159687: +0x5C(a, b), or 0x0015969B..0x001596A8: +0x3C(a, b). Its EAX is the result.
    return guest::call_stdcall(guest::virtual_target(object, alternate ? 0x5C : 0x3C), {object, a, b});
}

}  // namespace game::draw
