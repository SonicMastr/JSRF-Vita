#pragma once
// The texture side table (spec M3b-D6, §4.3 Textures, §4.6): which rhi texture stands for each guest texture header.
// Every texture the game binds before the title is written through D3DTexture_LockRect before first use and never
// changed without a Lock (survey §6; facts §8 to frame 12300), so a texture is uploaded at its first bind and again
// at the first bind after a Lock.
#include <rhi/rhi.h>

#include <cstdint>
#include <unordered_map>

#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

struct TextureEntry {
    rhi::TextureId id = 0;
    DWORD format = 0;                       // the header's whole Format dword when the entry was made
    uint32_t width = 0, height = 0, levels = 0;
    bool dirty = true;                      // a Lock since the last upload
};

class TextureCache {
public:
    // The rhi id for `texture` at a draw: creates it and records its upload into `frame` on first use or when dirty.
    // A texture xd3d8 cannot convert gets the shared opaque magenta 1x1 texture instead (warn_once per format). 0 for
    // no texture.
    rhi::TextureId bind(D3DBaseTexture* texture, rhi::FrameList& frame);
    // D3DTexture_LockRect / D3DVolumeTexture_LockBox (and a surface level's lock): upload again at the next bind.
    void mark_dirty(const void* header);
    // The resource was destroyed: records destroy_texture into `frame` and drops the entry.
    void forget(const void* header, rhi::FrameList& frame);
    // The entry for `header`, or nullptr when it was never bound (or was forgotten).
    const TextureEntry* find(const void* header) const;

private:
    rhi::TextureId magenta(rhi::FrameList& frame);

    std::unordered_map<const void*, TextureEntry> entries_;
    rhi::TextureId next_id_ = 1;            // ids are never reused while the device lives
    rhi::TextureId magenta_id_ = 0;         // created at the first unconvertible bind
};

// The current device's cache.
TextureCache& textures();

// For destroy_resource (surfaces.cpp): forgets `resource` into the current frame if a device exists and the texture
// was ever bound; otherwise nothing.
void forget_texture(const void* resource);

// For the Lock functions (resources.cpp): marks `resource` dirty if a device exists.
void mark_texture_dirty(const void* resource);

}  // namespace xd3d8::detail
