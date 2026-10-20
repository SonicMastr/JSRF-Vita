#include "gxm/m17/vita/gpu_live_vita.h"

#include <cstdio>

#if defined(JSRF_ENABLE_RAZOR) && defined(JSRF_RAZOR_GPU_TRACE)
#include <psp2/razor_hud.h>
#endif

namespace rhi::gxm::m17::vita {

#if defined(JSRF_ENABLE_RAZOR) && defined(JSRF_RAZOR_GPU_TRACE)

bool GpuLiveSession::start(uint32_t group, std::string& note) {
    if (running_) return true;
    if (group >= SCE_RAZOR_GPU_LIVE_METRICS_GROUP_NUM) {
        note = "gxm gpu live: off (metrics group " + std::to_string(group) + " does not exist)";
        return false;
    }
    char text[160];
    int status = sceRazorGpuLiveSetMetricsGroup(group);
    if (status >= 0) status = sceRazorGpuLiveStart();
    if (status < 0) {
        std::snprintf(text, sizeof text,
                      "gxm gpu live: off (Razor refused metrics group %u: 0x%08X; host0:hud_settings.ini needs LIVE = 1)",
                      unsigned(group), unsigned(status));
        note = text;
        return false;
    }
    for (std::vector<uint8_t>& buffer : buffers_) buffer.assign(kBufferBytes, 0);
    // The first buffer collects from now; its results come back with the next call.
    SceRazorGpuLiveResultInfo ignored{};
    (void)sceRazorGpuLiveSetBuffer(buffers_[0].data(), kBufferBytes, &ignored);
    next_ = 1;
    running_ = true;
    std::snprintf(text, sizeof text, "gxm gpu live: metrics group %u, two %u-byte result buffers", unsigned(group),
                  unsigned(kBufferBytes));
    note = text;
    return true;
}

void GpuLiveSession::collect(GpuLiveWindows& windows, uint64_t frame) {
    if (!running_) return;
    SceRazorGpuLiveResultInfo results{};
    const int status = sceRazorGpuLiveSetBuffer(buffers_[next_].data(), kBufferBytes, &results);
    next_ ^= 1;
    if (status < 0) {
        ++errors_;
        return;
    }
    // The results lie in the buffer the previous call handed over; its size bounds the walk.
    if (results.result_data && results.entry_count != 0)
        windows.add(frame, static_cast<const uint8_t*>(results.result_data), results.buffer_size, results.entry_count,
                    results.overflow_count);
}

void GpuLiveSession::stop() {
    if (!running_) return;
    (void)sceRazorGpuLiveStop();
    running_ = false;
}

#else

bool GpuLiveSession::start(uint32_t, std::string& note) {
    note = "gxm gpu live: off (this is not a Razor GPU-timing build: JSRF_VITA_RAZOR_GPU_TRACE)";
    return false;
}
void GpuLiveSession::collect(GpuLiveWindows&, uint64_t) {}
void GpuLiveSession::stop() {}

#endif

}  // namespace rhi::gxm::m17::vita
