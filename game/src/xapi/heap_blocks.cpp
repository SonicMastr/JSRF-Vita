// XAPILIB's heap: block sizes, the extra area, and free-list insertion (spec M11 §4 items 1-2).
#include "game/global.h"
#include "game/kernel.h"
#include "xapi/heap.h"

namespace game::xapi {
namespace {

uint8_t* in_use_bitmap(Heap& heap) {
    return reinterpret_cast<uint8_t*>(heap.free_lists_in_use);
}

}  // namespace

void link_free_block(xmem::GuestAddr heap_address, xmem::GuestAddr block) {
    Heap& heap = heap_at(heap_address);
    HeapEntry& entry = entry_at(block);
    const uint16_t size = entry.size;
    // The list entry the block goes in front of.
    xmem::GuestAddr before;
    if (size < 0x80) {
        before = free_list(heap_address, size);
        if (list_at(before).flink == before) in_use_bitmap(heap)[size >> 3] |= uint8_t(1u << (size & 7));
    } else {
        const xmem::GuestAddr head = free_list(heap_address, 0);
        before = list_at(head).flink;
        while (before != head && size > entry_at(before - 8).size) before = list_at(before).flink;
    }
    // InsertTailList(before, &entry.free_links), in the original's store order.
    const xmem::GuestAddr links = block + 8;
    const xmem::GuestAddr after = list_at(before).blink;
    entry.free_links.flink = before;
    entry.free_links.blink = after;
    list_at(after).flink = links;
    list_at(before).blink = links;
}

void unlink_free_block(xmem::GuestAddr heap_address, xmem::GuestAddr block) {
    Heap& heap = heap_at(heap_address);
    HeapEntry& entry = entry_at(block);
    const xmem::GuestAddr flink = entry.free_links.flink, blink = entry.free_links.blink;
    list_at(blink).flink = flink;
    list_at(flink).blink = blink;
    // Both links name the list head when the block was the list's only one.
    if (flink == blink && entry.size < 0x80) in_use_bitmap(heap)[entry.size >> 3] ^= uint8_t(1u << (entry.size & 7));
    if ((entry.flags & kEntryFillPattern) != 0)
        unreachable("RtlpRemoveFreeBlock: a FILL_PATTERN block (no code sets the flag, heap survey §8)");
}

// 0x00148E3A. The entry is the 16 bytes before the pointer: its flags at -0x0B, its size at -0x10, its unused bytes at
// -0x0A. A virtual block's entry holds a byte count, and its committed size sits at -0x18 (survey §4.4).
uint32_t block_size(xmem::GuestAddr, uint32_t, xmem::GuestAddr pointer) {
    const HeapEntry& entry = entry_at(pointer - 0x10);
    if ((entry.flags & kEntryBusy) == 0) return 0xFFFFFFFF;
    if ((entry.flags & kEntryVirtualAlloc) != 0) return global<uint32_t>(pointer - 0x18) - entry.size;
    return uint32_t(entry.size) * 16 - entry.unused_bytes;
}

// 0x00148991. A virtual block's extra area is at its reservation's start + 8, which is 0x18 before its busy entry
// (survey §4.4); a normal block's is its last 16 bytes.
xmem::GuestAddr extra_stuff(xmem::GuestAddr entry) {
    const HeapEntry& e = entry_at(entry);
    if ((e.flags & kEntryVirtualAlloc) != 0) return entry - 0x18;
    return entry + uint32_t(e.size) * 16 - 0x10;
}

// 0x00148897. TotalFreeSize grows by all of `units` first. Then the run becomes free blocks of at most 0xFF00 units (the
// most a 16-bit size can hold, rounded down), each linked into its free list:
//   - a block under 0x80 units goes at the tail of free_lists[size], setting the list's bitmap bit when the list was
//     empty; the allocator takes from the tail too, so these lists are last in, first out;
//   - a larger one goes into list 0 before the first block of equal or larger size, which keeps list 0 ascending.
// A run of exactly 0xFF01 units is split 0xFEF0 + 0x11, not 0xFF00 + 1: a one-unit block would hold no data. The pieces
// before the last are written with no flags; the last keeps the first block's flags without BUSY, EXTRA_PRESENT and
// FILL_PATTERN (AND 0xF8). The insertion stops at the segment's last valid entry; otherwise the block after the run is
// told its new previous size, unless the run's flags say it was the segment's last block.
void insert_free_block(xmem::GuestAddr heap_address, xmem::GuestAddr block, uint32_t units) {
    Heap& heap = heap_at(heap_address);
    const HeapEntry& first = entry_at(block);
    const uint8_t segment_index = first.segment_index;
    uint16_t previous_size = first.previous_size;
    const HeapSegment& segment = segment_at(heap.segments[segment_index]);
    const uint8_t flags = first.flags;
    heap.total_free_size += units;
    xmem::GuestAddr current = block;
    while (units != 0) {
        HeapEntry& entry = entry_at(current);
        uint16_t size;
        if (units > 0xFF00) {
            size = units == 0xFF01 ? 0xFEF0 : 0xFF00;
            entry.flags = 0;
        } else {
            size = uint16_t(units);
            entry.flags = flags;
        }
        entry.flags &= 0xF8;
        entry.previous_size = previous_size;
        entry.segment_index = segment_index;
        entry.size = size;
        link_free_block(heap_address, current);

        units -= size;
        current += uint32_t(size) * 16;
        previous_size = size;
        if (current >= segment.last_valid_entry) return;
    }
    if ((flags & kEntryLastEntry) == 0) entry_at(current).previous_size = previous_size;
}

}  // namespace game::xapi
