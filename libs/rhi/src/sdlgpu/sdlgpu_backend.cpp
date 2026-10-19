// rhi on SDL3 GPU (spec M3a-D3, M3b §4.2). Each frame:
//   1. the frame is validated, and its texture commands checked against the textures earlier frames left
//      (texture_table.h); the textures it creates are created;
//   2. one copy pass uploads the arena's vertices and indices and every texture level the frame updates (plan ruling
//      R3);
//   3. the passes run on the offscreen 640x480 back buffer (plan ruling R2) or on target textures (spec M8-D3), a
//      Clear inside a pass restarting the render pass, and each draw binding its own pipeline, viewport, buffers,
//      textures and uniforms (ruling R1);
//   4. at a probe frame the back buffer is downloaded (spec M3b §4.7);
//   5. the back buffer is blitted to the window's swapchain image and the command buffer submitted;
//   6. the textures the frame destroys are released (ruling R3).
#include <SDL3/SDL.h>
#include <xplat/xplat.h>

#include <memory>

#include "program_uniforms.h"
#include "rhi/rhi.h"
#include "sdlgpu/fixed_resources.h"
#include "sdlgpu/frame_probe.h"
#include "sdlgpu/frame_upload.h"
#include "sdlgpu/pipeline_cache.h"
#include "sdlgpu/render_target.h"
#include "sdlgpu/sampler_cache.h"
#include "sdlgpu/texture_store.h"
#include "texture_table.h"

namespace rhi {
namespace {

using namespace rhi::detail;

bool fail(std::string& err, const char* what) {
    err = std::string(what) + ": " + SDL_GetError();
    return false;
}

// Owns the device and its claim on the window. It is SdlGpuBackend's first member, so it is destroyed last, after
// every member that releases its objects through the device.
struct DeviceOwner {
    SDL_GPUDevice* device;
    SDL_Window* window;
    ~DeviceOwner() {
        SDL_ReleaseWindowFromGPUDevice(device, window);
        SDL_DestroyGPUDevice(device);
    }
};

class SdlGpuBackend : public Backend {
public:
    SdlGpuBackend(SDL_GPUDevice* device, SDL_Window* window, const SdlGpuOptions& options)
        : owner_{device, window}, fixed_(device), target_(device), textures_(device), upload_(device),
          samplers_(device), probe_(device, options) {}

    // Waits for the GPU first, so nothing the members release below is still in use.
    ~SdlGpuBackend() override { SDL_WaitForGPUIdle(owner_.device); }

    bool initialize(std::string& err) {
        if (!fixed_.create(err) || !target_.create(err) || !upload_.initialize(err)) return false;
        pipelines_ = std::make_unique<PipelineCache>(owner_.device, fixed_.vertex_shader(), fixed_.pixel_shader(),
                                                     RenderTarget::kColorFormat, target_.depth_format());
        return true;
    }

    const char* name() const override { return SDL_GetGPUDeviceDriver(owner_.device); }

