// Razor GPU live metrics per window (gxm/m17/gpu_live.h): entries laid out as VitaSDK's psp2/razor_hud.h lays them out,
// built here byte by byte, summed into the --gxm-scope-windows windows and reported.
#include <doctest/doctest.h>

#include "gxm/m17/gpu_live.h"

#include <cstring>
#include <string>
#include <vector>

namespace {

using rhi::gxm::m17::GpuLiveWindows;

template <typename T>
void put(std::vector<uint8_t>& out, size_t at, T value) {
    std::memcpy(out.data() + at, &value, sizeof value);
}

// One SceRazorGpuLiveEntryJob (0x48 bytes).
void job(std::vector<uint8_t>& out, uint8_t type, int8_t core, uint16_t scene, uint32_t gpu_frame, uint64_t start,
         uint64_t end, std::vector<uint32_t> values = {}) {
    const size_t at = out.size();
    out.resize(at + 0x48);
    put<uint16_t>(out, at + 0, 0x48);
    put<uint16_t>(out, at + 2, 0);   // SCE_RAZOR_LIVE_TRACE_METRIC_ENTRY_TYPE_JOB
    put<uint64_t>(out, at + 8, start);
    put<uint64_t>(out, at + 16, end);
    put<uint8_t>(out, at + 24, type);
    put<int8_t>(out, at + 25, core);
    put<uint16_t>(out, at + 26, scene);
    put<uint32_t>(out, at + 28, gpu_frame);
    for (size_t i = 0; i < values.size(); ++i) put<uint32_t>(out, at + 32 + 4 * i, values[i]);
}

void job_percent(std::vector<uint8_t>& out, uint8_t type, uint16_t scene, uint32_t gpu_frame, uint64_t start,
                 uint64_t end, std::vector<float> percents) {
    std::vector<uint32_t> bits;
    for (float p : percents) {
        uint32_t b;
        std::memcpy(&b, &p, 4);
        bits.push_back(b);
    }
    job(out, type, 0, scene, gpu_frame, start, end, bits);
}

// One SceRazorGpuLiveEntryFrame (0x20 bytes).
void frame(std::vector<uint8_t>& out, uint32_t gpu_frame, uint32_t duration, uint32_t active) {
    const size_t at = out.size();
    out.resize(at + 0x20);
    put<uint16_t>(out, at + 0, 0x20);
    put<uint16_t>(out, at + 2, 2);   // ..._ENTRY_TYPE_FRAME
    put<uint64_t>(out, at + 8, 1000);
    put<uint32_t>(out, at + 16, duration);
    put<uint32_t>(out, at + 20, gpu_frame);
    put<uint32_t>(out, at + 24, active);
}

// One SceRazorGpuLiveEntryParameterBuffer (0x18 bytes).
void parameter_buffer(std::vector<uint8_t>& out, uint32_t peak, uint8_t partial, uint8_t paused) {
    const size_t at = out.size();
    out.resize(at + 0x18);
    put<uint16_t>(out, at + 0, 0x18);
    put<uint16_t>(out, at + 2, 1);   // ..._ENTRY_TYPE_PARAMETER_BUFFER
    put<uint32_t>(out, at + 16, peak);
    put<uint8_t>(out, at + 20, partial);
    put<uint8_t>(out, at + 21, paused);
}

}  // namespace

TEST_CASE("GXM GPU live: a window sums its frames' jobs and GPU frames, per frame, and ignores frames outside it") {
    GpuLiveWindows windows({{10, 11}, {50, 60}}, 1);
    // Frame 10: GPU frame 7, two scenes; vertex 1 ms on core 0 and 0.5 ms on core 1, fragment 3 ms, firmware 0.1 ms.
    std::vector<uint8_t> a;
    job_percent(a, 1, 0, 7, 0, 1000, {50.0f});             // vertex (group 1), 50% USSE vertex
    job(a, 1, 1, 1, 7, 100, 600);                           // vertex, core 1, scene 1: 0% (no values)
    job_percent(a, 2, 1, 7, 1000, 4000, {80.0f, 10.0f, 30.0f});   // fragment: 80% USSE, 10% dep., 30% non-dep.
    job(a, 0, 0, 0, 7, 4000, 4100);                         // firmware
    frame(a, 7, 16000, 4100);
    windows.add(10, a.data(), a.size(), 5, 0);
    // Frame 11: GPU frame 8, one scene; fragment 1 ms at 20% USSE; one overflow.
    std::vector<uint8_t> b;
    job_percent(b, 2, 0, 8, 0, 1000, {20.0f, 0.0f, 0.0f});
    frame(b, 8, 18000, 1000);
    windows.add(11, b.data(), b.size(), 2, 1);
    // Frame 12 is outside every window.
    windows.add(12, a.data(), a.size(), 5, 0);

    const std::vector<std::string> lines = windows.lines();
    REQUIRE(lines.size() == 4);
    CHECK(lines[0] ==
          "GXM GPU window 10-11: 2 frames, GPU frames 2 of 17.00 ms, active 2.55 ms a frame; vertex jobs 0.75, fragment "
          "jobs 2.00 (the last scene's 2.00), firmware 0.05 ms a frame (summed over the cores); scenes 1.50 a frame; "
          "partial renders 0, vertex pauses 0, parameter buffer peak 0 bytes; overflows 1, malformed 0");
    // Group 1: each percentage weighted by its job's duration: vertex (50 * 1000 + 0 * 500) / 1500; fragment USSE
    // (80 * 3000 + 20 * 1000) / 4000 = 65, dependent (10 * 3000) / 4000 = 7.5, non-dependent (30 * 3000) / 4000 = 22.5.
    CHECK(lines[1] ==
          "GXM GPU window 10-11 group 1: USSE vertex 33.3%, USSE fragment 65.0%, dependent texture reads 7.5%, "
          "non-dependent texture reads 22.5%");
    CHECK(lines[2].rfind("GXM GPU window 50-60: 0 frames", 0) == 0);
}

