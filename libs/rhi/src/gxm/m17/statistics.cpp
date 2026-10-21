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
    lines.push_back("GXM fragment-free draws: " + to_string(fragment_free_draws) + " without a fragment program, " +
                    to_string(alpha_certified_draws) + " of them alpha-certified");
    lines.push_back("GXM culled draws: " + to_string(culled_draws) + " wholly beyond a side of the screen");
    lines.push_back("GXM frame arenas: runs drawn in place " + to_string(arena_runs_in_place) + ", runs copied " +
                    to_string(arena_runs_copied) + ", resident runs " + to_string(resident_runs));
    for (const TimeScope& scope : time_scopes) {
        lines.push_back("GXM time " + scope.name + ": " + to_string(scope.microseconds) + " us over " +
                        to_string(scope.count));
    }
    return lines;
}

ScopeWindows::ScopeWindows(std::vector<std::pair<uint64_t, uint64_t>> windows, std::vector<std::string> scopes)
    : windows_(std::move(windows)), scopes_(std::move(scopes)), sums_(windows_.size() * scopes_.size(), 0),
      frames_(windows_.size(), 0) {}

void ScopeWindows::add_frame(uint64_t frame, const uint64_t* microseconds) {
    for (size_t w = 0; w < windows_.size(); ++w) {
        if (frame < windows_[w].first || frame > windows_[w].second) continue;
        ++frames_[w];
        for (size_t s = 0; s < scopes_.size(); ++s) sums_[w * scopes_.size() + s] += microseconds[s];
    }
}

std::vector<std::string> ScopeWindows::lines() const {
    using std::to_string;
    std::vector<std::string> lines;
    for (size_t w = 0; w < windows_.size(); ++w)
        for (size_t s = 0; s < scopes_.size(); ++s)
            lines.push_back("GXM time window " + to_string(windows_[w].first) + "-" + to_string(windows_[w].second) +
                            " " + scopes_[s] + ": " + to_string(sums_[w * scopes_.size() + s]) + " us over " +
                            to_string(frames_[w]) + " frames");
    return lines;
}

}  // namespace rhi::gxm::m17
