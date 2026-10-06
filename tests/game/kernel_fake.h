#pragma once
// A fake kernel for the game core's tests (spec M11-D2): game::kernel's services over a GuestMemory buffer, with the
// rules of xkrnl's own (libs/xkrnl/src/mm.cpp, rtl_critical_section.cpp, rtl.cpp's status table), so a heap test can
// work out the bytes the hybrid host's kernel would leave:
//   - virtual memory is handed out from [low, high) in address order, at 64 KB boundaries, in whole 4 KB pages; MEM_COMMIT
//     without a base reserves and commits in one go; a MEM_RELEASE with a size, or a MEM_DECOMMIT, decommits pages, which
//     read as zero when committed again; a size-0 MEM_RELEASE frees the whole reservation from its base;
//   - a critical section is the Xbox RTL_CRITICAL_SECTION with the NT protocol, owned by one fake thread (kThread);
//   - the last error is kept here, and an NTSTATUS maps to its Win32 error as RtlNtStatusToDosError's table does.
// Every call is recorded in `calls`, so a test can check their order. One FakeKernel at a time: it installs itself on
// construction and removes itself on destruction.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#include "game/kernel.h"
#include "guest_memory.h"

namespace test_support {

class FakeKernel {
  public:
    static constexpr uint32_t kPage = 0x1000;
    static constexpr uint32_t kGranularity = 0x10000;
    static constexpr uint32_t kThread = 0x0FEE0000;   // the KTHREAD the fake's one thread owns critical sections as

    // NT status codes the fake returns (xkrnl's status.h).
    static constexpr game::kernel::NtStatus kInvalidParameter = game::kernel::NtStatus(0xC000000D);
    static constexpr game::kernel::NtStatus kNoMemory = game::kernel::NtStatus(0xC0000017);
    static constexpr game::kernel::NtStatus kConflictingAddresses = game::kernel::NtStatus(0xC0000018);
    static constexpr game::kernel::NtStatus kFreeVmNotAtBase = game::kernel::NtStatus(0xC000009F);
    static constexpr game::kernel::NtStatus kMemoryNotAllocated = game::kernel::NtStatus(0xC00000A0);

    static constexpr uint32_t kMemCommit = 0x1000, kMemReserve = 0x2000, kMemDecommit = 0x4000, kMemRelease = 0x8000;
    static constexpr uint32_t kMemTopDown = 0x100000, kMemNoZero = 0x800000;

    FakeKernel(GuestMemory& memory, xmem::GuestAddr low, xmem::GuestAddr high) : memory_(memory), low_(low), high_(high) {
        current_ = this;
        services_.allocate_virtual_memory = [](xmem::GuestAddr* b, uint32_t z, uint32_t* s, uint32_t t, uint32_t p) {
            return current_->allocate_memory(b, z, s, t, p);
        };
        services_.free_virtual_memory = [](xmem::GuestAddr* b, uint32_t* s, uint32_t t) {
            return current_->free_memory(b, s, t);
        };
        services_.initialize_critical_section = [](xmem::GuestAddr s) { current_->initialize(s); };
        services_.enter_critical_section = [](xmem::GuestAddr s) { current_->enter(s); };
        services_.leave_critical_section = [](xmem::GuestAddr s) { current_->leave(s); };
        services_.set_last_error = [](uint32_t e) {
            current_->calls.push_back("set_last_error " + std::to_string(e));
            current_->last_error = e;
        };
        services_.set_last_nt_error = [](game::kernel::NtStatus status) {
            const uint32_t error = dos_error(status);
            current_->calls.push_back("set_last_nt_error " + hex(uint32_t(status)));
            current_->last_error = error;
            return error;
        };
        services_.fatal = [](const char* message) { throw std::runtime_error(message); };
        game::kernel::set_services(&services_);
    }
    ~FakeKernel() {
        game::kernel::set_services(nullptr);
        current_ = nullptr;
    }
    FakeKernel(const FakeKernel&) = delete;
    FakeKernel& operator=(const FakeKernel&) = delete;

    std::vector<std::string> calls;   // "allocate 0x... 0x... 0x... 0x...", "enter 0x...", ... in call order
    uint32_t last_error = 0;
    game::kernel::NtStatus fail_next_allocate = 0;   // when non-zero, the next allocate returns it and changes nothing

