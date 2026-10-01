#include "runtime/fs_tls.h"

#include <windows.h>

#include <cstdio>
#include <cstdlib>

namespace host::runtime {

uint32_t fake_kpcr_tls_slot() {
    static const uint32_t slot = [] {
        const DWORD s = TlsAlloc();
        if (s == TLS_OUT_OF_INDEXES || s >= 64) {
            std::fprintf(stderr, "jsrf: TlsAlloc returned %lu; fs: stubs need a slot below 64\n", s);
            std::abort();
        }
        return uint32_t(s);
    }();
    return slot;
}

void set_current_fake_kpcr(void* kpcr) {
    TlsSetValue(fake_kpcr_tls_slot(), kpcr);
}

}  // namespace host::runtime
