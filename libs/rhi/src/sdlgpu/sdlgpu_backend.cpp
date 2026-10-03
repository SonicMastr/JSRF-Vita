// rhi on SDL3 GPU (spec M3a-D3). M3a needs only clears and presents: each pass becomes one render pass on the
// swapchain image, whose load op is the pass's clear.
#include <SDL3/SDL.h>
#include <xplat/xplat.h>

#include "rhi/rhi.h"

namespace rhi {
namespace {

class SdlGpuBackend : public Backend {
public:
    SdlGpuBackend(SDL_GPUDevice* device, SDL_Window* window) : device_(device), window_(window) {}
    ~SdlGpuBackend() override {
        SDL_ReleaseWindowFromGPUDevice(device_, window_);
        SDL_DestroyGPUDevice(device_);
    }

    const char* name() const override { return SDL_GetGPUDeviceDriver(device_); }

    bool execute(const FrameList& frame, std::string& err) override {
        err = validate(frame);
        if (!err.empty()) return false;
        SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
        if (!cmd) return fail(err, "SDL_AcquireGPUCommandBuffer");
        // Waits until a swapchain image is free (the display's own pacing); a minimized window has none, and then
        // the frame is skipped, which is not an error.
        SDL_GPUTexture* swapchain = nullptr;
        if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window_, &swapchain, nullptr, nullptr)) {
            SDL_CancelGPUCommandBuffer(cmd);
            return fail(err, "SDL_WaitAndAcquireGPUSwapchainTexture");
        }
        size_t pass = 0;
        for (const Command c : frame.commands()) {
            if (c != Command::BeginPass) continue;
            // The pass counter advances even without a swapchain image, so it stays in step with the commands.
            const ClearOp& clear = frame.pass_clear(pass++);
            if (swapchain) run_pass(cmd, swapchain, clear);
        }
        if (!SDL_SubmitGPUCommandBuffer(cmd)) return fail(err, "SDL_SubmitGPUCommandBuffer");
        return true;
    }

private:
    static bool fail(std::string& err, const char* what) {
        err = std::string(what) + ": " + SDL_GetError();
        return false;
    }

    // One pass: clear (or keep) the swapchain image. A pass without a colour clear still needs a defined image, and
    // the previous frame's contents are not kept by every driver, so it clears to opaque black instead of loading.
    static void run_pass(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* target, const ClearOp& clear) {
        SDL_GPUColorTargetInfo color{};
        color.texture = target;
        color.load_op = SDL_GPU_LOADOP_CLEAR;
        color.store_op = SDL_GPU_STOREOP_STORE;
        if (clear.color) color.clear_color = SDL_FColor{clear.rgba[0], clear.rgba[1], clear.rgba[2], clear.rgba[3]};
        else color.clear_color = SDL_FColor{0, 0, 0, 1};
        SDL_GPURenderPass* render_pass = SDL_BeginGPURenderPass(cmd, &color, 1, nullptr);
        SDL_EndGPURenderPass(render_pass);
    }

    SDL_GPUDevice* device_;
    SDL_Window* window_;
};

}  // namespace

std::unique_ptr<Backend> create_sdlgpu_backend(xplat_window* window, std::string& err) {
    auto* sdl_window = static_cast<SDL_Window*>(xplat_window_native(window));
    // Every shader format SDL can consume: SDL picks the best available driver (Direct3D 12 or Vulkan on Windows).
    // M3a compiles no shaders; M3b supplies programs in these formats.
    const SDL_GPUShaderFormat formats = SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_DXBC;
    SDL_GPUDevice* device = SDL_CreateGPUDevice(formats, false, nullptr);
    if (!device) {
        err = std::string("SDL_CreateGPUDevice: ") + SDL_GetError();
        return nullptr;
    }
    if (!SDL_ClaimWindowForGPUDevice(device, sdl_window)) {
        err = std::string("SDL_ClaimWindowForGPUDevice: ") + SDL_GetError();
        SDL_DestroyGPUDevice(device);
        return nullptr;
    }
    return std::make_unique<SdlGpuBackend>(device, sdl_window);
}

}  // namespace rhi
