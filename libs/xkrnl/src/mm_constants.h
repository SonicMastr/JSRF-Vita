#pragma once
// Memory constants of the Xbox kernel's Nt*VirtualMemory and Mm* functions. They have the NT names and values, which
// <windows.h> also defines as macros, so this header (and every file that includes it) must not meet <windows.h>.
#include <cstddef>

#include "xkrnl/xbox_types.h"

namespace xkrnl {

// The Xbox's page size and allocation granularity (NT on x86: 4 KB pages, 64 KB reservations). Everything the guest
// sees (addresses, rounding, the alignment cap) uses these, never the host's values, so the arena lays out the same on
// every host (spec M14-D1, D4). The host's own page only has to divide a 4 KB page (GuestArena checks).
constexpr size_t kXboxPageBytes = 0x1000;
constexpr size_t kXboxGranularity = 0x10000;

// AllocationType / FreeType / MEMORY_BASIC_INFORMATION.State and Type.
constexpr ULONG MEM_COMMIT = 0x1000;
constexpr ULONG MEM_RESERVE = 0x2000;
constexpr ULONG MEM_DECOMMIT = 0x4000;
constexpr ULONG MEM_RELEASE = 0x8000;
constexpr ULONG MEM_FREE = 0x10000;
constexpr ULONG MEM_PRIVATE = 0x20000;
constexpr ULONG MEM_RESET = 0x80000;      // "the contents are no longer needed"; valid on the Xbox, not supported here
constexpr ULONG MEM_TOP_DOWN = 0x100000;   // a placement hint
constexpr ULONG MEM_NOZERO = 0x800000;     // Xbox only: "do not zero the pages"

// Page protections. The low byte is the access; the bits above it are modifiers.
constexpr ULONG PAGE_NOACCESS = 0x01;
constexpr ULONG PAGE_READONLY = 0x02;
constexpr ULONG PAGE_READWRITE = 0x04;
constexpr ULONG PAGE_EXECUTE = 0x10;
constexpr ULONG PAGE_EXECUTE_READ = 0x20;
constexpr ULONG PAGE_EXECUTE_READWRITE = 0x40;
constexpr ULONG PAGE_GUARD = 0x100;
constexpr ULONG PAGE_NOCACHE = 0x200;
constexpr ULONG PAGE_WRITECOMBINE = 0x400;

// Guest addresses at or above this are kernel addresses on the Xbox (spec M2 §4.4); the host hands out nothing there
// and the Nt*VirtualMemory functions refuse ranges that reach it.
constexpr size_t kGuestAddressLimit = 0x80000000u;

}  // namespace xkrnl
