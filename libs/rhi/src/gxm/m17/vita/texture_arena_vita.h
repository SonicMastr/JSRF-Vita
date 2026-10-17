#pragma once
// The texture arena on the device (spec M17-D7, D3; plan Task 28): the only libgxm calls the arena needs.
// Everything that decides anything lives in gxm/m17/texture_arena.h; this file only
//  - turns the GPU's fragment notification word into the arena's NotificationSource (GxmNotifications),
//  - builds the SceGxmTexture control words over a revision (init_sampled_texture, init_linear_target_texture).
// The arena's memory is not allocated here: device_vita.cpp holds the one CDRAM block, maps it once READ, and writes its
// constant prefix (static_data.h); the TextureArena is built over Device::texture_arena_base() and texture_arena_bytes().
// The upload copy itself (Morton and block reorder) is TextureArena::update(), which writes through that base.
#include <psp2/gxm.h>

#include <cstdint>
#include <string>

#include "gxm/m17/texture_arena.h"

namespace rhi::gxm::m17::vita {

// The fragment notification word the scenes signal (spec M17-D5). `word` is the address the renderer passed to
// sceGxmEndScene as the fragment notification; the same word serves every scene, each storing its own serial.
//
// sceGxmNotificationWait returns when `*address == value` (SDK gxm/init.h), not when the word has passed `value`, so
// a wait for a serial the word has already passed would never return. The arena therefore only ever waits for the
// newest submitted scene (spec M17-D2): no later scene is submitted while the render thread waits, so the word reaches
// that value and stays there. wait() also returns at once when the word has reached it already.
class GxmNotifications final : public NotificationSource {
public:
    explicit GxmNotifications(volatile uint32_t* word) : word_(word) {}
    uint32_t current() const override { return *word_; }
    bool wait(uint32_t serial) override;

private:
    volatile uint32_t* word_;
};

// Control words over a revision of the arena (spec M17-D7). `texels` is the revision's start in the mapped block, a
// multiple of SCE_GXM_TEXTURE_ALIGNMENT (the arena's 64-byte granule guarantees it for the block's 256 KiB-aligned
// base). RGBA8 is swizzled A8B8G8R8, BC1 and BC2 swizzled UBC1/UBC2 (block formats need the swizzled layout). The
// stage's filters, address modes, mip count and bias are the sampler words' job (sampler_words.h), applied afterwards.
bool init_sampled_texture(const TextureDesc& desc, const void* texels, SceGxmTexture& out, std::string& err);

// A colour target is also the sampling storage: a LINEAR RGBA8 texture over the target's own memory, no copy. The row
// stride the SDK assumes is the width rounded up to 8 pixels, which linear_target_stride() matches.
bool init_linear_target_texture(uint32_t width, uint32_t height, const void* pixels, SceGxmTexture& out,
                                std::string& err);

}  // namespace rhi::gxm::m17::vita
