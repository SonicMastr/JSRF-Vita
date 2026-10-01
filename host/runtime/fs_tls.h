#pragma once
#include <cstdint>

namespace host::runtime {

// Windows TLS slot holding the calling thread's fake KPCR. Allocated on first use. Rewritten fs: stubs
// read it straight from TEB.TlsSlots (fs:[0xE10 + 4*slot]), which only covers slots 0..63, so the
// process aborts if TlsAlloc returns a higher index.
uint32_t fake_kpcr_tls_slot();

// Makes `kpcr` the fake KPCR for the calling thread.
void set_current_fake_kpcr(void* kpcr);

}  // namespace host::runtime