    // Whether the page holding `address` is committed.
    bool committed(xmem::GuestAddr address) const {
        for (const auto& [base, r] : reservations_)
            if (address >= base && address < base + r.size) return r.committed[(address - base) / kPage];
        return false;
    }
    // The reservations, base -> size.
    std::map<xmem::GuestAddr, uint32_t> reservations() const {
        std::map<xmem::GuestAddr, uint32_t> out;
        for (const auto& [base, r] : reservations_) out[base] = r.size;
        return out;
    }

    static std::string hex(uint32_t v) {
        char text[16];
        std::snprintf(text, sizeof text, "0x%08X", v);
        return text;
    }

  private:
    struct Reservation {
        uint32_t size = 0;
        std::vector<bool> committed;   // one per page
    };

    static uint32_t round_up(uint32_t v, uint32_t to) { return (v + to - 1) & ~(to - 1); }
    static uint32_t round_down(uint32_t v, uint32_t to) { return v & ~(to - 1); }

    // RtlNtStatusToDosError's table for the statuses the fake returns; 317 (ERROR_MR_MID_NOT_FOUND) otherwise.
    static uint32_t dos_error(game::kernel::NtStatus status) {
        switch (uint32_t(status)) {
            case 0xC000000D: return 87;    // ERROR_INVALID_PARAMETER
            case 0xC0000017: return 8;     // ERROR_NOT_ENOUGH_MEMORY
            case 0xC0000018: return 487;   // ERROR_INVALID_ADDRESS
            default: return 317;
        }
    }

    Reservation* containing(xmem::GuestAddr address, xmem::GuestAddr* base_out) {
        for (auto& [base, r] : reservations_) {
            if (address >= base && address < base + r.size) {
                *base_out = base;
                return &r;
            }
        }
        return nullptr;
    }

    // The first free range of `length` bytes at a 64 KB boundary, from low_ up.
    bool find_free(uint32_t length, xmem::GuestAddr* out) const {
        xmem::GuestAddr candidate = round_up(low_, kGranularity);
        for (const auto& [base, r] : reservations_) {
            if (candidate + length <= base) break;
            if (base + r.size > candidate) candidate = round_up(base + r.size, kGranularity);
        }
        if (candidate + length > high_) return false;
        *out = candidate;
        return true;
    }

    void zero(xmem::GuestAddr start, uint32_t length) { std::memset(xmem::host<uint8_t>(start), 0, length); }

    game::kernel::NtStatus allocate_memory(xmem::GuestAddr* base_in_out, uint32_t zero_bits, uint32_t* size_in_out,
                                           uint32_t allocation_type, uint32_t protect) {
        calls.push_back("allocate " + hex(*base_in_out) + " " + hex(*size_in_out) + " " + hex(allocation_type) + " " +
                        hex(protect));
        if (fail_next_allocate != 0) {
            const game::kernel::NtStatus status = fail_next_allocate;
            fail_next_allocate = 0;
            return status;
        }
        (void)zero_bits;
        // MEM_TOP_DOWN and MEM_NOZERO are hints (mm.cpp): placement is the kernel's, and fresh pages are zero.
        const uint32_t type = allocation_type & ~(kMemTopDown | kMemNoZero);
        if (*size_in_out == 0 || type == 0 || (type & ~(kMemReserve | kMemCommit)) != 0) return kInvalidParameter;
        xmem::GuestAddr base = *base_in_out;
        uint32_t size = *size_in_out;
        if ((type & kMemReserve) != 0 || base == 0) {
            const xmem::GuestAddr start = base ? round_down(base, kGranularity) : 0;
            const uint32_t length = base ? round_up(base + size, kPage) - start : round_up(size, kPage);
            xmem::GuestAddr reserved = start;
            if (base) {
                xmem::GuestAddr found = 0;
                if (containing(start, &found) || containing(start + length - 1, &found)) return kConflictingAddresses;
            } else if (!find_free(length, &reserved)) {
                return kNoMemory;
            }
            Reservation r;
            r.size = length;
            r.committed.assign(length / kPage, (type & kMemCommit) != 0);
            reservations_[reserved] = r;
            base = reserved;
            size = length;
        } else {
            // MEM_COMMIT alone: whole pages inside one reservation.
            const xmem::GuestAddr start = round_down(base, kPage);
            const uint32_t length = round_up(base + size, kPage) - start;
            xmem::GuestAddr block = 0;
            Reservation* r = containing(start, &block);
            if (!r || start + length > block + r->size) return kConflictingAddresses;
            for (uint32_t page = 0; page < length / kPage; ++page) r->committed[(start - block) / kPage + page] = true;
            base = start;
            size = length;
        }
        *base_in_out = base;
        *size_in_out = size;
        return game::kernel::kStatusSuccess;
    }

