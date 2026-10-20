#include "gxm/m17/gpu_live.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace rhi::gxm::m17 {

namespace {

// psp2/razor_hud.h's entry types and sizes (gpu_live.h).
constexpr uint16_t kEntryJob = 0, kEntryParameterBuffer = 1, kEntryFrame = 2;
constexpr size_t kHeaderBytes = 8, kJobBytes = 0x48, kParameterBufferBytes = 0x18, kFrameBytes = 0x20;

template <typename T>
T read(const uint8_t* at) {
    T value;
    std::memcpy(&value, at, sizeof value);
    return value;
}

// A job type's stage and metrics group (SceRazorLiveTraceMetricJobType): 0 firmware; 1, 3, 5, 7 vertex and 2, 4, 6, 8
// fragment, for groups 1, 2, 3 and 0.
enum class Stage { firmware, vertex, fragment, unknown };
Stage stage_of(uint8_t type) {
    if (type == 0) return Stage::firmware;
    if (type > 8) return Stage::unknown;
    return type % 2 == 1 ? Stage::vertex : Stage::fragment;
}
uint32_t group_of(uint8_t type) {
    static const uint32_t kGroups[9] = {0, 1, 1, 2, 2, 3, 3, 0, 0};
    return type <= 8 ? kGroups[type] : 0;
}

std::string format(const char* pattern, ...) {
    char text[512];
    va_list args;
    va_start(args, pattern);
    std::vsnprintf(text, sizeof text, pattern, args);
    va_end(args);
    return text;
}

double per(uint64_t value, uint64_t count) { return count ? double(value) / double(count) : 0.0; }

}  // namespace

GpuLiveWindows::GpuLiveWindows(std::vector<std::pair<uint64_t, uint64_t>> windows, uint32_t group) : group_(group) {
    for (const auto& w : windows) {
        Window window;
        window.first = w.first;
        window.last = w.second;
        windows_.push_back(window);
    }
}

void GpuLiveWindows::add(uint64_t frame, const uint8_t* data, size_t bytes, uint32_t entry_count,
                         uint32_t overflow_count) {
    for (Window& w : windows_) {
        if (frame < w.first || frame > w.last) continue;
        ++w.frames;
        w.overflows += overflow_count;
        size_t at = 0;
        for (uint32_t n = 0; n < entry_count; ++n) {
            if (bytes - at < kHeaderBytes) { ++w.malformed; break; }
            const uint16_t size = read<uint16_t>(data + at);
            const uint16_t type = read<uint16_t>(data + at + 2);
            const size_t needed = type == kEntryJob ? kJobBytes
                                : type == kEntryParameterBuffer ? kParameterBufferBytes
                                : type == kEntryFrame ? kFrameBytes : kHeaderBytes;
            if (size < needed || size > bytes - at) { ++w.malformed; break; }
            const uint8_t* e = data + at;
            if (type == kEntryJob) {
                const uint64_t start = read<uint64_t>(e + 8), end = read<uint64_t>(e + 16);
                const uint64_t us = end > start ? end - start : 0;
                const uint8_t job_type = e[24];
                const uint16_t scene = read<uint16_t>(e + 26);
                const uint32_t gpu_frame = read<uint32_t>(e + 28);
                uint32_t& scenes = w.scenes[gpu_frame];
                scenes = std::max<uint32_t>(scenes, uint32_t(scene) + 1);
                const Stage stage = stage_of(job_type);
                const uint32_t group = group_of(job_type);
                if (stage == Stage::firmware) w.firmware_us += us;
                if (stage == Stage::vertex) {
                    w.vertex_us += us;
                    ++w.vertex_jobs;
                    if (group == 1) w.vertex_weighted[0] += double(read<float>(e + 32)) * double(us);
                    if (group == 2) for (int i = 0; i < 4; ++i) w.vertex_sum[i] += read<uint32_t>(e + 32 + 4 * i);
                    if (group == 3) w.vertex_sum[0] += read<uint32_t>(e + 32);
                }
                if (stage == Stage::fragment) {
                    w.fragment_us += us;
                    w.scene_fragment_us[{gpu_frame, uint32_t(scene)}] += us;
                    ++w.fragment_jobs;
                    if (group == 1)
                        for (int i = 0; i < 3; ++i) w.fragment_weighted[i] += double(read<float>(e + 32 + 4 * i)) * double(us);
                    if (group == 2) for (int i = 0; i < 3; ++i) w.fragment_sum[i] += read<uint32_t>(e + 32 + 4 * i);
                    if (group == 3) w.fragment_sum[0] += read<uint32_t>(e + 32);
                }
            } else if (type == kEntryParameterBuffer) {
                w.peak_bytes = std::max<uint64_t>(w.peak_bytes, read<uint32_t>(e + 16));
                w.partial_renders += e[20] != 0;
                w.vertex_pauses += e[21] != 0;
            } else if (type == kEntryFrame) {
                ++w.gpu_frames;
                w.frame_us += read<uint32_t>(e + 16);
                w.active_us += read<uint32_t>(e + 24);
            }
            at += size;
        }
    }
}

