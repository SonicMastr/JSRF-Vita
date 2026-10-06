#pragma once
// The CRT's _atol and the isspace it calls (spec M12-D11): game code parses numbers from text with _atol, which the
// C++ maps to crt::atol. Decompiled bit for bit, as M11's CRT front end is. Like those functions, they take guest
// addresses (spec M11-D1).
//
// The CRT's globals they read stay at the C locale: the game never calls setlocale, so __mb_cur_max (0x0022F150) keeps
// its initial 1 (every reference to it is a read) and _pctype (0x0022F148) points at the C locale's ctype table.
#include <xmem/guest.h>

#include <cstdint>

namespace game::crt {

constexpr xmem::GuestAddr kCtypeTable = 0x0022F148;   // _pctype: the address of the ctype table's 2-byte entries
constexpr xmem::GuestAddr kMbCurMax = 0x0022F150;     // __mb_cur_max

// isspace, 0x0017F0B7 (cdecl: c): c's ctype entry masked with _SPACE (8), so 8 or 0, for c up to 0xFF; 0 above. The
// value is the original's EAX, which its callers test whole.
uint32_t is_space(uint32_t c);
// _atol, 0x0017C6EB (cdecl: string; 0x0017C743 is a JMP to it): spaces skipped, one optional sign, then decimal digits
// until the first other character, accumulated with 32-bit wrap-around.
int32_t atol(xmem::GuestAddr string);
// The same on bytes the C++ holds: a copy the original made on its stack, which the C++ keeps on the host instead
// (game/src/text/printer_text.cpp).
int32_t atol_bytes(const uint8_t* text);

}  // namespace game::crt
