#pragma once
// Razor GPU live metrics on the device (gpu_live.h; SDK tools guide, Razor 2.7 "GPU live metrics"). Only a GPU-timing
// build (JSRF_VITA_RAZOR_GPU_TRACE: device_vita.h's kRazorCapture) can run them: live metrics use the same PA hardware
// as GPU traces and CPU captures, and host0:hud_settings.ini must select LIVE = 1 (one performance mode at a time).
// The SDK flow: SCE_SYSMODULE_RAZOR_HUD loaded before sceGxmInitialize (razor_vita.h does), then
// sceRazorGpuLiveSetMetricsGroup and sceRazorGpuLiveStart after it, sceRazorGpuLiveSetBuffer once a frame with two
// buffers in turn (one collects while the other's results are read), and sceRazorGpuLiveStop before sceGxmTerminate.
#include "gxm/m17/gpu_live.h"

#include <cstdint>
#include <string>
#include <vector>

namespace rhi::gxm::m17::vita {

class GpuLiveSession {
public:
    // Starts metrics group `group` (0-3). False, with `note` saying why, when this build cannot (not a GPU-timing build)
    // or Razor refuses (LIVE is not the HUD settings' performance mode); the run goes on without GPU live lines.
    bool start(uint32_t group, std::string& note);
    // Once a frame, on the render thread: hands Razor the next buffer and gives `windows` the results it returns for
    // executed frame `frame`. Does nothing unless start() succeeded.
    void collect(GpuLiveWindows& windows, uint64_t frame);
    // Stops collecting; call before sceGxmTerminate. Harmless when not started.
    void stop();
    bool running() const { return running_; }
    // Failed sceRazorGpuLiveSetBuffer calls since start().
    uint64_t errors() const { return errors_; }

private:
    static constexpr size_t kBufferBytes = 64 * 1024;   // a frame's jobs: two stages, four cores, ~10 scenes, 72 bytes each
    std::vector<uint8_t> buffers_[2];
    int next_ = 0;
    bool running_ = false;
    uint64_t errors_ = 0;
};

}  // namespace rhi::gxm::m17::vita
