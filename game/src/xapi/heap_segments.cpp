// XAPILIB's heap: coalescing, page commits and decommits, segments, and growing a block in place (spec M11 §4 items
// 3-4). Store orders follow the disassembly; the comments name the subtleties a different order would change.
#include <cstdint>
#include <cstring>

#include "game/global.h"
#include "game/kernel.h"
#include "xapi/heap.h"

namespace game::xapi {
namespace {

// The segment a block belongs to.
HeapSegment& segment_of(Heap& heap, const HeapEntry& entry) {
    return segment_at(heap.segments[entry.segment_index]);
}

}  // namespace

// 0x001485F2. First the block before (found through its previous size), when it is a different block, is free, and the
// two together fit in 0xFF00 units; then the block after, unless the block is its segment's last, under the same
// conditions. When remove_from_list is set, the block is itself on a free list and is unlinked (and its size taken from
// TotalFreeSize) before its first merge. A merged block keeps only the LAST_ENTRY flag of the last block in it, and the
// block after it learns its new previous size.
xmem::GuestAddr coalesce_free_blocks(xmem::GuestAddr heap_address, xmem::GuestAddr block, uint32_t* free_size,
                                     uint8_t remove_from_list) {
    Heap& heap = heap_at(heap_address);
    bool remove = remove_from_list != 0;

    const xmem::GuestAddr previous = block - uint32_t(entry_at(block).previous_size) * 16;
    if (previous != block && (entry_at(previous).flags & kEntryBusy) == 0 &&
        uint32_t(entry_at(previous).size) + *free_size <= 0xFF00) {
        if (remove) {
            unlink_free_block(heap_address, block);
            heap.total_free_size -= entry_at(block).size;
            remove = false;
        }
        unlink_free_block(heap_address, previous);
        HeapEntry& merged = entry_at(previous);
        merged.flags = entry_at(block).flags & kEntryLastEntry;
        if ((merged.flags & kEntryLastEntry) != 0) segment_of(heap, merged).last_entry_in_segment = previous;
        *free_size += merged.size;
        heap.total_free_size -= merged.size;
        merged.size = uint16_t(*free_size);
        block = previous;
        if ((merged.flags & kEntryLastEntry) == 0) entry_at(block + *free_size * 16).previous_size = uint16_t(*free_size);
    }

    HeapEntry& entry = entry_at(block);
    if ((entry.flags & kEntryLastEntry) != 0) return block;
    const xmem::GuestAddr next = block + *free_size * 16;
    const HeapEntry& following = entry_at(next);
    if ((following.flags & kEntryBusy) != 0 || uint32_t(following.size) + *free_size > 0xFF00) return block;
    if (remove) {
        unlink_free_block(heap_address, block);
        heap.total_free_size -= entry.size;
    }
    entry.flags = following.flags & kEntryLastEntry;
    if ((entry.flags & kEntryLastEntry) != 0) segment_of(heap, entry).last_entry_in_segment = block;
    unlink_free_block(heap_address, next);
    *free_size += following.size;
    heap.total_free_size -= following.size;
    entry.size = uint16_t(*free_size);
    if ((entry.flags & kEntryLastEntry) == 0) entry_at(block + *free_size * 16).previous_size = uint16_t(*free_size);
    return block;
}

// 0x00148435. The first range of at least *size bytes (starting at `address`, when that is not 0) is committed with
// NtAllocateVirtualMemory(MEM_COMMIT, PAGE_READWRITE), which may round *size up. The committed pages become a block at
// the range's start, whose previous block is found:
//   - as the segment's last entry when that is LAST_ENTRY and ends where the range starts;
//   - otherwise by walking from the end of the range before (or the segment's first entry) to the last block before
//     this range. The walk fails, and 0 is returned with the pages left committed and counted, when the block before
//     the range is not where the walk ends.
// The range shrinks from its start; an emptied one is unlinked and its record returned, and the new block is the
// segment's last entry when the range reached the segment's end (otherwise the first entry is). The largest-range
// field is recomputed when the range was the largest.
xmem::GuestAddr find_and_commit_pages(xmem::GuestAddr heap_address, xmem::GuestAddr segment_address, uint32_t* size,
                                      xmem::GuestAddr address) {
    Heap& heap = heap_at(heap_address);
    HeapSegment& segment = segment_at(segment_address);
    xmem::GuestAddr previous_range = 0;
    xmem::GuestAddr link = segment_address + uint32_t(offsetof(HeapSegment, uncommitted_ranges));
    xmem::GuestAddr range = segment.uncommitted_ranges;
    while (range != 0) {
        const UncommittedRange& r = range_at(range);
        if (r.size >= *size && (address == 0 || r.address == address)) break;
        previous_range = range;
        link = range;
        range = r.next;
    }
    if (range == 0) return 0;

    UncommittedRange& r = range_at(range);
    xmem::GuestAddr new_block = r.address;
    if (heap.commit_routine != 0)
        unreachable("RtlpFindAndCommitPages: a heap with a commit routine (the process heap has none, heap survey §8)");
    if (kernel::allocate_virtual_memory(&new_block, 0, size, kMemCommit, kPageReadWrite) < 0) return 0;
    segment.number_of_uncommitted_pages -= *size >> 12;
    if (segment.largest_uncommitted_range == r.size) segment.largest_uncommitted_range = 0;

    xmem::GuestAddr previous_block = segment.last_entry_in_segment;
    const HeapEntry& last = entry_at(previous_block);
    if (!((last.flags & kEntryLastEntry) != 0 && previous_block + uint32_t(last.size) * 16 == r.address)) {
        previous_block = previous_range == 0 ? segment.first_entry
                                             : range_at(previous_range).address + range_at(previous_range).size;
        if ((entry_at(previous_block).flags & kEntryLastEntry) == 0) {
            xmem::GuestAddr walk = previous_block;
            for (;;) {
                previous_block = walk;
                walk += uint32_t(entry_at(walk).size) * 16;
                if (walk >= segment.last_valid_entry || entry_at(walk).size == 0) {
                    if (walk != new_block) return 0;
                    break;
                }
                if ((entry_at(walk).flags & kEntryLastEntry) != 0) {
                    previous_block = walk;
                    break;
                }
            }
        }
    }

    HeapEntry& before = entry_at(previous_block);
    HeapEntry& block = entry_at(new_block);
    before.flags &= uint8_t(~kEntryLastEntry);
    r.address += *size;
    r.size -= *size;
    if (r.size == 0) {
        if (r.address == segment.last_valid_entry) {
            block.flags = kEntryLastEntry;
            segment.last_entry_in_segment = new_block;
        } else {
            block.flags = 0;
            segment.last_entry_in_segment = segment.first_entry;
        }
        global<xmem::GuestAddr>(link) = r.next;
        return_uncommitted_range(segment_address, range);
        --segment.number_of_uncommitted_ranges;
    } else {
        block.flags = kEntryLastEntry;
        segment.last_entry_in_segment = new_block;
    }
    block.segment_index = before.segment_index;
    block.size = uint16_t(*size >> 4);
    block.previous_size = before.size;
    if ((block.flags & kEntryLastEntry) == 0) entry_at(new_block + uint32_t(block.size) * 16).previous_size = block.size;

    if (segment.largest_uncommitted_range == 0) {
        for (xmem::GuestAddr each = segment.uncommitted_ranges; each != 0; each = range_at(each).next)
            if (range_at(each).size >= segment.largest_uncommitted_range)
                segment.largest_uncommitted_range = range_at(each).size;
    }
    return new_block;
}

// 0x00148E69. The segment's first block is the first 16-byte boundary after its 0x44-byte header. When that block's
// entry is not already committed (it is for the process heap), the pages up to it are committed first, and FALSE is
// returned when they cannot be (or lie past the commit limit). The divisions by 0x1000 are IDIVs of positive values.
// Then the header is filled, the pages after the committed part are recorded as uncommitted, the segment goes into the
// heap's table, and the committed space after the header becomes one free LAST_ENTRY block.
uint8_t initialize_heap_segment(xmem::GuestAddr heap_address, xmem::GuestAddr segment_address, uint8_t segment_index,
                                uint32_t flags, xmem::GuestAddr base, xmem::GuestAddr uncommitted,
                                xmem::GuestAddr commit_limit) {
    const uint32_t number_of_pages = uint32_t(int32_t(commit_limit - base) / 0x1000);
    const xmem::GuestAddr first_entry = (segment_address + 0x57) & 0xFFFFFFF0;
    // A segment at the heap's own base follows the heap's entry; another has no block before it.
    const uint16_t previous_size = heap_address == base ? heap_at(heap_address).entry.size : 0;
    const uint16_t header_units = uint16_t(int32_t(first_entry - segment_address) >> 4);
    if (first_entry + 0x10 >= uncommitted) {
        if (first_entry + 0x10 >= commit_limit) return 0;
        uint32_t size = first_entry - uncommitted + 0x10;
        if (kernel::allocate_virtual_memory(&uncommitted, 0, &size, kMemCommit, kPageReadWrite) < 0) return 0;
        uncommitted += size;
    }
    const uint32_t uncommitted_pages = uint32_t(int32_t(commit_limit - uncommitted) / 0x1000);

    HeapSegment& segment = segment_at(segment_address);
    segment.entry.previous_size = previous_size;
    segment.entry.size = header_units;
    segment.flags = flags;
    segment.heap = heap_address;
    segment.base_address = base;
    segment.entry.flags = kEntryBusy;
    segment.last_valid_entry = base + number_of_pages * 0x1000;
    segment.entry.segment_index = segment_index;
    segment.signature = 0xFFEEFFEE;
    segment.first_entry = first_entry;
    segment.number_of_pages = number_of_pages;
    segment.number_of_uncommitted_pages = uncommitted_pages;
    if (uncommitted_pages != 0) insert_uncommitted_pages(segment_address, uncommitted, uncommitted_pages << 12);

    heap_at(heap_address).segments[segment_index] = segment_address;
    HeapEntry& first = entry_at(first_entry);
    const uint32_t units = uint32_t(int32_t(uncommitted - first_entry) >> 4);
    first.flags = kEntryLastEntry;
    segment.last_entry_in_segment = first_entry;
    first.previous_size = segment.entry.size;
    first.segment_index = segment_index;
    insert_free_block(heap_address, first_entry, units);
    return 1;
}

// 0x0014910E. The whole pages inside the run [block, block + units) are decommitted, and what is left on either side
// becomes free blocks:
//   - the leading part, from the block to its first page boundary, keeps the block's place and becomes LAST_ENTRY;
//   - the trailing part, from the run's last page boundary to its end, starts a new block after the uncommitted pages.
// A one-unit part would be an unusable block, so the boundary moves by a page instead and the part becomes 0x101 units.
// When the run starts on a page boundary, the block before it becomes the segment's last entry instead; when nothing
// trails, the block after the run gets a previous size of 0. When there is no whole page, no range record to be had, or
// the decommit fails, the run is freed as it is. A heap with a commit routine would never decommit (the original frees
// the run whole); the process heap has none, so that path stops, as find_and_commit_pages's does.
void decommit_free_block(xmem::GuestAddr heap_address, xmem::GuestAddr block, uint32_t units) {
    Heap& heap = heap_at(heap_address);
    if (heap.commit_routine != 0)
        unreachable("RtlpDeCommitFreeBlock: a heap with a commit routine (the process heap has none, heap survey §8)");
    HeapEntry& entry = entry_at(block);
    const xmem::GuestAddr segment_address = heap.segments[entry.segment_index];
    xmem::GuestAddr previous_free = 0;
    xmem::GuestAddr decommit_base = (block + 0xFFF) & 0xFFFFF000;
    uint32_t leading_units = uint32_t(int32_t(decommit_base - block) >> 4);
    if (uint16_t(leading_units) == 1) {
        decommit_base += 0x1000;
        leading_units = 0x101;
    } else if (entry.previous_size != 0 && decommit_base == block) {
        previous_free = block - uint32_t(entry.previous_size) * 16;
    }

    xmem::GuestAddr run_end = block + units * 16;
    xmem::GuestAddr next_block = 0;   // the block after the run, when nothing trails it
    xmem::GuestAddr decommit_end = run_end & 0xFFFFF000;
    uint32_t trailing_units = uint32_t(int32_t(run_end - decommit_end) >> 4);
    if (uint16_t(trailing_units) == 1) {
        decommit_end -= 0x1000;
        trailing_units = 0x101;
    } else if (uint16_t(trailing_units) == 0 && (entry.flags & kEntryLastEntry) == 0) {
        next_block = run_end;
    }
    const uint32_t trailing = uint16_t(trailing_units);
    const xmem::GuestAddr trailing_block = run_end - trailing * 16;
    uint32_t decommit_size = decommit_end > decommit_base ? decommit_end - decommit_base : 0;

    const auto free_whole_run = [&] { insert_free_block(heap_address, block, units); };
    if (decommit_size == 0) return free_whole_run();
    // A record is taken and given back at once: it makes sure insert_uncommitted_pages will find one.
    const xmem::GuestAddr record = take_uncommitted_range(segment_address);
    if (record == 0) return free_whole_run();
    const kernel::NtStatus status = kernel::free_virtual_memory(&decommit_base, &decommit_size, kMemDecommit);
    return_uncommitted_range(segment_address, record);
    if (status < 0) return free_whole_run();
    insert_uncommitted_pages(segment_address, decommit_base, decommit_size);
    HeapSegment& segment = segment_at(segment_address);
    segment.number_of_uncommitted_pages += decommit_size >> 12;

    if (uint16_t(leading_units) != 0) {
        entry.flags = kEntryLastEntry;
        entry.size = uint16_t(leading_units);
        heap.total_free_size += uint16_t(leading_units);
        segment.last_entry_in_segment = block;
        entry.flags &= 0xF8;
        link_free_block(heap_address, block);
    } else if (previous_free != 0) {
        entry_at(previous_free).flags |= kEntryLastEntry;
        segment.last_entry_in_segment = previous_free;
    } else if (segment.last_entry_in_segment >= decommit_base &&
               segment.last_entry_in_segment < decommit_base + decommit_size) {
        segment.last_entry_in_segment = segment.first_entry;
    }

    if (trailing != 0) {
        HeapEntry& tail = entry_at(trailing_block);
        tail.previous_size = 0;
        tail.flags = 0;
        tail.segment_index = segment.entry.segment_index;
        tail.size = uint16_t(trailing);
        entry_at(trailing_block + trailing * 16).previous_size = uint16_t(trailing);
        tail.flags &= 0xF8;
        link_free_block(heap_address, trailing_block);
        heap.total_free_size += trailing;
    } else if (next_block != 0) {
        entry_at(next_block).previous_size = 0;
    }
}

// 0x00148A3C. Fails (FALSE) when `index` is past the virtual-memory threshold. A busy block grows:
//   - when it is its segment's last, into newly committed pages right after it (find_and_commit_pages), merged with
//     any free block there; when that is still too small, it is freed again (and counted in TotalFreeSize twice, as NT
//     5.1 does) and the grow fails;
//   - otherwise into the free block after it, when the two are big enough together.
// A remainder of at most 2 units is absorbed into the block. A larger one becomes a free block after it, merged with
// the free block after that when there is one (inserted with insert_free_block when the sum passes 0xFF00 units). The
// block's unused bytes are recomputed for `size`, the new bytes are zeroed under HEAP_ZERO_MEMORY (8), and the
// settable user flags (bits 5-7) come from flags bits 9-11.
uint8_t grow_block_in_place(xmem::GuestAddr heap_address, uint32_t flags, xmem::GuestAddr block, uint32_t size,
                            uint32_t index) {
    Heap& heap = heap_at(heap_address);
    if (index > heap.virtual_memory_threshold) return 0;
    HeapEntry& busy = entry_at(block);
    const uint8_t busy_flags = busy.flags;
    const xmem::GuestAddr next = block + uint32_t(busy.size) * 16;
    uint32_t total = 0;          // the block's units plus what it can grow into
    uint8_t following_flags = 0;  // the flags of what it grows into (their LAST_ENTRY moves to what is left)

    if ((busy_flags & kEntryLastEntry) != 0) {
        uint32_t free_size = ((index - busy.size) * 16 + 0xFFF) & 0xFFFFF000;
        xmem::GuestAddr committed =
            find_and_commit_pages(heap_address, heap.segments[busy.segment_index], &free_size, next);
        if (committed == 0) return 0;
        free_size >>= 4;
        committed = coalesce_free_blocks(heap_address, committed, &free_size, 0);
        following_flags = entry_at(committed).flags;
        total = uint32_t(busy.size) + free_size;
        if (total < index) {
            insert_free_block(heap_address, committed, free_size);
            heap.total_free_size += free_size;
            return 0;
        }
    } else {
        const HeapEntry& following = entry_at(next);
        following_flags = following.flags;
        if ((following_flags & kEntryBusy) != 0) return 0;
        total = uint32_t(following.size) + busy.size;
        if (total < index) return 0;
        unlink_free_block(heap_address, next);
        heap.total_free_size -= entry_at(next).size;
    }

    const uint32_t old_size = uint32_t(busy.size) * 16 - busy.unused_bytes;
    uint32_t free_size = total - index;
    if (free_size <= 2) {
        index += free_size;
        free_size = 0;
    }
    if ((busy_flags & kEntryExtraPresent) != 0) {
        // The 16-byte extra area moves to the block's new end (four dword copies, forward).
        const xmem::GuestAddr from = block + uint32_t(busy.size) * 16 - 0x10, to = block + index * 16 - 0x10;
        for (uint32_t i = 0; i < 16; i += 4) global<uint32_t>(to + i) = global<uint32_t>(from + i);
    }
    busy.size = uint16_t(index);
    busy.unused_bytes = uint8_t((index << 4) - size);

    if (free_size == 0) {
        const uint8_t last = following_flags & kEntryLastEntry;
        busy.flags |= last;
        if (last == 0) entry_at(block + index * 16).previous_size = uint16_t(index);
        else segment_of(heap, busy).last_entry_in_segment = block;
    } else {
        const xmem::GuestAddr split = block + index * 16;
        HeapEntry& rest = entry_at(split);
        rest.previous_size = uint16_t(index);
        rest.segment_index = busy.segment_index;
        if ((following_flags & kEntryLastEntry) != 0) {
            segment_of(heap, rest).last_entry_in_segment = split;
            rest.flags = following_flags;
            rest.size = uint16_t(free_size);
            rest.flags = following_flags & 0xF8;
            link_free_block(heap_address, split);
            heap.total_free_size += free_size;
        } else {
            const xmem::GuestAddr after = split + free_size * 16;
            const uint8_t after_flags = entry_at(after).flags;
            if ((after_flags & kEntryBusy) != 0) {
                rest.flags = following_flags & uint8_t(~kEntryLastEntry);
                rest.size = uint16_t(free_size);
                entry_at(split + free_size * 16).previous_size = uint16_t(free_size);
                rest.flags &= 0xF8;
                link_free_block(heap_address, split);
                heap.total_free_size += free_size;
            } else {
                unlink_free_block(heap_address, after);
                heap.total_free_size -= entry_at(after).size;
                free_size += entry_at(after).size;
                rest.flags = after_flags;
                if (free_size <= 0xFF00) {
                    rest.size = uint16_t(free_size);
                    if ((after_flags & kEntryLastEntry) == 0)
                        entry_at(split + free_size * 16).previous_size = uint16_t(free_size);
                    else
                        segment_of(heap, rest).last_entry_in_segment = split;
                    rest.flags &= 0xF8;
                    link_free_block(heap_address, split);
                    heap.total_free_size += free_size;
                } else {
                    insert_free_block(heap_address, split, free_size);
                }
            }
        }
    }

    if ((flags & 8) != 0 && size > old_size)
        std::memset(xmem::host<uint8_t>(block + 0x10 + old_size), 0, size - old_size);
    // AL = ((flags >> 4) ^ busy.flags) & 0x1F ^ (flags >> 4): the low five bits from the block, the high three from flags.
    const uint8_t user = uint8_t(flags >> 4);
    busy.flags = uint8_t(((user ^ busy.flags) & 0x1F) ^ user);
    return 1;
}

}  // namespace game::xapi
