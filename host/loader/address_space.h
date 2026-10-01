#pragma once
#include <cstdint>
#include <string>

#include "loader/va_span.h"

namespace host::loader {

constexpr uint32_t kXbeLow = 0x00011000;           // first XBE section (spec §4: .text starts here)
constexpr uint32_t kXbeHigh = 0x00288620;          // end of the last XBE section (spec §4: image ends here)
constexpr uint32_t kReservationSize = 0x278000;    // kXbeHigh - kXbeLow rounded up to a page

// Verifies that `reservation` (jsrf.exe's .text$00xbe array) starts at kXbeLow and that
// [kXbeLow, kXbeHigh) is committed, image-backed and writable+executable (spec §6.1).
bool check_layout(const void* reservation, std::string& err);

// The guest range [kXbeLow, kXbeLow + kReservationSize) as an identity-mapped VaSpan.
VaSpan xbe_span();

}  // namespace host::loader
