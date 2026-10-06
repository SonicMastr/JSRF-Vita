// XAPILIB's heap: RtlReAllocateHeap (spec M11 §4 item 7). The original guards it with two levels of SEH: a __finally
// that leaves the lock, and an __except that turns every exception but STATUS_NO_MEMORY into a null result. Only a
// corrupt heap raises there, which is outside the contract (spec M11-D4); each path below leaves the lock itself.
#include <cstdint>
#include <cstring>

#include "game/global.h"
#include "game/kernel.h"
#include "xapi/heap.h"

namespace game::xapi {
namespace {

// The flags bits that make RtlReAllocateHeap leave room for an extra area: HEAP_SETTABLE_USER_VALUE (0x100) and the
// tag bits (0x3C000000).
constexpr uint32_t kFlagsWantingExtra = 0x3C000100;

// RemoveEntryList on a free block, toggling a small list's bit when it empties: realloc's inlined form, with no
// fill-pattern check (that flag is never set, heap survey §8).
void take_off_list(Heap& heap, xmem::GuestAddr block) {
    HeapEntry& entry = entry_at(block);
    const xmem::GuestAddr flink = entry.free_links.flink, blink = entry.free_links.blink;
    list_at(blink).flink = flink;
    list_at(flink).blink = blink;
    if (flink == blink && entry.size < 0x80) {
        uint8_t* bitmap = reinterpret_cast<uint8_t*>(heap.free_lists_in_use);
        bitmap[entry.size >> 3] ^= uint8_t(1u << (entry.size & 7));
    }
}

void zero(xmem::GuestAddr address, uint32_t bytes) {
    std::memset(xmem::host<uint8_t>(address), 0, bytes);
}

// The 16-byte extra area moves with a block's end (four dword copies, forward).
void move_extra(xmem::GuestAddr from, xmem::GuestAddr to) {
    for (uint32_t i = 0; i < 16; i += 4) global<uint32_t>(to + i) = global<uint32_t>(from + i);
}

// Frees `free_size` units at `split`, the tail cut off a block: as a free block of its own when the block was the
// segment's last or is followed by a busy block, merged with the free block after it otherwise (inserted through
// insert_free_block past 0xFF00 units). The split's flags and links are written as the original writes them.
void free_tail(xmem::GuestAddr heap_address, xmem::GuestAddr split, uint32_t free_size, uint8_t flags) {
    Heap& heap = heap_at(heap_address);
    HeapEntry& rest = entry_at(split);
    if ((flags & kEntryLastEntry) != 0) {
        segment_at(heap.segments[rest.segment_index]).last_entry_in_segment = split;
        rest.size = uint16_t(free_size);
        rest.flags &= 0xF8;
        link_free_block(heap_address, split);
        heap.total_free_size += free_size;
        return;
    }
    const xmem::GuestAddr next = split + free_size * 16;
    HeapEntry& after = entry_at(next);
    if ((after.flags & kEntryBusy) != 0) {
        rest.size = uint16_t(free_size);
        after.previous_size = uint16_t(free_size);
        rest.flags &= 0xF8;
        link_free_block(heap_address, split);
        heap.total_free_size += free_size;
        return;
    }
    rest.flags = after.flags;
    take_off_list(heap, next);
    heap.total_free_size -= after.size;
    free_size += after.size;
    if (free_size > 0xFF00) {
        insert_free_block(heap_address, split, free_size);
        return;
    }
    rest.size = uint16_t(free_size);
    if ((rest.flags & kEntryLastEntry) == 0)
        entry_at(split + free_size * 16).previous_size = uint16_t(free_size);
    else
        segment_at(heap.segments[rest.segment_index]).last_entry_in_segment = split;
    rest.flags &= 0xF8;
    link_free_block(heap_address, split);
    heap.total_free_size += free_size;
}

}  // namespace

// 0x0014A12E. The new allocation is rounded as the allocator rounds (with the heap's AlignRound and AlignMask, 16 bytes
// more when an extra area is wanted; a virtual block's is whole pages with its 0x20-byte prefix). Under the lock, which
// the nested allocate and free then do not take again (HEAP_NO_SERIALIZE is toggled into the flags):
//   - shrinking or keeping the size: never by exactly one unit; the bytes past the old size are zeroed under
//     HEAP_ZERO_MEMORY; a virtual block gives back its tail pages (a partial MEM_RELEASE); a normal block frees its tail
//     (free_tail);
//   - growing: in place when grow_block_in_place can (normal blocks), otherwise into a new block from allocate, which
//     gets the old extra area's settable value, the old contents (the smaller of the two sizes), zeroes past the old
//     size under HEAP_ZERO_MEMORY; the old block is freed.
xmem::GuestAddr reallocate(xmem::GuestAddr heap_address, uint32_t flags, xmem::GuestAddr pointer, uint32_t size) {
    if (pointer == 0) return 0;
    Heap& heap = heap_at(heap_address);
    flags |= heap.force_flags;
    if (size > 0x7FFFFFFF) return 0;
    uint32_t allocation_size = ((size != 0 ? size : 1) + heap.align_round) & heap.align_mask;
    const xmem::GuestAddr block = pointer - 0x10;
    HeapEntry& entry = entry_at(block);
    if ((flags & kFlagsWantingExtra) != 0 || heap.pseudo_tag_entries != 0 || (entry.flags & kEntryExtraPresent) != 0)
        allocation_size += 0x10;
    bool locked = false;
    if ((flags & kHeapNoSerialize) == 0) {
        kernel::enter_critical_section(heap.lock_variable);
        locked = true;
        flags ^= kHeapNoSerialize;
    }
    const auto leave = [&](xmem::GuestAddr result) {
        if (result == 0 && (flags & kHeapGenerateExceptions) != 0)
            unreachable("RtlReAllocateHeap: HEAP_GENERATE_EXCEPTIONS (no caller passes it, heap survey §8)");
        if (locked) kernel::leave_critical_section(heap.lock_variable);
        return result;
    };
    if ((entry.flags & kEntryBusy) == 0) return leave(pointer);

    const bool is_virtual = (entry.flags & kEntryVirtualAlloc) != 0;
    uint32_t old_index = 0, old_size = 0;
    if (is_virtual) {
        old_size = global<uint32_t>(block - 0x20 + 0x18) - entry.size;   // committed size minus the bytes past it
        old_index = (entry.size + old_size) >> 4;
        allocation_size = (allocation_size + 0x20 + 0xFFF) & 0xFFFFF000;
    } else {
        old_index = entry.size;
        old_size = old_index * 16 - entry.unused_bytes;
    }
    uint32_t index = allocation_size >> 4;

    if (index <= old_index) {
        if (index + 1 == old_index) {
            ++index;
            allocation_size += 0x10;
        }
        if (is_virtual) {
            entry.size = uint16_t(allocation_size - size);
        } else {
            if ((entry.flags & kEntryExtraPresent) != 0)
                move_extra(block + old_index * 16 - 0x10, block + index * 16 - 0x10);
            entry.unused_bytes = uint8_t(allocation_size - size);
        }
        if (size > old_size && (flags & kHeapZeroMemory) != 0) zero(pointer + old_size, size - old_size);
        if (index == old_index) return leave(pointer);

        const uint8_t old_flags = entry.flags & 0xFE;   // AND EAX, 0xFFFFFFFE: not busy
        if ((old_flags & kEntryVirtualAlloc) != 0) {
            const xmem::GuestAddr base = block - 0x20;
            xmem::GuestAddr tail = base + allocation_size;
            uint32_t tail_size = old_index * 16 - allocation_size;
            if (kernel::free_virtual_memory(&tail, &tail_size, kMemRelease) >= 0)
                global<uint32_t>(base + 0x18) -= tail_size;   // the committed size
            return leave(pointer);
        }
        const xmem::GuestAddr split = block + index * 16;
        HeapEntry& rest = entry_at(split);
        rest.flags = old_flags;
        rest.previous_size = uint16_t(index);
        rest.segment_index = entry.segment_index;
        const uint32_t free_size = uint32_t(entry.size) - index;
        entry.size = uint16_t(index);
        entry.flags &= uint8_t(~kEntryLastEntry);
        free_tail(heap_address, split, free_size, old_flags);
        return leave(pointer);
    }

    if (!is_virtual && grow_block_in_place(heap_address, flags, block, size, index) != 0) return leave(pointer);
    if ((flags & kHeapReallocInPlaceOnly) != 0) return leave(0);   // _realloc never passes it (heap survey §8)

    // The new block's flags: no tag index; with an extra area, its settable user flags and HEAP_SETTABLE_USER_VALUE,
    // and the area's tag index; otherwise the small tag index.
    flags &= 0xC003FFFF;
    if ((entry.flags & kEntryExtraPresent) != 0) {
        flags &= 0xFFFFF1FF;
        flags |= ((uint32_t(entry.flags) & 0xE0) | 0x10) << 4;
        const uint16_t tag = global<uint16_t>(extra_stuff(block) + 2);
        if (tag != 0 && (tag & 0x8000) == 0) flags |= uint32_t(tag) << 18;
    } else if (entry.small_tag_index != 0) {
        flags |= uint32_t(entry.small_tag_index) << 18;
    }
    const xmem::GuestAddr moved = allocate(heap_address, flags & ~kHeapZeroMemory, size);
    if (moved == 0) return leave(0);
    const xmem::GuestAddr moved_block = moved - 0x10;
    if ((entry_at(moved_block).flags & kEntryExtraPresent) != 0) {
        const xmem::GuestAddr extra = extra_stuff(moved_block);
        if ((entry.flags & kEntryExtraPresent) != 0) {
            global<uint32_t>(extra + 4) = global<uint32_t>(extra_stuff(block) + 4);   // the settable value
        } else {
            zero(extra, 16);
        }
    }
    std::memmove(xmem::host<uint8_t>(moved), xmem::host<uint8_t>(pointer), size < old_size ? size : old_size);
    if (size > old_size && (flags & kHeapZeroMemory) != 0) zero(moved + old_size, size - old_size);
    free_block(heap_address, flags, pointer);
    return leave(moved);
}

}  // namespace game::xapi
