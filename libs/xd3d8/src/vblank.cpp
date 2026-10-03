#include "vblank.h"

#include <xkrnl/functions.h>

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
    xkrnl::KeCancelTimer(&timer_);
    xkrnl::KeRemoveQueueDpc(&dpc_);
    // A DPC that was already running sees running_ == false and does not re-arm; wait for it to leave. Host code
    // cannot wait on a guest DPC through the dispatcher's internals, so this short stall loop is intended.
    while (in_dpc_) xkrnl::KeStallExecutionProcessor(100);
}

void VblankSource::arm_next() {
    const uint64_t now = xkrnl::KeQueryInterruptTime();
    xkrnl::KeSetTimer(&timer_, relative_until(clock_.next_field_start(now), now), &dpc_);
}

void XBOXAPI VblankSource::on_dpc(xkrnl::KDPC*, xkrnl::PVOID context, xkrnl::PVOID, xkrnl::PVOID) {
    auto* self = static_cast<VblankSource*>(context);
    self->in_dpc_ = true;
    if (self->running_) {
        D3DVBLANKDATA data{};
        data.VBlank = ++self->fields_;
        data.Swap = self->swaps_;
        // Guest code: the game's callback (0x0015F9D0) runs here, at DISPATCH_LEVEL on the timer/DPC thread, which
        // has a guest thread context, like the Xbox's vblank DPC.
        if (const D3DVBLANKCALLBACK callback = self->callback_) callback(&data);
        if (self->running_) self->arm_next();
    }
    self->in_dpc_ = false;
}

void VblankSource::wait_for_next_field() const {
    const uint64_t now = xkrnl::KeQueryInterruptTime();
    xkrnl::LARGE_INTEGER delay = relative_until(clock_.next_field_start(now), now);
    xkrnl::KeDelayExecutionThread(xkrnl::kKernelMode, xkrnl::FALSE, &delay);
}

}  // namespace xd3d8::detail