std::string GpuLiveWindows::group_line(const Window& w) const {
    const std::string head = format("GXM GPU window %llu-%llu group %u: ", (unsigned long long)w.first,
                                    (unsigned long long)w.last, unsigned(group_));
    const double vertex_us = double(w.vertex_us), fragment_us = double(w.fragment_us);
    const auto weighted = [](double sum, double us) { return us > 0 ? sum / us : 0.0; };
    switch (group_) {
        case 1:
            return head + format("USSE vertex %.1f%%, USSE fragment %.1f%%, dependent texture reads %.1f%%, "
                                 "non-dependent texture reads %.1f%%",
                                 weighted(w.vertex_weighted[0], vertex_us), weighted(w.fragment_weighted[0], fragment_us),
                                 weighted(w.fragment_weighted[1], fragment_us),
                                 weighted(w.fragment_weighted[2], fragment_us));
        case 2:
            return head + format("primitives %.0f in, %.0f out; vertices %.0f in, %.0f out; pixels %.0f before HSR, "
                                 "%.0f output, %.0f samples (a frame)",
                                 per(w.vertex_sum[0], w.frames), per(w.vertex_sum[1], w.frames),
                                 per(w.vertex_sum[2], w.frames), per(w.vertex_sum[3], w.frames),
                                 per(w.fragment_sum[0], w.frames), per(w.fragment_sum[1], w.frames),
                                 per(w.fragment_sum[2], w.frames));
        case 3:
            return head + format("tiling memory writes %.0f bytes, ISP parameter reads %.0f bytes (a frame)",
                                 per(w.vertex_sum[0], w.frames), per(w.fragment_sum[0], w.frames));
        default:
            return head + "parameter buffer usage only";
    }
}

std::vector<std::string> GpuLiveWindows::lines() const {
    std::vector<std::string> out;
    for (const Window& w : windows_) {
        uint64_t scenes = 0, last_scene_us = 0;
        for (const auto& s : w.scenes) {
            scenes += s.second;
            const auto found = w.scene_fragment_us.find({s.first, s.second - 1});
            if (found != w.scene_fragment_us.end()) last_scene_us += found->second;
        }
        out.push_back(format(
            "GXM GPU window %llu-%llu: %llu frames, GPU frames %llu of %.2f ms, active %.2f ms a frame; vertex jobs "
            "%.2f, fragment jobs %.2f (the last scene's %.2f), firmware %.2f ms a frame (summed over the cores); scenes "
            "%.2f a frame; partial renders %llu, vertex pauses %llu, parameter buffer peak %llu bytes; overflows %llu, "
            "malformed %llu",
            (unsigned long long)w.first, (unsigned long long)w.last, (unsigned long long)w.frames,
            (unsigned long long)w.gpu_frames, per(w.frame_us, w.gpu_frames) / 1000.0,
            per(w.active_us, w.gpu_frames) / 1000.0, per(w.vertex_us, w.frames) / 1000.0,
            per(w.fragment_us, w.frames) / 1000.0, per(last_scene_us, w.frames) / 1000.0,
            per(w.firmware_us, w.frames) / 1000.0,
            per(scenes, w.scenes.size()), (unsigned long long)w.partial_renders,
            (unsigned long long)w.vertex_pauses, (unsigned long long)w.peak_bytes, (unsigned long long)w.overflows,
            (unsigned long long)w.malformed));
        out.push_back(group_line(w));
    }
    return out;
}

}  // namespace rhi::gxm::m17
