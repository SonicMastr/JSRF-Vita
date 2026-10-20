#pragma once
// The texture side table (spec M3b-D6, §4.3 Textures, §4.6): which rhi texture stands for each guest texture header.
// Every texture the game binds before the title is written through D3DTexture_LockRect before first use and never
// changed without a Lock (survey §6; facts §8 to frame 12300), so a texture is uploaded at its first bind and again
// at the first bind after a Lock. Its rhi texture is created earlier, when D3DDevice_CreateTexture makes it: the game
// creates its textures while it loads (frames 1-102 and 2428-2431), but binds 100 of them first at the title's first
// frame, where creating them cost the render thread about 50 ms (facts §10.1).
#include <rhi/rhi.h>

#include <cstdint>
#include <memory>
#include "address_map.h"
#include <vector>

#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

struct TextureEntry {
    rhi::TextureId id = 0;
    DWORD format = 0;                       // the header's whole Format dword when the entry was made
    uint32_t width = 0, height = 0, levels = 0;
    bool dirty = true;                      // a Lock since the last upload
};

struct Conversion;

// Where the texture bookkeeping's commands go (spec M18-D4.1, D4.2): the recorder, which sends them to the back as
// texture packets, or a FrameList directly (FrameListTextures, for the tests that drive the cache). A level is uploaded
// as an immutable buffer the frame list then shares, converted by the front before it is handed over.
class TextureSink {
public:
    virtual void create(rhi::TextureId id, const rhi::TextureDesc& desc) = 0;
    virtual void upload(rhi::TextureId id, uint32_t mip, std::shared_ptr<const std::vector<uint8_t>> pixels) = 0;
    virtual void destroy(rhi::TextureId id) = 0;

protected:
    ~TextureSink() = default;
};

// The commands straight into `frame`: FrameList::update_texture's shared overload records the TextureUpdate its copying
// overload would.
class FrameListTextures final : public TextureSink {
public:
    explicit FrameListTextures(rhi::FrameList& frame) : frame_(frame) {}
    void create(rhi::TextureId id, const rhi::TextureDesc& desc) override { frame_.create_texture(id, desc); }
    void upload(rhi::TextureId id, uint32_t mip, std::shared_ptr<const std::vector<uint8_t>> pixels) override {
        frame_.update_texture(id, mip, std::move(pixels));
    }
    void destroy(rhi::TextureId id) override { frame_.destroy_texture(id); }

private:
    rhi::FrameList& frame_;
};

class TextureCache {
public:
    // D3DDevice_CreateTexture: records the rhi texture's create into `sink` now, for a texture xd3d8 can convert; its
    // levels are uploaded at its first bind. Nothing for any other texture, which bind() handles (and warns about).
    void create(const D3DBaseTexture* texture, TextureSink& sink);
    // The rhi id for `texture` at a draw: creates it if CreateTexture did not, and records its upload into `sink` when
    // dirty (always at the first bind), each level converted now into a buffer of its own.
    // A texture xd3d8 cannot convert gets the shared opaque magenta 1x1 texture instead (warn_once per format). 0 for
    // no texture.
    rhi::TextureId bind(D3DBaseTexture* texture, TextureSink& sink);
    // The same, straight into `frame` (tests).
    rhi::TextureId bind(D3DBaseTexture* texture, rhi::FrameList& frame) {
        FrameListTextures sink(frame);
        return bind(texture, sink);
    }
    // D3DTexture_LockRect / D3DVolumeTexture_LockBox (and a surface level's lock): upload again at the next bind.
    void mark_dirty(const void* header);
    // The resource was destroyed: records destroy_texture into `sink` and drops the entry.
    void forget(const void* header, TextureSink& sink);
    // The entry for `header`, or nullptr when it has none (neither created at CreateTexture nor bound, or forgotten).
    const TextureEntry* find(const void* header) const;
    // An id no texture has had; the render targets take theirs from here too (spec M8-D3).
    rhi::TextureId allocate_id() { return next_id_++; }

private:
    TextureEntry& add(const D3DBaseTexture* texture, const Conversion& conversion, TextureSink& sink);
    rhi::TextureId magenta(TextureSink& sink);

    AddressMap<const void*, TextureEntry> entries_;   // per bind: no division per lookup (address_map.h)
    rhi::TextureId next_id_ = 1;            // ids are never reused while the device lives
    rhi::TextureId magenta_id_ = 0;         // created at the first unconvertible bind
};

// The current device's cache.
TextureCache& textures();

// For destroy_resource (surfaces.cpp): forgets `resource` into the current frame if a device exists and the texture
// has an rhi texture (created at CreateTexture or at a bind); otherwise nothing.
void forget_texture(const void* resource);

// For destroy_resource (surfaces.cpp): the memory at `data` is freed, so the render targets on it are destroyed in
// the current frame, if a device exists (spec M8-D3).
void forget_render_targets(DWORD data);

// For D3DDevice_CreateTexture (resources.cpp): creates the rhi texture now if a device exists (TextureCache::create).
// Without a device the texture is created at its first bind.
void create_texture_early(const D3DBaseTexture* texture);

// For the Lock functions (resources.cpp): marks `resource` dirty if a device exists.
void mark_texture_dirty(const void* resource);

}  // namespace xd3d8::detail
