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
#include "xapi/virtual_memory.h"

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
static_assert(sizeof(HeapEntry) == 16 && offsetof(HeapEntry, size) == 0 && offsetof(HeapEntry, previous_size) == 2 &&
                  offsetof(HeapEntry, segment_index) == 4 && offsetof(HeapEntry, flags) == 5 &&
                  offsetof(HeapEntry, unused_bytes) == 6 && offsetof(HeapEntry, small_tag_index) == 7 &&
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
// Every field the code uses, at its offset (survey §4.1).
static_assert(offsetof(Heap, signature) == 0x10 && offsetof(Heap, flags) == 0x14 &&
                  offsetof(Heap, force_flags) == 0x18 && offsetof(Heap, virtual_memory_threshold) == 0x1C &&
                  offsetof(Heap, segment_reserve) == 0x20 && offsetof(Heap, segment_commit) == 0x24 &&
                  offsetof(Heap, decommit_free_block_threshold) == 0x28 &&
                  offsetof(Heap, decommit_total_free_threshold) == 0x2C && offsetof(Heap, total_free_size) == 0x30 &&
                  offsetof(Heap, maximum_allocation_size) == 0x34 && offsetof(Heap, header_validate_length) == 0x3A &&
                  offsetof(Heap, ucr_segments) == 0x48 && offsetof(Heap, unused_uncommitted_ranges) == 0x4C &&
                  offsetof(Heap, align_round) == 0x50 && offsetof(Heap, align_mask) == 0x54 &&
                  offsetof(Heap, virtual_allocd_blocks) == 0x58 && offsetof(Heap, segments) == 0x60 &&
                  offsetof(Heap, free_lists_in_use) == 0x160 && offsetof(Heap, free_lists_in_use_terminate) == 0x170 &&
                  offsetof(Heap, pseudo_tag_entries) == 0x17C && offsetof(Heap, free_lists) == 0x180 &&
                  offsetof(Heap, lock_variable) == 0x580 && offsetof(Heap, commit_routine) == 0x584 &&
                  sizeof(Heap) == 0x590,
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
static_assert(offsetof(HeapSegment, signature) == 0x10 && offsetof(HeapSegment, flags) == 0x14 &&
                  offsetof(HeapSegment, heap) == 0x18 && offsetof(HeapSegment, largest_uncommitted_range) == 0x1C &&
                  offsetof(HeapSegment, base_address) == 0x20 && offsetof(HeapSegment, number_of_pages) == 0x24 &&
                  offsetof(HeapSegment, first_entry) == 0x28 && offsetof(HeapSegment, last_valid_entry) == 0x2C &&
                  offsetof(HeapSegment, number_of_uncommitted_pages) == 0x30 &&
                  offsetof(HeapSegment, number_of_uncommitted_ranges) == 0x34 &&
                  offsetof(HeapSegment, uncommitted_ranges) == 0x38 &&
                  offsetof(HeapSegment, last_entry_in_segment) == 0x40 && sizeof(HeapSegment) == 0x44,
              "HEAP_SEGMENT (survey §4.2)");

// HEAP_UNCOMMMTTED_RANGE, 16 bytes (survey §4.5): a run of a segment's uncommitted pages.
struct UncommittedRange {
    xmem::GuestAddr next;
    xmem::GuestAddr address;
    uint32_t size;      // bytes
    uint32_t filler;
};
static_assert(sizeof(UncommittedRange) == 16 && offsetof(UncommittedRange, next) == 0 &&
                  offsetof(UncommittedRange, address) == 4 && offsetof(UncommittedRange, size) == 8,
              "HEAP_UNCOMMMTTED_RANGE (survey §4.5)");

// HEAP_UCR_SEGMENT (survey §4.5): a 64 KB reservation holding UncommittedRange records, which follow this 16-byte
// header; it is committed a page at a time.
struct UcrSegment {
    xmem::GuestAddr next;
    uint32_t reserved_size;
    uint32_t committed_size;
    uint32_t filler;
};
static_assert(sizeof(UcrSegment) == 16 && offsetof(UcrSegment, next) == 0 && offsetof(UcrSegment, reserved_size) == 4 &&
                  offsetof(UcrSegment, committed_size) == 8,
              "HEAP_UCR_SEGMENT (survey §4.5)");

// The process heap's address, stored by XapiInitProcess (0x0014AE08) and read by GetProcessHeap.
constexpr xmem::GuestAddr kProcessHeap = 0x0027DCD4;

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

// ---- Free lists (heap_blocks.cpp) ----
// RtlpInsertFreeBlockDirect, which the original inlines: links the free block `block` (its size already written) into
// its list: under 0x80 units at the tail of free_lists[size], setting the list's bitmap bit when the list was empty;
// otherwise into list 0, before the first block of equal or larger size.
void link_free_block(xmem::GuestAddr heap, xmem::GuestAddr block);
// RtlpRemoveFreeBlock, which the original inlines: unlinks a free block, and toggles its list's bitmap bit (XOR) when
// the list empties and the block is under 0x80 units. A FILL_PATTERN block would have its fill checked here; no code
// sets that flag (heap survey §8), so it stops the program (spec M11-D4).
void unlink_free_block(xmem::GuestAddr heap, xmem::GuestAddr block);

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
// RtlpInsertUnCommittedPages, 0x001483A2 (stdcall: segment, address, size): records [address, address + size) as
// uncommitted, merged with an adjacent range on either side.
void insert_uncommitted_pages(xmem::GuestAddr segment, xmem::GuestAddr address, uint32_t size);

// ---- Coalescing, commits and segments (heap_segments.cpp) ----
// An in/out size the caller owns is a host pointer (on the hybrid host the caller's guest stack variable).
// RtlpCoalesceFreeBlocks, 0x001485F2 (stdcall: heap, block, &free_size, remove_from_list): merges a free block with free
// neighbours; returns the merged block's address and updates *free_size (units).
xmem::GuestAddr coalesce_free_blocks(xmem::GuestAddr heap, xmem::GuestAddr block, uint32_t* free_size,
                                     uint8_t remove_from_list);
// RtlpFindAndCommitPages, 0x00148435 (stdcall: heap, segment, &size, address): commits *size bytes of the first
// uncommitted range big enough (at `address`, when not 0), and makes them a block; returns its address, or 0.
xmem::GuestAddr find_and_commit_pages(xmem::GuestAddr heap, xmem::GuestAddr segment, uint32_t* size,
                                      xmem::GuestAddr address);
// RtlpInitializeHeapSegment, 0x00148E69 (stdcall: heap, segment, index, flags, base, uncommitted, commit limit): fills
// a HEAP_SEGMENT and frees its committed space as one block; FALSE when its first block cannot be committed.
uint8_t initialize_heap_segment(xmem::GuestAddr heap, xmem::GuestAddr segment, uint8_t segment_index, uint32_t flags,
                                xmem::GuestAddr base, xmem::GuestAddr uncommitted, xmem::GuestAddr commit_limit);
// RtlpDeCommitFreeBlock, 0x0014910E (stdcall: heap, block, units): decommits the whole pages inside a free run, and
// frees what is left on either side; a run with no whole page is freed as it is.
void decommit_free_block(xmem::GuestAddr heap, xmem::GuestAddr block, uint32_t units);
// RtlpGrowBlockInPlace, 0x00148A3C (stdcall: heap, flags, busy block, size, allocation index): grows a busy block to
// `index` units without moving it, from the free block after it or from newly committed pages; TRUE when it did.
uint8_t grow_block_in_place(xmem::GuestAddr heap, uint32_t flags, xmem::GuestAddr block, uint32_t size, uint32_t index);

// ---- The heap's entry points (heap_core.cpp) ----
// HEAP_* flags the code reads.
constexpr uint32_t kHeapNoSerialize = 0x01;
constexpr uint32_t kHeapGrowable = 0x02;
constexpr uint32_t kHeapGenerateExceptions = 0x04;
constexpr uint32_t kHeapZeroMemory = 0x08;
// RtlpExtendHeap, 0x00148F87 (stdcall: heap, bytes): a free block of at least `bytes`, from an existing segment's
// uncommitted pages or a new segment; 0 when there is none.
xmem::GuestAddr extend_heap(xmem::GuestAddr heap, uint32_t bytes);
// RtlCreateHeap, 0x001493B8 (stdcall: flags, base, reserve, commit, lock, parameters): a new heap, or 0. XapiInitProcess
// (0x0014AE08) makes the process heap with it (no base or lock, parameters of length 0x30 and all 0); a caller-supplied
// base is not decompiled.
xmem::GuestAddr create_heap(uint32_t flags, xmem::GuestAddr base, uint32_t reserve, uint32_t commit, xmem::GuestAddr lock,
                            xmem::GuestAddr parameters);
// RtlDestroyHeap, 0x001489AD (stdcall: heap): releases the heap's virtual blocks, record segments and segments; 0.
xmem::GuestAddr destroy_heap(xmem::GuestAddr heap);
// RtlAllocateHeap, 0x001497DC (stdcall: heap, flags, size): the user pointer of a new block of `size` bytes, or 0.
xmem::GuestAddr allocate(xmem::GuestAddr heap, uint32_t flags, uint32_t size);
// RtlFreeHeap, 0x00149F5E (stdcall: heap, flags, pointer): frees a block; FALSE only when a virtual block's release
// fails. A null pointer is TRUE.
uint8_t free_block(xmem::GuestAddr heap, uint32_t flags, xmem::GuestAddr pointer);

// RtlReAllocateHeap, 0x0014A12E (stdcall: heap, flags, pointer, size): the block resized in place when it can be,
// otherwise moved to a new block; 0 when the pointer is null, the size is above 0x7FFFFFFF, or no block can be had.
// A block that is not busy comes back unchanged.
xmem::GuestAddr reallocate(xmem::GuestAddr heap, uint32_t flags, xmem::GuestAddr pointer, uint32_t size);
constexpr uint32_t kHeapReallocInPlaceOnly = 0x10;

// ---- XAPI (heap_api.cpp) ----
// GetProcessHeap, 0x0014A838.
xmem::GuestAddr process_heap();
// HeapFree, 0x0014A821 (stdcall: heap, flags, pointer): RtlFreeHeap's result as a BOOL.
uint32_t heap_free(xmem::GuestAddr heap, uint32_t flags, xmem::GuestAddr pointer);
// LocalAlloc (and GlobalAlloc), 0x0014A83E (stdcall: flags, size): a block from the process heap, zeroed for
// LMEM_ZEROINIT (0x40); no other flag is supported.
xmem::GuestAddr local_alloc(uint32_t flags, uint32_t size);
// LocalFree (and GlobalFree), 0x0014A85B (stdcall: pointer): 0 when freed, the pointer when not.
xmem::GuestAddr local_free(xmem::GuestAddr pointer);
// HeapDestroy, 0x0014A805 (stdcall: heap): TRUE, or FALSE with last error 6 (ERROR_INVALID_HANDLE) when RtlDestroyHeap
// does not return 0, which it always does.
uint32_t heap_destroy(xmem::GuestAddr heap);

}  // namespace game::xapi
