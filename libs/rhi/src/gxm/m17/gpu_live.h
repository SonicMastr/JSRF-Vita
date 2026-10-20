#pragma once
// Razor GPU live metrics summed over windows of frames (the user's profiling rule, 2026-10-19: every device build gets a
// GPU profile, not only log numbers; spec M18-D10). A GPU-timing build run with --gxm-gpu-live <group> and LIVE = 1 in
// host0:hud_settings.ini hands the renderer, once a frame, the entries sceRazorGpuLiveSetBuffer returns
// (vita/gpu_live_vita.cpp); this portable part reads them and reports each --gxm-scope-windows window:
//   GXM GPU window <first>-<last>: <frames> frames, GPU frames <n> of <ms> ms, active <ms> ms a frame;
//     vertex jobs <ms>, fragment jobs <ms>, firmware <ms> ms a frame (summed over the cores); scenes <n> a frame;
//     partial renders <n>; overflows <n>
// and one line of the group's values (below). Entries are credited to the window of the frame whose execute() handed
// them over: SetBuffer returns the previous frame's results, so a window's first and last frames are off by one or two,
// which a window of hundreds of frames does not notice. The GPU frame entries count and time the GPU's own frames.
//
// The entry layouts are VitaSDK's psp2/razor_hud.h (each with VITASDK_BUILD_ASSERT_EQ on its size), read by offset so
// the parser builds and is tested on every host:
//   header (8 bytes): +0 entry_size u16, +2 entry_type u16 (0 job, 1 parameter buffer, 2 frame), +4 reserved
//   job (0x48):       +8 start_time u64 us, +16 end_time u64 us, +24 type u8, +25 core i8, +26 scene_index u16,
//                     +28 frame_number u32, +32 job_values (32 bytes), +64 process_id u32, +68 unk
//   parameter buffer (0x18): +8 peak_usage_timestamp u64, +16 peak_usage_value u32 bytes, +20 partial_render u8,
//                     +21 vertex_job_paused u8
//   frame (0x20):     +8 start_time u64, +16 duration u32 us, +20 frame_number u32, +24 gpu_activity_duration_time u32 us
// Job types: 0 firmware, 1/3/5/7 vertex (groups 1, 2, 3, 0), 2/4/6/8 fragment (groups 1, 2, 3, 0). The job values by
// group: 1 (overview 1) vertex: usse_vertex_processing_percent f32; fragment: usse_fragment_processing_percent,
// usse_dependent_texture_reads_percent, usse_non_dependent_texture_reads_percent (f32 each); 2 vertex: vdm primitives in,
// mte primitives out, vdm vertices in, mte vertices out (u32 each); fragment: pixels before HSR, output pixels, output
// samples (u32 each); 3 vertex: tiling accelerated memory writes (bytes); fragment: ISP parameter fetch reads (bytes).
// The SDK guide (Razor 2.7) puts every time in the PMON clock domain, not the CPU's, so only durations are used here.
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace rhi::gxm::m17 {

class GpuLiveWindows {
public:
    GpuLiveWindows() = default;
    // `windows` are inclusive frame ranges, counted as ScopeWindows counts them; `group` is the metrics group the run
    // selected (SceRazorGpuLiveMetricsGroup: 0 parameter-buffer usage, 1-3 overview 1-3).
    GpuLiveWindows(std::vector<std::pair<uint64_t, uint64_t>> windows, uint32_t group);
    bool empty() const { return windows_.empty(); }
    // Frame `frame`'s results: `entry_count` entries in `bytes` bytes at `data` (SceRazorGpuLiveResultInfo's
    // result_data and entry_count), and the results the buffer had no room for. An entry whose size is too small for
    // its type, or that runs past `bytes`, ends the read and is counted as malformed.
    void add(uint64_t frame, const uint8_t* data, size_t bytes, uint32_t entry_count, uint32_t overflow_count);
    // Two lines per window, in the order given (above); a window the run never reached says 0 frames.
    std::vector<std::string> lines() const;

private:
    struct Window {
        uint64_t first = 0, last = 0;
        uint64_t frames = 0;           // frames whose results were added
        uint64_t gpu_frames = 0;       // frame entries
        uint64_t frame_us = 0, active_us = 0;
        uint64_t vertex_us = 0, fragment_us = 0, firmware_us = 0;
        uint64_t vertex_jobs = 0, fragment_jobs = 0;
        uint64_t partial_renders = 0, vertex_pauses = 0, peak_bytes = 0;
        uint64_t overflows = 0, malformed = 0;
        // Group values: duration-weighted percentages (group 1) or sums (groups 2 and 3).
        double vertex_weighted[4] = {}, fragment_weighted[4] = {};
        uint64_t vertex_sum[4] = {}, fragment_sum[4] = {};
        // Each GPU frame's scene count: one more than the largest scene index its jobs name.
        std::map<uint32_t, uint32_t> scenes;
        // Each (GPU frame, scene)'s fragment job time, for the last scene's share: the present (spec M17-D13).
        std::map<std::pair<uint32_t, uint32_t>, uint64_t> scene_fragment_us;
    };
    std::string group_line(const Window& w) const;
    std::vector<Window> windows_;
    uint32_t group_ = 0;
};

}  // namespace rhi::gxm::m17
