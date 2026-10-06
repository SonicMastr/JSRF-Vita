// XAPILIB's heap: its entry points (spec M11 §4 items 5-6): extending, creating and destroying the heap, and the
// allocator and the free, as the disassembly does them. The original guards the lock with SEH (__try/__finally, the
// stubs 0x00149F4B and 0x0014A11B); here each path leaves the lock itself, at the point the original's path does.
#include <cstdint>
#include <cstring>

#include "game/global.h"
#include "game/kernel.h"
#include "xapi/heap.h"

namespace game::xapi {
namespace {

// The defaults RtlCreateHeap takes for parameters the caller leaves 0, from the XBE's data (the process heap gets them
// all: XapiInitProcess passes no parameters).
constexpr xmem::GuestAddr kDefaultSegmentReserve = 0x0022DFD4;
constexpr xmem::GuestAddr kDefaultSegmentCommit = 0x0022DFD8;
constexpr xmem::GuestAddr kDefaultDeCommitTotalFree = 0x0022DFDC;
constexpr xmem::GuestAddr kDefaultDeCommitFreeBlock = 0x0022DFE0;
// NtGlobalFlag-shaped bytes the heap tests. Nothing writes them (they are .bss, heap survey §8), so they are 0.
constexpr xmem::GuestAddr kGlobalFlagHeapTagging = 0x0027DCD9;   // bit 3: heap tags
constexpr xmem::GuestAddr kGlobalFlagHeapFlags = 0x0027DCDA;     // bit 5: or 0x80 into the heap's flags

// RTL_HEAP_PARAMETERS, 0x30 bytes, as RtlCreateHeap reads it. XapiInitProcess (0x0014AE08) passes one with Length
// 0x30 and every other field 0, so the process heap takes every default.
struct HeapParameters {
    uint32_t length;                         // +0x00 must be 0x30, or the parameters are ignored
    uint32_t segment_reserve;                // +0x04
    uint32_t segment_commit;                 // +0x08
    uint32_t decommit_free_block_threshold;  // +0x0C bytes
    uint32_t decommit_total_free_threshold;  // +0x10 bytes
    uint32_t maximum_allocation_size;        // +0x14
    uint32_t virtual_memory_threshold;       // +0x18 bytes
    uint32_t initial_commit;                 // +0x1C used only with a caller-supplied base
    uint32_t initial_reserve;                // +0x20
    xmem::GuestAddr commit_routine;          // +0x24
    uint32_t reserved[2];                    // +0x28
};
static_assert(sizeof(HeapParameters) == 0x30 && offsetof(HeapParameters, commit_routine) == 0x24,
              "RTL_HEAP_PARAMETERS (RtlCreateHeap 0x001493B8)");

uint32_t round_up(uint32_t value, uint32_t to) {
    return (value + to - 1) & ~(to - 1);
}

uint8_t* in_use_bitmap(Heap& heap) {
    return reinterpret_cast<uint8_t*>(heap.free_lists_in_use);
}

// The lowest set bit of a non-zero value: the helper 0x0014B6C0 (BSF EAX, ECX; RET), whose 4 bytes are too few for a
// row of their own.
uint32_t lowest_set_bit(uint32_t value) {
    uint32_t bit = 0;
    while ((value & 1) == 0) {
        value >>= 1;
        ++bit;
    }
    return bit;
}

// RemoveEntryList on a free block, toggling its list's bit when a small list empties: the allocator's inlined form,
// which has no fill-pattern check. The exact-fit path (0x0014985B) toggles with no size test, but it sees only small
// blocks once allocate refuses a size that wraps to no units; the merge with a free block after a split (CMP CX,0x80;
// JNC) can see a list-0 block, whose list has no bit.
void take_off_list(Heap& heap, xmem::GuestAddr block) {
    HeapEntry& entry = entry_at(block);
    const xmem::GuestAddr flink = entry.free_links.flink, blink = entry.free_links.blink;
    list_at(blink).flink = flink;
    list_at(flink).blink = blink;
    if (flink == blink && entry.size < 0x80) in_use_bitmap(heap)[entry.size >> 3] ^= uint8_t(1u << (entry.size & 7));
}

}  // namespace

// 0x00148F87. Each of the 64 segments in turn is asked for the pages, when it has enough uncommitted pages in one
// range; the first that commits them gives a block, which is coalesced with its free neighbours and freed. Otherwise
// a growable heap takes the first empty segment slot for a new segment: it reserves max(bytes + 0x1000,
// SegmentReserve), halving down to bytes + 0x1000 while the reserve fails, adds the reserve to SegmentReserve, commits
// max(bytes + 0x1000, SegmentCommit) and initializes the segment; its first block is returned. A failure after the
// reserve releases it (MEM_RELEASE with the reserved size, as the original passes it).
xmem::GuestAddr extend_heap(xmem::GuestAddr heap_address, uint32_t bytes) {
    Heap& heap = heap_at(heap_address);
    const uint32_t pages = (bytes + 0xFFF) >> 12;
    uint32_t commit_size = pages << 12;
    uint8_t empty_slot = 0x40;
    for (uint8_t index = 0; index < 0x40; ++index) {
        const xmem::GuestAddr segment = heap.segments[index];
        if (segment == 0) {
            if (empty_slot == 0x40) empty_slot = index;
            continue;
        }
        const HeapSegment& s = segment_at(segment);
        if (pages > s.number_of_uncommitted_pages || commit_size > s.largest_uncommitted_range) continue;
        const xmem::GuestAddr committed = find_and_commit_pages(heap_address, segment, &commit_size, 0);
        if (committed == 0) continue;
        commit_size >>= 4;
        const xmem::GuestAddr merged = coalesce_free_blocks(heap_address, committed, &commit_size, 0);
        insert_free_block(heap_address, merged, commit_size);
        return merged;
    }
    if (empty_slot == 0x40 || (heap.flags & kHeapGrowable) == 0) return 0;

    xmem::GuestAddr base = 0;
    const uint32_t least = bytes + 0x1000;
    uint32_t reserve = least > heap.segment_reserve ? least : heap.segment_reserve;
    kernel::NtStatus status = kernel::allocate_virtual_memory(&base, 0, &reserve, kMemReserve, kPageReadWrite);
    while (status < 0 && reserve != least) {
        reserve >>= 1;
        if (reserve < least) reserve = least;
        status = kernel::allocate_virtual_memory(&base, 0, &reserve, kMemReserve, kPageReadWrite);
    }
    if (status < 0) return 0;
    heap.segment_reserve += reserve;
    uint32_t commit = least > heap.segment_commit ? least : heap.segment_commit;
    status = kernel::allocate_virtual_memory(&base, 0, &commit, kMemCommit, kPageReadWrite);
    if (status >= 0 &&
        initialize_heap_segment(heap_address, base, empty_slot, 0, base, base + commit, base + reserve) == 0)
        status = kernel::NtStatus(0xC0000017);   // STATUS_NO_MEMORY
    if (status < 0) {
        kernel::free_virtual_memory(&base, &reserve, kMemRelease);
        return 0;
    }
    return segment_at(base).first_entry;
}

// 0x001493B8. Copies the parameters when their length is 0x30 (the original does so under SEH; a bad pointer is outside
// the contract) and fills the settings left 0 from the defaults in the XBE's data. Rounds the reserve and commit to
// pages (no commit: one page, and a reserve of 256 KB when none is given; no reserve: the commit rounded to 64 KB),
// reserves and commits the heap, and lays out its first page: the HEAP header, eight uncommitted-range records after
// it, the critical section after those (when the heap is serialized and no lock is given), and segment 0 at the next
// 16-byte boundary after header + 0x80 bytes.
xmem::GuestAddr create_heap(uint32_t flags, xmem::GuestAddr base, uint32_t reserve, uint32_t commit,
                            xmem::GuestAddr lock, xmem::GuestAddr parameters) {
    HeapParameters settings = {};
    if (parameters != 0 && global<uint32_t>(parameters) == sizeof(HeapParameters))
        std::memcpy(&settings, xmem::host<uint8_t>(parameters), sizeof settings);
    if ((global<uint8_t>(kGlobalFlagHeapFlags) & 0x20) != 0) flags |= 0x80;
    if (settings.segment_reserve == 0) settings.segment_reserve = global<uint32_t>(kDefaultSegmentReserve);
    if (settings.segment_commit == 0) settings.segment_commit = global<uint32_t>(kDefaultSegmentCommit);
    if (settings.decommit_free_block_threshold == 0)
        settings.decommit_free_block_threshold = global<uint32_t>(kDefaultDeCommitFreeBlock);
    if (settings.decommit_total_free_threshold == 0)
        settings.decommit_total_free_threshold = global<uint32_t>(kDefaultDeCommitTotalFree);
    if (settings.maximum_allocation_size == 0) settings.maximum_allocation_size = 0x7FFDEFFF;
    if (settings.virtual_memory_threshold == 0 || settings.virtual_memory_threshold > 0xFF000)
        settings.virtual_memory_threshold = 0xFF000;
    if (commit == 0) {
        commit = 0x1000;
        reserve = reserve == 0 ? 0x40000 : round_up(reserve, 0x1000);
    } else {
        commit = round_up(commit, 0x1000);
        reserve = reserve == 0 ? round_up(commit, 0x10000) : round_up(reserve, 0x1000);
    }
    uint32_t header_size = 0x590;   // the HEAP alone; 0x5AC with its own critical section
    if ((flags & kHeapNoSerialize) == 0) {
        if (lock != 0) {
            flags |= 0x80000000;   // the caller's lock
        } else {
            header_size = 0x5AC;
            lock = 0xFFFFFFFF;     // "make one"
        }
    } else if (lock != 0) {
        return 0;
    }
    if (base != 0) unreachable("RtlCreateHeap: a caller-supplied base (XapiInitProcess passes none, heap survey §8)");
    if (settings.commit_routine != 0) return 0;   // a commit routine needs a caller-supplied base

    xmem::GuestAddr heap_address = 0;
    if (kernel::allocate_virtual_memory(&heap_address, 0, &reserve, kMemReserve, kPageReadWrite) < 0) return 0;
    const uint32_t segment_flags = 0;
    if (commit == 0) commit = 0x1000;
    xmem::GuestAddr committed_base = heap_address;
    xmem::GuestAddr uncommitted = heap_address;
    if (kernel::allocate_virtual_memory(&committed_base, 0, &commit, kMemCommit, kPageReadWrite) < 0) {
        kernel::free_virtual_memory(&heap_address, &reserve, kMemRelease);
        return 0;
    }
    uncommitted += commit;

    // Eight uncommitted-range records right after the header (at the next 8-byte boundary), each linked to the next
    // through its first dword, from the heap's unused list (Heap+0x4C).
    xmem::GuestAddr record = (heap_address + 0x597) & 0xFFFFFFF8;
    xmem::GuestAddr link = heap_address + uint32_t(offsetof(Heap, unused_uncommitted_ranges));
    for (int i = 0; i < 8; ++i) {
        global<xmem::GuestAddr>(link) = record;
        link = record;
        record += sizeof(UncommittedRange);
    }
    const xmem::GuestAddr after_records = record;
    global<xmem::GuestAddr>(link) = 0;
    if ((global<uint8_t>(kGlobalFlagHeapTagging) & 8) != 0)
        unreachable("RtlCreateHeap: heap tagging (the flag byte 0x0027DCD9 has no writer, heap survey §8)");
    const uint32_t header_bytes = (header_size + 0x80 + 0xF) & 0xFFFFFFF0;

    Heap& heap = heap_at(heap_address);
    heap.entry.size = uint16_t(header_bytes >> 4);
    heap.entry.flags = kEntryBusy;
    heap.signature = 0xEEFFEEFF;
    heap.flags = flags;
    heap.force_flags = flags & 0x6001007D;
    heap.free_lists_in_use_terminate = 0xFFFF;   // OR WORD PTR [heap + 0x170], 0xFFFF
    heap.header_validate_length = uint16_t(after_records - heap_address);
    heap.header_validate_copy = 0;
    for (uint32_t i = 0; i < 128; ++i) {
        const xmem::GuestAddr list = free_list(heap_address, i);
        list_at(list).blink = list;
        list_at(list).flink = list;
    }
    const xmem::GuestAddr virtual_blocks = heap_address + uint32_t(offsetof(Heap, virtual_allocd_blocks));
    heap.virtual_allocd_blocks.blink = virtual_blocks;
    heap.virtual_allocd_blocks.flink = heap.virtual_allocd_blocks.blink;
    if (lock == 0xFFFFFFFF) {
        lock = after_records;
        kernel::initialize_critical_section(lock);
    }
    heap.lock_variable = lock;
    if (initialize_heap_segment(heap_address, heap_address + header_bytes, 0, segment_flags, committed_base,
                                uncommitted, committed_base + reserve) == 0)
        return 0;
    heap.process_heaps_list_index = 0;
    heap.segment_reserve = settings.segment_reserve;
    heap.segment_commit = settings.segment_commit;
    heap.decommit_free_block_threshold = settings.decommit_free_block_threshold >> 4;
    heap.decommit_total_free_threshold = settings.decommit_total_free_threshold >> 4;
    heap.maximum_allocation_size = settings.maximum_allocation_size;
    heap.virtual_memory_threshold = (settings.virtual_memory_threshold + 0xF) >> 4;
    heap.commit_routine = settings.commit_routine;
    heap.align_round = 0x1F;
    heap.align_mask = 0xFFFFFFF0;
    return heap_address;
}

// 0x001489AD. Each virtual block's reservation is released (its link read first), the lock forgotten unless the heap
// is unserialized, then the record segments and the segments from 63 down to 0, so segment 0, which holds the heap
// itself, goes last. No lock is taken and nothing is checked. It always returns 0. Destroying the process heap would
// tear down every allocation; its only caller, HeapDestroy from the pool teardown 0x001436D0, is gated (spec M11-D4).
xmem::GuestAddr destroy_heap(xmem::GuestAddr heap_address) {
    if (heap_address == 0) return 0;
    if (heap_address == process_heap())
        unreachable("RtlDestroyHeap: the process heap (HeapDestroy's one caller, 0x001436D0, is gated, heap survey §7)");
    Heap& heap = heap_at(heap_address);
    const xmem::GuestAddr head = heap_address + uint32_t(offsetof(Heap, virtual_allocd_blocks));
    for (xmem::GuestAddr block = list_at(head).flink; block != head;) {
        xmem::GuestAddr release = block;
        block = list_at(block).flink;
        uint32_t size = 0;
        kernel::free_virtual_memory(&release, &size, kMemRelease);
    }
    if ((heap.flags & kHeapNoSerialize) == 0) heap.lock_variable = 0;
    xmem::GuestAddr ucr = heap.ucr_segments;
    heap.ucr_segments = 0;
    while (ucr != 0) {
        xmem::GuestAddr release = ucr;
        ucr = ucr_segment_at(ucr).next;
        uint32_t size = 0;
        kernel::free_virtual_memory(&release, &size, kMemRelease);
    }
    for (int index = 63; index >= 0; --index) {
        const xmem::GuestAddr segment = heap.segments[index];
        if (segment != 0) destroy_heap_segment(segment);
    }
    return 0;
}

// 0x001497DC. The request is rounded to an allocation of (size + 0x1F) & ~0xF bytes (a 16-byte entry included; a size
// of 0 counts as 1) and taken, under the heap's lock unless HEAP_NO_SERIALIZE:
//   - an exact fit from the tail of its small list (under 0x80 units), keeping only the block's LAST_ENTRY flag;
//   - otherwise from the tail of the first non-empty larger small list, found through the in-use bitmap;
//   - otherwise from list 0, ascending, the first block at least as big, or from a block extend_heap makes;
//   - above the virtual-memory threshold, from a reservation of its own (growable heaps only), linked into the heap's
//     list of virtual blocks.
// A split leaves the rest free (merged with a free block after it); a rest of one unit is absorbed. The lock is left
// before HEAP_ZERO_MEMORY zeroes the `size` bytes. A failure returns 0 (HEAP_GENERATE_EXCEPTIONS is never passed).
xmem::GuestAddr allocate(xmem::GuestAddr heap_address, uint32_t flags, uint32_t size) {
    Heap& heap = heap_at(heap_address);
    bool locked = false;
    flags |= heap.force_flags;
    const uint32_t allocation_size = ((size != 0 ? size : 1) + 0x1F) & 0xFFFFFFF0;
    const uint32_t index = allocation_size >> 4;
    // A size of 0xFFFFFFE1 or more wraps to 0 units (no overflow test, heap survey §5.2). The original would then take
    // list 0's tail as an exact fit and toggle a bit past the 16-byte in-use bitmap, in the heap's header. The CRT
    // refuses such sizes, and the direct callers pass buffer and file sizes far below them (heap survey §6.1).
    if (index == 0) unreachable("RtlAllocateHeap: a size above 0xFFFFFFE0 wrapped to 0 units (heap survey §5.2)");
    if ((flags & kHeapNoSerialize) == 0) {
        kernel::enter_critical_section(heap.lock_variable);
        locked = true;
    }
    const auto leave = [&] {
        if (locked) kernel::leave_critical_section(heap.lock_variable);
        locked = false;
    };
    const auto fail = [&]() -> xmem::GuestAddr {
        if ((flags & kHeapGenerateExceptions) != 0)
            unreachable("RtlAllocateHeap: HEAP_GENERATE_EXCEPTIONS (no caller passes it, heap survey §8)");
        leave();
        return 0;
    };

    xmem::GuestAddr block = 0;
    bool exact = false;
    if (index < 0x80) {
        const xmem::GuestAddr list = free_list(heap_address, index);
        if (list_at(list).flink != list) {
            block = list_at(list).blink - 8;
            exact = true;
        } else {
            // The first non-empty list above, from the in-use bitmap: the bits from `index` up in its dword, then the
            // dwords after it.
            uint32_t word = index >> 5;
            uint32_t bits = heap.free_lists_in_use[word] & ~((1u << (index & 31)) - 1);
            while (bits == 0 && word < 3) bits = heap.free_lists_in_use[++word];
            if (bits != 0) block = list_at(free_list(heap_address, word * 32 + lowest_set_bit(bits))).blink - 8;
        }
    } else if (index > heap.virtual_memory_threshold) {
        if ((heap.flags & kHeapGrowable) == 0) return fail();   // STATUS_BUFFER_TOO_SMALL
        xmem::GuestAddr base = 0;
        uint32_t bytes = allocation_size + 0x20;
        // MEM_NOZERO unless the caller wants zeroed memory: ~(flags << 20) & 0x800000.
        const uint32_t type = kMemCommit | (~(flags << 20) & kMemNoZero);
        if (kernel::allocate_virtual_memory(&base, 0, &bytes, type, kPageReadWrite) < 0) return fail();
        std::memset(xmem::host<uint8_t>(base), 0, 0x30);
        HeapEntry& busy = entry_at(base + 0x20);
        busy.size = uint16_t(bytes - size);
        busy.flags = kEntryBusy | kEntryExtraPresent | kEntryVirtualAlloc;
        global<uint32_t>(base + 0x18) = bytes;   // committed size
        global<uint32_t>(base + 0x1C) = bytes;   // reserved size
        // InsertTailList(&heap.virtual_allocd_blocks, base).
        const xmem::GuestAddr head = heap_address + uint32_t(offsetof(Heap, virtual_allocd_blocks));
        const xmem::GuestAddr last = list_at(head).blink;
        list_at(base).flink = head;
        list_at(base).blink = last;
        list_at(last).flink = base;
        list_at(head).blink = base;
        leave();
        return base + 0x30;
    }

    if (exact) {
        HeapEntry& e = entry_at(block);
        const uint8_t old_flags = e.flags;
        take_off_list(heap, block);
        heap.total_free_size -= index;
        e.flags = uint8_t((old_flags & kEntryLastEntry) | kEntryBusy);
        e.unused_bytes = uint8_t(allocation_size - size);
        e.small_tag_index = 0;
    } else {
        if (block != 0) {
            take_off_list(heap, block);
        } else {
            // List 0: its largest block (the tail) must be big enough; then the first from the head that is.
            const xmem::GuestAddr head = free_list(heap_address, 0);
            const xmem::GuestAddr tail = list_at(head).blink;
            if (head != tail && entry_at(tail - 8).size >= index) {
                for (xmem::GuestAddr link = list_at(head).flink; link != head; link = list_at(link).flink) {
                    if (entry_at(link - 8).size >= index) {
                        block = link - 8;
                        break;
                    }
                }
            }
            if (block == 0) {
                block = extend_heap(heap_address, allocation_size);
                if (block == 0) return fail();   // STATUS_NO_MEMORY
            }
            // RemoveEntryList: list 0, and extend_heap's block is in list 0 too, so no bit to toggle.
            const HeapEntry& e = entry_at(block);
            list_at(e.free_links.blink).flink = e.free_links.flink;
            list_at(e.free_links.flink).blink = e.free_links.blink;
        }

        HeapEntry& e = entry_at(block);
        uint8_t old_flags = e.flags;
        heap.total_free_size -= e.size;
        e.flags = kEntryBusy;
        uint32_t free_size = uint32_t(e.size) - index;
        e.size = uint16_t(index);
        e.unused_bytes = uint8_t(allocation_size - size);
        e.small_tag_index = 0;
        if (free_size == 1) {
            // One unit left: absorbed into the allocation.
            e.size = uint16_t(e.size + 1);
            e.unused_bytes = uint8_t(e.unused_bytes + 0x10);
        } else if (free_size != 0) {
            const xmem::GuestAddr split = block + index * 16;
            HeapEntry& rest = entry_at(split);
            rest.flags = old_flags;
            rest.previous_size = uint16_t(index);
            rest.segment_index = e.segment_index;
            rest.size = uint16_t(free_size);
            if ((old_flags & kEntryLastEntry) != 0) {
                rest.flags &= kEntryLastEntry;
                link_free_block(heap_address, split);
                heap.total_free_size += free_size;
            } else {
                const xmem::GuestAddr next = split + free_size * 16;
                HeapEntry& after = entry_at(next);
                if ((after.flags & kEntryBusy) != 0) {
                    after.previous_size = uint16_t(free_size);
                    rest.flags &= kEntryLastEntry;
                    link_free_block(heap_address, split);
                    heap.total_free_size += free_size;
                } else {
                    rest.flags = after.flags;
                    take_off_list(heap, next);
                    heap.total_free_size -= after.size;
                    free_size += after.size;
                    if (free_size > 0xFF00) {
                        insert_free_block(heap_address, split, free_size);
                    } else {
                        rest.size = uint16_t(free_size);
                        if ((rest.flags & kEntryLastEntry) == 0)
                            entry_at(split + free_size * 16).previous_size = uint16_t(free_size);
                        rest.flags &= kEntryLastEntry;
                        link_free_block(heap_address, split);
                        heap.total_free_size += free_size;
                    }
                }
            }
            old_flags = 0;
            if ((entry_at(split).flags & kEntryLastEntry) != 0)
                segment_at(heap.segments[entry_at(split).segment_index]).last_entry_in_segment = split;
        }
        // No split: the block stays its segment's last when it was.
        if ((old_flags & kEntryLastEntry) != 0) e.flags |= kEntryLastEntry;
    }

    const xmem::GuestAddr pointer = block + 0x10;
    leave();
    if ((flags & kHeapZeroMemory) != 0) std::memset(xmem::host<uint8_t>(pointer), 0, size);
    return pointer;
}

// 0x00149F5E. A virtual block is unlinked, the lock left, and its reservation released. Otherwise the block is coalesced
// with its free neighbours and goes, keeping only its LAST_ENTRY flag:
//   - under 0x80 units, to the tail of its small list;
//   - when it is at least DeCommitFreeBlockThreshold units and the heap's free total would reach
//     DeCommitTotalFreeThreshold, to decommit_free_block;
//   - up to 0xFF00 units, into list 0; beyond, through insert_free_block.
uint8_t free_block(xmem::GuestAddr heap_address, uint32_t flags, xmem::GuestAddr pointer) {
    if (pointer == 0) return 1;
    Heap& heap = heap_at(heap_address);
    bool locked = false;
    uint8_t result = 1;
    flags |= heap.force_flags;
    xmem::GuestAddr block = pointer - 0x10;
    if ((flags & kHeapNoSerialize) == 0) {
        kernel::enter_critical_section(heap.lock_variable);
        locked = true;
    }
    if ((entry_at(block).flags & kEntryVirtualAlloc) != 0) {
        xmem::GuestAddr base = block - 0x20;
        const xmem::GuestAddr flink = list_at(base).flink, blink = list_at(base).blink;
        list_at(blink).flink = flink;
        list_at(flink).blink = blink;
        if (locked) kernel::leave_critical_section(heap.lock_variable);
        locked = false;
        uint32_t size = 0;
        if (kernel::free_virtual_memory(&base, &size, kMemRelease) < 0) result = 0;
    } else {
        uint32_t free_size = entry_at(block).size;
        block = coalesce_free_blocks(heap_address, block, &free_size, 0);
        HeapEntry& e = entry_at(block);
        if (free_size < 0x80) {
            e.flags &= kEntryLastEntry;
            link_free_block(heap_address, block);
            heap.total_free_size += free_size;
        } else if (free_size >= heap.decommit_free_block_threshold &&
                   heap.total_free_size + free_size >= heap.decommit_total_free_threshold) {
            decommit_free_block(heap_address, block, free_size);
        } else if (free_size <= 0xFF00) {
            e.flags &= kEntryLastEntry;
            link_free_block(heap_address, block);
            heap.total_free_size += free_size;
        } else {
            insert_free_block(heap_address, block, free_size);
        }
    }
    if (locked) kernel::leave_critical_section(heap.lock_variable);
    return result;
}

}  // namespace game::xapi
