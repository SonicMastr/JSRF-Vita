#include "target_surfaces_vita.h"
#include <algorithm>
#include <unordered_set>

namespace rhi::gxm {
TargetSurfaces::Color* TargetSurfaces::color(TextureId id) {
    for (auto& entry : colors_) if (entry.id == id) return &entry;
    return nullptr;
}
TargetSurfaces::Depth* TargetSurfaces::depth(TextureId id) {
    for (auto& entry : depths_) if (entry.id == id) return &entry;
    return nullptr;
}
bool TargetSurfaces::admits(const TexturePlan& plan, std::string& err) const {
    std::unordered_set<TextureId> ids;
    for (const auto& entry : colors_) ids.insert(entry.id);
    for (const auto& pass : plan.passes) if (pass.color) ids.insert(pass.color->id);
    if (ids.size() <= kMaxTargetColors) return true;
    err = "GXM native color target object budget exhausted";
    return false;
}
PrepareResult TargetSurfaces::prepare(const TexturePlan& plan, const TextureMemory& memory, std::string& err) {
    if (!admits(plan, err)) return PrepareResult::BudgetExceeded;
    for (const auto& pass : plan.passes) {
        if (pass.color && !color(pass.color->id)) {
            const auto& image = *pass.color;
            colors_.push_back({image.id});
            auto& stored = colors_.back();
            SceGxmRenderTargetParams params{};
            params.width = static_cast<uint16_t>(image.desc.width);
            params.height = static_cast<uint16_t>(image.desc.height);
            // SDK render_target.h: one queued scene bounds firmware storage;
            // GXM blocks when reusing a busy target, rather than losing work.
            // Production queue-depth tuning remains a measured budget gate.
            params.scenesPerFrame = 1; params.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
            params.driverMemBlock = -1;
            if (!check(sceGxmCreateRenderTarget(&params, &stored.target), "create texture target", err) ||
                !check(sceGxmColorSurfaceInit(&stored.surface, SCE_GXM_COLOR_FORMAT_A8B8G8R8,
                    SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                    SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, image.desc.width, image.desc.height,
                    image.row_bytes / 4, memory.data(image)), "create target color surface", err))
                return PrepareResult::DriverFailure;
        }
        if (pass.depth && !depth(pass.depth->id)) {
            const auto& image = *pass.depth;
            depths_.push_back({image.id});
            auto& stored = depths_.back();
            if (!check(sceGxmDepthStencilSurfaceInit(&stored.surface, SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8,
                SCE_GXM_DEPTH_STENCIL_SURFACE_LINEAR, image.row_bytes / 4, memory.data(image),
                static_cast<uint8_t*>(memory.data(image)) + image.stencil_offset), "create target depth surface", err))
                return PrepareResult::DriverFailure;
            sceGxmDepthStencilSurfaceSetBackgroundDepth(&stored.surface, 1);
            sceGxmDepthStencilSurfaceSetBackgroundStencil(&stored.surface, 0);
            sceGxmDepthStencilSurfaceSetForceStoreMode(&stored.surface, SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED);
        }
    }
    return PrepareResult::Ready;
}
void TargetSurfaces::retire(const TextureHeap& heap, uint64_t completed) {
    const auto retained = [&](TextureId id) {
        for (const auto& image : heap.image_records()) if (image.id == id)
            return image.current || image.last_fragment > completed;
        return false;
    };
    colors_.erase(std::remove_if(colors_.begin(), colors_.end(), [&](const Color& entry) {
        if (retained(entry.id)) return false;
        if (entry.target) (void)sceGxmDestroyRenderTarget(entry.target);
        return true;
    }), colors_.end());
    depths_.erase(std::remove_if(depths_.begin(), depths_.end(), [&](const Depth& entry) {
        return !retained(entry.id);
    }), depths_.end());
}
TargetBinding TargetSurfaces::binding(const TexturePass& pass) {
    auto* c = color(pass.color->id);
    auto* d = pass.depth ? depth(pass.depth->id) : nullptr;
    return {c->target, &c->surface, d ? &d->surface : nullptr,
        &c->written, d ? &d->written : nullptr};
}
void TargetSurfaces::reset() {
    for (const auto& entry : colors_) if (entry.target) (void)sceGxmDestroyRenderTarget(entry.target);
    colors_.clear(); depths_.clear();
}
} // namespace rhi::gxm
