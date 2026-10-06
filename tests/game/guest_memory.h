#pragma once
// A zeroed buffer standing in for the guest addresses [low, high) while one test runs (spec M9-D2): xmem's base is set
// so that guest address `low` is the buffer's byte at `low` modulo 64, and put back afterwards. Game code under test
// reads and writes its globals and structures through xmem, so it touches only this buffer. A guest address keeps its
// alignment up to 64 bytes in host memory, as the original's aligned loads (MOVAPS) expect.
#include <xmem/guest.h>

#include <cstdint>
#include <cstring>
#include <vector>

namespace test_support {

class GuestMemory {
  public:
    GuestMemory(xmem::GuestAddr low, xmem::GuestAddr high)
        : low_(low), storage_(high - low + 2 * kAlign, 0), saved_base_(xmem::base()) {
        // The first byte at or after storage_'s start whose host address is congruent to `low` modulo kAlign.
        const uintptr_t start = reinterpret_cast<uintptr_t>(storage_.data());
        const uintptr_t skew = (low - start) % kAlign;
        bytes_ = storage_.data() + skew;
        xmem::set_base(reinterpret_cast<uintptr_t>(bytes_) - low);
    }
    ~GuestMemory() { xmem::set_base(saved_base_); }
    GuestMemory(const GuestMemory&) = delete;
    GuestMemory& operator=(const GuestMemory&) = delete;

    // The value at guest address `address` (read or written by the test).
    template <typename T>
    T& at(xmem::GuestAddr address) {
        return *xmem::host<T>(address);
    }
    uint32_t dword(xmem::GuestAddr address) const {
        uint32_t v;
        std::memcpy(&v, &bytes_[address - low_], 4);
        return v;
    }
    void write(xmem::GuestAddr address, const void* data, size_t size) {
        std::memcpy(&bytes_[address - low_], data, size);
    }

  private:
    static constexpr uintptr_t kAlign = 64;
    xmem::GuestAddr low_;
    std::vector<uint8_t> storage_;
    uint8_t* bytes_ = nullptr;   // guest address low_, inside storage_
    uintptr_t saved_base_;
};

}  // namespace test_support
