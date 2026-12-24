#include "stats.h"

#include <cstdio>

namespace jet2::gxm {

Stats operator-(const Stats& now, const Stats& before) {
    Stats d;
    d.frames = now.frames - before.frames;
    d.draws = now.draws - before.draws;
    d.dropped_draws = now.dropped_draws - before.dropped_draws;
    d.slot_bytes = now.slot_bytes - before.slot_bytes;
    d.vertex_constant_bytes = now.vertex_constant_bytes - before.vertex_constant_bytes;
    d.vertex_constant_blocks = now.vertex_constant_blocks - before.vertex_constant_blocks;
    d.pixel_constant_bytes = now.pixel_constant_bytes - before.pixel_constant_bytes;
    d.pixel_constant_blocks = now.pixel_constant_blocks - before.pixel_constant_blocks;
    d.stream_bytes = now.stream_bytes - before.stream_bytes;
    d.stream_blocks = now.stream_blocks - before.stream_blocks;
    d.whole_palette_draws = now.whole_palette_draws - before.whole_palette_draws;
    d.slot_overflows = now.slot_overflows - before.slot_overflows;
    d.gpu_waits = now.gpu_waits - before.gpu_waits;
    d.gpu_wait_ns = now.gpu_wait_ns - before.gpu_wait_ns;
    d.render_waits = now.render_waits - before.render_waits;
    d.render_wait_ns = now.render_wait_ns - before.render_wait_ns;
    d.failed_creations = now.failed_creations - before.failed_creations;
    d.bank_hits = now.bank_hits - before.bank_hits;
    d.bank_misses = now.bank_misses - before.bank_misses;
    return d;
}

std::string stats_line(const Stats& d, uint64_t elapsed_ns) {
    // Per frame, so that lines at different frame rates compare; a second without a frame shows totals.
    const double frames = d.frames ? static_cast<double>(d.frames) : 1.0;
    const double seconds = static_cast<double>(elapsed_ns) / 1e9;
    const auto kb = [frames](uint64_t bytes) { return static_cast<double>(bytes) / frames / 1024.0; };
    const auto a_frame = [frames](uint64_t count) { return static_cast<double>(count) / frames; };
    const double rows_a_block =
        d.vertex_constant_blocks ? static_cast<double>(d.vertex_constant_bytes) / 16.0 / d.vertex_constant_blocks : 0.0;
    char line[512];
    std::snprintf(line, sizeof line,
                  "gxm: %u frames in %.1f s; per frame %.1f draws, %.1f KB to slots (vertex constants %.1f KB in %.1f "
                  "blocks, pixel constants %.1f KB in %.1f, vertices and indices %.1f KB in %.1f; vertex rows %.1f a block, "
                  // "game thread" is the device layer's thread here; scripts read the line, so the words stay
                  "%.1f draws with the whole palette), game thread waited: "
                  "for a frame slot %.2f ms, for the render thread %.2f ms; slot overflows %u, dropped draws %u, "
                  "failed creations %u, shaders %u found %u missing",
                  static_cast<unsigned>(d.frames), seconds, a_frame(d.draws), kb(d.slot_bytes),
                  kb(d.vertex_constant_bytes), a_frame(d.vertex_constant_blocks), kb(d.pixel_constant_bytes),
                  a_frame(d.pixel_constant_blocks), kb(d.stream_bytes), a_frame(d.stream_blocks), rows_a_block,
                  a_frame(d.whole_palette_draws), static_cast<double>(d.gpu_wait_ns) / frames / 1e6, static_cast<double>(d.render_wait_ns) / frames / 1e6,
                  static_cast<unsigned>(d.slot_overflows), static_cast<unsigned>(d.dropped_draws),
                  static_cast<unsigned>(d.failed_creations), static_cast<unsigned>(d.bank_hits),
                  static_cast<unsigned>(d.bank_misses));
    return line;
}

}  // namespace jet2::gxm
