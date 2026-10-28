// Texture uploads (spec M3b §4.3 Textures; formats: survey §6, facts §8 item 4).
#include "texture_cache.h"

#include <xgraphics/xgraphics.h>
#include <xkrnl/log.h>

#include <algorithm>
#include <memory>
#include <vector>

#include "device.h"
#include "formats.h"
#include "frame_builder.h"
#include "guest_ptr.h"
#include "resources.h"

namespace xd3d8::detail {
// How a bound format reaches rhi (declared in texture_cache.h for TextureCache::add).
struct Conversion {
    rhi::TextureFormat format = rhi::TextureFormat::RGBA8;
    bool swizzled = false;            // Morton-ordered texels to unswizzle and expand; false: DXT blocks as they are
    uint32_t bytes_per_pixel = 0;     // swizzled formats
    void (*expand)(const void*, uint32_t, uint8_t*) = nullptr;
};

namespace {

// Xbox D3DFORMAT codes (bits 8-15 of Format; the per-format table at 0x0019A058, formats.h).
bool conversion_for(DWORD code, Conversion& c) {
    switch (code) {
        // DXT levels are stored block-linear, which is exactly BC1/BC2's layout (survey §6: decoded correctly).
        case 0x0C: c = Conversion{rhi::TextureFormat::BC1, false, 0, nullptr}; return true;   // DXT1
        case 0x0E: c = Conversion{rhi::TextureFormat::BC2, false, 0, nullptr}; return true;   // DXT2/3
        case 0x02: c = Conversion{rhi::TextureFormat::RGBA8, true, 2, &xgraphics::a1r5g5b5_to_rgba8}; return true;
        case 0x03: c = Conversion{rhi::TextureFormat::RGBA8, true, 2, &xgraphics::x1r5g5b5_to_rgba8}; return true;
        case 0x05: c = Conversion{rhi::TextureFormat::RGBA8, true, 2, &xgraphics::r5g6b5_to_rgba8}; return true;
        // A4R4G4B4 (swizzled), bound in Dogenzaka Hill's cutscenes (the T6 Dogenzaka run warned for 0x4), which the
        // survey's routes never reached; magenta until 2026-10-19.
        case 0x04: c = Conversion{rhi::TextureFormat::RGBA8, true, 2, &xgraphics::a4r4g4b4_to_rgba8}; return true;
        case 0x06: c = Conversion{rhi::TextureFormat::RGBA8, true, 4, &xgraphics::a8r8g8b8_to_rgba8}; return true;
        // X8R8G8B8 (swizzled), bound in the GG's Garage (spec M5 §1 census): the X byte is ignored, alpha is opaque.
        case 0x07: c = Conversion{rhi::TextureFormat::RGBA8, true, 4, &xgraphics::x8r8g8b8_to_rgba8}; return true;
        default: return false;   // 0x0F DXT4/5 (no BC3 in rhi) and every format the game never binds (survey §6)
    }
}

// Why `t` cannot be converted, or Refusal::None with `c` filled in.
enum class Refusal { None, Layout, Format, Size };
Refusal refusal_for(const D3DBaseTexture& t, Conversion& c) {
    if (t.Size != 0 || format_dimension(t.Format) != 2 || format_is_cube(t.Format)) return Refusal::Layout;
    const DWORD code = format_code(t.Format);
    if (!conversion_for(code, c)) return Refusal::Format;
    const uint32_t width = 1u << format_log2_width(t.Format), height = 1u << format_log2_height(t.Format);
    // Direct3D 12 needs BC textures whose top level is whole 4x4 blocks; the game's are 32-1024 (survey §6).
    if (is_dxt(code) && (width % 4 != 0 || height % 4 != 0)) return Refusal::Size;
    return Refusal::None;
}

// Whether `t` can be bound, and how. Each refusal warns once per format code.
bool convertible(const D3DBaseTexture& t, Conversion& c) {
    const DWORD code = format_code(t.Format);
    switch (refusal_for(t, c)) {
        case Refusal::None:
            return true;
        case Refusal::Layout:
            xkrnl::warn_once("TextureCache layout", code,
                             "linear, cube and volume textures are not converted; bound as opaque magenta");
            return false;
        case Refusal::Format:
            xkrnl::warn_once("TextureCache format", code, "a texture format xd3d8 cannot convert; bound as opaque magenta");
            return false;
        case Refusal::Size:
            xkrnl::warn_once("TextureCache size", code, "a DXT texture smaller than a 4x4 block; bound as opaque magenta");
            return false;
    }
    return false;
}

// Records the upload of every level of `t` (spec §4.3: "a bind of a dirty texture uploads every level"). Spec
// M18-D4.2: each level is converted now, on the front, into a buffer of its own that nothing changes afterwards and the
// frame list shares, so the back reads no guest memory and allocates nothing for it.
void upload_levels(const D3DBaseTexture& t, const Conversion& c, const TextureEntry& e, TextureSink& sink) {
    std::vector<uint8_t> linear;
    for (uint32_t level = 0; level < e.levels; ++level) {
        const LevelLayout l = level_layout(t, level);
        const uint8_t* src = guest_ptr<const uint8_t>(t.Data + l.offset);
        if (!c.swizzled) {
            // BC blocks, tightly packed, as they are.
            sink.upload(e.id, level, std::make_shared<const std::vector<uint8_t>>(src, src + l.bytes));
            continue;
        }
        // Each level is a swizzled surface of its own size (resources.cpp level_layout).
        linear.resize(size_t(l.width) * l.height * c.bytes_per_pixel);
        xgraphics::unswizzle_rect(src, l.width, l.height, c.bytes_per_pixel, linear.data(), l.width * c.bytes_per_pixel);
        auto rgba = std::make_shared<std::vector<uint8_t>>(size_t(l.width) * l.height * 4);
        c.expand(linear.data(), l.width * l.height, rgba->data());
        sink.upload(e.id, level, std::move(rgba));
    }
}

}  // namespace

TextureEntry& TextureCache::add(const D3DBaseTexture* texture, const Conversion& conversion, TextureSink& sink) {
    TextureEntry e;
    e.id = next_id_++;
    e.format = texture->Format;
    e.width = 1u << format_log2_width(texture->Format);
    e.height = 1u << format_log2_height(texture->Format);
    e.levels = std::max<uint32_t>(1, format_levels(texture->Format));
    sink.create(e.id, rhi::TextureDesc{conversion.format, e.width, e.height, e.levels});
    return *entries_.emplace(texture, e).first;
}

void TextureCache::create(const D3DBaseTexture* texture, TextureSink& sink) {
    Conversion conversion;
    // Silent: a texture xd3d8 cannot convert warns at its first bind, the only time it matters.
    if (entries_.contains(texture) || refusal_for(*texture, conversion) != Refusal::None) return;
    add(texture, conversion, sink);
}

rhi::TextureId TextureCache::bind(D3DBaseTexture* texture, TextureSink& sink) {
    if (!texture) return 0;
    // Spec M24-D4: a clean entry for a swizzled header (Size 0) that still holds the entry's Format binds its id. That
    // is what the rest would decide: a swizzled texture is never a render target (color_for), an entry exists only
    // for a header refusal_for accepted, and refusal_for reads only Format and Size.
    TextureEntry* found = entries_.find(texture);
    if (found && !found->dirty && texture->Size == 0 && found->format == texture->Format) return found->id;
    // Spec M8-D3: the NV2A samples whatever is in the texture's memory; when a render target was drawn there, that is
    // the target texture (the character select's portrait is level 0 of the texture it samples).
    if (const RenderTargets::Entry* target = device().render_targets.color_for(*texture)) return target->id;
    if (found && found->format != texture->Format) {
        // The header now describes another texture (rebuilt in place): its old rhi texture goes, a new one comes.
        sink.destroy(found->id);
        entries_.erase(texture);
        found = nullptr;
    }
    Conversion conversion;
    if (!convertible(*texture, conversion)) return magenta(sink);
    // A texture D3DDevice_CreateTexture made has its entry already; one made any other way is created here.
    TextureEntry& e = found ? *found : add(texture, conversion, sink);
    if (e.dirty) {
        upload_levels(*texture, conversion, e, sink);
        e.dirty = false;
    }
    return e.id;
}

void TextureCache::mark_dirty(const void* header) {
    if (TextureEntry* e = entries_.find(header)) e->dirty = true;
}

void TextureCache::forget(const void* header, TextureSink& sink) {
    const TextureEntry* e = entries_.find(header);
    if (!e) return;
    sink.destroy(e->id);
    entries_.erase(header);
}

const TextureEntry* TextureCache::find(const void* header) const {
    return entries_.find(header);
}

rhi::TextureId TextureCache::magenta(TextureSink& sink) {
    if (magenta_id_ == 0) {
        magenta_id_ = next_id_++;
        sink.create(magenta_id_, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 1, 1, 1});
        // Opaque magenta (spec M3b-D9).
        sink.upload(magenta_id_, 0, std::make_shared<const std::vector<uint8_t>>(std::vector<uint8_t>{255, 0, 255, 255}));
    }
    return magenta_id_;
}

TextureCache& textures() {
    return device().texture_cache;
}

// Each of these opens the frame where today's code called frame() (spec M18-D4.1): before the bookkeeping, and only
// when there is a command to record.
void forget_render_targets(DWORD data) {
    Device* d = current_device();
    if (d && d->render_targets.has(data)) {
        ensure_frame();
        d->render_targets.forget(data, d->recorder);
    }
}

void forget_texture(const void* resource) {
    Device* d = current_device();
    if (d && d->texture_cache.find(resource)) {
        ensure_frame();
        d->texture_cache.forget(resource, d->recorder);
    }
}

void create_texture_early(const D3DBaseTexture* texture) {
    // --d3d-discard (spec M18-D1): no draw ever binds it, so no rhi texture is made, and Release finds none to destroy.
    if (discard_recording()) return;
    if (Device* d = current_device()) {
        ensure_frame();   // today's code opened the frame whether or not the texture could be converted
        d->texture_cache.create(texture, d->recorder);
    }
}

void mark_texture_dirty(const void* resource) {
    if (Device* d = current_device()) d->texture_cache.mark_dirty(resource);
}

}  // namespace xd3d8::detail
