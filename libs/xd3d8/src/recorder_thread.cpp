#include "recorder_thread.h"

#include <cstdio>
#include <cstdlib>

namespace xd3d8::detail {
namespace {

// Spec M18-D4.1 "Logging": the back's message ring holds 256 first occurrences, its once-set 1,024 (function, value)
// pairs, both fixed at boot; a full one drops and counts.
constexpr size_t kOnceSlots = 1024;
constexpr size_t kRingSlots = 256;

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
               Handshake::Config{config.timeout_us, 50}),
      messages_(kOnceSlots, kRingSlots),
      may_spin_(config.may_spin) {
    // From here the back's warnings and retired shaders go through the message ring, which the front empties at each
    // Swap and each wait (spec M18-D4.1): the recorder may take neither the kernel's warned-set lock nor the log's.
    back_.set_log(messages_.log());
    back_.set_messages(&messages_);
    // The stack the same xd3d8 code runs on today on the game thread (spec M18-D4.7: host_native/vita/budget.h).
    thread_ = xplat_thread_create_placed(&RecorderThread::main, this, 256u << 10, "d3d recorder", config.placement);
    if (!thread_) {
        std::fprintf(stderr, "xd3d8: cannot create the d3d recorder thread (%s)\n", xplat_last_error());
        std::abort();
    }
}

RecorderThread::~RecorderThread() {
    channel_.stop();
    xplat_thread_join(thread_);
    xplat_semaphore_destroy(front_sem_);
    xplat_semaphore_destroy(back_sem_);
}

int RecorderThread::main(void* arg) {
    auto* self = static_cast<RecorderThread*>(arg);
    self->channel_.back_loop([self](const PacketHeader& header) { self->back_.execute(header); }, self->may_spin_);
    return 0;
}

}  // namespace xd3d8::detail
