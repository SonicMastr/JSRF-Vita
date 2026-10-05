#include "vblank.h"

#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>

namespace xd3d8::detail {
namespace {

constexpr uint64_t kLinesPerField = 525;   // 480p: 525 lines per frame, one field per frame
constexpr uint64_t kActiveLines = 480;

// A relative due time (negative 100 ns count) from now until `target`, at least 1 tick.
xkrnl::LARGE_INTEGER relative_until(uint64_t target, uint64_t now) {
    xkrnl::LARGE_INTEGER due;
    due.QuadPart = -int64_t(target > now ? target - now : 1);
    return due;
}

}  // namespace

uint64_t FieldClock::next_field_start(uint64_t t) const {
    // field_at(t) is the last field starting at or before t, so the next one starts strictly after t. Before t0 that
    // is field 1 (field 0 starts at t0, which is also in the future there, but waits never target it).
    return field_start(field_at(t) + 1);
}

D3DRASTER_STATUS raster_status_at(const FieldClock& clock, uint64_t t) {
    const uint64_t field = clock.field_at(t);
    const uint64_t start = clock.field_start(field);
    const uint64_t length = clock.field_start(field + 1) - start;
    const uint64_t line = (t - start) * kLinesPerField / length;
    D3DRASTER_STATUS st{};
    if (line == 0 || line >= kActiveLines) {
        st.InVBlank = 1;
        st.ScanLine = 0;
    } else {
        st.InVBlank = 0;
        st.ScanLine = UINT(line);
    }
    return st;
}

void VblankSource::start() {
    clock_ = FieldClock(xkrnl::KeQueryInterruptTime());
    fields_ = 0;
    xkrnl::KeInitializeTimerEx(&timer_, xkrnl::NotificationTimer);
    xkrnl::KeInitializeDpc(&dpc_, &VblankSource::on_dpc, this);
    running_ = true;
    arm_next();
}

void VblankSource::stop() {
    if (!running_.exchange(false)) return;
    // A DPC is taken off the queue and run entirely under the dispatch lock (ke_timer_dpc.cpp run_queued_dpcs: it
    // raises to DISPATCH_LEVEL before the first dequeue and lowers after the last routine). Raising to DISPATCH_LEVEL
    // here therefore waits for a DPC that is running or about to run, and while we hold it no DPC can start. That
    // closes both races: a DPC dequeued but not yet running when we looked, and an arm_next() after the cancel.
    // running_ is already false, so a DPC that runs after we let go does nothing and does not re-arm.
    const xkrnl::KIRQL old_irql = xkrnl::KeRaiseIrqlToDpcLevel();
    xkrnl::KeCancelTimer(&timer_);
    xkrnl::KeRemoveQueueDpc(&dpc_);
    xkrnl::KfLowerIrql(old_irql);
}

void VblankSource::arm_next() {
    const uint64_t now = xkrnl::KeQueryInterruptTime();
    xkrnl::KeSetTimer(&timer_, relative_until(clock_.next_field_start(now), now), &dpc_);
}

void XBOXAPI VblankSource::on_dpc(xkrnl::KDPC*, xkrnl::PVOID context, xkrnl::PVOID, xkrnl::PVOID) {
    auto* self = static_cast<VblankSource*>(context);
    if (!self->running_) return;   // stop() was called; it may be about to destroy the source
    D3DVBLANKDATA data{};
    data.VBlank = ++self->fields_;
    data.Swap = self->swaps_;
    // Guest code: the game's callback (0x0015F9D0) runs here, at DISPATCH_LEVEL on the timer/DPC thread, which
    // has a guest thread context, like the Xbox's vblank DPC.
    if (const D3DVBLANKCALLBACK callback = self->callback_) {
        if (xkrnl::on_guest_thread_stacks()) {
            // Deterministic mode (spec M4b-D13): the callback is guest code, so it runs on the guest stack.
            const uint32_t arg = uint32_t(uintptr_t(&data));
            xkrnl::call_guest(reinterpret_cast<const void*>(callback), &arg, 1);
        } else {
            callback(&data);
        }
    }
    if (self->running_) self->arm_next();
}

void VblankSource::wait_for_next_field() const {
    const uint64_t now = xkrnl::KeQueryInterruptTime();
    xkrnl::LARGE_INTEGER delay = relative_until(clock_.next_field_start(now), now);
    xkrnl::KeDelayExecutionThread(xkrnl::kKernelMode, xkrnl::FALSE, &delay);
}

}  // namespace xd3d8::detail
