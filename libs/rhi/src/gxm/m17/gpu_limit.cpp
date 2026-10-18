#include "gpu_limit.h"

#include <cstdio>

namespace rhi::gxm::m17 {

FragmentSample fragment_sample(uint64_t frame, uint64_t submit_ns, uint64_t callback_ns,
                               uint64_t previous_callback_end_ns) {
    FragmentSample s;
    s.frame = frame;
    s.latency_ns = callback_ns > submit_ns ? callback_ns - submit_ns : 0;
    // The display thread was still busy with the previous entry until previous_callback_end_ns; a callback that began
    // within the gap after it may have found its frame finished earlier.
    s.display_bound = previous_callback_end_ns != 0 && callback_ns < previous_callback_end_ns + kDisplayIdleGapNs;
    return s;
}

GpuLimitWindows::GpuLimitWindows(std::vector<std::pair<uint64_t, uint64_t>> windows) {
    for (const auto& [first, last] : windows) {
        Window w;
        w.first = first;
        w.last = last;
        windows_.push_back(w);
    }
}

void GpuLimitWindows::add_frame(uint64_t frame, uint64_t gpu_wait_ns, uint64_t gpu_wait_queued_ns) {
    for (Window& w : windows_) {
        if (frame < w.first || frame > w.last) continue;
        ++w.frames;
        w.wait_ns += gpu_wait_ns;
        w.wait_queued_ns += gpu_wait_queued_ns;
    }
}

void GpuLimitWindows::add_fragment(const FragmentSample& sample) {
    for (Window& w : windows_) {
        if (sample.frame < w.first || sample.frame > w.last) continue;
        if (sample.display_bound) {
            ++w.display_bound;
            continue;
        }
        ++w.samples;
        w.sum_ns += sample.latency_ns;
        if (sample.latency_ns > w.max_ns) w.max_ns = sample.latency_ns;
        if (sample.latency_ns > kGpuLimitFrameNs) ++w.over;
    }
}

std::vector<std::string> GpuLimitWindows::lines() const {
    std::vector<std::string> lines;
    for (const Window& w : windows_) {
        const double frames = w.frames ? double(w.frames) : 1.0;
        char head[160];
        std::snprintf(head, sizeof head, "GXM gpu window %llu-%llu: gpu waits %.2f ms a frame (%.2f with a frame queued); ",
                      static_cast<unsigned long long>(w.first), static_cast<unsigned long long>(w.last),
                      double(w.wait_ns) / 1e6 / frames, double(w.wait_queued_ns) / 1e6 / frames);
        char tail[200];
        if (w.samples == 0) {
            std::snprintf(tail, sizeof tail, "submit to fragment: no GPU-bound frame, %llu display-bound",
                          static_cast<unsigned long long>(w.display_bound));
        } else {
            std::snprintf(tail, sizeof tail,
                          "submit to fragment mean %.2f ms, max %.2f ms, %llu of %llu frames over 15.5 ms, "
                          "%llu display-bound",
                          double(w.sum_ns) / 1e6 / double(w.samples), double(w.max_ns) / 1e6,
                          static_cast<unsigned long long>(w.over), static_cast<unsigned long long>(w.samples),
                          static_cast<unsigned long long>(w.display_bound));
        }
        lines.push_back(std::string(head) + tail);
    }
    return lines;
}

}  // namespace rhi::gxm::m17
