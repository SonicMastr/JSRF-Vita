#pragma once
// Off-screen render targets (spec M8-D3). The NV2A renders to any surface and samples the same memory as a texture, and
// JSRF's character select does both: it renders into level 0 of a linear texture, then draws that texture (survey
// docs/superpowers/notes/2026-10-06-m8-survey.md §4). Here a surface other than the back buffer is an rhi color target
// texture, and its depth surface an rhi depth target texture, both keyed by the surface's memory. A linear texture of
// a color target's size on its memory binds that target. Creating a target logs one Info line,
// "d3d: color target <w>x<h> format 0x<code> at 0x<memory>" (or "depth target"), which integration_save looks for.
#include <rhi/rhi.h>

#include <cstdint>
#include <vector>

#include "texture_cache.h"
#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

class RenderTargets {
public:
    struct Entry {
        DWORD data = 0;                  // the surface's memory
        uint32_t width = 0, height = 0;
        rhi::TextureId id = 0;
    };

    // The rhi target a pass draws to while `color` and `depth` are the device's targets: Target::Backbuffer for the
    // back buffer, otherwise the targets of their memory, created through `sink` the first time (or when the memory now
    // holds a surface of another size). `next_id` gives each new texture its id.
    rhi::Target target_for(const D3DSurface* color, const D3DSurface* depth, const D3DSurface* back_buffer,
                           TextureSink& sink, rhi::TextureId (*next_id)());
    // The color target `texture` samples: one on its memory, when the texture is linear (Size set) and of the
    // target's size. A target the game drew into is level 0 of such a texture (survey §4). Anything else, such as a
    // texture placed later on memory a target once used, is not an alias. nullptr when there is none.
    const Entry* color_for(const D3DBaseTexture& texture) const;
    // Whether a target lives on `data`.
    bool has(DWORD data) const;
    // The memory at `data` is freed: its targets are destroyed through `sink`.
    void forget(DWORD data, TextureSink& sink);

private:
    rhi::TextureId find_or_create(std::vector<Entry>& entries, const D3DSurface& surface, rhi::TextureUsage usage,
                                  TextureSink& sink, rhi::TextureId (*next_id)());
    std::vector<Entry> colors_;
    std::vector<Entry> depths_;
};

}  // namespace xd3d8::detail
