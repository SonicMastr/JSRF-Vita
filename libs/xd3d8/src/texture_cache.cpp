// Texture uploads (spec M3b §4.3 Textures; formats: survey §6, facts §8 item 4).
#include "texture_cache.h"

#include <xgraphics/xgraphics.h>
#include <xkrnl/log.h>

#include <algorithm>
#include <vector>

#include "device.h"
#include "formats.h"
#include "frame_builder.h"
#include "guest_ptr.h"
#include "resources.h"

namespace xd3d8::detail {
namespace {

// How a bound format reaches rhi.
struct Conversion {
    rhi::TextureFormat format = rhi::TextureFormat::RGBA8;
    bool swizzled = false;            // Morton-ordered texels to unswizzle and expand; false: DXT blocks as they are
    uint32_t bytes_per_pixel = 0;     // swizzled formats
    void (*expand)(const void*, uint32_t, uint8_t*) = nullptr;
};

// Xbox D3DFORMAT codes (bits 8-15 of Format; the per-format table at 0x0019A058, formats.h).
bool conversion_for(DWORD code, Conversion& c) {
    switch (code) {
        // DXT levels are stored block-linear, which is exactly BC1/BC2's layout (survey §6: decoded correctly).
        case 0x0C: c = Conversion{rhi::TextureFormat::BC1, false, 0, nullptr}; return true;   // DXT1
        case 0x0E: c = Conversion{rhi::TextureFormat::BC2, false, 0, nullptr}; return true;   // DXT2/3
        case 0x02: c = Conversion{rhi::TextureFormat::RGBA8, true, 2, &xgraphics::a1r5g5b5_to_rgba8}; return true;
        case 0x03: c = Conversion{rhi::TextureFormat::RGBA8, true, 2, &xgraphics::x1r5g5b5_to_rgba8}; return true;
        case 0x05: c = Conversion{rhi::TextureFormat::RGBA8, true, 2, &xgraphics::r5g6b5_to_rgba8}; return true;
        case 0x06: c = Conversion{rhi::TextureFormat::RGBA8, true, 4, &xgraphics::a8r8g8b8_to_rgba8}; return true;
        default: return false;   // 0x0F DXT4/5 (no BC3 in rhi) and every format the game never binds (survey §6)
    }
}

// Whether `t` can be converted, and how. Each refusal warns once per format code.
bool convertible(const D3DBaseTexture& t, Conversion& c) {
    const DWORD code = format_code(t.Format);
    if (t.Size != 0 || format_dimension(t.Format) != 2 || format_is_cube(t.Format)) {
        xkrnl::warn_once("TextureCache layout", code,
                         "linear, cube and volume textures are not converted; bound as opaque magenta");
        return false;
    }
    if (!conversion_for(code, c)) {
        xkrnl::warn_once("TextureCache format", code, "a texture format xd3d8 cannot convert; bound as opaque magenta");
        return false;
    }
    const uint32_t width = 1u << format_log2_width(t.Format), height = 1u << format_log2_height(t.Format);
    if (is_dxt(code) && (width % 4 != 0 || height % 4 != 0)) {
        // Direct3D 12 needs BC textures whose top level is whole 4x4 blocks; the game's are 32-1024 (survey §6).
        xkrnl::warn_once("TextureCache size", code, "a DXT texture smaller than a 4x4 block; bound as opaque magenta");
        return false;
    }
    return true;
}

// Records the upload of every level of `t` (spec §4.3: "a bind of a dirty texture uploads every level").
void upload_levels(const D3DBaseTexture& t, const Conversion& c, const TextureEntry& e, rhi::FrameList& frame) {
    std::vector<uint8_t> linear, rgba;
    for (uint32_t level = 0; level < e.levels; ++level) {
        const LevelLayout l = level_layout(t, level);
        const uint8_t* src = guest_ptr<const uint8_t>(t.Data + l.offset);
        if (!c.swizzled) {
            frame.update_texture(e.id, level, frame.append(src, l.bytes));   // BC blocks, tightly packed
            continue;
        }
        // Each level is a swizzled surface of its own size (resources.cpp level_layout).
        linear.resize(size_t(l.width) * l.height * c.bytes_per_pixel);
        xgraphics::unswizzle_rect(src, l.width, l.height, c.bytes_per_pixel, linear.data(), l.width * c.bytes_per_pixel);
        rgba.resize(size_t(l.width) * l.height * 4);
        c.expand(linear.data(), l.width * l.height, rgba.data());
        frame.update_texture(e.id, level, frame.append(rgba.data(), rgba.size()));
    }
}

}  // namespace

rhi::TextureId TextureCache::bind(D3DBaseTexture* texture, rhi::FrameList& frame) {
    if (!texture) return 0;
    auto it = entries_.find(texture);
    if (it != entries_.end() && it->second.format != texture->Format) {
        // The header now describes another texture (rebuilt in place): its old rhi texture goes, a new one comes.
        frame.destroy_texture(it->second.id);
        entries_.erase(it);
        it = entries_.end();
    }
    Conversion conversion;
    if (!convertible(*texture, conversion)) return magenta(frame);
    if (it == entries_.end()) {
        TextureEntry e;
        e.id = next_id_++;
        e.format = texture->Format;
        e.width = 1u << format_log2_width(texture->Format);
        e.height = 1u << format_log2_height(texture->Format);
        e.levels = std::max<uint32_t>(1, format_levels(texture->Format));
        frame.create_texture(e.id, rhi::TextureDesc{conversion.format, e.width, e.height, e.levels});
        it = entries_.emplace(texture, e).first;
    }
    TextureEntry& e = it->second;
    if (e.dirty) {
        upload_levels(*texture, conversion, e, frame);
        e.dirty = false;
    }
    return e.id;
}

void TextureCache::mark_dirty(const void* header) {
    const auto it = entries_.find(header);
    if (it != entries_.end()) it->second.dirty = true;
}

void TextureCache::forget(const void* header, rhi::FrameList& frame) {
    const auto it = entries_.find(header);
    if (it == entries_.end()) return;
    frame.destroy_texture(it->second.id);
    entries_.erase(it);
}

const TextureEntry* TextureCache::find(const void* header) const {
    const auto it = entries_.find(header);
    return it == entries_.end() ? nullptr : &it->second;
}

rhi::TextureId TextureCache::magenta(rhi::FrameList& frame) {
    if (magenta_id_ == 0) {
        magenta_id_ = next_id_++;
        frame.create_texture(magenta_id_, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 1, 1, 1});
        const uint8_t texel[4] = {255, 0, 255, 255};   // opaque magenta (spec M3b-D9)
        frame.update_texture(magenta_id_, 0, frame.append(texel, sizeof texel));
    }
    return magenta_id_;
}

TextureCache& textures() {
    return device().texture_cache;
}

void forget_texture(const void* resource) {
    Device* d = current_device();
    if (d && d->texture_cache.find(resource)) d->texture_cache.forget(resource, frame());
}

void mark_texture_dirty(const void* resource) {
    if (Device* d = current_device()) d->texture_cache.mark_dirty(resource);
}

}  // namespace xd3d8::detail
