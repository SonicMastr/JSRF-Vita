#include "textures_vita.h"

#include <cstdio>

namespace jet2gxm {

SceGxmTextureFormat gxm_texture_format(TexelFormat texel) {
    // Graphics guide 6.3: A8R8G8B8 is U8U8U8U8_ARGB; DXT1/3/5 are UBC1/2/3.
    switch (texel) {
        case TexelFormat::Bgra8: return SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ARGB;
        case TexelFormat::Ubc1: return SCE_GXM_TEXTURE_FORMAT_UBC1_ABGR;
        case TexelFormat::Ubc2: return SCE_GXM_TEXTURE_FORMAT_UBC2_ABGR;
        case TexelFormat::Ubc3: return SCE_GXM_TEXTURE_FORMAT_UBC3_ABGR;
    }
    return SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ARGB;
}

bool init_gxm_texture(SceGxmTexture& out, const TexturePlan& plan, const void* data, std::string& err) {
    const SceGxmTextureFormat format = gxm_texture_format(plan.texel);
    int status = 0;
    switch (plan.shape) {
        case TextureShape::Swizzled:
            status = sceGxmTextureInitSwizzled(&out, data, format, plan.width, plan.height, plan.levels);
            break;
        case TextureShape::Cube:
            // Face order is +X -X +Y -Y +Z -Z, D3D's own subresource order: assumed, not checked on the device.
            status = sceGxmTextureInitCube(&out, data, format, plan.width, plan.height, plan.levels);
            break;
        case TextureShape::Linear:
            // The implicit stride is the width rounded up to 8 texels, as the plan stored it.
            status = sceGxmTextureInitLinear(&out, data, format, plan.width, plan.height, 1);
            break;
    }
    if (status < 0) {
        char text[64];
        std::snprintf(text, sizeof text, "sceGxmTextureInit: 0x%08X", unsigned(status));
        err = text;
        return false;
    }
    return true;
}

}  // namespace jet2gxm
