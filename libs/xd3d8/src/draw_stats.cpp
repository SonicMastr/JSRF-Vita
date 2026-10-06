#include "draw_stats.h"

namespace xd3d8::detail {

const char* skip_reason_name(SkipReason reason) {
    switch (reason) {
        case SkipReason::State: return "state";
        case SkipReason::Fvf: return "fvf";
        case SkipReason::Prim: return "prim";
        case SkipReason::Vsh: return "vsh";
        case SkipReason::Decl: return "decl";
        case SkipReason::Range: return "range";
        case SkipReason::Feedback: return "feedback";
        case SkipReason::kCount: break;
    }
    return "?";
}

std::string format_draw_stats(const DrawStats& stats) {
    uint64_t skipped = 0;
    std::string reasons;
    for (size_t i = 0; i < size_t(SkipReason::kCount); ++i) {
        if (stats.skipped[i] == 0) continue;
        skipped += stats.skipped[i];
        if (!reasons.empty()) reasons += ", ";
        reasons += skip_reason_name(SkipReason(i));
        reasons += ": ";
        reasons += std::to_string(stats.skipped[i]);
    }
    if (reasons.empty()) reasons = "none";
    return "d3d: draws " + std::to_string(stats.executed) + " executed, " + std::to_string(skipped) + " skipped (" +
           reasons + ")";
}

}  // namespace xd3d8::detail
