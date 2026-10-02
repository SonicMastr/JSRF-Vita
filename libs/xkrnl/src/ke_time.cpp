// Time (spec M2 §4.6): system time, interrupt time, delays, busy-waits, and the KeTickCount thread.
#include <xplat/xplat.h>

#include <cstdio>
#include <cstdlib>

#include "kernel_state.h"
#include "time_util.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {

uint64_t interrupt_time_100ns(const KernelState& k) {
    return (xplat_monotonic_ns() - k.boot_ns) / 100;
}

TickCounter::~TickCounter() {
    stop();
}

void TickCounter::start(KernelState& k) {
    if (thread_) return;
    k_ = &k;
    tick_ = static_cast<volatile uint32_t*>(k.data.get(data_ordinal::KeTickCount));
    stop_ = false;
    thread_ = xplat_thread_create(&TickCounter::run, this, 0, "xbox tick");
    if (!thread_) {
        // KeTickCount would stay 0 and every timing loop in the guest would hang with nothing in the log.
        std::fprintf(stderr, "xkrnl: cannot create the KeTickCount thread\n");
        std::abort();
    }
}

void TickCounter::stop() {
    if (!thread_) return;
    stop_ = true;
    xplat_thread_join(thread_);
    thread_ = nullptr;
}

int TickCounter::run(void* self) {
    auto* t = static_cast<TickCounter*>(self);
    while (!t->stop_) {
        // KeTickCount is milliseconds since boot. Guest code reads it directly through its data thunk; an aligned
        // 32-bit store is atomic on x86, so readers never see a torn value.
        *t->tick_ = uint32_t(interrupt_time_100ns(*t->k_) / 10'000);
        xplat_sleep_ns(1'000'000);
    }
    return 0;
}

}  // namespace detail

void XBOXAPI KeQuerySystemTime(LARGE_INTEGER* CurrentTime) {
    CurrentTime->QuadPart = detail::system_time_100ns();
}

uint64_t XBOXAPI KeQueryInterruptTime() {
    return detail::interrupt_time_100ns(detail::state());
}

NTSTATUS XBOXAPI KeDelayExecutionThread(KPROCESSOR_MODE WaitMode, BOOLEAN Alertable, LARGE_INTEGER* Interval) {
    // A wait on no objects: it ends at the timeout, or early for an APC when alertable. Only an alertable
    // user-mode wait delivers user APCs (Dispatcher::wait), so the caller's own WaitMode is passed on. Running out
    // the full interval is success for a delay.
    const NTSTATUS status = detail::state().dispatcher.wait(detail::current_thread(), nullptr, 0, WaitAny,
                                                            Alertable != 0, WaitMode, Interval);
    return status == STATUS_TIMEOUT ? STATUS_SUCCESS : status;
}

void XBOXAPI KeStallExecutionProcessor(ULONG MicroSeconds) {
    // A busy-wait, like the Xbox's: callers use it for short hardware delays and expect no reschedule.
    const uint64_t end = xplat_monotonic_ns() + uint64_t(MicroSeconds) * 1000;
    while (xplat_monotonic_ns() < end) {
    }
}

}  // namespace xkrnl
