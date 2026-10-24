#include "recorder_thread.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace xd3d8::detail {
namespace {

// Spec M18-D4.1 "Logging": the back's message ring holds 256 first occurrences, its once-set 1,024 (function, value)
// pairs, both fixed at boot; a full one drops and counts.
constexpr size_t kOnceSlots = 1024;
constexpr size_t kRingSlots = 256;

// Spec M18-D4.6 "Batched wakes": a draw's check point posts a sleeping recorder only once this much is unread: a
// quarter of the ring, at most 64 KiB (64 KiB at the Vita's 256 KiB). A quarter is also what a room wait frees, so the
// held packets never fill the ring by themselves: the front writes three quarters more before it waits. Heavy writes
// about 6 MiB a frame, so this posts about 100 times a frame instead of at each of its 577 draws.
size_t wake_bytes_for(size_t ring_bytes) {
    return std::min(ring_bytes / 4, size_t(64) << 10);
}

xplat_semaphore* make_semaphore() {
    xplat_semaphore* s = xplat_semaphore_create(0);
    if (!s) {
        std::fprintf(stderr, "xd3d8: cannot create the recorder thread's semaphores (%s)\n", xplat_last_error());
        std::abort();
    }
    return s;
}

}  // namespace

void RecorderThread::post(void* sem) {
    xplat_semaphore_post(static_cast<xplat_semaphore*>(sem));
}

bool RecorderThread::wait(void* sem, uint32_t timeout_us) {
    return xplat_semaphore_wait_timeout_ns(static_cast<xplat_semaphore*>(sem), uint64_t(timeout_us) * 1000) != 0;
}

RecorderThread::RecorderThread(BackRecorder& back, size_t ring_bytes, const RecorderThreadConfig& config)
    : back_(back),
      front_sem_(make_semaphore()),
      back_sem_(make_semaphore()),
      channel_(ring_bytes, Waker{&RecorderThread::post, &RecorderThread::wait, front_sem_},
               Waker{&RecorderThread::post, &RecorderThread::wait, back_sem_},
               Handshake::Config{config.timeout_us, 50, wake_bytes_for(ring_bytes)}),
      messages_(kOnceSlots, kRingSlots),
      boost_(&RecorderThread::set_level, this),
      placement_(config.placement),
      boosted_(config.boosted),
      boost_changes_level_(config.boosted.vita_priority != config.placement.vita_priority ||
                           config.boosted.vita_cpu_mask != config.placement.vita_cpu_mask ||
                           config.boosted.desktop_level != config.placement.desktop_level),
      front_sink_(back.sink()),
      may_spin_(config.may_spin) {
    // From here the back's warnings and retired shaders go through the message ring, which the front empties at each
    // Swap and each wait (spec M18-D4.1): the recorder may take neither the kernel's warned-set lock nor the log's.
    back_.set_log(messages_.log());
    back_.set_messages(&messages_);
    back_.set_sink(FrameSink{&RecorderThread::acquire_boosted, &RecorderThread::finished, &RecorderThread::push_boosted,
                             this});
    // The stack the same xd3d8 code runs on today on the game thread (spec M18-D4.7: host_native/vita/budget.h).
    xplat_thread* thread =
        xplat_thread_create_placed(&RecorderThread::main, this, 256u << 10, "d3d recorder", config.placement);
    thread_.store(thread, std::memory_order_release);
    if (!thread) {
        std::fprintf(stderr, "xd3d8: cannot create the d3d recorder thread (%s)\n", xplat_last_error());
        std::abort();
    }
}

RecorderThread::~RecorderThread() {
    channel_.stop();
    xplat_thread_join(thread_.load(std::memory_order_acquire));
    back_.set_sink(front_sink_);
    xplat_semaphore_destroy(front_sem_);
    xplat_semaphore_destroy(back_sem_);
}

void RecorderThread::set_level(void* self, bool boosted) {
    auto* t = static_cast<RecorderThread*>(self);
    // Under m18 on the Vita the boosted placement is the thread's own (plan Task T4.6): changing to it would be two
    // priority syscalls that change nothing, about 11,000 of them in a heavy run of the devkit's front-cost series.
    if (!t->boost_changes_level_) return;
    xplat_thread* thread = t->thread_.load(std::memory_order_acquire);
    if (thread) xplat_thread_set_priority_of(thread, boosted ? t->boosted_ : t->placement_);
}

rhi::FrameList RecorderThread::acquire_boosted(void* self) {
    auto* t = static_cast<RecorderThread*>(self);
    t->boost_.raise();
    rhi::FrameList frame = t->front_sink_.acquire ? t->front_sink_.acquire(t->front_sink_.ctx) : rhi::FrameList{};
    t->boost_.lower();
    return frame;
}

void RecorderThread::finished(void* self, const rhi::FrameList& frame) {
    auto* t = static_cast<RecorderThread*>(self);
    if (t->front_sink_.finished) t->front_sink_.finished(t->front_sink_.ctx, frame);
}

void RecorderThread::push_boosted(void* self, rhi::FrameList&& frame) {
    auto* t = static_cast<RecorderThread*>(self);
    t->boost_.raise();
    if (t->front_sink_.push) t->front_sink_.push(t->front_sink_.ctx, std::move(frame));
    t->boost_.lower();
}

int RecorderThread::main(void* arg) {
    auto* self = static_cast<RecorderThread*>(arg);
    // The two packets that wait on the frame queue (OpenFrame's acquire, Present's push) are run only after the packets
    // before them have been published, so a front that waits for room is not held behind a wait of the back's.
    self->channel_.back_loop(
        [self](const PacketHeader& header) { self->back_.execute(header); }, self->may_spin_,
        [](const PacketHeader& header) {
            return header.type == uint16_t(PacketType::OpenFrame) || header.type == uint16_t(PacketType::Present);
        });
    return 0;
}

}  // namespace xd3d8::detail
