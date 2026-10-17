#pragma once
// M17 native GXM renderer: the counters the backend reports and their text (spec M17-D22; plan Task 15). Portable
// code. report_statistics() writes these lines at render-loop exit and every 600 frames; README documents them.
#include <cstdint>
#include <string>
#include <vector>

namespace rhi::gxm::m17 {

// One of the backend's time scopes (M17-D4): total microseconds over `count` entries.
struct TimeScope {
    std::string name;
    uint64_t microseconds = 0;
    uint64_t count = 0;
};

struct BackendStats {
    // GXM bank (M17-D11): draws that missed. A strict-bank or deterministic miss ends the run, so it counts once.
    uint64_t bank_misses = 0;
    uint64_t strict_fallbacks = 0;
    uint64_t magenta_draws = 0;
    // GXM slots (M17-D5)
    uint64_t slot_overflows = 0;
    uint64_t split_draws = 0;
    uint64_t slot_peak_bytes = 0;
    // GXM targets (M17-D4a)
    uint64_t scenes_per_frame_overflows = 0;
    // GXM patcher (M17-D6)
    uint64_t patcher_failures = 0;
    uint64_t vertex_programs_patched = 0;
    uint64_t fragment_programs_patched = 0;
    // GXM uniforms (M17-D6): blocks reused of blocks needed
    uint64_t uniforms_reused = 0;
    uint64_t uniforms_total = 0;
    // GXM opaque alpha (M17-D20)
    uint64_t opaque_alpha_draws = 0;
    // The backend's time scopes, reported after the six lines above; none gives no line.
    std::vector<TimeScope> time_scopes;

    // The exact M17-D22 lines, in this order:
    //   GXM bank: misses <n> (strict fallback <a>, magenta <b>)
    //   GXM slots: overflows <n>, split draws <n>, peak bytes <n>
    //   GXM targets: scenes-per-frame overflows <n>
    //   GXM patcher: failures <n>, vertex programs <n>, fragment programs <n>
    //   GXM uniforms: reused <n> of <m>
    //   GXM opaque alpha: <n> draws without fragment discard
    // then one "GXM time <name>: <microseconds> us over <count>" per time scope (the spec names the scopes but not
    // their line, so this text is a choice).
    std::vector<std::string> statistic_lines() const;
};

}  // namespace rhi::gxm::m17
