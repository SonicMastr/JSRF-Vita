#include "errors.h"
#include "targets_vita.h"

#include <algorithm>
#include <cstdio>

#include "memory.h"

namespace jet2gxm {

namespace {

std::string code_text(const char* what, int status) {
    char text[96];
    std::snprintf(text, sizeof text, "%s: 0x%08X", what, unsigned(status));
    return text;
}

}  // namespace

bool init_colour_surface(SceGxmColorSurface& out, const ColourLayout& layout, uint8_t* memory, std::string& err) {
    // U8U8U8U8_ARGB stores B,G,R,A bytes. The output register is 32 bits for a UCHAR4 fragment output. No MSAA
    // downscale, no gamma (guide 3.5).
    const int status = sceGxmColorSurfaceInit(&out, SCE_GXM_COLOR_FORMAT_U8U8U8U8_ARGB, SCE_GXM_COLOR_SURFACE_LINEAR,
                                              SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,
                                              layout.width, layout.height, layout.stride_pixels, memory);
    if (status < 0) {
        err = code_text("sceGxmColorSurfaceInit", status);
        return false;
    }
    return true;
}

bool init_target_texture(SceGxmTexture& out, const ColourLayout& layout, const uint8_t* memory, std::string& err) {
    // The implicit stride of a linear texture is the width rounded up to 8, the stride of the surface.
    const int status = sceGxmTextureInitLinear(&out, memory, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ARGB, layout.width,
                                               layout.height, 1);
    if (status < 0) {
        err = code_text("sceGxmTextureInitLinear (target)", status);
        return false;
    }
    return true;
}

bool init_display_texture(SceGxmTexture& out, const uint8_t* pixels, uint32_t width, uint32_t height,
                          std::string& err) {
    const int status = sceGxmTextureInitLinear(&out, pixels, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, width, height, 1);
    if (status < 0) {
        err = code_text("sceGxmTextureInitLinear (display)", status);
        return false;
    }
    return true;
}

bool init_depth_surface(SceGxmDepthStencilSurface& out, const DepthLayout& layout, uint8_t* memory, std::string& err) {
    const int status = sceGxmDepthStencilSurfaceInit(&out, SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8,
                                                     SCE_GXM_DEPTH_STENCIL_SURFACE_LINEAR, layout.stride_samples,
                                                     memory, memory + layout.stencil_offset);
    if (status < 0) {
        err = code_text("sceGxmDepthStencilSurfaceInit", status);
        return false;
    }
    sceGxmDepthStencilSurfaceSetBackgroundDepth(&out, 0.0f);
    sceGxmDepthStencilSurfaceSetBackgroundStencil(&out, 0);
    set_depth_persistence(out, false, false);
    return true;
}

void set_depth_persistence(SceGxmDepthStencilSurface& surface, bool load, bool store) {
    sceGxmDepthStencilSurfaceSetForceLoadMode(&surface, load ? SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED
                                                             : SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED);
    sceGxmDepthStencilSurfaceSetForceStoreMode(&surface, store ? SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED
                                                               : SCE_GXM_DEPTH_STENCIL_FORCE_STORE_DISABLED);
}

SceGxmRenderTarget* RenderTargetCache::get(uint32_t width, uint32_t height, uint32_t scenes_per_frame,
                                           bool multisampled, std::string& err) {
    for (const Size& size : sizes_)
        if (size.width == width && size.height == height && size.multisampled == multisampled) return size.target;
    const std::string name = "render target " + std::to_string(width) + "x" + std::to_string(height) +
                             (multisampled ? " (2x msaa)" : "");
    if (width == 0 || height == 0 || width > kMaxTargetSize || height > kMaxTargetSize || sizes_.size() >= kMaxSizes) {
        err = name + ": bad size, or " + std::to_string(kMaxSizes) + " sizes exist already";
        return nullptr;
    }

    SceGxmRenderTargetParams params{};
    params.flags = 0;
    params.width = uint16_t(width);
    params.height = uint16_t(height);
    params.scenesPerFrame = uint16_t(std::min(std::max(scenes_per_frame, 1u), 8u));
    params.multisampleMode = multisampled ? SCE_GXM_MULTISAMPLE_2X : SCE_GXM_MULTISAMPLE_NONE;
    params.multisampleLocations = 0;
    params.driverMemBlock = -1;   // SCE_UID_INVALID_UID while asking for the size

    unsigned int driver_bytes = 0;
    int status = sceGxmGetRenderTargetMemSize(&params, &driver_bytes);
    if (status < 0) {
        err = name + ": " + code_text("sceGxmGetRenderTargetMemSize", status);
        return nullptr;
    }
    const uint32_t bytes = round_to_granule(driver_bytes, MemoryKind::Contiguous);
    const SceUID uid = sceKernelAllocMemBlock("gxm-target-driver", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW,
                                              bytes, nullptr);
    if (uid < 0) {
        err = name + ": " + code_text("sceKernelAllocMemBlock", uid);
        return nullptr;
    }
    // libgxm refuses a mapped driver block (M17 finding), so it is not mapped.
    params.driverMemBlock = uid;
    SceGxmRenderTarget* target = nullptr;
    status = sceGxmCreateRenderTarget(&params, &target);
    if (status < 0) {
        jet2::gxm::note_result("sceKernelFreeMemBlock", sceKernelFreeMemBlock(uid));
        err = name + ": " + code_text("sceGxmCreateRenderTarget", status);
        return nullptr;
    }
    sizes_.push_back({width, height, multisampled, target, uid});
    return target;
}

void RenderTargetCache::destroy_all() {
    for (const Size& size : sizes_) {
        jet2::gxm::note_result("sceGxmDestroyRenderTarget", sceGxmDestroyRenderTarget(size.target));
        jet2::gxm::note_result("sceKernelFreeMemBlock", sceKernelFreeMemBlock(size.driver_memory));
    }
    sizes_.clear();
}

}  // namespace jet2gxm
