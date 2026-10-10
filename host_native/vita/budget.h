#pragma once
// M15-D4: PC GLES2 new_game measurement and installed newlib findings are recorded in the M15 memory note.
#include <cstdint>

namespace host::native_host::vita {
// PC debug CRT peak: 52,244,060 payload bytes; 64 MiB leaves 14,864,804 bytes for allocator and platform differences.
inline constexpr uint32_t kHeapBytes = 64u << 20;
// PC Windows x64 committed backing: guest max 28,672 bytes, launcher 73,728 bytes (M15 memory note).
// Allow larger ARM/compiler/platform frames and unmeasured routes; device checks are still required.
inline constexpr uint32_t kGuestHostStackBytes = 256u << 10;
inline constexpr uint32_t kMainStackBytes = 512u << 10;
}  // namespace host::native_host::vita