TEST_CASE("GXM GPU live: the last scene's fragment time is each GPU frame's highest scene, the present") {
    GpuLiveWindows windows({{1, 2}}, 1);
    // Frame 1: GPU frame 4, the game scene (0) 6 ms of fragment jobs on two cores, the present (1) 0.5 ms.
    std::vector<uint8_t> a;
    job_percent(a, 2, 0, 4, 0, 4000, {50.0f, 0.0f, 0.0f});
    job_percent(a, 2, 0, 4, 1000, 3000, {50.0f, 0.0f, 0.0f});
    job_percent(a, 2, 1, 4, 5000, 5500, {10.0f, 0.0f, 0.0f});
    frame(a, 4, 16000, 5500);
    windows.add(1, a.data(), a.size(), 4, 0);
    // Frame 2: GPU frame 5, a game scene of 3 ms, a scene of 1 ms (a render target's, say), the present 0.25 ms.
    std::vector<uint8_t> b;
    job_percent(b, 2, 0, 5, 0, 3000, {50.0f, 0.0f, 0.0f});
    job_percent(b, 2, 1, 5, 3000, 4000, {50.0f, 0.0f, 0.0f});
    job_percent(b, 2, 2, 5, 4000, 4250, {10.0f, 0.0f, 0.0f});
    frame(b, 5, 16000, 4250);
    windows.add(2, b.data(), b.size(), 4, 0);
    const std::vector<std::string> lines = windows.lines();
    REQUIRE(lines.size() == 2);
    // Fragment jobs (6 + 0.5 + 4 + 0.25) / 2 = 5.375; the last scenes' (0.5 + 0.25) / 2 = 0.375; 2.5 scenes a frame.
    CHECK(lines[0].find("fragment jobs 5.38 (the last scene's 0.38)") != std::string::npos);
    CHECK(lines[0].find("scenes 2.50 a frame") != std::string::npos);
}

TEST_CASE("GXM GPU live: groups 2 and 3 sum their counters, group 0 keeps the parameter buffer's peak") {
    {
        GpuLiveWindows windows({{1, 1}}, 2);
        std::vector<uint8_t> e;
        job(e, 3, 0, 0, 1, 0, 10, {100, 90, 300, 250});   // vertex (group 2): primitives in/out, vertices in/out
        job(e, 4, 0, 0, 1, 10, 20, {5000, 4000, 4000});   // fragment (group 2): before HSR, output pixels, samples
        windows.add(1, e.data(), e.size(), 2, 0);
        CHECK(windows.lines()[1] ==
              "GXM GPU window 1-1 group 2: primitives 100 in, 90 out; vertices 300 in, 250 out; pixels 5000 before "
              "HSR, 4000 output, 4000 samples (a frame)");
    }
    {
        GpuLiveWindows windows({{1, 2}}, 3);
        std::vector<uint8_t> e;
        job(e, 5, 0, 0, 1, 0, 10, {4096});   // vertex (group 3): tiling accelerated memory writes
        job(e, 6, 0, 0, 1, 10, 20, {8192});  // fragment (group 3): ISP parameter fetch reads
        windows.add(1, e.data(), e.size(), 2, 0);
        windows.add(2, e.data(), e.size(), 2, 0);
        CHECK(windows.lines()[1] ==
              "GXM GPU window 1-2 group 3: tiling memory writes 4096 bytes, ISP parameter reads 8192 bytes (a frame)");
    }
    {
        GpuLiveWindows windows({{1, 3}}, 0);
        std::vector<uint8_t> e;
        parameter_buffer(e, 3u << 20, 1, 0);
        parameter_buffer(e, 2u << 20, 0, 1);
        windows.add(2, e.data(), e.size(), 2, 0);
        const std::vector<std::string> lines = windows.lines();
        CHECK(lines[0].find("partial renders 1, vertex pauses 1, parameter buffer peak 3145728 bytes") !=
              std::string::npos);
        CHECK(lines[1] == "GXM GPU window 1-3 group 0: parameter buffer usage only");
    }
}

TEST_CASE("GXM GPU live: an entry too short for its type or past the buffer ends the read and is counted") {
    GpuLiveWindows windows({{1, 1}}, 1);
    std::vector<uint8_t> e;
    frame(e, 1, 16000, 1000);
    std::vector<uint8_t> bad = e;
    put<uint16_t>(bad, 0, 0x10);   // a frame entry of 16 bytes: too short
    windows.add(1, bad.data(), bad.size(), 1, 0);
    std::vector<uint8_t> cut = e;
    cut.resize(0x18);              // the entry runs past the buffer
    windows.add(1, cut.data(), cut.size(), 1, 0);
    const std::vector<std::string> lines = windows.lines();
    CHECK(lines[0].find("2 frames, GPU frames 0 of") != std::string::npos);
    CHECK(lines[0].find("malformed 2") != std::string::npos);
}
