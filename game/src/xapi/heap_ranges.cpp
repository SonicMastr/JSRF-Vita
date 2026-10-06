// XAPILIB's heap: the uncommitted-range records and the release of a segment (spec M11 §4 items 1-2).
#include "game/global.h"
#include "xapi/heap.h"

namespace game::xapi {

// 0x00148261. Records come from the heap's list of unused ones (Heap+0x4C). When it is empty, more are made:
//   - if the newest record segment (Heap+0x48) still has reserved pages, one more page of it is committed;
//   - otherwise a new one is reserved (64 KB) and its first page committed, and it goes at the head of the segment list;
//     if the commit fails, the reservation is released again (MEM_RELEASE with the reserved size, as the original
//     passes it).
// Every 16-byte record in the newly committed memory is then linked into the unused list, in address order, and the
// first one is taken. A failed kernel call returns 0.
xmem::GuestAddr take_uncommitted_range(xmem::GuestAddr segment) {
    const xmem::GuestAddr heap_address = segment_at(segment).heap;
    Heap& heap = heap_at(heap_address);
    if (heap.unused_uncommitted_ranges == 0) {
        xmem::GuestAddr ucr = heap.ucr_segments;
        xmem::GuestAddr first_record = 0;
        if (ucr != 0 && ucr_segment_at(ucr).committed_size != ucr_segment_at(ucr).reserved_size) {
            uint32_t size = 0x1000;
            xmem::GuestAddr address = ucr + ucr_segment_at(ucr).committed_size;
            if (kernel::allocate_virtual_memory(&address, 0, &size, kMemCommit, kPageReadWrite) < 0) return 0;
            ucr_segment_at(ucr).committed_size += size;
            first_record = address;
        } else {
            xmem::GuestAddr base = 0;
            uint32_t reserve = 0x10000;
            if (kernel::allocate_virtual_memory(&base, 0, &reserve, kMemReserve, kPageReadWrite) < 0) return 0;
            uint32_t commit = 0x1000;
            if (kernel::allocate_virtual_memory(&base, 0, &commit, kMemCommit, kPageReadWrite) < 0) {
                kernel::free_virtual_memory(&base, &reserve, kMemRelease);
                return 0;
            }
            ucr = base;
            UcrSegment& record_segment = ucr_segment_at(ucr);
            record_segment.next = heap.ucr_segments;
            heap.ucr_segments = ucr;
            record_segment.reserved_size = reserve;
            record_segment.committed_size = commit;
            first_record = ucr + sizeof(UcrSegment);
        }
        // Each record's first dword is its link: the list head, then each record, points at the next one.
        const xmem::GuestAddr end = ucr + ucr_segment_at(ucr).committed_size;
        xmem::GuestAddr link = heap_address + uint32_t(offsetof(Heap, unused_uncommitted_ranges));
        for (xmem::GuestAddr record = first_record; record < end; record += sizeof(UncommittedRange)) {
            global<xmem::GuestAddr>(link) = record;
            link = record;
        }
        global<xmem::GuestAddr>(link) = 0;
    }
    const xmem::GuestAddr range = heap.unused_uncommitted_ranges;
    heap.unused_uncommitted_ranges = range_at(range).next;
    return range;
}

// 0x00148381: the record goes back at the head of the unused list, its address and size cleared.
void return_uncommitted_range(xmem::GuestAddr segment, xmem::GuestAddr range) {
    Heap& heap = heap_at(segment_at(segment).heap);
    UncommittedRange& record = range_at(range);
    record.next = heap.unused_uncommitted_ranges;
    heap.unused_uncommitted_ranges = range;
    record.address = 0;
    record.size = 0;
}

// 0x001483A2. The segment's ranges are kept in ascending address order. Walking them:
//   - a range that ends where the new pages start absorbs them: it is unlinked and its record returned, the new pages
//     grow to cover it, and the walk goes on from the same link;
//   - the first range that starts after them either begins where they end, and grows backwards to cover them, or
//     the new pages get a record of their own, linked in front of it.
// The segment's range count and its largest range (bytes) follow; a new record is not made when no record is left.
void insert_uncommitted_pages(xmem::GuestAddr segment_address, xmem::GuestAddr address, uint32_t size) {
    HeapSegment& segment = segment_at(segment_address);
    xmem::GuestAddr link = segment_address + uint32_t(offsetof(HeapSegment, uncommitted_ranges));
    for (xmem::GuestAddr range = global<xmem::GuestAddr>(link); range != 0; range = global<xmem::GuestAddr>(link)) {
        UncommittedRange& r = range_at(range);
        if (r.address > address) {
            if (address + size != r.address) break;
            r.size += size;
            r.address = address;
            if (r.size > segment.largest_uncommitted_range) segment.largest_uncommitted_range = r.size;
            return;
        }
        if (r.address + r.size == address) {
            size += r.size;
            address = r.address;
            global<xmem::GuestAddr>(link) = r.next;
            return_uncommitted_range(segment_address, range);
            --segment.number_of_uncommitted_ranges;
            if (size > segment.largest_uncommitted_range) segment.largest_uncommitted_range = size;
        } else {
            link = range;   // the record's link is its first dword
        }
    }
    const xmem::GuestAddr record = take_uncommitted_range(segment_address);
    if (record == 0) return;
    UncommittedRange& r = range_at(record);
    r.address = address;
    r.size = size;
    r.next = global<xmem::GuestAddr>(link);
    global<xmem::GuestAddr>(link) = record;
    ++segment.number_of_uncommitted_ranges;
    if (size >= segment.largest_uncommitted_range) segment.largest_uncommitted_range = size;
}

// 0x001485C0: NtFreeVirtualMemory(&base, &0, MEM_RELEASE) on the segment's reservation, unless the caller supplied
// the memory (flag bit 0); then it returns 0.
kernel::NtStatus destroy_heap_segment(xmem::GuestAddr segment) {
    const HeapSegment& s = segment_at(segment);
    if ((s.flags & 1) != 0) return 0;
    xmem::GuestAddr base = s.base_address;
    uint32_t size = 0;
    return kernel::free_virtual_memory(&base, &size, kMemRelease);
}

}  // namespace game::xapi
