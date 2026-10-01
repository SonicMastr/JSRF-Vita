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
uint32_t addr(const void* p) {
    return uint32_t(uintptr_t(p));
}

}  // namespace

bool init_xbox_thread(XboxThread& t, const xbe::Tls* tls, std::span<const uint8_t> tls_template, std::string& err) {
    std::memset(t.kpcr, 0, sizeof t.kpcr);
    std::memset(t.kthread, 0, sizeof t.kthread);
    std::memset(t.slots, 0, sizeof t.slots);

    // Without a TLS directory there is no per-thread data to describe; a small zeroed block keeps
    // KTHREAD.TlsData pointing at valid memory.
    const uint32_t size = tls ? xbe::tls_block_size(*tls) : 16;
    t.tls_block.assign(size, 0);
    std::copy_n(tls_template.begin(), std::min<size_t>(tls_template.size(), size), t.tls_block.begin());
    if (tls) {
        // The CRT (0x17E3F8) loads the block with "mov eax, fs:[4]; mov eax, [eax + tls_index*4]". StackBase
        // points one past slots[], so the negative tls_index (-5 in JSRF) selects slots[64 + tls_index].
        const int32_t idx = xbe::tls_index(*tls);
        if (idx < -64 || idx >= 0) {
            err = "TLS index " + std::to_string(idx) + " does not fit the 64-entry fake TLS slot array";
            return false;
        }
        t.slots[64 + idx] = addr(t.tls_block.data());
    }

    put32(t.kpcr, kpcr_off::StackBase, addr(t.slots + 64));
    put32(t.kpcr, kpcr_off::StackLimit, addr(t.slots));
    put32(t.kpcr, kpcr_off::Self, addr(t.kpcr));
    put32(t.kpcr, kpcr_off::SelfPcr, addr(t.kpcr));
    put32(t.kpcr, kpcr_off::Prcb, addr(t.kpcr + kpcr_off::PrcbData));
    t.kpcr[kpcr_off::Irql] = 0;  // PASSIVE_LEVEL
    put32(t.kpcr, kpcr_off::CurrentThread, addr(t.kthread));
    put32(t.kthread, kthread_off::TlsData, addr(t.tls_block.data()));
    put32(t.kthread, kthread_off::UniqueThread, GetCurrentThreadId());

    set_current_fake_kpcr(t.kpcr);
    return true;
}

}  // namespace host::runtime
