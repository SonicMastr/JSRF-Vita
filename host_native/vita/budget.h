#pragma once
// M15-D4: PC GLES2 new_game measurement and installed newlib findings are recorded in the M15 memory note.
#include <cstdint>

namespace host::native_host::vita {
// PC debug CRT peak: 52,244,060 payload bytes; 64 MiB leaves 14,864,804 bytes for allocator and platform differences.
inline constexpr uint32_t kHeapBytes = 64u << 20;
}  // namespace host::native_host::vita
