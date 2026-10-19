// Time (spec M2 §4.6): system time, interrupt time, delays, busy-waits, and the KeTickCount thread.
#include <xplat/xplat.h>

#include <cstdio>
#include <cstdlib>

#include "host_threads.h"
#include "kernel_state.h"
#include "time_util.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {

uint64_t interrupt_time_100ns(const KernelState& k) {
    if (k.clock) return k.clock->now_ns() / 100;   // spec M4b-D4: the kernel's own reads never step the clock
    return (xplat_monotonic_ns() - k.boot_ns) / 100;
}

int64_t system_time_100ns(const KernelState& k) {
    if (k.clock) return kDeterministicEpoch100ns + int64_t(k.clock->now_ns() / 100);
    return system_time_100ns();
}

uint64_t ticks_from_now_100ns(const KernelState& k, int64_t timeout) {
    if (timeout < 0) return uint64_t(0) - uint64_t(timeout);   // relative: as ticks_from_now_100ns(int64_t)
    const int64_t remaining = timeout - system_time_100ns(k);
    return remaining <= 0 ? 0 : uint64_t(remaining);
}

uint64_t read_virtual_ns(KernelState& k) {
    // Amendment A5: only the token holder's reads move the clock. Any other host thread (the render loop samples the
    // game's QPC for its pacing line) reads it as it is, so host scheduling cannot leak into virtual time.
    if (k.token && !k.token->is_holder(current_thread_or_null())) return k.clock->now_ns();
    return k.clock->read_ns();
}

TickCounter::~TickCounter() {
    stop();
}

void TickCounter::start(KernelState& k) {
    if (thread_) return;
    k_ = &k;
    tick_ = static_cast<volatile uint32_t*>(k.data.get(data_ordinal::KeTickCount));
    stop_ = false;
    // Spec M18-D5: placed as the tick role when the host gave a placement policy.
    thread_ = create_host_thread(&TickCounter::run, this, k.config.host_thread_stack_bytes, "xbox tick",
                                 HostThreadRole::Tick, 0);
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

void XBOXAPI KeQuerySystemTime(xmem::GuestPtr<LARGE_INTEGER> CurrentTime) {
    CurrentTime->QuadPart = detail::system_time_100ns(detail::state());
}

uint64_t XBOXAPI KeQueryInterruptTime() {
    detail::KernelState& k = detail::state();
    if (k.clock) return detail::read_virtual_ns(k) / 100;   // spec M4b-D4 (b): a guest read steps the clock
    return detail::interrupt_time_100ns(k);
}

NTSTATUS delay_execution(KPROCESSOR_MODE wait_mode, bool alertable, int64_t interval) {
    LARGE_INTEGER due;
    due.QuadPart = interval;
    const NTSTATUS status =
        detail::state().dispatcher.wait(detail::current_thread(), nullptr, 0, WaitAny, alertable, wait_mode, &due);
    return status == STATUS_TIMEOUT ? STATUS_SUCCESS : status;
}

NTSTATUS XBOXAPI KeDelayExecutionThread(KPROCESSOR_MODE WaitMode, BOOLEAN Alertable,
                                        xmem::GuestPtr<LARGE_INTEGER> Interval) {
    // A wait on no objects: it ends at the timeout, or early for an APC when alertable. Only an alertable
    // user-mode wait delivers user APCs (Dispatcher::wait), so the caller's own WaitMode is passed on. Running out
    // the full interval is success for a delay.
    const NTSTATUS status = detail::state().dispatcher.wait(detail::current_thread(), nullptr, 0, WaitAny,
                                                            Alertable != 0, WaitMode, Interval.get());
    return status == STATUS_TIMEOUT ? STATUS_SUCCESS : status;
}

void XBOXAPI KeStallExecutionProcessor(ULONG MicroSeconds) {
    detail::KernelState& k = detail::state();
    if (k.clock) {
        // Spec M4b-D4: a stall moves virtual time on by its length instead of busy-waiting on the host clock. Only the
        // token holder's stall does (pre-flight P17): another host thread must not move the clock.
        if (!k.token || k.token->is_holder(detail::current_thread_or_null()))
            k.clock->advance_by(uint64_t(MicroSeconds) * 1000);
        return;
    }
    // A busy-wait, like the Xbox's: callers use it for short hardware delays and expect no reschedule.
    const uint64_t end = xplat_monotonic_ns() + uint64_t(MicroSeconds) * 1000;
    while (xplat_monotonic_ns() < end) {
    }
}

}  // namespace xkrnl
