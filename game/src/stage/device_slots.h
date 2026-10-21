#pragma once
// Small helpers of the stage file that share the render device wrapper's resource slots: a table of 4096 reference counts
// at 0x002537D0 (0x0006EA90, 0x0006EAE0), an aligned allocator (0x0006EBB0, 0x0006EBE0), and the relocation of a loaded
// block's offsets (0x0006E970). What the resources are is not known yet [I].
#include <xmem/guest.h>

#include <cstdint>

namespace game::stage {

using xmem::GuestAddr;

constexpr GuestAddr kSlotCounts = 0x002537D0;   // 0x1000 dwords
constexpr uint32_t kSlotCount = 0x1000;
constexpr GuestAddr kClass1CC620Vtable = 0x001CC620;

// 0x0006EA90 (a thiscall that never reads ECX, RET 4; bound as stdcall): the first slot with no reference is asked of the
// render device wrapper's slot 0x40 as (wrapper, slot, argument, 0); a negative result (or no free slot) gives -1,
// else the result is the slot the device returned and its count goes up by one. Returns that slot.
uint32_t acquire_slot(uint32_t argument);
// 0x0006EAE0 (RET 4, bound as stdcall): drops a reference of slot `slot` (below 0x1000, with a count above 0); at 0 or
// below the device wrapper's slot 0x44 is called with the slot and the count is cleared.
void release_slot(uint32_t slot);
// 0x0006EBB0 (RET 4, bound as stdcall): a block of `size` bytes at a 16-byte boundary: malloc(size + 0x14), the result
// rounded up to (p + 0x13) & ~0xF, and p stored just before it. 0 when malloc fails.
GuestAddr aligned_malloc(uint32_t size);
// 0x0006EBE0 (RET 4, bound as stdcall): frees the block aligned_malloc gave.
void aligned_free(GuestAddr block);
// 0x0006E970 (RET 8, bound as stdcall): adds `base` to the offsets of a loaded block of records of 0x80 bytes at `base`
// (`header`'s second dword is how many): the records' pointers, the ones in the structures they name, and the +0x1C
// dword of each 0x20-byte entry of the array at +0x70 (0 for -1 and 0xCDCDCDCD, which mean "none").
void relocate_block(GuestAddr header, GuestAddr base);
// 0x0006E950 (thiscall, RET 4): the deleting destructor of the class with vtable 0x001CC620: stores the vtable and, when
// bit 0 of `flags` is set, frees the object. Returns it.
GuestAddr destroy_1cc620(GuestAddr self, uint32_t flags);

}  // namespace game::stage
