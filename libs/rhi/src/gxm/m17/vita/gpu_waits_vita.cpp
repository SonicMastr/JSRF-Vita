#include "gxm/m17/vita/gpu_waits_vita.h"

#include <chrono>
#include <utility>

#include "gxm/m17/gpu_limit.h"

namespace rhi::gxm::m17::vita {
namespace {

// One renderer, one render thread: plain state, touched only by that thread.
GpuWaitAccount g_account;
std::function<uint64_t()> g_queued_for_ns;

}  // namespace

void set_frame_queued_probe(std::function<uint64_t()> probe) {
    g_queued_for_ns = std::move(probe);
}

int timed_notification_wait(const SceGxmNotification* notification) {
    const auto start = std::chrono::steady_clock::now();
    const int status = sceGxmNotificationWait(notification);
    const uint64_t wait_ns =
        uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
    g_account.wait_ns += wait_ns;
    if (g_queued_for_ns) g_account.queued_ns += queued_part(wait_ns, g_queued_for_ns());
    return status;
}

GpuWaitAccount take_gpu_wait_account() {
    const GpuWaitAccount account = g_account;
    g_account = GpuWaitAccount{};
    return account;
}

}  // namespace rhi::gxm::m17::vita
