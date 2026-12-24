// Asking for memory before it is read. The Cortex-A9 of the Vita asks for nothing by itself, and a loop over memory
// that is in no cache waits for each line of 32 bytes: 8 MB read so took 65 ms, with a prefetch for every line 18 ms
// (one for every second line: 34 ms). How far ahead makes no difference between 96 and 512 bytes. A prefetch of an
// address that is not mapped does nothing, so a loop may ask past its end.
#pragma once

namespace jet2gxm {

constexpr unsigned kCacheLine = 32;
constexpr unsigned kPrefetchAhead = 256;

// For the line kPrefetchAhead bytes after `at`: call it at least once for every kCacheLine bytes read.
inline void prefetch_ahead(const void* at) { __builtin_prefetch(static_cast<const char*>(at) + kPrefetchAhead); }

}  // namespace jet2gxm
