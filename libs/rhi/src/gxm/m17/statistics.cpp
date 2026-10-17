#include "statistics.h"

namespace rhi::gxm::m17 {

std::vector<std::string> BackendStats::statistic_lines() const {
    using std::to_string;
    std::vector<std::string> lines;
    lines.push_back("GXM bank: misses " + to_string(bank_misses) + " (strict fallback " + to_string(strict_fallbacks) +
                    ", magenta " + to_string(magenta_draws) + ")");
    lines.push_back("GXM slots: overflows " + to_string(slot_overflows) + ", split draws " + to_string(split_draws) +
                    ", peak bytes " + to_string(slot_peak_bytes));
    lines.push_back("GXM targets: scenes-per-frame overflows " + to_string(scenes_per_frame_overflows));
    lines.push_back("GXM patcher: failures " + to_string(patcher_failures) + ", vertex programs " +
                    to_string(vertex_programs_patched) + ", fragment programs " + to_string(fragment_programs_patched));
    lines.push_back("GXM uniforms: reused " + to_string(uniforms_reused) + " of " + to_string(uniforms_total));
    lines.push_back("GXM opaque alpha: " + to_string(opaque_alpha_draws) + " draws without fragment discard");
    for (const TimeScope& scope : time_scopes) {
        lines.push_back("GXM time " + scope.name + ": " + to_string(scope.microseconds) + " us over " +
                        to_string(scope.count));
    }
    return lines;
}

}  // namespace rhi::gxm::m17
