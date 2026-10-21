#pragma once
// M17 native GXM renderer: the counters the backend reports and their text (spec M17-D22; plan Task 15). Portable
// code. report_statistics() writes these lines at render-loop exit and every 600 frames; README documents them.
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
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
    // Spec M18-D4.14, D4.15: draws run with the fragment program disabled, and those of them whose alpha test was
    // certified to pass for every fragment (the stencil shadow volumes).
    uint64_t fragment_free_draws = 0;
    uint64_t alpha_certified_draws = 0;
    // Spec M18-D4.19: fixed-function draws not drawn because their run lies wholly beyond a side of the screen.
    uint64_t culled_draws = 0;
    // GXM frame arenas (M17-D5a): vertex and index runs drawn where the recording's arena holds them, and runs copied
    // into the frame slots (a heap arena, or a frame that outgrew its block).
    uint64_t arena_runs_in_place = 0;
    uint64_t arena_runs_copied = 0;
    // Spec M18-D4.11: resident vertex runs drawn where they lie in the mapped guest block (not in the two above).
    uint64_t resident_runs = 0;
    // The backend's time scopes, reported after the nine lines above; none gives no line.
    std::vector<TimeScope> time_scopes;

    // The exact M17-D22 lines, in this order:
    //   GXM bank: misses <n> (strict fallback <a>, magenta <b>)
    //   GXM slots: overflows <n>, split draws <n>, peak bytes <n>
    //   GXM targets: scenes-per-frame overflows <n>
    //   GXM patcher: failures <n>, vertex programs <n>, fragment programs <n>
    //   GXM uniforms: reused <n> of <m>
    //   GXM opaque alpha: <n> draws without fragment discard
    //   GXM fragment-free draws: <n> without a fragment program, <m> of them alpha-certified   (M18-D4.14, D4.15)
    //   GXM culled draws: <n> wholly beyond a side of the screen                                (M18-D4.19)
    //   GXM frame arenas: runs drawn in place <n>, runs copied <n>       (M17-D5a)
    // then one "GXM time <name>: <microseconds> us over <count>" per time scope (the spec names the scopes but not
    // their line, so this text is a choice).
    std::vector<std::string> statistic_lines() const;
};

// The backend's time scopes summed over chosen windows of frames (--gxm-scope-windows, spec M17-D17 "Reported"): a
// device measurement reads a scene's render-thread cost per window without any log line during the run. Frames are
// counted as the render loop counts them for its "frame <n>: <fps> fps" lines, so the windows of the FPS medians (intro
// 121-1111, heavy 1171-1441, ...) select the same frames: the n-th execute() that succeeded is frame n.
class ScopeWindows {
public:
    ScopeWindows() = default;
    // `windows` are inclusive frame ranges; `scopes` the names of the scopes add_frame() is given, in that order.
    ScopeWindows(std::vector<std::pair<uint64_t, uint64_t>> windows, std::vector<std::string> scopes);
    bool empty() const { return windows_.empty(); }
    // Frame `frame`'s microseconds in each scope (one value per scope name).
    void add_frame(uint64_t frame, const uint64_t* microseconds);
    // One line per window and scope, windows in the order given, scopes in theirs:
    //   GXM time window <first>-<last> <scope>: <microseconds> us over <frames> frames
    // <frames> counts the window's frames that ran; a window the run never reached says 0.
    std::vector<std::string> lines() const;

private:
    std::vector<std::pair<uint64_t, uint64_t>> windows_;
    std::vector<std::string> scopes_;
    std::vector<uint64_t> sums_;     // window-major: sums_[w * scopes + s]
    std::vector<uint64_t> frames_;   // per window
};

}  // namespace rhi::gxm::m17
