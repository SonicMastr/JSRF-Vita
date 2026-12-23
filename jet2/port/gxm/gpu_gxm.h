// The gpu::Device (Jet2 host/gpu.h, from the user's clone) of the GXM renderer, the game thread's half. It does as
// little as it can for each call: it allocates what the call creates, writes a record into the ring (encode.h) and
// returns. The render thread (render_platform.h) plays the records into libgxm.
//
// What each call records is in records.h; what it does besides is beside each method. All methods are for the game
// thread only: gpu.h lets compile threads call CreateShader, but device.cpp starts none while ShaderCached is true.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "bank.h"
#include "encode.h"
#include "frame_slots.h"
#include "geometry.h"
#include "gpu.h"
#include "gpu_progress.h"
#include "memory.h"
#include "objects.h"
#include "render_platform.h"
#include "resources.h"
#include "ring.h"
#include "stats.h"
#include "targets.h"
#include "textures.h"

namespace jet2::gxm {

struct GxmOptions {
    std::string bank_path;          // the shader bank (bank.h), built on the user's machine
    std::string reference_bank_path;  // the frame compare's second programs (JET2_REFERENCE_BANK); empty: no compare
    std::string miss_path;          // where shaders missing from it are appended; empty: they are only counted
    uint32_t ring_bytes = 1u << 20;                       // a power of two (ring.h); JET2_GXM_RING_KB
    SlotFill slot_fill = SlotFill::kRender;               // who writes the frame slots; JET2_GXM_SLOT_FILL
    uint32_t slot_bytes = jet2gxm::kFrameSlotBytes;       // one of the three frame slots (memory.h's budget)
    void (*log)(const char* line) = nullptr;              // null: nothing is logged
    uint64_t stats_interval_ns = 1000000000u;             // jet2_gxm_log_stats
};

// JET2_GXM_SLOT_FILL (render, the default, or device) and JET2_GXM_RING_KB (a power of two from 256 to 4096; 1024
// without it), each null or empty when not given, into `options`. A value that is not one is reported to options.log and
// the default is used.
void read_renderer_options(const char* slot_fill, const char* ring_kb, GxmOptions& options);

// Texture and geometry data on its way to the render thread: plain cached heap memory.
class HeapStaging : public Staging {
public:
    void* allocate(uint32_t bytes) override;
    void release(void* block) override;
};

class GxmDevice final : public gpu::Device {
public:
    ~GxmDevice() override;  // records the shutdown, waits for the render thread, frees everything

    const char* Name() override { return "gxm"; }
    // Storage is allocated here (textures.h, targets.h), so that a failure is known at once; the data goes to staging
    // and the resource worker fills the storage. Null for what the Vita cannot hold (HDR formats) or out of memory.
    gpu::Texture* CreateTexture(const gpu::TextureDesc& desc, const gpu::SubData* initial) override;
    // Freed once the frame it is recorded in is done on the GPU.
    void Release(gpu::Texture* texture) override;
    void ClearColour(gpu::Texture* target, const float rgba[4], const RECT* rects, UINT count) override;
    void ClearDepth(gpu::Texture* target, bool depth, bool stencil, float z, uint8_t s) override;
    void Copy(gpu::Texture* to, gpu::Texture* from) override;
    // Waits for the render thread and the GPU: screenshots only.
    bool Read(gpu::Texture* texture, std::vector<uint8_t>& pixels, UINT& width, UINT& height) override;
    // A lookup in the bank by the source's hash; never compiles and never fails (programs.h resolve_shader).
    gpu::Shader* CreateShader(gpu::Stage stage, const std::string& source, uint16_t attributes) override;
    bool ShaderCached(gpu::Stage, const std::string&) override { return true; }  // so device.cpp never waits for one
    gpu::Geometry* CreateGeometry(const float* vertices, UINT stride, UINT vertex_count, const uint32_t* indices,
                                  UINT index_count) override;
    void Release(gpu::Geometry* geometry) override;
    void Submit(const gpu::Draw& draw) override;
    UINT Samples(UINT) override { return 1; }  // targets are single-sampled (targets.h)
    void EndFrame(gpu::Texture* back, UINT width, UINT height) override;
    // Ends the frame record. Waits while the render thread is still on the frame before: at most one frame ahead.
    void Present() override;
    void SetVSync(bool on) override;
    void Resize(UINT, UINT) override {}  // the Vita's screen does not change

    // Waits until the render thread has played everything recorded.
    void drain();
    Stats stats() const;
    // Logs what happened since the last line, when options.stats_interval_ns has passed.
    void log_stats();

private:
    friend std::unique_ptr<GxmDevice> make_gxm_device(std::unique_ptr<RenderPlatform>, const GxmOptions&, uint32_t,
                                                      uint32_t);
    struct Impl;
    GxmDevice(std::unique_ptr<RenderPlatform> platform, const GxmOptions& options);
    bool init(uint32_t width, uint32_t height);

    void log(const std::string& line) const;
    bool load_bank();
    bool make_stand_in_textures();
    // Gives the draw white textures where the pixel program samples and the game bound nothing usable.
    void fill_sampled_units(const gpu::Shader& pixel, DrawInfo& info) const;
    // The draw's textures, targets and geometry are in use until the GPU is done with this frame.
    void note_use(gpu::Texture* texture);
    void note_use(gpu::Geometry* geometry);
    // Allocates the texture's or target's storage; false with `error`.
    bool allocate_storage(gpu::Texture& texture, std::string& error);
    void release_storage(gpu::Texture& texture);
    // Frees what was released in frames the GPU has finished.
    void retire();
    // Waits for the GPU to finish the frames presented and frees what that allows. False when there is nothing to wait
    // for. For an allocation that failed.
    bool reclaim();

    std::unique_ptr<Impl> impl_;
};

// The device over a render platform: maps its memory, loads the bank, starts the render thread. Null, with the reason
// logged, when any of that fails.
std::unique_ptr<GxmDevice> make_gxm_device(std::unique_ptr<RenderPlatform> platform, const GxmOptions& options,
                                           uint32_t width, uint32_t height);

}  // namespace jet2::gxm

namespace gpu {
// The Vita's device (gpu_gxm_vita.cpp), with the signature of CreateVulkan. Null when it cannot be made.
Device* CreateGxmDevice(SDL_Window* window, UINT width, UINT height);
}  // namespace gpu

// Logs the device's counters once a second; the host calls it as often as it likes. No device: nothing.
extern "C" void jet2_gxm_log_stats(void);
