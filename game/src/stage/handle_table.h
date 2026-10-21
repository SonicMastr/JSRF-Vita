#pragma once
// A table built from the 95 entries of 0x1C bytes at 0x001FBCC0 (the XBE's data), and the device handles resolved for it
// (0x000694C0, 0x000696B0 of the stage file). What the entries are is not known yet [I]: an entry whose first dword is 0
// starts a run, and the table keeps the entries' +0x14 dwords, the addresses of the run starts and the runs' lengths.
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

namespace game::stage {

using xmem::GuestAddr;

constexpr GuestAddr kEntryTable = 0x001FBCC0;
constexpr uint32_t kEntryCount = 95;     // 0x0006953C..0x00069556: 0xA64 bytes of 0x1C
constexpr uint32_t kEntryBytes = 0x1C;
constexpr uint32_t kEntryIndexOffset = 0x18;   // the entry's own index is stored here
constexpr uint32_t kEntryValueOffset = 0x14;   // the dword copied into the table's block
constexpr uint32_t kBlockBytes = 0x17C;        // kEntryCount dwords

struct HandleTable {
    GuestAddr block;            // +0x00: kBlockBytes of VirtualAlloc'd memory, the entries' +0x14 dwords
    uint32_t block_bytes;       // +0x04: 0x17C
    uint32_t dword_0x08;        // 0
    uint32_t dword_0x0C;        // 0
    uint32_t start_count;       // +0x10: how many entries have a first dword of 0
    GuestAddr starts;           // +0x14: their addresses (start_count dwords)
    GuestAddr run_lengths;      // +0x18: the length of each run between starts (malloc'd for start_count dwords)
    uint8_t slots[0x578 - 0x1C];   // +0x1C: the handle slots 0x000696B0 fills through the device (from +0x378)
};
static_assert(offsetof(HandleTable, start_count) == 0x10 && offsetof(HandleTable, starts) == 0x14 &&
                  offsetof(HandleTable, run_lengths) == 0x18 && offsetof(HandleTable, slots) == 0x1C && sizeof(HandleTable) == 0x578,
              "0x000694C0");

// 0x000694C0 (thiscall, no argument): builds the table (see above). Returns it. Lockstep-only: VirtualAlloc and malloc.
HandleTable* build_handle_table(HandleTable* self);
// 0x000696B0 (thiscall, no argument): resolves the handles through slots 0x0DC and 0x0E0 of the render device wrapper at
// *(0x00251D6C), writing each into the table at +0x378 ... +0x574 (their addresses are the calls' last argument). The
// ids come from the XBE's tables at 0x0020C39C-0x0020C5xx. Lockstep-only: every call is virtual.
void resolve_handles(HandleTable* self);

}  // namespace game::stage
