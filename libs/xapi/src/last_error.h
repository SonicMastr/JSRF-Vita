#pragma once
// Reports an error through the game's own SetLastError (xapi::Services in xpp.h), so GetLastError returns it. Does
// nothing when the host gave no SetLastError (tests).
#include <cstdint>

namespace xapi::detail {

void report_last_error(uint32_t error);

}  // namespace xapi::detail
