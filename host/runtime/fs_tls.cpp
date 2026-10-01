#include "runtime/fs_tls.h"

#include <windows.h>

#include <cstdio>
#include <cstdlib>

namespace host::runtime {

uint32_t fake_kpcr_tls_slot() {
    // Allocated once, on first use (the static initializer is thread-safe). The same slot index is used by
    // every thread; each thread stores its own fake KPCR pointer in it with set_current_fake_kpcr().
    static const uint32_t slot = [] {
        const DWORD s = TlsAlloc();
        // Slots 64 and up are not in TEB.TlsSlots (they use an expansion array), so the generated stubs
        // could not read them with one fs: load. Fresh processes hand out low indexes, so this should not
        // happen; if it does, stopping loudly is better than rewriting code to read the wrong memory.
        if (s == TLS_OUT_OF_INDEXES || s >= 64) {
            std::fprintf(stderr, "jsrf: TlsAlloc returned %lu; fs: stubs need a slot below 64\n", s);
            std::abort();
        }
        return uint32_t(s);
    }();
    return slot;
}

// TlsSetValue stores into the calling thread's TEB.TlsSlots[slot], the exact location the stubs read.
void set_current_fake_kpcr(void* kpcr) {
    TlsSetValue(fake_kpcr_tls_slot(), kpcr);
}

}  // namespace host::runtime
