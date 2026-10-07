#include "game/hybrid/kernel_services.h"

#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>

#include <cstdint>

#include "game/hybrid/orig.h"
#include "game/kernel.h"

namespace game::hybrid {
namespace {

kernel::NtStatus allocate_virtual_memory(xmem::GuestAddr* base, uint32_t zero_bits, uint32_t* size,
                                         uint32_t allocation_type, uint32_t protect) {
    // The kernel writes the base and size back on success, and leaves them on failure (libs/xkrnl/src/mm.cpp), as the
    // original reads its own variables after the call.
    return xkrnl::allocate_virtual_memory(*base, zero_bits, *size, allocation_type, protect);
}

kernel::NtStatus free_virtual_memory(xmem::GuestAddr* base, uint32_t* size, uint32_t free_type) {
    return xkrnl::free_virtual_memory(*base, *size, free_type);
}

void initialize_critical_section(xmem::GuestAddr section) {
    xkrnl::RtlInitializeCriticalSection(xmem::GuestPtr<xkrnl::RTL_CRITICAL_SECTION>::at(section));
}

void enter_critical_section(xmem::GuestAddr section) {
    xkrnl::RtlEnterCriticalSection(xmem::GuestPtr<xkrnl::RTL_CRITICAL_SECTION>::at(section));
}

void leave_critical_section(xmem::GuestAddr section) {
    xkrnl::RtlLeaveCriticalSection(xmem::GuestPtr<xkrnl::RTL_CRITICAL_SECTION>::at(section));
}

// XAPI keeps the last error in the calling thread's XAPI data, which it finds through fs: (SetLastError 0x00146429:
// [[KPCR.StackBase + tls_index * 4] + 4], the index at 0x00264850). The host rewrites those fs: reads to the fake KPCR
// of the current guest thread, so the game's own functions are called, on the guest stack (game::orig).
void set_last_error(uint32_t error) {
    orig<void(__stdcall*)(uint32_t)>(0x00146429)(error);
}

// XapiSetLastNTError (0x00146457): RtlNtStatusToDosError, then SetLastError; it returns the DOS error in EAX.
uint32_t set_last_nt_error(kernel::NtStatus status) {
    return orig<uint32_t(__stdcall*)(kernel::NtStatus)>(0x00146457)(status);
}

kernel::Services g_services;

}  // namespace

void install_kernel_services(void (*fatal)(const char* message)) {
    g_services.allocate_virtual_memory = allocate_virtual_memory;
    g_services.free_virtual_memory = free_virtual_memory;
    g_services.initialize_critical_section = initialize_critical_section;
    g_services.enter_critical_section = enter_critical_section;
    g_services.leave_critical_section = leave_critical_section;
    g_services.set_last_error = set_last_error;
    g_services.set_last_nt_error = set_last_nt_error;
    g_services.fatal = fatal;
    kernel::set_services(&g_services);
}

}  // namespace game::hybrid
