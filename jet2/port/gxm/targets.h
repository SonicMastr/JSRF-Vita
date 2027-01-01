#pragma once
// Colour targets and depth-stencil buffers: their surface layouts and their memory in the target pool. No libgxm call
// here (targets_vita.h initialises the surfaces and the SceGxmRenderTarget).
//
// Colour: linear U8U8U8U8_ARGB (B,G,R,A in memory, as gpu::Device::Read returns it), stride 8 pixels: the stride
// sceGxmTextureInitLinear assumes, so the same memory is sampled directly (our M17 finding). The guide asks 2 pixels
// for a colour surface (Graphics guide 3.5).
// Depth: DF32_S8 linear; the stride and the rows in 32-sample tiles (guide 3.5, SCE_GXM_TILE_SIZEX), the float depth
// plane first, the stencil plane after it. The game never samples a depth buffer (device.cpp looks only at colour
// targets when a texture is bound), so no sampled layout is needed.
// The game's multisampling: off on the Vita; a target asking for samples is single-sampled (gpu::Device::Samples
// returns 1). The renderer's own 2x switch (msaa.h) multisamples the picture's scenes instead: depth and stencil are
// stored at the sample rate (libgxm Overview, Depth/Stencil/Mask Surface), and with 2x the samples double in Y only
// (the SDK samples, api_libgxm/basic/main.c): the same stride, twice the rows.
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "gpu.h"
#include "memory.h"

namespace jet2gxm {

constexpr uint32_t kMaxTargetSize = 4096;
constexpr uint32_t kTargetAlignment = 256;   // above the 4 and 16 bytes the surfaces need (guide 3.5)

struct ColourLayout {
    uint32_t width = 0, height = 0;
    uint32_t stride_pixels = 0;
    uint32_t bytes = 0;
};
struct DepthLayout {
    uint32_t width = 0, height = 0;
    uint32_t stride_samples = 0;
    uint32_t rows = 0;
    uint32_t stencil_offset = 0;   // of the stencil plane from the start of the buffer
    uint32_t bytes = 0;
};
ColourLayout colour_layout(uint32_t width, uint32_t height);
DepthLayout depth_layout(uint32_t width, uint32_t height, bool multisampled = false);

enum class TargetKind : uint8_t { Colour, Depth };

struct Target {
    TargetKind kind = TargetKind::Colour;
    uint32_t width = 0, height = 0;
    ColourLayout colour;   // when kind is Colour
    DepthLayout depth;     // when kind is Depth
    DepthLayout depth_msaa;   // the same memory for a 2x scene, where it may have one; rows 0: none
    Allocation memory;
    uint32_t last_use = 0;
    bool used = false;
    bool released = false;
};

// Targets allocated in an arena (read-write mapped). Single-threaded.
class TargetPool {
public:
    explicit TargetPool(GpuArena& arena) : arena_(arena) {}
    // Null and `err` for what is not a 2D BGRA8 or DEPTH target of 1..4096, or when the pool is full.
    Target* create(const gpu::TextureDesc& desc, std::string& err);
    // From here on, depth buffers of the picture's sizes (msaa.h) are large enough for 2x scenes too.
    void allow_multisampled_depth() { multisampled_depth_ = true; }
    void note_use(Target& target, uint32_t serial);
    void release(Target* target);                  // freed after its last frame
    void retire(uint32_t completed_serial);
    size_t live_count() const { return targets_.size(); }

private:
    GpuArena& arena_;
    std::vector<std::unique_ptr<Target>> targets_;
    std::vector<Target*> releasing_;
    bool multisampled_depth_ = false;
};

// A colour surface's pixels, tight, B G R A, top row first (gpu::Device::Read). The CPU reads video memory very slowly
// (guide 2.5): for screenshots and tests only. The GPU must have finished the surface.
void read_colour(const ColourLayout& layout, const uint8_t* surface, std::vector<uint8_t>& out);

}  // namespace jet2gxm
