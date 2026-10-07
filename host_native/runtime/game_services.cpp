#include "game_services.h"

#include <game/kernel.h>
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>

#include <cstdint>

namespace native {
namespace {

constexpr uint32_t kSetLastError = 0x00146429;         // XAPI's SetLastError, stdcall (game/kernel.h)
constexpr uint32_t kXapiSetLastNtError = 0x00146457;   // XapiSetLastNTError, stdcall, returns the DOS error

game::kernel::NtStatus allocate_virtual_memory(xmem::GuestAddr* base, uint32_t zero_bits, uint32_t* size,
                                               uint32_t allocation_type, uint32_t protect) {
    // The kernel writes the base and size back on success and leaves them on failure, as the original reads its own
    // variables after the call (game/hybrid/src/kernel_services.cpp).
    return xkrnl::allocate_virtual_memory(*base, zero_bits, *size, allocation_type, protect);
}

game::kernel::NtStatus free_virtual_memory(xmem::GuestAddr* base, uint32_t* size, uint32_t free_type) {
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

// The game's own functions, on the calling thread's guest stack: XAPI keeps the error in the thread's XAPI data, which
// it finds through fs:, the thread's fake KPCR.
void set_last_error(uint32_t error) {
    const uint32_t args[1] = {error};
    xkrnl::call_routine(kSetLastError, args, 1);
}

uint32_t set_last_nt_error(game::kernel::NtStatus status) {
    const uint32_t args[1] = {uint32_t(status)};
    return xkrnl::call_routine(kXapiSetLastNtError, args, 1);
}

game::kernel::Services g_services;

}  // namespace

void install_game_kernel_services(void (*fatal)(const char* message)) {
    g_services.allocate_virtual_memory = allocate_virtual_memory;
    g_services.free_virtual_memory = free_virtual_memory;
    g_services.initialize_critical_section = initialize_critical_section;
    g_services.enter_critical_section = enter_critical_section;
    g_services.leave_critical_section = leave_critical_section;
    g_services.set_last_error = set_last_error;
    g_services.set_last_nt_error = set_last_nt_error;
    g_services.fatal = fatal;
    game::kernel::set_services(&g_services);
}

}  // namespace native
