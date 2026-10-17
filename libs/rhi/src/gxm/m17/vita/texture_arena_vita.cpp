#include "gxm/m17/vita/texture_arena_vita.h"

#include <cstdio>
#include <limits>

#include "gxm/m17/slot_ring.h"

namespace rhi::gxm::m17::vita {

namespace {

constexpr uint32_t kCdramGranule = 256u << 10;   // SDK sysmem: CDRAM memblocks are allocated in 256 KiB units

bool gxm_ok(int status, const char* operation, std::string& err) {
    if (status >= 0) return true;
    char message[128];
    std::snprintf(message, sizeof message, "GXM %s failed: 0x%08X", operation, unsigned(status));
    err = message;
    return false;
}

}  // namespace

bool TextureArenaBlock::allocate(uint32_t bytes, std::string& err) {
    if (uid_ >= 0 || bytes == 0 || bytes > std::numeric_limits<uint32_t>::max() - (kCdramGranule - 1)) {
        err = "texture arena: invalid allocation request";
        return false;
    }
    size_ = (bytes + kCdramGranule - 1) & ~(kCdramGranule - 1);
    uid_ = sceKernelAllocMemBlock("jsrf-gxm-textures", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, size_, nullptr);
    if (uid_ < 0) {
        char message[128];
        std::snprintf(message, sizeof message, "texture arena: allocate %u bytes in CDRAM failed: 0x%08X", size_,
                      unsigned(uid_));
        err = message;
        uid_ = -1;
        size_ = 0;
        return false;
    }
    if (!gxm_ok(sceKernelGetMemBlockBase(uid_, &base_), "get texture arena base", err)) return false;
    // Mapped once, READ only: the GPU samples textures and never writes them (spec M17-D3). The CPU writes through
    // the memblock's own mapping.
    mapped_ = gxm_ok(sceGxmMapMemory(base_, size_, SCE_GXM_MEMORY_ATTRIB_READ), "map texture arena", err);
    return mapped_;
}

void TextureArenaBlock::release() {
    if (mapped_) (void)sceGxmUnmapMemory(base_);
    if (uid_ >= 0) (void)sceKernelFreeMemBlock(uid_);
    uid_ = -1;
    base_ = nullptr;
    size_ = 0;
    mapped_ = false;
}

bool GxmNotifications::wait(uint32_t serial) {
    if (!serial_pending(*word_, serial)) return true;
    SceGxmNotification notification;
    notification.address = word_;
    notification.value = serial;
    return sceGxmNotificationWait(&notification) >= 0;
}

bool init_sampled_texture(const TextureDesc& desc, const void* texels, SceGxmTexture& out, std::string& err) {
    SceGxmTextureFormat format = SCE_GXM_TEXTURE_FORMAT_A8B8G8R8;
    if (desc.format == TextureFormat::BC1) format = SCE_GXM_TEXTURE_FORMAT_UBC1_ABGR;
    else if (desc.format == TextureFormat::BC2) format = SCE_GXM_TEXTURE_FORMAT_UBC2_ABGR;
    else if (desc.format != TextureFormat::RGBA8) {
        err = "texture arena: a Sampled texture is RGBA8, BC1 or BC2";
        return false;
    }
    return gxm_ok(sceGxmTextureInitSwizzled(&out, texels, format, desc.width, desc.height, desc.mip_levels),
                  "initialize swizzled texture", err);
}

bool init_linear_target_texture(uint32_t width, uint32_t height, const void* pixels, SceGxmTexture& out,
                                std::string& err) {
    return gxm_ok(sceGxmTextureInitLinear(&out, pixels, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, width, height, 0),
                  "initialize linear target texture", err);
}

}  // namespace rhi::gxm::m17::vita
