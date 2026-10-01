#pragma once
#include <cstdint>
#include <string>

#include "loader/va_span.h"

namespace host::loader {

constexpr uint32_t kXbeLow = 0x00011000;           // first XBE section (spec §4: .text starts here)
constexpr uint32_t kXbeHigh = 0x00288620;          // end of the last XBE section (spec §4: image ends here)
constexpr uint32_t kReservationSize = 0x278000;    // kXbeHigh - kXbeLow rounded up to a page

static_assert(kXbeLow + kReservationSize >= kXbeHigh, "the reservation must cover every XBE section");

// Verifies jsrf.exe's .text$00xbe array, given its first byte and the byte just past its end:
//   1. it starts at kXbeLow (so the XBE's addresses land on it);
//   2. it is exactly kReservationSize bytes (reserve.asm and kReservationSize are written independently,
//      and bytes after a short array would be host code that map_sections() must never overwrite);
//   3. [kXbeLow, kXbeHigh) is committed, image-backed and writable+executable (spec §6.1).
bool check_layout(const void* reservation_start, const void* reservation_end, std::string& err);

// The guest range [kXbeLow, kXbeLow + kReservationSize) as an identity-mapped VaSpan.
VaSpan xbe_span();

}  // namespace host::loader
