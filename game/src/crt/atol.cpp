// The CRT's _atol and isspace (spec M12-D11).
#include "crt/atol.h"

#include "game/global.h"
#include "game/kernel.h"

namespace game::crt {

// 0x0017F0B7. With __mb_cur_max above 1 the original asks _isctype (0x0017FC64) instead; the game's is 1 for good.
// MOVZX EAX, byte ptr [ECX + EAX*2]: the low byte of c's 2-byte entry.
uint32_t is_space(uint32_t c) {
    if (c > 0xFF) return 0;
    if (int32_t(global<uint32_t>(kMbCurMax)) > 1)
        unreachable("isspace: a multibyte locale (__mb_cur_max 0x0022F150 is 1, and nothing writes it)");
    return global<uint8_t>(global<xmem::GuestAddr>(kCtypeTable) + c * 2) & 8u;
}

// 0x0017C6EB. The digit test compares the zero-extended byte with '0' and '9' (CMP ECX,0x30; JL / CMP ECX,0x39; JG).
// LEA EAX,[EAX+EAX*4]; LEA EAX,[ECX+EAX*2] is total * 10 + digit, wrapping in 32 bits; a '-' sign is a NEG at the end.
int32_t atol_bytes(const uint8_t* text) {
    const uint8_t* p = text;
    while (is_space(*p) != 0) ++p;
    uint32_t c = *p++;
    const uint32_t sign = c;
    if (c == '-' || c == '+') c = *p++;
    uint32_t total = 0;
    while (c >= '0' && c <= '9') {
        total = total * 10 + (c - '0');
        c = *p++;
    }
    return int32_t(sign == '-' ? 0u - total : total);
}

// Guest memory is contiguous behind one base (xmem), so the string's bytes are host bytes in order.
int32_t atol(xmem::GuestAddr string) {
    return atol_bytes(xmem::host<uint8_t>(string));
}

}  // namespace game::crt
