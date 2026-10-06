#pragma once
// XAPILIB's heap (spec M11, survey docs/superpowers/notes/2026-10-06-m11-heap-survey.md): the Windows NT 5.1 RtlHeap,
// statically linked into the XBE at 0x00148261-0x0014A878, built with a 16-byte HEAP_ENTRY and with its debug features
// stripped. Every HEAP and HEAP_SEGMENT field sits 8 bytes later than in XP's, because the heap's own entry is 16 bytes.
// The game has one heap, the process heap, made by XapiInitProcess (0x0014AE08) and kept at 0x0027DCD4.
//
// The functions are decompiled bit for bit (spec M11-D1): the lockstep hash covers the whole heap, its free-list links,
// its counters and the stale bytes in it (M4b-D8). They take and return guest addresses, because every value they
// handle is a guest link or goes to the game. The NT 5.1 name of each is in its comment; the XDK's own names are unknown.
//
// The guest is little-endian, and so is every target (x86, ARM): the free-list bitmap is read both as bytes and as
// dwords, as the original reads it.
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

#include "game/kernel.h"

namespace game::xapi {

// A doubly linked list entry (LIST_ENTRY): guest addresses of other entries.
struct ListEntry {
    xmem::GuestAddr flink;
    xmem::GuestAddr blink;
};
static_assert(sizeof(ListEntry) == 8, "LIST_ENTRY");

// HEAP_ENTRY, 16 bytes (survey §4.3). A block's user data follows its entry, so the pointer the heap hands out is the
// entry's address + 0x10. Sizes are in units of 16 bytes and include the entry.
struct HeapEntry {
    uint16_t size;              // +0x00 in units of 16 bytes; a virtual block's busy entry holds a byte count here
    uint16_t previous_size;     // +0x02 the physically preceding block's size, in units
    uint8_t segment_index;      // +0x04 the index into Heap::segments
    uint8_t flags;              // +0x05 kEntry* below
    uint8_t unused_bytes;       // +0x06 allocated bytes the caller did not ask for (0x10 to 0x2F)
    uint8_t small_tag_index;    // +0x07 always 0 here
    ListEntry free_links;       // +0x08 a free block's place in its free list; a busy block keeps the stale links
};
static_assert(sizeof(HeapEntry) == 16 && offsetof(HeapEntry, flags) == 5 && offsetof(HeapEntry, unused_bytes) == 6 &&
                  offsetof(HeapEntry, free_links) == 8,
              "HEAP_ENTRY (survey §4.3)");

// HEAP_ENTRY.Flags.
constexpr uint8_t kEntryBusy = 0x01;
constexpr uint8_t kEntryExtraPresent = 0x02;
constexpr uint8_t kEntryFillPattern = 0x04;
constexpr uint8_t kEntryVirtualAlloc = 0x08;
constexpr uint8_t kEntryLastEntry = 0x10;   // the last block before the segment's uncommitted pages or its end

// HEAP, 0x590 bytes (survey §4.1); in the process heap the 8 uncommitted-range records, the critical section and
// segment 0 follow it.
struct Heap {
    HeapEntry entry;                              // +0x000
    uint32_t signature;                           // +0x010 0xEEFFEEFF
    uint32_t flags;                               // +0x014 HEAP_GROWABLE (2) for the process heap
    uint32_t force_flags;                         // +0x018 or'd into every call's flags
    uint32_t virtual_memory_threshold;            // +0x01C in units: larger requests get their own reservation
    uint32_t segment_reserve;                     // +0x020 bytes; grows by every new segment's reserve
    uint32_t segment_commit;                      // +0x024 bytes
    uint32_t decommit_free_block_threshold;       // +0x028 in units
    uint32_t decommit_total_free_threshold;       // +0x02C in units
    uint32_t total_free_size;                     // +0x030 in units: the sum of every free block
    uint32_t maximum_allocation_size;             // +0x034
    uint16_t process_heaps_list_index;            // +0x038
    uint16_t header_validate_length;              // +0x03A
    uint32_t header_validate_copy;                // +0x03C
    uint16_t next_available_tag_index;            // +0x040
    uint16_t maximum_tag_index;                   // +0x042
    uint32_t tag_entries;                         // +0x044
    xmem::GuestAddr ucr_segments;                 // +0x048 UcrSegment list: where uncommitted-range records come from
    xmem::GuestAddr unused_uncommitted_ranges;    // +0x04C UncommittedRange records not in use, singly linked
    uint32_t align_round;                         // +0x050 0x1F: a 16-byte entry plus 15
    uint32_t align_mask;                          // +0x054 0xFFFFFFF0
    ListEntry virtual_allocd_blocks;              // +0x058 the blocks with a reservation of their own
    xmem::GuestAddr segments[64];                 // +0x060 by HEAP_ENTRY.segment_index
    uint32_t free_lists_in_use[4];                // +0x160 bit i: free_lists[i] is not empty (i = 1 to 127)
    uint16_t free_lists_in_use_terminate;         // +0x170
    uint16_t allocator_back_trace_index;          // +0x172
    uint32_t non_dedicated_list_length;           // +0x174
    uint32_t large_blocks_index;                  // +0x178
    xmem::GuestAddr pseudo_tag_entries;           // +0x17C
    ListEntry free_lists[128];                    // +0x180 list i: free blocks of i units; list 0: 0x80 units or
                                                  //        more, in ascending size
    xmem::GuestAddr lock_variable;                // +0x580 the heap's RTL_CRITICAL_SECTION
    xmem::GuestAddr commit_routine;               // +0x584 0 for the process heap
    uint32_t front_end[2];                        // +0x588
};
static_assert(offsetof(Heap, signature) == 0x10 && offsetof(Heap, total_free_size) == 0x30 &&
                  offsetof(Heap, ucr_segments) == 0x48 && offsetof(Heap, unused_uncommitted_ranges) == 0x4C &&
                  offsetof(Heap, virtual_allocd_blocks) == 0x58 && offsetof(Heap, segments) == 0x60 &&
                  offsetof(Heap, free_lists_in_use) == 0x160 && offsetof(Heap, pseudo_tag_entries) == 0x17C &&
                  offsetof(Heap, free_lists) == 0x180 && offsetof(Heap, lock_variable) == 0x580 &&
                  offsetof(Heap, commit_routine) == 0x584 && sizeof(Heap) == 0x590,
              "HEAP (survey §4.1)");

// HEAP_SEGMENT, 0x44 bytes (survey §4.2); its first block starts at +0x50.
struct HeapSegment {
    HeapEntry entry;                              // +0x00
    uint32_t signature;                           // +0x10 0xFFEEFFEE
    uint32_t flags;                               // +0x14 bit 0: the caller's memory, never released
    xmem::GuestAddr heap;                         // +0x18
    uint32_t largest_uncommitted_range;           // +0x1C bytes; 0 means "recompute"
    xmem::GuestAddr base_address;                 // +0x20
    uint32_t number_of_pages;                     // +0x24
    xmem::GuestAddr first_entry;                  // +0x28
    xmem::GuestAddr last_valid_entry;             // +0x2C base + pages * 0x1000
    uint32_t number_of_uncommitted_pages;         // +0x30
    uint32_t number_of_uncommitted_ranges;        // +0x34
    xmem::GuestAddr uncommitted_ranges;           // +0x38 UncommittedRange list, in ascending address order
    uint16_t allocator_back_trace_index;          // +0x3C
    uint16_t reserved;                            // +0x3E
    xmem::GuestAddr last_entry_in_segment;        // +0x40
};
static_assert(offsetof(HeapSegment, heap) == 0x18 && offsetof(HeapSegment, base_address) == 0x20 &&
                  offsetof(HeapSegment, last_valid_entry) == 0x2C && offsetof(HeapSegment, uncommitted_ranges) == 0x38 &&
                  offsetof(HeapSegment, last_entry_in_segment) == 0x40 && sizeof(HeapSegment) == 0x44,
              "HEAP_SEGMENT (survey §4.2)");

// HEAP_UNCOMMMTTED_RANGE, 16 bytes (survey §4.5): a run of a segment's uncommitted pages.
struct UncommittedRange {
    xmem::GuestAddr next;
    xmem::GuestAddr address;
    uint32_t size;      // bytes
    uint32_t filler;
};
static_assert(sizeof(UncommittedRange) == 16, "HEAP_UNCOMMMTTED_RANGE (survey §4.5)");

// HEAP_UCR_SEGMENT (survey §4.5): a 64 KB reservation holding UncommittedRange records, which follow this 16-byte
// header; it is committed a page at a time.
struct UcrSegment {
    xmem::GuestAddr next;
    uint32_t reserved_size;
    uint32_t committed_size;
    uint32_t filler;
};
static_assert(sizeof(UcrSegment) == 16, "HEAP_UCR_SEGMENT (survey §4.5)");

// The process heap's address, stored by XapiInitProcess (0x0014AE08) and read by GetProcessHeap.
constexpr xmem::GuestAddr kProcessHeap = 0x0027DCD4;

// The kernel's virtual-memory arguments the heap passes.
constexpr uint32_t kMemCommit = 0x1000;
constexpr uint32_t kMemReserve = 0x2000;
constexpr uint32_t kMemDecommit = 0x4000;
constexpr uint32_t kMemRelease = 0x8000;
constexpr uint32_t kMemNoZero = 0x800000;
constexpr uint32_t kPageReadWrite = 4;

// Guest structures by address.
inline Heap& heap_at(xmem::GuestAddr address) {
    return *xmem::host<Heap>(address);
}
inline HeapSegment& segment_at(xmem::GuestAddr address) {
    return *xmem::host<HeapSegment>(address);
}
inline HeapEntry& entry_at(xmem::GuestAddr address) {
    return *xmem::host<HeapEntry>(address);
}
inline ListEntry& list_at(xmem::GuestAddr address) {
    return *xmem::host<ListEntry>(address);
}
inline UncommittedRange& range_at(xmem::GuestAddr address) {
    return *xmem::host<UncommittedRange>(address);
}
inline UcrSegment& ucr_segment_at(xmem::GuestAddr address) {
    return *xmem::host<UcrSegment>(address);
}
// The guest address of free list `index` of the heap at `heap`.
inline xmem::GuestAddr free_list(xmem::GuestAddr heap, uint32_t index) {
    return heap + uint32_t(offsetof(Heap, free_lists)) + index * 8;
}

// ---- Blocks (heap_blocks.cpp) ----
// RtlSizeHeap, 0x00148E3A (stdcall: heap, flags, pointer; neither of the first two is read): the size the caller asked
// for, from the block's entry; 0xFFFFFFFF when the block is not busy.
uint32_t block_size(xmem::GuestAddr heap, uint32_t flags, xmem::GuestAddr pointer);
// RtlpGetExtraStuffPointer, 0x00148991 (stdcall: entry): where a block's 16-byte "extra" area is.
xmem::GuestAddr extra_stuff(xmem::GuestAddr entry);
// RtlpInsertFreeBlock, 0x00148897 (stdcall: heap, block, units): `units` free units from `block` on, as free blocks.
void insert_free_block(xmem::GuestAddr heap, xmem::GuestAddr block, uint32_t units);

// ---- Uncommitted ranges and segments (heap_ranges.cpp) ----
// RtlpCreateUnCommittedRange, 0x00148261 (stdcall: segment): an unused UncommittedRange record, or 0.
xmem::GuestAddr take_uncommitted_range(xmem::GuestAddr segment);
// RtlpDestroyUnCommittedRange, 0x00148381 (stdcall: segment, range): gives the record back.
void return_uncommitted_range(xmem::GuestAddr segment, xmem::GuestAddr range);
// RtlpDestroyHeapSegment, 0x001485C0 (stdcall: segment): releases the segment's reservation unless it is the caller's.
kernel::NtStatus destroy_heap_segment(xmem::GuestAddr segment);

// ---- XAPI (heap_api.cpp) ----
// GetProcessHeap, 0x0014A838.
xmem::GuestAddr process_heap();

}  // namespace game::xapi
