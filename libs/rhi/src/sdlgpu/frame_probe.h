#pragma once
// The frame probe (spec M3b §4.7, M3b-D10): at the frames the host lists, the back buffer is downloaded after the
// frame's draws, its statistics are logged through SdlGpuOptions::log, and with a probe folder it is saved as
// frame_<n>.bmp. Saved images show game art; they stay in the user's folder and are never committed (AGENTS rule 3).
#include <SDL3/SDL_gpu.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "rhi/rhi.h"

namespace rhi::detail {

// Removes from `pending` (sorted) every frame number up to `frame` and says whether there was one. A listed frame that
// was never executed (the FrameQueue drops frames when the render thread falls behind, unless they were given to
// FrameQueue::keep, spec M5-D8) is thereby probed at the next frame that is executed, and each listed number is probed
// at most once.
bool take_due_probes(std::vector<uint64_t>& pending, uint64_t frame);

class FrameProbe {
public:
    FrameProbe(SDL_GPUDevice* device, const SdlGpuOptions& options);
    ~FrameProbe();
    FrameProbe(const FrameProbe&) = delete;
    FrameProbe& operator=(const FrameProbe&) = delete;

    bool due(uint64_t frame) { return take_due_probes(pending_, frame); }
    // Records the download of `back_buffer` (RenderTarget's 640x480 RGBA8 texture) into `cmd`, after the frame's
    // render passes.
    bool record_download(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* back_buffer, std::string& err);
    // Once the command buffer has finished: logs the probe line and saves the image. A failure to save is logged,
    // not returned: the probe is a diagnostic and must not end the game.
    void report(uint64_t frame, const float clear_rgba[4]);

private:
    SDL_GPUDevice* device_;
    std::vector<uint64_t> pending_;
    std::string dir_;
    std::function<void(const std::string&)> log_;
    SDL_GPUTransferBuffer* download_ = nullptr;
};

}  // namespace rhi::detail
