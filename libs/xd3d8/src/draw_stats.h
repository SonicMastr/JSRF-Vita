#pragma once
// Executed and skipped draws (spec M3b-D9, §4.3 "Counters"): a draw xd3d8 cannot render is skipped with a reason,
// counted, and its cause warned once; never silent. Swap logs the counts every kDrawStatsFrames presented frames.
#include <cstddef>
#include <cstdint>
#include <string>

namespace xd3d8::detail {

// Feedback (spec M8-D3): a draw that samples the target it draws to; the NV2A allows it, a GPU forbids it.
enum class SkipReason : uint8_t { State, Fvf, Prim, Vsh, Decl, Range, Feedback, kCount };

struct DrawStats {
    uint64_t executed = 0;
    uint64_t skipped[size_t(SkipReason::kCount)] = {};
};

constexpr uint64_t kDrawStatsFrames = 600;   // about 10 s at 59.94 Hz, like the host's pacing line

// "state", "fvf", "prim", "vsh", "decl", "range", "feedback".
const char* skip_reason_name(SkipReason reason);

// "d3d: draws <e> executed, <s> skipped (<reason>: <n>, ...)" with only the nonzero reasons, in enum order, or
// "(none)" when nothing was skipped.
std::string format_draw_stats(const DrawStats& stats);

}  // namespace xd3d8::detail
