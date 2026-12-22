// The processor accessors jet2/vita/prelude.h declares, for the XDK code that read them with x86 instructions.
#include <cstdint>

#include <xapi/time.h>
#include <xkrnl/kernel.h>
#include <xmem/guest.h>

#include "unimplemented.h"

namespace {

// xmem's base is 0 here (spec M28-D8), so the fake KPCR's guest address is its pointer.
unsigned char *current_thread_block(const char *caller) {
    const xmem::GuestAddr kpcr = xkrnl::current_kpcr();
    if (kpcr == 0) jet2_unimplemented(caller);   // not a kernel thread: there is no block to read
    return xmem::host<unsigned char>(kpcr);
}

}  // namespace

extern "C" unsigned char *jet2_kpcr(void) {
    return current_thread_block("jet2_kpcr outside an Xbox thread");
}

// The KPCR starts with the NT_TIB (xkrnl/kpcr.h), and our kernel fills it there, as jsrf-native's Cpu::tib_base
// does (host_native/runtime/guest_calls.cpp).
extern "C" unsigned char *jet2_tib(void) {
    return current_thread_block("jet2_tib outside an Xbox thread");
}

// The same counter as QueryPerformanceCounter (733,333,333 Hz, the virtual clock in deterministic mode).
extern "C" unsigned long long jet2_time_counter(void) {
    int64_t count = 0;
    xapi::QueryPerformanceCounter(xmem::GuestPtr<int64_t>::from(&count));
    return static_cast<unsigned long long>(count);
}
