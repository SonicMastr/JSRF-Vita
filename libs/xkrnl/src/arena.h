#pragma once
// The guest arena (spec M4b-D2): one range of address space that every address xkrnl hands the guest comes from:
// NtAllocateVirtualMemory reservations, Mm* memory, and the low pool at offset 0 (plan ruling R1). Address-ordered
// first fit, so the same requests in the same order get the same addresses whatever else the process has mapped (the
// old next-fit search among the driver's allocations moved the heap by multiples of 64 KB between runs, survey §1.1).
//
// The whole range is one OS reservation, so the OS cannot say where a guest reservation starts or ends (VirtualQuery's
// AllocationBase is the arena's base). The arena therefore keeps its own bookkeeping for every block, page by page
// (plan ruling R2), and NtQueryVirtualMemory, NtFreeVirtualMemory and MmQueryAllocationSize answer from it. It also
// makes the OS calls that change pages (commit, decommit, protect), so the two cannot drift apart. Thread-safe. The
// arena's lock is a leaf: take no other lock while holding it (it is taken under xdsound's ApiLock, at
// libs/xdsound/src/dsound.cpp:165).
#include <xplat/xplat.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <vector>

#include "xkrnl/kernel.h"

namespace xkrnl::detail {

// Who owns a block. Only Virtual blocks can be freed or decommitted through NtFreeVirtualMemory, and only they are
// hashed (spec M4b-D8 "heap"); Mm blocks are MmAllocate*/MmFree* memory; the one Pool block is the low pool.
// Virtual: NtAllocateVirtualMemory. Mm: MmAllocateContiguousMemory[Ex] / MmAllocateSystemMemory. Pool: the low pool.
// Stack: a guest thread's stack block in deterministic mode (spec M4b-D13); NtQueryVirtualMemory describes it like
// any block, but Nt*/Mm* allocation and free calls never take or give one back.
enum class ArenaKind : uint8_t { Virtual, Mm, Pool, Stack };

struct ArenaRun {
    uintptr_t base = 0;
    size_t size = 0;
};

// Bytes in Virtual, Mm and Stack blocks (the fixed pool is not counted): now, the peaks, and the largest block.
struct ArenaStats {
    size_t reserved = 0, committed = 0;
    size_t peak_reserved = 0, peak_committed = 0;
    size_t largest_request = 0;
    size_t peak_end_offset = 0;   // exclusive high-water end of any block, pool included, relative to the arena base
};

struct ArenaBlockInfo {
    uintptr_t base = 0;
    size_t size = 0;
    ArenaKind kind = ArenaKind::Virtual;
};

// What backs the arena's range.
// - Reserved: address space the OS commits and decommits (xplat_vm_commit, xplat_vm_decommit).
// - Committed: memory that is committed already and can only change its protection: jsrf.exe's .arena image section
//   (spec M14-D1). The arena keeps commits itself. It zeroes a page it commits fresh and takes all access away from a
//   page it decommits, so the guest sees what a reservation would give it.
enum class ArenaBacking : uint8_t { Reserved, Committed };

class GuestArena {
public:
    // [base, base + size) must be on the allocation granularity, and either reserved and not committed (Reserved) or
    // committed (Committed).
    GuestArena(uintptr_t base, size_t size, ArenaBacking backing = ArenaBacking::Reserved);
    ~GuestArena();   // decommits what is still committed; whoever reserved the range releases it
    GuestArena(const GuestArena&) = delete;
    GuestArena& operator=(const GuestArena&) = delete;

    uintptr_t base() const { return base_; }
    size_t size() const { return size_; }
    bool contains(const void* p) const;

    // The lowest free range of `size` bytes (rounded up to whole pages) that starts on a multiple of `alignment`,
    // now a block of `kind` with every page reserved. nullopt if nothing fits.
    std::optional<uintptr_t> reserve(size_t size, size_t alignment, ArenaKind kind, int allocation_prot);
    // The exact range [start, start + size rounded up to pages); `start` must be page-aligned and the range free.
    bool reserve_at(uintptr_t start, size_t size, ArenaKind kind, int allocation_prot);
    // Gives back the whole block that starts at `base` (its pages are decommitted first). False if no block of
    // `kind` starts there. `size_out` receives the block's size.
    bool release(uintptr_t base, ArenaKind kind, size_t* size_out = nullptr);