    bool execute(const FrameList& frame, std::string& err) override {
        err = validate(frame);
        if (err.empty()) err = refuse_resident_vertices(frame, "the SDL GPU backend");
        if (!err.empty()) return false;
        for (const auto& draw : frame.draws()) {
            // M16: the optional GXM point layout needs a qualified desktop
            // entry before it can mutate resources or submit a fixed draw.
            for (unsigned i=0;i<draw.layout.count;++i) {
                if (draw.program.vertex!=VertexMode::Nv2a && draw.layout.attributes[i].slot==AttribSlot::PointSize) {
                    err="per-vertex fixed point sizes are unavailable on this backend";
                    return false;
                }
            }
            if (draw.program.vertex == VertexMode::Nv2a && !supports_nv2a_vertices()) {
                err = "NV2A vertex lowering is unavailable on this backend";
                return false;
            }
        }
        err = apply_texture_commands(frame, table_);
        if (!err.empty()) return false;
        for (const TextureCreate& create : frame.texture_creates()) {
            if (!textures_.create(create, err)) return false;
        }
        SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(owner_.device);
        if (!cmd) return fail(err, "SDL_AcquireGPUCommandBuffer");
        // No swapchain image is acquired yet, so a failure here can still cancel the command buffer.
        if (!upload_.record(cmd, frame, textures_, err) || !run_passes(cmd, frame, err)) {
            SDL_CancelGPUCommandBuffer(cmd);
            return false;
        }
        const bool probing = probe_.due(frame.frame_number());
        if (probing && !probe_.record_download(cmd, target_.color(), err)) {
            SDL_CancelGPUCommandBuffer(cmd);
            return false;
        }
        // Waits until a swapchain image is free (the display's own pacing). A minimized window has none; the frame is
        // then rendered but not shown, which is not an error.
        SDL_GPUTexture* swapchain = nullptr;
        Uint32 width = 0, height = 0;
        if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd, owner_.window, &swapchain, &width, &height)) {
            SDL_CancelGPUCommandBuffer(cmd);
            return fail(err, "SDL_WaitAndAcquireGPUSwapchainTexture");
        }
        if (swapchain) blit_to_window(cmd, swapchain, width, height);
        if (!submit(cmd, frame, probing, err)) return false;
        for (const TextureId id : frame.texture_destroys()) textures_.destroy(id);
        return true;
    }

private:
    // Runs the frame's passes, clears and draws in command order. Ends any open render pass before returning.
    bool run_passes(SDL_GPUCommandBuffer* cmd, const FrameList& frame, std::string& err) {
        SDL_GPURenderPass* pass = nullptr;
        size_t passes = 0, clears = 0, draws = 0;
        Target target;   // the open pass's
        bool ok = true;
        for (const Command c : frame.commands()) {
            if (!ok) break;
            switch (c) {
                case Command::BeginPass:
                    target = frame.pass_target(passes);
                    pass = begin(cmd, target, frame.pass_clear(passes++), err);
                    ok = pass != nullptr;
                    break;
                case Command::Clear:
                    // SDL GPU clears only as a render pass begins (its load ops). So a clear inside a pass ends the
                    // render pass and begins another on the same target, which clears what the clear names and keeps
                    // the rest.
                    SDL_EndGPURenderPass(pass);
                    pass = begin(cmd, target, frame.clears()[clears++], err);
                    ok = pass != nullptr;
                    break;
                case Command::Draw:
                    ok = draw(cmd, pass, frame.draws()[draws++], err);
                    break;
                case Command::EndPass:
                    SDL_EndGPURenderPass(pass);
                    pass = nullptr;
                    break;
                default:
                    break;   // BeginFrame, Present and the texture commands have no work here
            }
        }
        if (pass) SDL_EndGPURenderPass(pass);
        return ok;
    }

    // A render pass on the back buffer or on a pass's target textures.
    SDL_GPURenderPass* begin(SDL_GPUCommandBuffer* cmd, const Target& target, const ClearOp& clear, std::string& err) {
        if (target.color != 0) return textures_.begin_target_pass(cmd, target, clear, err);
        SDL_GPURenderPass* pass = target_.begin(cmd, clear);
        if (!pass) fail(err, "SDL_BeginGPURenderPass");
        return pass;
    }

