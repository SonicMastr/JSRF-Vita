// Frame probe statistics (spec M3b §4.7, M3b-D10).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "rhi/rhi.h"

namespace rhi {
namespace {

// A 0..1 channel as the byte an RGBA8 target stores: clamped, then rounded to nearest.
uint8_t to_byte(float channel) {
    const float clamped = std::min(1.0f, std::max(0.0f, channel));
    return uint8_t(std::lround(clamped * 255.0f));
}

}  // namespace

ProbeResult probe_image(const uint8_t* rgba, uint32_t width, uint32_t height, const float clear_rgba[4]) {
    const uint8_t clear[3] = {to_byte(clear_rgba[0]), to_byte(clear_rgba[1]), to_byte(clear_rgba[2])};
    const size_t pixels = size_t(width) * height;
    // One bit per 24-bit RGB colour (2 MB), in 64-bit words. Not std::vector<bool>: its proxy references made the
    // probe take 60-90 ms in Debug builds, long enough to drop three frames from the queue each time (facts §10.1).
    std::vector<uint64_t> seen((size_t(1) << 24) / 64, 0);
    size_t differing = 0;
    uint32_t colours = 0;
    for (size_t i = 0; i < pixels; ++i) {
        const uint8_t* p = rgba + i * 4;
        if (p[0] != clear[0] || p[1] != clear[1] || p[2] != clear[2]) ++differing;
        const uint32_t rgb = uint32_t(p[0]) << 16 | uint32_t(p[1]) << 8 | uint32_t(p[2]);
        uint64_t& word = seen[rgb / 64];
        const uint64_t bit = uint64_t(1) << (rgb % 64);
        if ((word & bit) == 0) {
            word |= bit;
            ++colours;
        }
    }
    ProbeResult result{};
    result.differs_percent = pixels == 0 ? 0.0 : 100.0 * double(differing) / double(pixels);
    result.colours = colours;
    return result;
}

std::string format_probe_line(uint64_t frame, const ProbeResult& r, const float clear_rgba[4]) {
    char line[128];
    std::snprintf(line, sizeof line, "probe frame %llu: %.1f%% differs from clear %02x%02x%02x, %u colours",
                  static_cast<unsigned long long>(frame), r.differs_percent, unsigned(to_byte(clear_rgba[0])),
                  unsigned(to_byte(clear_rgba[1])), unsigned(to_byte(clear_rgba[2])), unsigned(r.colours));
    return line;
}

void last_color_clear(const FrameList& frame, float rgba[4]) {
    const float black[4] = {0, 0, 0, 1};
    std::copy(black, black + 4, rgba);
    size_t passes = 0, clears = 0;
    for (const Command c : frame.commands()) {
        const ClearOp* op = nullptr;
        if (c == Command::BeginPass) op = &frame.pass_clear(passes++);
        if (c == Command::Clear) op = &frame.clears()[clears++];
        if (op && op->color) std::copy(op->rgba, op->rgba + 4, rgba);
    }
}

}  // namespace rhi
