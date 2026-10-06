#pragma once
// Off-screen render targets (spec M8-D3). The NV2A renders to any surface and samples the same memory as a texture, and
// JSRF's character select does both: it renders into level 0 of a linear texture, then draws that texture (survey
// docs/superpowers/notes/2026-10-06-m8-survey.md §4). Here a surface other than the back buffer is an rhi color target
// texture, and its depth surface an rhi depth target texture, both keyed by the surface's memory. A texture whose
// memory is a color target's binds that target.
#include <rhi/rhi.h>

#include <cstdint>
#include <vector>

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
    // back buffer, otherwise the targets of their memory, created in `frame` the first time (or when the memory now
    // holds a surface of another size). `next_id` gives each new texture its id.
    rhi::Target target_for(const D3DSurface* color, const D3DSurface* depth, const D3DSurface* back_buffer,
                           rhi::FrameList& frame, rhi::TextureId (*next_id)());
    // The color target on `data`, or nullptr.
    const Entry* color_at(DWORD data) const;
    // The memory at `data` is freed: its targets are destroyed in `frame`.
    void forget(DWORD data, rhi::FrameList& frame);

private:
    rhi::TextureId find_or_create(std::vector<Entry>& entries, const D3DSurface& surface, rhi::TextureUsage usage,
                                  rhi::FrameList& frame, rhi::TextureId (*next_id)());
    std::vector<Entry> colors_;
    std::vector<Entry> depths_;
};

}  // namespace xd3d8::detail
