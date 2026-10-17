// Frame probe statistics (spec M3b §4.7, M3b-D10) and the difference hash (spec M5-D6).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "probe_report.h"
#include "rhi/rhi.h"

namespace rhi {
namespace {

// A 0..1 channel as the byte an RGBA8 target stores: clamped, then rounded to nearest.
uint8_t to_byte(float channel) {
    const float clamped = std::min(1.0f, std::max(0.0f, channel));
    return uint8_t(std::lround(clamped * 255.0f));
}

// The dHash grid (spec M5-D6): 9 columns give 8 horizontal neighbour comparisons per row, 8 rows give 64 bits.
constexpr uint32_t kHashColumns = 9;
constexpr uint32_t kHashRows = 8;

// The cell holding pixel i when `size` pixels are split into `cells`: the c with c * size / cells <= i <
// (c + 1) * size / cells (integer division), which is (i * cells + cells - 1) / size.
uint32_t cell_of(uint32_t i, uint32_t size, uint32_t cells) {
    return uint32_t((uint64_t(i) * cells + cells - 1) / size);
}

// The image's dHash (rhi.h). Luminance is kept in integers, 299 R + 587 G + 114 B (the BT.601 weights times 1000),
// and two cells' means are compared by cross-multiplying their sums and pixel counts, so no rounding enters. An empty
// cell (in an image narrower than 9 or shorter than 8 pixels) has sum and count 0, so it never compares brighter.
uint64_t difference_hash(const uint8_t* rgba, uint32_t width, uint32_t height) {
    uint64_t sum[kHashRows][kHashColumns] = {};
    uint64_t count[kHashRows][kHashColumns] = {};
    for (uint32_t y = 0; y < height; ++y) {
        const uint32_t row = cell_of(y, height, kHashRows);
        for (uint32_t x = 0; x < width; ++x) {
            const uint32_t column = cell_of(x, width, kHashColumns);
            const uint8_t* p = rgba + (size_t(y) * width + x) * 4;
            sum[row][column] += 299u * p[0] + 587u * p[1] + 114u * p[2];
            ++count[row][column];
        }
    }
    uint64_t hash = 0;
    for (uint32_t r = 0; r < kHashRows; ++r) {
        for (uint32_t c = 0; c + 1 < kHashColumns; ++c) {
            // mean(c) > mean(c + 1), compared as sum(c) * count(c + 1) > sum(c + 1) * count(c).
            if (sum[r][c] * count[r][c + 1] > sum[r][c + 1] * count[r][c])
                hash |= uint64_t(1) << (r * (kHashColumns - 1) + c);
        }
    }
    return hash;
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
    result.dhash = difference_hash(rgba, width, height);
    return result;
}

std::string format_probe_line(uint64_t frame, const ProbeResult& r, const float clear_rgba[4]) {
    char line[160];
    std::snprintf(line, sizeof line,
                  "probe frame %llu: %.1f%% differs from clear %02x%02x%02x, %u colours, dhash %016llx",
                  static_cast<unsigned long long>(frame), r.differs_percent, unsigned(to_byte(clear_rgba[0])),
                  unsigned(to_byte(clear_rgba[1])), unsigned(to_byte(clear_rgba[2])), unsigned(r.colours),
                  static_cast<unsigned long long>(r.dhash));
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

namespace detail {

// Declared in probe_report.h with report_probe, which needs SDL to save the image; this half is pure C++, so it lives with
// the probe statistics and the gxm renderer's shim tests can link it.
bool take_due_probes(std::vector<uint64_t>& pending, uint64_t frame) {
    const auto end = std::upper_bound(pending.begin(), pending.end(), frame);
    const bool due = end != pending.begin();
    pending.erase(pending.begin(), end);
    return due;
}

}  // namespace detail

}  // namespace rhi
