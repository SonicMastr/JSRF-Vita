#pragma once
// The render thread's GPU waits for the GPU-limit signal of spec M18-D1 (gxm/m17/gpu_limit.h). Vita only. Every
// sceGxmNotificationWait the renderer makes inside execute() for the GPU to finish earlier scenes (the frame slots'
// wait_for_submitted, GxmNotifications::wait for the texture arena and the parked targets) goes through
// timed_notification_wait, which adds the wait, and the part of it during which a frame was queued, to the frame's
// account. A probe's waits count too, but probes are never part of a timing run (M18-D0). Render thread only.
#include <psp2/gxm.h>

#include <cstdint>
#include <functional>

namespace rhi::gxm::m17::vita {

struct GpuWaitAccount {
    uint64_t wait_ns = 0;     // time in notification waits
    uint64_t queued_ns = 0;   // the part of it during which the FrameQueue held a frame (gpu_limit.h queued_part)
};

// How long a frame has been queued, read at the end of each wait (GpuOptions::frame_queued_for_ns); empty: never.
void set_frame_queued_probe(std::function<uint64_t()> probe);
// sceGxmNotificationWait, timed into the account; returns its status.
int timed_notification_wait(const SceGxmNotification* notification);
// The account since the last call, which starts a new one.
GpuWaitAccount take_gpu_wait_account();

}  // namespace rhi::gxm::m17::vita
