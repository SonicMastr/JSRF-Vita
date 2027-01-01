#pragma once
// The libgxm side of targets.h: colour and depth surfaces over a target's memory, the texture that samples a colour
// target, and the SceGxmRenderTarget (tiling data) of each size.
#include <psp2/gxm.h>
#include <psp2/kernel/sysmem.h>

#include <string>
#include <vector>

#include "targets.h"

namespace jet2gxm {

// The mode of a scene with 1, 2 or 4 samples a pixel, which its render target and its fragment programs are made for.
inline SceGxmMultisampleMode multisample_mode(uint32_t samples) {
    return samples == 4 ? SCE_GXM_MULTISAMPLE_4X : samples == 2 ? SCE_GXM_MULTISAMPLE_2X : SCE_GXM_MULTISAMPLE_NONE;
}

bool init_colour_surface(SceGxmColorSurface& out, const ColourLayout& layout, uint8_t* memory, std::string& err);
// The colour target as a texture: linear, no mips. A linear non-power-of-two texture is to be sampled with clamp
// addressing (assumed; the sampler is the draw's).
bool init_target_texture(SceGxmTexture& out, const ColourLayout& layout, const uint8_t* memory, std::string& err);
// A display buffer as a texture: linear A8B8G8R8 (context_vita.cpp create_display_buffers), whose implicit stride is
// the width rounded up to 8, which 960 is.
bool init_display_texture(SceGxmTexture& out, const uint8_t* pixels, uint32_t width, uint32_t height, std::string& err);
// DF32_S8, background depth 0 (the game's depth is reversed: 0 is the far plane), background stencil 0, nothing loaded
// or stored. The device enables load or store per scene with set_depth_persistence.
bool init_depth_surface(SceGxmDepthStencilSurface& out, const DepthLayout& layout, uint8_t* memory, std::string& err);
void set_depth_persistence(SceGxmDepthStencilSurface& surface, bool load, bool store);

// One SceGxmRenderTarget per size and multisample mode (the mode is part of the target: SceGxmRenderTargetParams),
// made when it is first asked for (creation is slow, guide 3.4: the sink asks for the sizes
// a stage needs at its start, GxmSink::make_render_targets). Its driver memory is an
// uncached contiguous block we allocate (M17's choice; the guide allows SCE_UID_INVALID_UID instead), never mapped.
class RenderTargetCache {
public:
    // The budget's contiguous MiB blocks (memory.h kTargetSizes); a multisampled target is a size of its own.
    static constexpr uint32_t kMaxSizes = 16;

    ~RenderTargetCache() { destroy_all(); }
    // Null and `err` when the size cannot be made. `scenes_per_frame` is used when the size is first made.
    SceGxmRenderTarget* get(uint32_t width, uint32_t height, uint32_t scenes_per_frame, uint32_t samples,
                            std::string& err);
    // Only when the GPU is idle (sceGxmFinish).
    void destroy_all();

private:
    struct Size {
        uint32_t width, height;
        uint32_t samples;
        SceGxmRenderTarget* target;
        SceUID driver_memory;
    };
    std::vector<Size> sizes_;
};

}  // namespace jet2gxm
