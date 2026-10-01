#include "runtime/xthread.h"

#include <windows.h>

#include <algorithm>
#include <cstring>

#include "runtime/fs_tls.h"

namespace host::runtime {
namespace {

void put32(uint8_t* base, uint32_t off, uint32_t v) {
    std::memcpy(base + off, &v, 4);
}

// The host is a 32-bit process, so every pointer fits the 32-bit fields the Xbox code reads.
static_assert(sizeof(void*) == 4, "the fake KPCR stores host pointers in 32-bit fields");

uint32_t addr(const void* p) {
    return uint32_t(uintptr_t(p));
}

}  // namespace

bool init_xbox_thread(XboxThread& t, const xbe::Tls* tls, std::span<const uint8_t> tls_template, std::string& err) {
    // Validate everything first: a rejected call must leave `t` (and the thread's installed KPCR) untouched.
    const uint32_t size = tls ? xbe::tls_block_size(*tls) : 16;
    int32_t tls_index = 0;
    if (tls) {
        tls_index = xbe::tls_index(*tls);
        if (tls_index < -64 || tls_index >= 0) {
            err = "TLS index " + std::to_string(tls_index) + " does not fit the 64-entry fake TLS slot array";
            return false;
        }
    }

    std::memset(t.kpcr, 0, sizeof t.kpcr);
    std::memset(t.kthread, 0, sizeof t.kthread);
    std::memset(t.slots, 0, sizeof t.slots);

    // Without a TLS directory there is no per-thread data to describe; a small zeroed block keeps
    // KTHREAD.TlsData pointing at valid memory.
    t.tls_block.assign(size, 0);
    std::copy_n(tls_template.begin(), std::min<size_t>(tls_template.size(), size), t.tls_block.begin());
    if (tls) {
        // The CRT (0x17E3F8) finds the block with "mov ecx, fs:[4]; mov edi, [ecx + eax*4]; add edi, 8", where
        // eax = [_tls_index]. StackBase points one past slots[], so the negative tls_index (-5 in JSRF)
        // selects slots[64 + tls_index].
        t.slots[64 + tls_index] = addr(t.tls_block.data());
    }

    put32(t.kpcr, kpcr_off::StackBase, addr(t.slots + 64));
    put32(t.kpcr, kpcr_off::StackLimit, addr(t.slots));
    put32(t.kpcr, kpcr_off::Self, addr(t.kpcr));
    put32(t.kpcr, kpcr_off::SelfPcr, addr(t.kpcr));
    put32(t.kpcr, kpcr_off::Prcb, addr(t.kpcr + kpcr_off::PrcbData));
    t.kpcr[kpcr_off::Irql] = 0;  // PASSIVE_LEVEL
    put32(t.kpcr, kpcr_off::CurrentThread, addr(t.kthread));
    // The block is published twice because the CRT reads both: through KTHREAD.TlsData (fs:[0x28] -> [+0x28])
    // and through slots[64 + tls_index] (fs:[4] -> [StackBase + tls_index*4]).
    put32(t.kthread, kthread_off::TlsData, addr(t.tls_block.data()));
    put32(t.kthread, kthread_off::UniqueThread, GetCurrentThreadId());

    set_current_fake_kpcr(t.kpcr);
    return true;
}

}  // namespace host::runtime
