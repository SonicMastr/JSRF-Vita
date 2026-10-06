#include "render_targets.h"

#include <xkrnl/log.h>

#include "surfaces.h"

namespace xd3d8::detail {

rhi::TextureId RenderTargets::find_or_create(std::vector<Entry>& entries, const D3DSurface& surface,
                                             rhi::TextureUsage usage, rhi::FrameList& frame,
                                             rhi::TextureId (*next_id)()) {
    DWORD width = 0, height = 0;
    surface_extent(surface, width, height);
    for (auto it = entries.begin(); it != entries.end(); ++it) {
        if (it->data != surface.Data) continue;
        if (it->width == width && it->height == height) return it->id;
        // The memory now holds a surface of another size: its old texture goes, a new one comes.
        frame.destroy_texture(it->id);
        entries.erase(it);
        break;
    }
    // Every color format renders as RGBA8 (spec M8-D3): it holds the 16- and 32-bit formats the game renders, and is
    // the back buffer's own, so the rhi pipelines serve every pass.
    const bool depth = usage == rhi::TextureUsage::DepthTarget;
    const rhi::TextureDesc desc{depth ? rhi::TextureFormat::D24S8 : rhi::TextureFormat::RGBA8, width, height, 1, usage};
    const rhi::TextureId id = next_id();
    frame.create_texture(id, desc);
    entries.push_back(Entry{surface.Data, width, height, id});
    xkrnl::log(xkrnl::LogLevel::Info, "d3d: %s target %ux%u format 0x%02X at 0x%08X", depth ? "depth" : "color",
               unsigned(width), unsigned(height), unsigned(format_code(surface.Format)), unsigned(surface.Data));
    return id;
}

rhi::Target RenderTargets::target_for(const D3DSurface* color, const D3DSurface* depth, const D3DSurface* back_buffer,
                                      rhi::FrameList& frame, rhi::TextureId (*next_id)()) {
    if (!color || color == back_buffer) return rhi::Target::Backbuffer;
    rhi::Target t;
    t.color = find_or_create(colors_, *color, rhi::TextureUsage::ColorTarget, frame, next_id);
    if (depth) {
        // rhi needs a depth target of the color target's size; a depth surface of another size draws without one.
        DWORD cw = 0, ch = 0, dw = 0, dh = 0;
        surface_extent(*color, cw, ch);
        surface_extent(*depth, dw, dh);
        if (cw == dw && ch == dh) t.depth = find_or_create(depths_, *depth, rhi::TextureUsage::DepthTarget, frame, next_id);
    }
    return t;
}

const RenderTargets::Entry* RenderTargets::color_for(const D3DBaseTexture& texture) const {
    if (texture.Size == 0) return nullptr;   // swizzled: never a target here (they are linear: survey §4)
    for (const Entry& e : colors_) {
        if (e.data == texture.Data && e.width == size_width(texture.Size) && e.height == size_height(texture.Size))
            return &e;
    }
    return nullptr;
}

bool RenderTargets::has(DWORD data) const {
    for (const std::vector<Entry>* entries : {&colors_, &depths_})
        for (const Entry& e : *entries)
            if (e.data == data) return true;
    return false;
}

void RenderTargets::forget(DWORD data, rhi::FrameList& frame) {
    for (std::vector<Entry>* entries : {&colors_, &depths_}) {
        for (auto it = entries->begin(); it != entries->end();) {
            if (it->data == data) {
                frame.destroy_texture(it->id);
                it = entries->erase(it);
            } else {
                ++it;
            }
        }
    }
}

}  // namespace xd3d8::detail
