#pragma once
// Logging for the libraries built on the kernel (spec M3a §4.1). xd3d8 and xdsound write through the current
// kernel's host log hook, so their lines land in jsrf.log in order with the kernel's own.
#include <cstdint>

#include "xkrnl/kernel.h"

namespace xkrnl {

// printf-style; one line without a trailing newline. Dropped when no kernel is current or it has no log hook. GCC and
// Clang check every call's arguments against its format (on the Vita a mismatched size shifts every later argument).
#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
void log(LogLevel level, const char* format, ...);

// M2-D7 for replacement libraries: one warning per (function, value), saying what was not supported and what
// happens instead. Needs a current kernel.
void warn_once(const char* function, uint32_t value, const char* what);

}  // namespace xkrnl
