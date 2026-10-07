#pragma once
// The parts of the frame probe (spec M3b §4.7, M3b-D10) that do not depend on the GPU API: which frames are due, and
// what is done with a downloaded back buffer. Both GPU backends use them, so their probe lines and images are the same.
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace rhi::detail {

// Removes from `pending` (sorted) every frame number up to `frame` and says whether there was one. A listed frame that
// was never executed (the FrameQueue drops frames when the render thread falls behind, unless they were given to
// FrameQueue::keep, spec M5-D8) is thereby probed at the next frame that is executed, and each listed number is probed
// at most once.
bool take_due_probes(std::vector<uint64_t>& pending, uint64_t frame);

// Logs the probe line of a downloaded back buffer (`rgba`: width x height RGBA8, rows top first, tightly packed)
// through `log`, and with a non-empty `dir` saves it as <dir>/frame_<n>.bmp. A failure to save is logged, not returned:
// the probe is a diagnostic and must not end the game. Saved images show game art; they stay in the user's folder and
// are never committed (AGENTS rule 3).
void report_probe(uint64_t frame, const uint8_t* rgba, uint32_t width, uint32_t height, const float clear_rgba[4],
                  const std::string& dir, const std::function<void(const std::string&)>& log);

}  // namespace rhi::detail
