#pragma once
// Globals and .rdata constants that more than one area reads, defined once (spec M12-D8). The C++ reads them where the
// original does, so a run sees the binary's own values.
#include <xmem/guest.h>

namespace game::common {

constexpr xmem::GuestAddr kZero = 0x001C43D0;   // .rdata: the float 0.0 (FCOMP and FLD [0x001C43D0])
constexpr xmem::GuestAddr kOne = 0x001C4578;    // .rdata: the float 1.0

// The game's language object: its first dword is the language (0 to 5), read through 0x00043700
// (common::read_dword_at_0) by the title's and logo's file-name tables (0x001EFC44, 0x001EFC5C) and the text printer.
constexpr xmem::GuestAddr kLanguage = 0x001FC724;

}  // namespace game::common