    bool draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, const DrawCall& d, std::string& err) {
        SDL_GPUGraphicsPipeline* pipeline = pipelines_->get(d, err);
        if (!pipeline) return false;
        SDL_GPUTextureSamplerBinding stages[4];
        for (int s = 0; s < 4; ++s) {
            // A stage without a texture samples the white texture: the pixel program declares all four stages.
            stages[s].texture = d.textures[s].texture != 0 ? textures_.get(d.textures[s].texture) : fixed_.white_texture();
            stages[s].sampler = samplers_.get(d.textures[s].sampler, err);
            if (!stages[s].sampler) return false;
        }
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        const SDL_GPUViewport viewport{d.viewport.x,     d.viewport.y,     d.viewport.width,
                                       d.viewport.height, d.viewport.min_z, d.viewport.max_z};
        SDL_SetGPUViewport(pass, &viewport);
        SDL_SetGPUStencilReference(pass, d.pipeline.stencil.ref);
        const SDL_GPUBufferBinding vertex_buffers[2] = {{upload_.arena_buffer(), d.vertices.offset},
                                                        {fixed_.defaults_buffer(), 0}};
        SDL_BindGPUVertexBuffers(pass, kVertexBufferSlot, vertex_buffers, 2);
        SDL_BindGPUFragmentSamplers(pass, 0, stages, 4);
        // Uniform slot 0 of each program holds its uniforms, slot 1 its part of the ProgramKey (program_uniforms.h).
        const VertexKeyUniforms vertex_key = vertex_key_uniforms(d.program, d.layout);
        const PixelKeyUniforms pixel_key = pixel_key_uniforms(d.program);
        SDL_PushGPUVertexUniformData(cmd, 0, &d.vertex_uniforms, sizeof d.vertex_uniforms);
        SDL_PushGPUVertexUniformData(cmd, 1, &vertex_key, sizeof vertex_key);
        SDL_PushGPUFragmentUniformData(cmd, 0, &d.pixel_uniforms, sizeof d.pixel_uniforms);
        SDL_PushGPUFragmentUniformData(cmd, 1, &pixel_key, sizeof pixel_key);
        SDL_PushGPUFragmentUniformData(cmd, 2, &d.combiner, sizeof d.combiner);   // spec M5-D1
        if (d.indices.size != 0) {
            const SDL_GPUBufferBinding indices{upload_.arena_buffer(), d.indices.offset};
            SDL_BindGPUIndexBuffer(pass, &indices, SDL_GPU_INDEXELEMENTSIZE_16BIT);
            SDL_DrawGPUIndexedPrimitives(pass, d.count, 1, d.first, 0, 0);
        } else {
            SDL_DrawGPUPrimitives(pass, d.count, 1, d.first, 0);
        }
        return true;
    }

    // Scales the 640x480 back buffer to the swapchain image, whatever the window's size.
    void blit_to_window(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* swapchain, Uint32 width, Uint32 height) {
        SDL_GPUBlitInfo blit{};
        blit.source.texture = target_.color();
        blit.source.w = RenderTarget::kWidth;
        blit.source.h = RenderTarget::kHeight;
        blit.destination.texture = swapchain;
        blit.destination.w = width;
        blit.destination.h = height;
        blit.load_op = SDL_GPU_LOADOP_DONT_CARE;   // the blit writes every pixel
        blit.filter = SDL_GPU_FILTER_LINEAR;
        SDL_BlitGPUTexture(cmd, &blit);
    }

    // Submits the frame. At a probe frame it also waits for the GPU and reports: the download must be complete.
    bool submit(SDL_GPUCommandBuffer* cmd, const FrameList& frame, bool probing, std::string& err) {
        if (!probing) {
            if (!SDL_SubmitGPUCommandBuffer(cmd)) return fail(err, "SDL_SubmitGPUCommandBuffer");
            return true;
        }
        SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        if (!fence) return fail(err, "SDL_SubmitGPUCommandBufferAndAcquireFence");
        const bool finished = SDL_WaitForGPUFences(owner_.device, true, &fence, 1);
        SDL_ReleaseGPUFence(owner_.device, fence);
        if (!finished) return fail(err, "SDL_WaitForGPUFences");
        float clear[4];
        last_color_clear(frame, clear);
        probe_.report(frame.frame_number(), clear);
        return true;
    }

    DeviceOwner owner_;   // first: destroyed last
    FixedResources fixed_;
    RenderTarget target_;
    TextureStore textures_;
    FrameUpload upload_;
    SamplerCache samplers_;
    std::unique_ptr<PipelineCache> pipelines_;   // needs the shaders and the depth format, so made by initialize()
    FrameProbe probe_;
    TextureTable table_;
};

}  // namespace

std::unique_ptr<Backend> create_sdlgpu_backend(xplat_window* window, const SdlGpuOptions& options, std::string& err) {
    auto* sdl_window = static_cast<SDL_Window*>(xplat_window_native(window));
    // DXBC only (spec M3b-D3): of SDL's Windows drivers only Direct3D 12 accepts DXBC (shader model 5.1), so this pins
    // Direct3D 12. Without it, startup is refused (risk M3b-R5).
    SDL_GPUDevice* device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXBC, false, nullptr);
    if (!device) {
        err = std::string("SDL_CreateGPUDevice (Direct3D 12 with DXBC shaders): ") + SDL_GetError();
        return nullptr;
    }
    if (!SDL_ClaimWindowForGPUDevice(device, sdl_window)) {
        err = std::string("SDL_ClaimWindowForGPUDevice: ") + SDL_GetError();
        SDL_DestroyGPUDevice(device);
        return nullptr;
    }
    auto backend = std::make_unique<SdlGpuBackend>(device, sdl_window, options);
    if (!backend->initialize(err)) return nullptr;
    return backend;
}

}  // namespace rhi
