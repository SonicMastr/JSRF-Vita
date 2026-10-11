#include "display_vita.h"
#include "raster_vita.h"
#include "gxm_diagnostic_shaders.h"
#include <psp2/display.h>
#include <psp2/kernel/clib.h>
#include <cstring>
#include <cstdio>

namespace rhi::gxm {
namespace {
SceDisplayFrameBuf framebuffer(void* address) {
    SceDisplayFrameBuf fb{};
    fb.size = sizeof fb; fb.base = address; fb.pitch = 960;
    fb.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    fb.width = 960; fb.height = 544;
    return fb;
}
}

void Display::configure(SceGxmInitializeParams& params) {
    params.displayQueueMaxPendingCount = 2;
    params.displayQueueCallback = flip;
    params.displayQueueCallbackDataSize = sizeof(Flip);
}

void Display::flip(const void* payload) {
    const auto& entry = *static_cast<const Flip*>(payload);
    const auto fb = framebuffer(entry.address);
    // VitaSDK psp2common/display.h names the SDK's NEXTVSYNC mode
    // SCE_DISPLAY_SETBUF_NEXTFRAME (value 1).
    int status = sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
    // SDK graphics guide 3.8: callback must wait until the old framebuffer
    // is no longer scanned out before returning ownership to the GPU.
    if (status >= 0) status = sceDisplayWaitSetFrameBuf();
    if (status < 0) {
        int zero = 0;
        entry.error->compare_exchange_strong(zero, status);
    }
}

bool Display::initialize(SceGxmShaderPatcher* patcher, const void* source, std::string& err) {
    patcher_ = patcher;
    for (unsigned i = 0; i < buffers_.size(); ++i) {
        if (!buffers_[i].allocate(960 * 544 * 4, MemoryPool::Cdram, Mapping::Data, err) ||
            !check(sceGxmColorSurfaceInit(&surfaces_[i], SCE_GXM_COLOR_FORMAT_A8B8G8R8,
                SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, 960, 544, 960, buffers_[i].data()), "display surface", err) ||
            !check(sceGxmSyncObjectCreate(&sync_[i]), "display sync", err)) return false;
        // Bars are persistent black. No CPU framebuffer copies in Present.
        auto* pixels = static_cast<uint32_t*>(buffers_[i].data());
        for (unsigned p = 0; p < 960 * 544; ++p) pixels[p] = 0xFF000000;
    }
    SceGxmRenderTargetParams rp{};
    rp.width = 960; rp.height = 544; rp.scenesPerFrame = 1;
    rp.multisampleMode = SCE_GXM_MULTISAMPLE_NONE; rp.driverMemBlock = -1;
    if (!check(sceGxmCreateRenderTarget(&rp, &target_), "display target", err) ||
        !check(sceGxmDepthStencilSurfaceInitDisabled(&depth_), "display depth", err) ||
        !check(sceGxmTextureInitLinear(&source_, source, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, 640, 480, 1),
            "back-buffer texture", err) ||
        !check(sceGxmTextureSetMinFilter(&source_, SCE_GXM_TEXTURE_FILTER_LINEAR), "present min filter", err) ||
        !check(sceGxmTextureSetMagFilter(&source_, SCE_GXM_TEXTURE_FILTER_LINEAR), "present mag filter", err) ||
        !check(sceGxmTextureSetUAddrMode(&source_, SCE_GXM_TEXTURE_ADDR_CLAMP), "present U clamp", err) ||
        !check(sceGxmTextureSetVAddrMode(&source_, SCE_GXM_TEXTURE_ADDR_CLAMP), "present V clamp", err)) return false;
    const auto* vp = reinterpret_cast<const SceGxmProgram*>(generated::kGxmPresentVertex);
    const auto* fp = reinterpret_cast<const SceGxmProgram*>(generated::kGxmPresentFragment);
    if (!check(sceGxmProgramCheck(vp), "present vertex binary", err) ||
        !check(sceGxmProgramCheck(fp), "present fragment binary", err) ||
        !check(sceGxmShaderPatcherRegisterProgram(patcher_, vp, &vertex_id_), "register present vertex", err) ||
        !check(sceGxmShaderPatcherRegisterProgram(patcher_, fp, &fragment_id_), "register present fragment", err)) return false;
    const auto* position = sceGxmProgramFindParameterByName(vp, "position");
    const auto* uv = sceGxmProgramFindParameterByName(vp, "uv");
    const auto* sampler = sceGxmProgramFindParameterByName(fp, "source");
    // SDK 3.5's compiler reflects this float2 ATTR as four components. The
    // stream supplies two typed scalars plus patcher padding (guide 4.2);
    // present.vert.cg consumes only xy. Device quadrant checks qualify it.
    const unsigned uv_components = uv ? sceGxmProgramParameterGetComponentCount(uv) : 0;
    if (!position || !uv || !sampler ||
        sceGxmProgramParameterGetCategory(position) != SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE ||
        sceGxmProgramParameterGetCategory(uv) != SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE ||
        sceGxmProgramParameterGetCategory(sampler) != SCE_GXM_PARAMETER_CATEGORY_SAMPLER ||
        sceGxmProgramParameterGetComponentCount(position) != 4 || (uv_components != 2 && uv_components != 4) ||
        sceGxmProgramParameterGetResourceIndex(sampler) != 0) {
        char message[256];
        std::snprintf(message, sizeof message,
            "GXM present reflection mismatch: position cat/components %d/%d, uv %d/%d, source cat/index %d/%d",
            position ? int(sceGxmProgramParameterGetCategory(position)) : -1,
            position ? int(sceGxmProgramParameterGetComponentCount(position)) : -1,
            uv ? int(sceGxmProgramParameterGetCategory(uv)) : -1,
            uv ? int(sceGxmProgramParameterGetComponentCount(uv)) : -1,
            sampler ? int(sceGxmProgramParameterGetCategory(sampler)) : -1,
            sampler ? int(sceGxmProgramParameterGetResourceIndex(sampler)) : -1);
        err = message; return false;
    }
    SceGxmVertexAttribute attributes[2]{};
    for (unsigned i = 0; i < 2; ++i) {
        attributes[i].streamIndex = 0; attributes[i].offset = i * 16;
        attributes[i].format = SCE_GXM_ATTRIBUTE_FORMAT_F32; attributes[i].componentCount = i ? 2 : 4;
        attributes[i].regIndex = sceGxmProgramParameterGetResourceIndex(i ? uv : position);
    }
    const SceGxmVertexStream stream{32, SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
    if (!check(sceGxmShaderPatcherCreateVertexProgram(patcher_, vertex_id_, attributes, 2, &stream, 1, &vertex_),
            "patch present vertex", err) ||
        !check(sceGxmShaderPatcherCreateFragmentProgram(patcher_, fragment_id_, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
            SCE_GXM_MULTISAMPLE_NONE, nullptr, vp, &fragment_), "patch present fragment", err) ||
        !geometry_.allocate(4096, MemoryPool::UncachedMain, Mapping::Data, err)) return false;
    // Same 4:3 scaling as the existing RHI: full height, centered pillarboxes.
    constexpr float half_width = (544.0f * 4.0f / 3.0f) / 960.0f;
    const float vertices[4][8] = {{-half_width,-1,.5f,1,0,1,0,0}, {half_width,-1,.5f,1,1,1,0,0},
        {-half_width,1,.5f,1,0,0,0,0}, {half_width,1,.5f,1,1,0,0,0}};
    const uint16_t indices[] = {0,1,2,2,1,3};
    std::memset(geometry_.data(), 0, geometry_.size());
    std::memcpy(geometry_.data(), vertices, sizeof vertices);
    std::memcpy(static_cast<uint8_t*>(geometry_.data()) + 160, indices, sizeof indices);
    const auto fb = framebuffer(buffers_[0].data());
    if (!check(sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME), "initial framebuffer", err)) return false;
    visible_ = true;
    return check(sceDisplayWaitSetFrameBuf(), "initial flip", err);
}

bool Display::present(SceGxmContext* context, std::string& err) {
    if (!check(error_.load(), "display callback", err)) return false;
    const uint32_t next = (front_ + 1) % buffers_.size();
    // Every write and flip carries this buffer's same sync object. GXM stalls
    // fragment processing until its old scan-out ownership has been released.
    if (!check(sceGxmBeginScene(context, 0, target_, nullptr, nullptr, sync_[next], &surfaces_[next], &depth_),
        "begin present", err)) return false;
    scene_open_ = true;
    sceGxmSetViewport(context, 480, 480, 272, -272, .5f, .5f);
    set_raster(context, {}); // State survives scenes, including stencil and fragment enable.
    // SDK context.h: polygon mode survives scenes independently of primitive
    // type. A point/line draw must not turn this display quad into its corners
    // or outline, including after a resource-only frame with no render pass.
    sceGxmSetFrontPolygonMode(context, SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
    sceGxmSetVertexProgram(context, vertex_); sceGxmSetFragmentProgram(context, fragment_);
    bool success = check(sceGxmSetVertexStream(context, 0, geometry_.data()), "present stream", err) &&
        check(sceGxmSetFragmentTexture(context, 0, &source_), "present texture", err) &&
        check(sceGxmDraw(context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16,
            static_cast<uint8_t*>(geometry_.data()) + 160, 6), "present draw", err);
    const auto draw_error = err;
    const int end_status = sceGxmEndScene(context, nullptr, nullptr);
    scene_open_ = end_status < 0;
    success = check(end_status, "end present", err) && success;
    if (!success) { if (!draw_error.empty()) err = draw_error; return false; }
    const Flip entry{buffers_[next].data(), &error_};
    if (!check(sceGxmDisplayQueueAddEntry(sync_[front_], sync_[next], &entry), "queue flip", err)) return false;
    queued_ = true;
    front_ = next;
    return true;
}

bool Display::read_pixel(uint32_t x, uint32_t y, uint8_t (&rgba)[4], std::string& err) {
    if (x >= 960 || y >= 544 || !queued_) { err = "GXM invalid display readback"; return false; }
    if (!check(sceGxmDisplayQueueFinish(), "drain display readback", err) ||
        !check(error_.load(), "display callback", err)) return false;
    SceDisplayFrameBuf fb{}; fb.size = sizeof fb;
    if (!check(sceDisplayGetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME), "query framebuffer", err)) return false;
    if (fb.base != buffers_[front_].data() || fb.pitch != 960 || fb.width != 960 || fb.height != 544) {
        err = "GXM displayed framebuffer does not match its queued owner"; return false;
    }
    std::memcpy(rgba, static_cast<const uint8_t*>(fb.base) + (size_t(y) * fb.pitch + x) * 4, 4);
    return true;
}

void Display::close_scene(SceGxmContext* context) {
    if (scene_open_) (void)sceGxmEndScene(context, nullptr, nullptr);
    scene_open_ = false;
}

void Display::reset() {
    if (queued_) (void)sceGxmDisplayQueueFinish();
    if (visible_) {
        // Stop scan-out before freeing the final displayed allocation (7.3).
        (void)sceDisplaySetFrameBuf(nullptr, SCE_DISPLAY_SETBUF_NEXTFRAME);
        (void)sceDisplayWaitSetFrameBuf();
    }
    if (patcher_) {
        if (vertex_) (void)sceGxmShaderPatcherReleaseVertexProgram(patcher_, vertex_);
        if (fragment_) (void)sceGxmShaderPatcherReleaseFragmentProgram(patcher_, fragment_);
        if (vertex_id_) (void)sceGxmShaderPatcherUnregisterProgram(patcher_, vertex_id_);
        if (fragment_id_) (void)sceGxmShaderPatcherUnregisterProgram(patcher_, fragment_id_);
    }
    if (target_) (void)sceGxmDestroyRenderTarget(target_);
    for (auto*& sync : sync_) { if (sync) (void)sceGxmSyncObjectDestroy(sync); sync = nullptr; }
    for (auto& buffer : buffers_) buffer.reset();
    geometry_.reset();
    patcher_ = nullptr; vertex_ = nullptr; fragment_ = nullptr; vertex_id_ = fragment_id_ = nullptr;
    target_ = nullptr; queued_ = visible_ = false;
}
} // namespace rhi::gxm