    // [start, start + size), rounded out to whole pages, must lie inside one block of `kind`.
    bool commit(uintptr_t start, size_t size, int prot, ArenaKind kind);
    bool decommit(uintptr_t start, size_t size, ArenaKind kind);
    // Every page of the range must be committed (Virtual or Mm blocks). `old_prot` gets the first page's protection.
    bool protect(uintptr_t start, size_t size, int prot, int* old_prot);

    std::optional<ArenaBlockInfo> block_containing(const void* p) const;
    // Counts the changes to the set of blocks (a reserve or a release): every block's base, size and kind, and so every
    // answer of block_containing, stays as it was while this does. Any thread. Commits, decommits and protection
    // changes do not move it.
    uint64_t block_generation() const { return block_generation_.load(std::memory_order_acquire); }
    // NtQueryVirtualMemory's view of the page that holds `p`, which must be inside the arena: in a block, the run of
    // pages from there with the same state and protection (never past the block's end); in free space, the free run
    // up to the next block or the end of the arena.
    xplat_vm_region query(const void* p) const;
    int page_protection(const void* p) const;   // XPLAT_VM_* of a committed page, -1 otherwise

    // The committed, readable pages of every block of `kind`, in address order; neighbouring readable pages of one block
    // form one run whatever else their protection says. A committed NOACCESS page splits a run (pre-flight P11): the
    // frame hash reads every run, and reading that page would fault.
    std::vector<ArenaRun> committed_runs(ArenaKind kind) const;
    ArenaStats stats() const;
    // True once each time the reserved peak passes another multiple of `step` (the arena: high-water log line).
    bool take_peak_step(size_t step);

private:
    static constexpr int8_t kReservedPage = -1;
    struct Block {
        size_t size = 0;
        ArenaKind kind = ArenaKind::Virtual;
        int allocation_prot = 0;
        std::vector<int8_t> pages;   // per page: kReservedPage, or the XPLAT_VM_* protection of a committed page
    };
    void take_locked(uintptr_t start, size_t length, ArenaKind kind, int allocation_prot);
    void give_back_locked(uintptr_t start, size_t length);
    // Commits [first, end) of `block` (at block_base) with `prot`, or decommits it, by the arena's backing.
    bool commit_pages_locked(const Block& block, uintptr_t block_base, uintptr_t first, uintptr_t end, int prot);
    bool decommit_pages(uintptr_t first, size_t length);
    // The block holding [start, start + length) entirely, or nullptr.
    Block* block_for_locked(uintptr_t start, size_t length, uintptr_t& block_base);
    const Block* block_at_or_before_locked(uintptr_t p, uintptr_t& block_base) const;

    const uintptr_t base_;
    const size_t size_;
    const size_t page_;
    const ArenaBacking backing_;
    mutable std::mutex lock_;
    std::map<uintptr_t, size_t> free_;    // start -> length; neighbours are merged
    std::map<uintptr_t, Block> blocks_;   // start -> block
    // block_generation(): bumped under lock_ with every change to blocks_, before the lock is released.
    std::atomic<uint64_t> block_generation_{0};
    ArenaStats stats_;
    size_t reported_steps_ = 0;
};

// The arena's address range: the one the host gave (jsrf.exe's .arena image section at 0x02000000, spec M14-D1; a
// unit test's guest block), or, when the host gave none, one this kernel reserves anywhere below 2 GB and releases
// again (amendment A7). 96 MB: the 32 MB pool
// plus 64 MB (pre-flight P9: jsrf_tests.exe is not large-address-aware and loads D3D12, so 256 MB contiguous could
// fail, and a failure aborts the whole unit run).
constexpr size_t kOwnArenaBytes = size_t(96) << 20;
class ArenaReservation {
public:
    explicit ArenaReservation(const GuestArenaRange& given);
    ~ArenaReservation();
    ArenaReservation(const ArenaReservation&) = delete;
    ArenaReservation& operator=(const ArenaReservation&) = delete;
    uintptr_t base() const { return base_; }
    size_t size() const { return size_; }
    ArenaBacking backing() const { return backing_; }

private:
    void* owned_ = nullptr;
    uintptr_t base_ = 0;
    size_t size_ = 0;
    ArenaBacking backing_ = ArenaBacking::Reserved;
};

}  // namespace xkrnl::detail
