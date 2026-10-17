#pragma once
#include <cstdint>

namespace game {

// 0x000B3E10: four stack arguments, RET 16. ECX is forwarded to recursion
// but never dereferenced; a STDCALL row can omit that unused object value.
// Entries are 16 bytes; only their first uint32 key is read. The result is
// an interval index or 0xFFFFFFFF. Both bounds are inclusive.
// The original reads the following entry even for a singleton range
// (0x000B3E88); callers must supply those same readable bytes.
uint32_t find_key_interval(const uint8_t* entries, float query,
                           uint32_t first, uint32_t last);

}  // namespace game