    game::kernel::NtStatus free_memory(xmem::GuestAddr* base_in_out, uint32_t* size_in_out, uint32_t free_type) {
        calls.push_back("free " + hex(*base_in_out) + " " + hex(*size_in_out) + " " + hex(free_type));
        if (free_type != kMemRelease && free_type != kMemDecommit) return kInvalidParameter;
        const xmem::GuestAddr address = *base_in_out;
        xmem::GuestAddr block = 0;
        Reservation* r = containing(address, &block);
        if (!r) return kMemoryNotAllocated;
        if (free_type == kMemDecommit || *size_in_out != 0) {
            // A decommit, or a MEM_RELEASE of part of a reservation, which xkrnl decommits (mm.cpp).
            const xmem::GuestAddr start = round_down(address, kPage);
            const xmem::GuestAddr end = *size_in_out == 0 ? block + r->size : round_up(address + *size_in_out, kPage);
            if (end > block + r->size) return kMemoryNotAllocated;
            zero(start, end - start);
            for (xmem::GuestAddr page = start; page < end; page += kPage) r->committed[(page - block) / kPage] = false;
            *base_in_out = start;
            *size_in_out = end - start;
            return game::kernel::kStatusSuccess;
        }
        if (block != address) return kFreeVmNotAtBase;
        zero(block, r->size);
        *size_in_out = r->size;
        reservations_.erase(block);
        return game::kernel::kStatusSuccess;
    }

    // The Xbox RTL_CRITICAL_SECTION (0x1C bytes) as xkrnl initializes it: a synchronization event's dispatcher header
    // (Type 1, Size 4 dwords, SignalState 0, an empty wait list pointing at itself), LockCount -1, RecursionCount 0,
    // OwningThread null.
    void initialize(xmem::GuestAddr section) {
        calls.push_back("initialize " + hex(section));
        memory_.at<uint8_t>(section) = 1;
        memory_.at<uint8_t>(section + 1) = 0;
        memory_.at<uint8_t>(section + 2) = 4;
        memory_.at<uint8_t>(section + 3) = 0;
        memory_.at<int32_t>(section + 4) = 0;
        memory_.at<uint32_t>(section + 8) = section + 8;
        memory_.at<uint32_t>(section + 0xC) = section + 8;
        memory_.at<int32_t>(section + 0x10) = -1;
        memory_.at<int32_t>(section + 0x14) = 0;
        memory_.at<uint32_t>(section + 0x18) = 0;
    }

    void enter(xmem::GuestAddr section) {
        calls.push_back("enter " + hex(section));
        int32_t& lock_count = memory_.at<int32_t>(section + 0x10);
        int32_t& recursion = memory_.at<int32_t>(section + 0x14);
        uint32_t& owner = memory_.at<uint32_t>(section + 0x18);
        if (++lock_count == 0) {
            owner = kThread;
            recursion = 1;
        } else if (owner == kThread) {
            ++recursion;
        } else {
            throw std::runtime_error("fake kernel: a critical section held by another thread");
        }
    }

    void leave(xmem::GuestAddr section) {
        calls.push_back("leave " + hex(section));
        int32_t& lock_count = memory_.at<int32_t>(section + 0x10);
        int32_t& recursion = memory_.at<int32_t>(section + 0x14);
        if (--recursion > 0) {
            --lock_count;
            return;
        }
        memory_.at<uint32_t>(section + 0x18) = 0;
        --lock_count;
    }

    static inline FakeKernel* current_ = nullptr;
    GuestMemory& memory_;
    xmem::GuestAddr low_, high_;
    std::map<xmem::GuestAddr, Reservation> reservations_;
    game::kernel::Services services_;
};

// The message `call` stops the program with: the fake's fatal service throws it, as game::unreachable (spec M11-D4)
// and a missing service do. "(no stop)" when the call returns.
template <typename Call>
std::string stop_message(Call call) {
    try {
        call();
    } catch (const std::runtime_error& e) {
        return e.what();
    }
    return "(no stop)";
}

}  // namespace test_support
