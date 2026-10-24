#include "arena.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <xkrnl/log.h>

#include "align.h"
#include "mm_constants.h"

namespace xkrnl::detail {

GuestArena::GuestArena(uintptr_t base, size_t size, ArenaBacking backing)
    : base_(base), size_(size), page_(xplat_vm_page_size()), backing_(backing) {
    // The guest commits and protects 4 KB Xbox pages (mm_constants.h kXboxPageBytes), so a host page must fit in one.
    if (page_ > kXboxPageBytes || kXboxPageBytes % page_ != 0) {
        std::fprintf(stderr, "xkrnl: the host's %llu-byte pages do not divide the Xbox's 4 KB pages\n",
                     static_cast<unsigned long long>(page_));
        std::abort();
    }
    free_[base] = size;
    // Committed memory starts as a reservation does: no access until a block commits it.
    if (backing_ == ArenaBacking::Committed) decommit_pages(base, size);
}

GuestArena::~GuestArena() {
    for (const auto& [start, block] : blocks_) decommit_pages(start, block.size);
}

bool GuestArena::commit_pages_locked(const Block& block, uintptr_t block_base, uintptr_t first, uintptr_t end,
                                     int prot) {
    void* const at = reinterpret_cast<void*>(first);
    if (backing_ == ArenaBacking::Reserved) return xplat_vm_commit(at, end - first, prot) != 0;
    // As VirtualAlloc(MEM_COMMIT) does: a page committed fresh reads as zero, one committed already keeps its bytes,
    // and every page takes the new protection. Zeroing needs write access first, which only the fresh pages get: a
    // page in use keeps its old protection until the last step, so no other thread sees it writable or no-access
    // meanwhile.
    // Each run of consecutive fresh pages takes one protection change, not one per page: a large commit (the heap
    // grows in megabytes) stays a handful of system calls.
    uintptr_t page = first;
    while (page < end) {
        if (block.pages[(page - block_base) / page_] != kReservedPage) {
            page += page_;
            continue;
        }
        const uintptr_t run = page;
        while (page < end && block.pages[(page - block_base) / page_] == kReservedPage) page += page_;
        void* const fresh = reinterpret_cast<void*>(run);
        if (!xplat_vm_protect(fresh, page - run, XPLAT_VM_READ | XPLAT_VM_WRITE, nullptr)) return false;
        std::memset(fresh, 0, page - run);
    }
    return xplat_vm_protect(at, end - first, prot, nullptr) != 0;
}

bool GuestArena::decommit_pages(uintptr_t first, size_t length) {
    void* const at = reinterpret_cast<void*>(first);
    if (backing_ == ArenaBacking::Reserved) return xplat_vm_decommit(at, length) != 0;
    return xplat_vm_protect(at, length, XPLAT_VM_NOACCESS, nullptr) != 0;
}

bool GuestArena::contains(const void* p) const {
    const uintptr_t a = uintptr_t(p);
    return a >= base_ && a - base_ < size_;
}

std::optional<uintptr_t> GuestArena::reserve(size_t size, size_t alignment, ArenaKind kind, int allocation_prot) {
    if (size == 0 || size > size_ || alignment == 0) return std::nullopt;   // checked before rounding can wrap
    const size_t length = round_up(size, page_);
    std::lock_guard<std::mutex> guard(lock_);
    for (const auto& [start, free_length] : free_) {
        const uintptr_t aligned = round_up(start, alignment);
        const size_t skipped = aligned - start;
        if (skipped > free_length || free_length - skipped < length) continue;
        take_locked(aligned, length, kind, allocation_prot);
        return aligned;
    }
    // Never silent (spec M14-D1's Vita amendment: the arena has a limit there, 120 MB): the request, the arena's size and
    // its largest free run, so a game that stops after this names the cause.
    size_t largest = 0;
    for (const auto& run : free_) largest = std::max(largest, run.second);
    xkrnl::log(xkrnl::LogLevel::Error,
               "arena: a guest allocation of %llu bytes (alignment %llu) found no room in the %llu MB arena (largest free run "
               "%llu bytes)",
               static_cast<unsigned long long>(length), static_cast<unsigned long long>(alignment),
               static_cast<unsigned long long>(size_ >> 20), static_cast<unsigned long long>(largest));
    return std::nullopt;
}

bool GuestArena::reserve_at(uintptr_t start, size_t size, ArenaKind kind, int allocation_prot) {
    if (size == 0 || start % page_ != 0 || !contains(reinterpret_cast<void*>(start))) return false;
    if (size > base_ + size_ - start) return false;
    const size_t length = round_up(size, page_);
    if (length > base_ + size_ - start) return false;
    std::lock_guard<std::mutex> guard(lock_);
    auto run = free_.upper_bound(start);   // the first free run that starts after `start`
    if (run == free_.begin()) return false;
    --run;                                 // the last one that starts at or before it
    if (start + length > run->first + run->second) return false;   // not entirely inside that free run
    take_locked(start, length, kind, allocation_prot);
    return true;
}

void GuestArena::take_locked(uintptr_t start, size_t length, ArenaKind kind, int allocation_prot) {
    auto run = std::prev(free_.upper_bound(start));   // the free run that holds [start, start + length)
    const uintptr_t run_start = run->first;
    const uintptr_t run_end = run->first + run->second;
    free_.erase(run);
    if (start > run_start) free_[run_start] = start - run_start;
    if (run_end > start + length) free_[start + length] = run_end - (start + length);
    Block block;
    block.size = length;
    block.kind = kind;
    block.allocation_prot = allocation_prot;
    block.pages.assign(length / page_, kReservedPage);
    blocks_[start] = std::move(block);
    block_generation_.fetch_add(1, std::memory_order_acq_rel);
    // M15-D4: the end, not the sum of allocations, determines the guest layout's high-water address.
    stats_.peak_end_offset = std::max(stats_.peak_end_offset, size_t(start - base_) + length);
    if (kind != ArenaKind::Pool) {
        stats_.reserved += length;
        stats_.peak_reserved = std::max(stats_.peak_reserved, stats_.reserved);
        stats_.largest_request = std::max(stats_.largest_request, length);
    }
}

void GuestArena::give_back_locked(uintptr_t start, size_t length) {
    // Merge with the free run right after and the one right before, as LowPool does.
    const auto next = free_.find(start + length);
    if (next != free_.end()) {
        length += next->second;
        free_.erase(next);
    }
    auto prev = free_.lower_bound(start);
    if (prev != free_.begin()) {
        --prev;
        if (prev->first + prev->second == start) {
            start = prev->first;
            length += prev->second;
            free_.erase(prev);
        }
    }
    free_[start] = length;
}

bool GuestArena::release(uintptr_t base, ArenaKind kind, size_t* size_out) {
    std::lock_guard<std::mutex> guard(lock_);
    const auto it = blocks_.find(base);
    if (it == blocks_.end() || it->second.kind != kind) return false;
    const Block& block = it->second;
    // Decommitted first, so the range reads as zero the next time any block commits it.
    decommit_pages(base, block.size);
    if (kind != ArenaKind::Pool) {
        const size_t committed = size_t(std::count_if(block.pages.begin(), block.pages.end(),
                                                      [](int8_t p) { return p != kReservedPage; })) * page_;
        stats_.reserved -= block.size;
        stats_.committed -= committed;
    }
    const size_t length = block.size;
    if (size_out) *size_out = length;
    blocks_.erase(it);
    block_generation_.fetch_add(1, std::memory_order_acq_rel);
    give_back_locked(base, length);
    return true;
}

GuestArena::Block* GuestArena::block_for_locked(uintptr_t start, size_t length, uintptr_t& block_base) {
    auto it = blocks_.upper_bound(start);
    if (it == blocks_.begin()) return nullptr;
    --it;
    if (start < it->first || start + length > it->first + it->second.size) return nullptr;
    block_base = it->first;
    return &it->second;
}

const GuestArena::Block* GuestArena::block_at_or_before_locked(uintptr_t p, uintptr_t& block_base) const {
    auto it = blocks_.upper_bound(p);
    if (it == blocks_.begin()) return nullptr;
    --it;
    if (p >= it->first + it->second.size) return nullptr;
    block_base = it->first;
    return &it->second;
}

bool GuestArena::commit(uintptr_t start, size_t size, int prot, ArenaKind kind) {
    const uintptr_t first = round_down(start, page_);
    const uintptr_t end = round_up(start + size, page_);
    std::lock_guard<std::mutex> guard(lock_);
    uintptr_t block_base = 0;
    Block* block = block_for_locked(first, end - first, block_base);
    if (!block || block->kind != kind) return false;
    if (!commit_pages_locked(*block, block_base, first, end, prot)) return false;
    for (uintptr_t page = first; page < end; page += page_) {
        int8_t& state = block->pages[(page - block_base) / page_];
        if (state == kReservedPage && kind != ArenaKind::Pool) stats_.committed += page_;
        state = int8_t(prot);
    }
    stats_.peak_committed = std::max(stats_.peak_committed, stats_.committed);
    return true;
}

bool GuestArena::decommit(uintptr_t start, size_t size, ArenaKind kind) {
    const uintptr_t first = round_down(start, page_);
    const uintptr_t end = round_up(start + size, page_);
    std::lock_guard<std::mutex> guard(lock_);
    uintptr_t block_base = 0;
    Block* block = block_for_locked(first, end - first, block_base);
    if (!block || block->kind != kind) return false;
    if (!decommit_pages(first, end - first)) return false;
    for (uintptr_t page = first; page < end; page += page_) {
        int8_t& state = block->pages[(page - block_base) / page_];
        if (state != kReservedPage && kind != ArenaKind::Pool) stats_.committed -= page_;
        state = kReservedPage;
    }
    return true;
}

bool GuestArena::protect(uintptr_t start, size_t size, int prot, int* old_prot) {
    const uintptr_t first = round_down(start, page_);
    const uintptr_t end = round_up(start + size, page_);
    std::lock_guard<std::mutex> guard(lock_);
    uintptr_t block_base = 0;
    Block* block = block_for_locked(first, end - first, block_base);
    if (!block || block->kind == ArenaKind::Pool) return false;
    for (uintptr_t page = first; page < end; page += page_) {
        if (block->pages[(page - block_base) / page_] == kReservedPage) return false;   // NT: STATUS_NOT_COMMITTED
    }
    if (!xplat_vm_protect(reinterpret_cast<void*>(first), end - first, prot, nullptr)) return false;
    if (old_prot) *old_prot = block->pages[(first - block_base) / page_];
    for (uintptr_t page = first; page < end; page += page_) block->pages[(page - block_base) / page_] = int8_t(prot);
    return true;
}

std::optional<ArenaBlockInfo> GuestArena::block_containing(const void* p) const {
    std::lock_guard<std::mutex> guard(lock_);
    uintptr_t block_base = 0;
    const Block* block = block_at_or_before_locked(uintptr_t(p), block_base);
    if (!block) return std::nullopt;
    return ArenaBlockInfo{block_base, block->size, block->kind};
}

xplat_vm_region GuestArena::query(const void* p) const {
    const uintptr_t page = round_down(uintptr_t(p), page_);
    xplat_vm_region r{};
    r.base = reinterpret_cast<void*>(page);
    std::lock_guard<std::mutex> guard(lock_);
    uintptr_t block_base = 0;
    if (const Block* block = block_at_or_before_locked(page, block_base)) {
        const size_t first = (page - block_base) / page_;
        const int8_t state = block->pages[first];
        size_t last = first;
        while (last + 1 < block->pages.size() && block->pages[last + 1] == state) ++last;
        r.allocation_base = reinterpret_cast<void*>(block_base);
        r.size = (last - first + 1) * page_;
        r.state = state == kReservedPage ? XPLAT_VM_RESERVED : XPLAT_VM_COMMITTED;
        r.prot = state == kReservedPage ? int(XPLAT_VM_NOACCESS) : int(state);
        r.allocation_prot = block->allocation_prot;
        return r;
    }
    // Free space: up to the next block, or the end of the arena.
    const auto next = blocks_.upper_bound(page);
    const uintptr_t end = next == blocks_.end() ? base_ + size_ : next->first;
    r.allocation_base = nullptr;
    r.size = end - page;
    r.state = XPLAT_VM_FREE;
    r.prot = XPLAT_VM_NOACCESS;
    r.allocation_prot = XPLAT_VM_NOACCESS;
    return r;
}

int GuestArena::page_protection(const void* p) const {
    std::lock_guard<std::mutex> guard(lock_);
    uintptr_t block_base = 0;
    const Block* block = block_at_or_before_locked(uintptr_t(p), block_base);
    if (!block) return -1;
    const int8_t state = block->pages[(uintptr_t(p) - block_base) / page_];
    return state == kReservedPage ? -1 : state;
}

std::vector<ArenaRun> GuestArena::committed_runs(ArenaKind kind) const {
    std::vector<ArenaRun> runs;
    std::lock_guard<std::mutex> guard(lock_);
    for (const auto& [start, block] : blocks_) {
        if (block.kind != kind) continue;
        const auto& pages = block.pages;   // a lambda cannot capture a structured binding in C++17
        const auto readable = [&pages](size_t i) {
            return pages[i] != kReservedPage && (pages[i] & XPLAT_VM_READ) != 0;
        };
        for (size_t i = 0; i < block.pages.size();) {
            if (!readable(i)) {
                ++i;
                continue;
            }
            size_t j = i;
            while (j < block.pages.size() && readable(j)) ++j;
            runs.push_back({start + i * page_, (j - i) * page_});
            i = j;
        }
    }
    return runs;
}

ArenaStats GuestArena::stats() const {
    std::lock_guard<std::mutex> guard(lock_);
    return stats_;
}

bool GuestArena::take_peak_step(size_t step) {
    std::lock_guard<std::mutex> guard(lock_);
    const size_t steps = stats_.peak_reserved / step;
    if (steps <= reported_steps_) return false;
    reported_steps_ = steps;
    return true;
}

ArenaReservation::ArenaReservation(const GuestArenaRange& given) {
    if (given.base) {
        base_ = uintptr_t(given.base);
        size_ = given.size;
        backing_ = given.committed ? ArenaBacking::Committed : ArenaBacking::Reserved;
        return;
    }
    owned_ = xplat_vm_reserve(nullptr, kOwnArenaBytes, 1);
    if (!owned_) {
        // Nothing the guest can be given would exist without it, like the pool before it.
        std::fprintf(stderr, "xkrnl: cannot reserve %llu bytes below 2 GB for the guest arena\n",
                     static_cast<unsigned long long>(kOwnArenaBytes));
        std::abort();
    }
    base_ = uintptr_t(owned_);
    size_ = kOwnArenaBytes;
}

ArenaReservation::~ArenaReservation() {
    if (owned_) xplat_vm_release(owned_);
}

}  // namespace xkrnl::detail
