#pragma once
// The GPU-limit signals of spec M18-D1, for stop rule G1 ("renderer first"): game-thread work alone cannot reach 60 fps
// when the render thread waits on the GPU with a frame queued, or when a frame's GPU work takes longer than a frame.
// Portable code; the Vita core feeds it (vita/gpu_waits_vita.h for the waits, display_vita.cpp for the frames' end).
//
//   - GPU waits: every notification wait the render thread makes inside execute() (the frame slots, the texture
//     arena's and the parked targets' retirement), with the part of it during which the FrameQueue held a frame the
//     game had already pushed (FrameQueue::queued_for_ns): the time the render thread could have spent on that frame.
//   - Submit to fragment: from the submission of a frame's last scene (the present's sceGxmEndScene) to the moment its
//     fragment work is done. libgxm's display thread calls the display-queue callback once the frame's sync object
//     says the GPU has finished it, but also only after the previous entry's callback returned (it waits for the
//     flip). So a callback that began right after the previous one ended may have found the frame done long before:
//     it is counted as display-bound and gives no GPU sample. One that began after a gap was waiting for the GPU.
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace rhi::gxm::m17 {

// G1's bound: a frame's submission-to-fragment time above this cannot be shown at 60 fps (M18-D1).
constexpr uint64_t kGpuLimitFrameNs = 15'500'000;
// A callback that begins less than this after the previous callback ended was held by the display queue, not by the GPU:
// longer than the display thread's own wake-up, far shorter than a frame.
constexpr uint64_t kDisplayIdleGapNs = 250'000;

// The part of a wait of `wait_ns` during which a frame was queued, given how long one had been queued when the wait
// ended (0: none was). The render thread is the only consumer and it is the one waiting, so a frame queued at the
// wait's end stayed queued from when it arrived.
inline uint64_t queued_part(uint64_t wait_ns, uint64_t queued_for_at_end_ns) {
    return wait_ns < queued_for_at_end_ns ? wait_ns : queued_for_at_end_ns;
}

struct FragmentSample {
    uint64_t frame = 0;          // the render loop's count of executed frames (as ScopeWindows counts them)
    uint64_t latency_ns = 0;     // submission of the frame's last scene to its display callback
    bool display_bound = false;  // the callback was held by the previous entry's flip: latency_ns is only a bound
};

// One frame's sample from the times the Vita core records (one clock): the last scene's submission, the callback's
// start and the previous callback's end (0 for the first frame).
FragmentSample fragment_sample(uint64_t frame, uint64_t submit_ns, uint64_t callback_ns, uint64_t previous_callback_end_ns);

// The signals summed over --gxm-scope-windows' windows of executed frames, reported at exit, one line a window:
//   GXM gpu window <a>-<b>: gpu waits <x> ms a frame (<y> with a frame queued); submit to fragment mean <m> ms,
//   max <M> ms, <n> of <k> frames over 15.5 ms, <d> display-bound
// <k> counts the GPU samples (frames whose callback waited for the GPU); with none, the second half reads
// "submit to fragment: no GPU-bound frame, <d> display-bound". A window the run never reached says 0 frames.
class GpuLimitWindows {
public:
    GpuLimitWindows() = default;
    explicit GpuLimitWindows(std::vector<std::pair<uint64_t, uint64_t>> windows);
    bool empty() const { return windows_.empty(); }
    void add_frame(uint64_t frame, uint64_t gpu_wait_ns, uint64_t gpu_wait_queued_ns);
    void add_fragment(const FragmentSample& sample);
    std::vector<std::string> lines() const;

private:
    struct Window {
        uint64_t first = 0, last = 0;
        uint64_t frames = 0;
        uint64_t wait_ns = 0, wait_queued_ns = 0;
        uint64_t samples = 0, sum_ns = 0, max_ns = 0, over = 0, display_bound = 0;
    };
    std::vector<Window> windows_;
};

}  // namespace rhi::gxm::m17
