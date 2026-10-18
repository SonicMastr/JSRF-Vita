#include "gxm/m17/vita/texture_arena_vita.h"

#include <cstdio>

#include "gxm/m17/slot_ring.h"
#include "gxm/m17/vita/gpu_waits_vita.h"

namespace rhi::gxm::m17::vita {

namespace {

bool gxm_ok(int status, const char* operation, std::string& err) {
    if (status >= 0) return true;
    char message[128];
    std::snprintf(message, sizeof message, "GXM %s failed: 0x%08X", operation, unsigned(status));
    err = message;
    return false;
}

}  // namespace

bool GxmNotifications::wait(uint32_t serial) {
    if (!serial_pending(*word_, serial)) return true;
    SceGxmNotification notification;
    notification.address = word_;
    notification.value = serial;
    return timed_notification_wait(&notification) >= 0;   // timed for the GPU-limit signal (spec M18-D1)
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
