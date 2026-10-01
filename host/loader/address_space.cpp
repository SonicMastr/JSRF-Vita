#include "loader/address_space.h"

#include <windows.h>

#include "symbols/csv.h"

namespace host::loader {

bool check_layout(const void* reservation_start, const void* reservation_end, std::string& err) {
    if (uintptr_t(reservation_start) != kXbeLow) {
        err = "reservation array is at " + symbols::hex8(uint32_t(uintptr_t(reservation_start))) + ", expected " +
              symbols::hex8(kXbeLow) + " (linker did not place .text$00xbe first)";
        return false;
    }
    const uintptr_t size = uintptr_t(reservation_end) - uintptr_t(reservation_start);
    if (size != kReservationSize) {
        err = "reservation array is " + symbols::hex8(uint32_t(size)) + " bytes, expected " +
              symbols::hex8(kReservationSize) + " (the DUP count in reserve.asm and kReservationSize disagree)";
        return false;
    }
    // Walk the range one VirtualQuery region at a time. Every region must come from the exe image
    // (not a later VirtualAlloc), be committed, and be RWX so the loader can write XBE code and data.
    uintptr_t a = kXbeLow;
    while (a < kXbeHigh) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(a), &mbi, sizeof mbi)) {
            err = "VirtualQuery failed at " + symbols::hex8(uint32_t(a));
            return false;
        }
        const DWORD p = mbi.Protect;
        const bool rwx = p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY;
        if (mbi.State != MEM_COMMIT || mbi.Type != MEM_IMAGE || !rwx) {
            err = "region at " + symbols::hex8(uint32_t(a)) + " is not committed RWX image memory (state " +
                  symbols::hex8(mbi.State) + ", type " + symbols::hex8(mbi.Type) + ", protect " + symbols::hex8(p) + ")";
            return false;
        }
        a = uintptr_t(mbi.BaseAddress) + mbi.RegionSize;
    }
    return true;
}

VaSpan xbe_span() {
    return {reinterpret_cast<uint8_t*>(uintptr_t(kXbeLow)), kXbeLow, kReservationSize};
}

}  // namespace host::loader
