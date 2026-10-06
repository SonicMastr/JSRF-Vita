#pragma once
// The kernel services the decompiled XAPI and CRT code calls (spec M11-D2). The original calls the Xbox kernel through
// its import thunks (NtAllocateVirtualMemory at 0x001C3F88, NtFreeVirtualMemory 0x001C3F8C, RtlInitializeCriticalSection
// 0x001C4094, RtlEnterCriticalSection 0x001C4064, RtlLeaveCriticalSection 0x001C4060) and XAPI's thread-error stores
// (SetLastError 0x00146429, XapiSetLastNTError 0x00146457). The portable core has no kernel of its own, so it calls
// them through this table: the hybrid host fills it at boot with xkrnl's implementations, the ones the guest's thunks
// reach (game_hybrid's install_kernel_services()); unit tests fill it with a fake kernel over guest memory; a native
// runtime fills it with its own. Every call keeps the original's order: entering and leaving a critical section are
// run-token preemption points in deterministic mode (spec M4b-D5).
//
// Addresses are guest addresses (xmem::GuestAddr) and sizes are the Xbox's 32-bit SIZE_T, so the table's shape does
// not depend on the host's pointer size.
#include <xmem/guest.h>

#include <cstdint>

namespace game::kernel {

using NtStatus = int32_t;

constexpr NtStatus kStatusSuccess = 0;

struct Services {
    // NtAllocateVirtualMemory(&base, zero_bits, &size, allocation_type, protect): the Xbox's five arguments. On success
    // the kernel writes back the page-rounded base and size.
    NtStatus (*allocate_virtual_memory)(xmem::GuestAddr* base, uint32_t zero_bits, uint32_t* size,
                                        uint32_t allocation_type, uint32_t protect) = nullptr;
    // NtFreeVirtualMemory(&base, &size, free_type).
    NtStatus (*free_virtual_memory)(xmem::GuestAddr* base, uint32_t* size, uint32_t free_type) = nullptr;
    // RtlInitializeCriticalSection, RtlEnterCriticalSection, RtlLeaveCriticalSection on a guest RTL_CRITICAL_SECTION
    // (0x1C bytes: a dispatcher header, LockCount +0x10, RecursionCount +0x14, OwningThread +0x18).
    void (*initialize_critical_section)(xmem::GuestAddr section) = nullptr;
    void (*enter_critical_section)(xmem::GuestAddr section) = nullptr;
    void (*leave_critical_section)(xmem::GuestAddr section) = nullptr;
    // XAPI's SetLastError: the calling thread's error, kept in its XAPI thread data.
    void (*set_last_error)(uint32_t error) = nullptr;
    // XAPI's XapiSetLastNTError (0x00146457, stdcall, RET 4): RtlNtStatusToDosError(status), stored as the calling
    // thread's error and returned in EAX.
    uint32_t (*set_last_nt_error)(NtStatus status) = nullptr;
    // Stops the program with `message`. The hybrid host logs it and exits; the tests throw.
    void (*fatal)(const char* message) = nullptr;
};

// Installs `services` (nullptr to clear). The hybrid host calls it once at boot, before any game code runs.
void set_services(const Services* services);
const Services* services();

// The calls the decompiled code makes. Each stops the program, through fatal or std::abort, when its service is not
// installed.
NtStatus allocate_virtual_memory(xmem::GuestAddr* base, uint32_t zero_bits, uint32_t* size, uint32_t allocation_type,
                                 uint32_t protect);
NtStatus free_virtual_memory(xmem::GuestAddr* base, uint32_t* size, uint32_t free_type);
void initialize_critical_section(xmem::GuestAddr section);
void enter_critical_section(xmem::GuestAddr section);
void leave_critical_section(xmem::GuestAddr section);
void set_last_error(uint32_t error);
uint32_t set_last_nt_error(NtStatus status);

}  // namespace game::kernel

namespace game {

// A path the survey shows is dead in this binary was reached (spec M11-D4). `what` names the path and its evidence,
// for example "RtlAllocateHeap: HEAP_GENERATE_EXCEPTIONS (no caller passes it, heap survey §8)". It calls the kernel
// table's fatal service, which does not return; without one it aborts.
[[noreturn]] void unreachable(const char* what);

}  // namespace game
