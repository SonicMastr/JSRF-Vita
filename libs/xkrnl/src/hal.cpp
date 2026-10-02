// HAL functions (spec M2 §3.1, §4.6): rebooting or shutting down ends the guest; nothing is ever pending.
#include <xplat/xplat.h>

#include <algorithm>
#include <cstdint>
#include <mutex>

#include "kernel_state.h"
#include "xkrnl/functions.h"

namespace xkrnl {

void XBOXAPI HalReturnToFirmware(ULONG Routine) {
    // Routine: 0 halt, 1 reboot, 2 quick reboot (how XLaunchNewImage leaves), 3 debugger reboot, 4 fatal-error
    // reboot (XapiBootToDash passes 4). All of them end the guest; boot() logs it and exits with code 0.
    detail::log(LogLevel::Info, "HalReturnToFirmware(%u): the guest asked to reboot or return to the dashboard",
                unsigned(Routine));
    detail::state().exit.request(ExitReason::ReturnToFirmware);
    // The Xbox never returns from here. Park this thread until the process ends. That is fine in jsrf.exe, whose
    // host runtime is never freed (host/boot.cpp), so ~Kernel never runs. But ~Kernel waits for every live guest
    // thread: a thread created by PsCreateSystemThread that parks here would hang a unit-test teardown. Tests call
    // this from a plain std::thread only.
    for (;;) xplat_sleep_ns(1'000'000'000);
}

void XBOXAPI HalInitiateShutdown() {
    detail::log(LogLevel::Info, "HalInitiateShutdown: the guest shut the console down");
    detail::state().exit.request(ExitReason::Shutdown);
}

BOOLEAN XBOXAPI HalIsResetOrShutdownPending() {
    return FALSE;   // the host has no reset or eject button
}

void XBOXAPI HalRegisterShutdownNotification(PVOID ShutdownRegistration, BOOLEAN Register) {
    // The routines would run before a real shutdown. The host ends the process instead, so they are only kept.
    detail::KernelState& k = detail::state();
    std::lock_guard<std::mutex> guard(k.shutdown_lock);
    auto& list = k.shutdown_registrations;
    if (Register) {
        list.push_back(ShutdownRegistration);
    } else {
        list.erase(std::remove(list.begin(), list.end(), ShutdownRegistration), list.end());
    }
}

}  // namespace xkrnl
