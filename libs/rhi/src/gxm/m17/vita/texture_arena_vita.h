#pragma once
// The texture arena on the device (spec M17-D7, D3; plan Task 28): the only libgxm and sysmem calls the arena needs.
// Everything that decides anything lives in gxm/m17/texture_arena.h; this file only
//  - allocates the arena's CDRAM block and maps it once for the GPU to read (TextureArenaBlock),
//  - turns the GPU's fragment notification word into the arena's NotificationSource (GxmNotifications),
//  - builds the SceGxmTexture control words over a revision (init_sampled_texture, init_linear_target_texture).
// The upload copy itself (Morton and block reorder) is TextureArena::update(), which writes through the block's base.
#include <psp2/gxm.h>
#include <psp2/kernel/sysmem.h>

#include <cstdint>
#include <string>

#include "gxm/m17/texture_arena.h"

namespace rhi::gxm::m17::vita {

// The arena's memory: one CDRAM memblock (spec M17-D3), mapped READ for the GPU. CDRAM memblocks come in 256 KiB units
// (SDK sysmem), so the size is rounded up to that; the 24 MiB default is already a multiple.
class TextureArenaBlock {
public:
    TextureArenaBlock() = default;
    ~TextureArenaBlock() { release(); }
    TextureArenaBlock(const TextureArenaBlock&) = delete;
    TextureArenaBlock& operator=(const TextureArenaBlock&) = delete;

    bool allocate(uint32_t bytes, std::string& err);
    // Unmaps and frees. The owner has drained the GPU first (sceGxmFinish at teardown, spec M17-D2).
    void release();

    uint8_t* data() const { return static_cast<uint8_t*>(base_); }
    uint32_t size() const { return size_; }

private:
    SceUID uid_ = -1;
    void* base_ = nullptr;
    uint32_t size_ = 0;
    bool mapped_ = false;
};

// The fragment notification word the scenes signal (spec M17-D5). `word` is the address the renderer passed to
// sceGxmEndScene as the fragment notification; the same word serves every scene, each storing its own serial.
//
// sceGxmNotificationWait returns when `*address == value` (SDK gxm/init.h), not when the word has passed `value`. The
// word moves on to the next scene's serial when that scene ends, so a wait that starts after the word has passed
// `value` would not return. wait() therefore checks the word first and calls the SDK only while the scene is still
// pending; the remaining race (the word jumps past `value` between the check and the SDK's own test) needs two scenes
// to finish inside a few microseconds, and is the first thing to look at if a device run ever hangs here.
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
