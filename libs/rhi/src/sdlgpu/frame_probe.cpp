#include "sdlgpu/frame_probe.h"

#include <SDL3/SDL.h>

#include <algorithm>

#include "sdlgpu/render_target.h"

namespace rhi::detail {
namespace {

constexpr uint32_t kBytes = RenderTarget::kWidth * RenderTarget::kHeight * 4;   // RGBA8, rows tightly packed

}  // namespace

FrameProbe::FrameProbe(SDL_GPUDevice* device, const SdlGpuOptions& options)
    : device_(device), pending_(options.probe_frames), dir_(options.probe_dir), log_(options.log) {
    std::sort(pending_.begin(), pending_.end());
}

FrameProbe::~FrameProbe() {
    if (download_) SDL_ReleaseGPUTransferBuffer(device_, download_);
}

bool FrameProbe::record_download(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* back_buffer, std::string& err) {
    if (!download_) {
        SDL_GPUTransferBufferCreateInfo info{};
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
        info.size = kBytes;
        download_ = SDL_CreateGPUTransferBuffer(device_, &info);
        if (!download_) {
            err = std::string("SDL_CreateGPUTransferBuffer for the probe: ") + SDL_GetError();
            return false;
        }
    }
    SDL_GPUTextureRegion source{};
    source.texture = back_buffer;
    source.w = RenderTarget::kWidth;
    source.h = RenderTarget::kHeight;
    source.d = 1;
    const SDL_GPUTextureTransferInfo destination{download_, 0, 0, 0};
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    SDL_DownloadFromGPUTexture(copy, &source, &destination);
    SDL_EndGPUCopyPass(copy);
    return true;
}

void FrameProbe::report(uint64_t frame, const float clear_rgba[4]) {
    auto* pixels = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(device_, download_, false));
    if (!pixels) {
        if (log_) log_("probe frame " + std::to_string(frame) + ": cannot read the image: " + SDL_GetError());
        return;
    }
    report_probe(frame, pixels, RenderTarget::kWidth, RenderTarget::kHeight, clear_rgba, dir_, log_);
    SDL_UnmapGPUTransferBuffer(device_, download_);
}

}  // namespace rhi::detail
