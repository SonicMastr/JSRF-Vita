#include "vblank.h"

#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>

#include <cstdio>
#include <cstdlib>

namespace xd3d8::detail {
namespace {

constexpr uint64_t kLinesPerField = 525;   // 480p: 525 lines per frame, one field per frame
constexpr uint64_t kActiveLines = 480;

// `T` from the kernel pool, zeroed: guest memory the kernel can link into its lists (spec M14-D5). The vblank source
// cannot run without it, so a full pool stops the process (guest address 0 would be the base, not a null pointer).
template <typename T>
T* pool_new() {
    const xkrnl::PVOID block = xkrnl::ExAllocatePool(sizeof(T));
    if (!block) {
        std::fprintf(stderr, "xd3d8: no pool memory for the vblank source\n");
        std::abort();
    }
    return xmem::host<T>(block);
}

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

uint64_t FlipQueue::queue_flip(const FieldClock& clock, uint64_t now) {
    // FLIP_STALL: the flip waits for a vblank, and for the flip before it, which already took the field it happened at.
    const uint64_t previous = flips_[(swaps_ + 1) & 1];   // flip n-1
    const uint64_t flip = clock.next_field_start(now > previous ? now : previous);
    flips_[swaps_ & 1] = flip;   // replaces flip n-2, which Swap n has just waited for
    ++swaps_;
    return flip;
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
    // A new device starts a new field clock, so the flips queued on the old one are gone. A deterministic kernel has a
    // virtual clock (spec M4b-D4); reading it here does not move it.
    flips_ = FlipQueue{};
    flip_queue_pacing_ = !xkrnl::virtual_clock_now_ns().has_value();
    timer_ = pool_new<xkrnl::KTIMER>();
    dpc_ = pool_new<xkrnl::KDPC>();
    data_ = pool_new<D3DVBLANKDATA>();
    context_ = xkrnl::host_context(this);
    xkrnl::KeInitializeTimerEx(xmem::GuestPtr<xkrnl::KTIMER>::from(timer_), xkrnl::NotificationTimer);
    xkrnl::KeInitializeDpc(xmem::GuestPtr<xkrnl::KDPC>::from(dpc_), xkrnl::host_routine(&VblankSource::on_dpc),
                           context_);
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
    xkrnl::KeCancelTimer(xmem::GuestPtr<xkrnl::KTIMER>::from(timer_));
    xkrnl::KeRemoveQueueDpc(xmem::GuestPtr<xkrnl::KDPC>::from(dpc_));
    xkrnl::KfLowerIrql(old_irql);
    xkrnl::release_host_context(context_);
    for (void* block : {static_cast<void*>(timer_), static_cast<void*>(dpc_), static_cast<void*>(data_)}) {
        xkrnl::ExFreePool(xmem::guest(block));
    }
    timer_ = nullptr;
    dpc_ = nullptr;
    data_ = nullptr;
    context_ = 0;
}

void VblankSource::arm_next() {
    const uint64_t now = xkrnl::KeQueryInterruptTime();
    xkrnl::KeSetTimer(xmem::GuestPtr<xkrnl::KTIMER>::from(timer_), relative_until(clock_.next_field_start(now), now),
                      xmem::GuestPtr<xkrnl::KDPC>::from(dpc_));
}

uint32_t VblankSource::on_dpc(const uint32_t* args, uint32_t) {
    auto* self = static_cast<VblankSource*>(xkrnl::host_context_object(args[1]));
    if (!self || !self->running_) return 0;   // stop() was called; it may be about to destroy the source
    *self->data_ = D3DVBLANKDATA{};
    self->data_->VBlank = ++self->fields_;
    self->data_->Swap = self->swaps_;
    // Guest code: the game's callback (0x0015F9D0) runs here, at DISPATCH_LEVEL on the timer/DPC thread, which
    // has a guest thread context, like the Xbox's vblank DPC. call_routine runs it on the guest stack in deterministic
    // mode (spec M4b-D13), and through a native host's caller elsewhere (spec M14-D6).
    if (const D3DVBLANKCALLBACK callback = self->callback_) {
        const uint32_t arg = xmem::guest(self->data_);
        xkrnl::call_routine(callback, &arg, 1);
    }
    if (self->running_) self->arm_next();
    return 0;
}

void VblankSource::wait_for_next_field() const {
    const uint64_t now = xkrnl::KeQueryInterruptTime();
    xkrnl::delay_execution(xkrnl::kKernelMode, false, relative_until(clock_.next_field_start(now), now).QuadPart);
}

void VblankSource::wait_for_swap() {
    if (!flip_queue_pacing_) {
        wait_for_next_field();
        return;
    }
    uint64_t now = xkrnl::KeQueryInterruptTime();
    const uint64_t target = flips_.wait_target();
    // A game slower than the display finds flip n-2 already past and goes on without a kernel call (spec M16-D11).
    if (target > now) {
        xkrnl::delay_execution(xkrnl::kKernelMode, false, relative_until(target, now).QuadPart);
        now = xkrnl::KeQueryInterruptTime();
    }
    flips_.queue_flip(clock_, now);
}

}  // namespace xd3d8::detail
