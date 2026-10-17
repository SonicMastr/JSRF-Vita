#include "gxm/m17/vita/render_targets_vita.h"

#include <cstdio>

#include "gxm/m17/slot_ring.h"
#include "gxm/m17/texture_layout.h"

namespace rhi::gxm::m17::vita {

namespace {

constexpr uint32_t kTileSize = SCE_GXM_TILE_SIZEX;   // 32 samples; also the tile height (SCE_GXM_TILE_SIZEY)

uint32_t round_up(uint32_t value, uint32_t granule) { return (value + granule - 1) / granule * granule; }

std::string code_text(int status) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08X", unsigned(status));
    return text;
}

// Wrap-safe "a is later than b" (slot_ring.h's convention).
bool serial_after(uint32_t a, uint32_t b) { return a != b && uint32_t(a - b) < 0x80000000u; }

std::string describe(const char* kind, TextureId id, uint32_t width, uint32_t height) {
    return std::string(kind) + " target " + std::to_string(id) + " (" + std::to_string(width) + "x" + std::to_string(height) + ")";
}

}  // namespace

ColorLayout color_target_layout(uint32_t width, uint32_t height) {
    ColorLayout layout;
    layout.stride_pixels = linear_target_stride(width);
    layout.bytes = round_up(layout.stride_pixels * height * 4, kTargetPoolGranule);
    return layout;
}

DepthLayout depth_target_layout(uint32_t width, uint32_t height) {
    DepthLayout layout;
    layout.stride_samples = round_up(width, kTileSize);
    const uint32_t rows = round_up(height, kTileSize);
    // 4 bytes of depth and 1 byte of stencil per sample, planes one after the other. The depth plane is a multiple of
    // 4096 bytes, so the stencil plane starts 16-byte aligned (SCE_GXM_DEPTHSTENCIL_SURFACE_ALIGNMENT).
    const uint32_t depth_plane = layout.stride_samples * rows * 4;
    layout.stencil_offset = depth_plane;
    layout.bytes = round_up(depth_plane + layout.stride_samples * rows, kTargetPoolGranule);
    return layout;
}

bool init_depth_surface(DepthSurface& surface, uint8_t* memory, uint32_t width, uint32_t height, std::string& err) {
    const DepthLayout layout = depth_target_layout(width, height);
    const int status = sceGxmDepthStencilSurfaceInit(&surface.surface, SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8,
                                                     SCE_GXM_DEPTH_STENCIL_SURFACE_LINEAR, layout.stride_samples, memory,
                                                     memory + layout.stencil_offset);
    if (status < 0) {
        err = "sceGxmDepthStencilSurfaceInit failed for " + std::to_string(width) + "x" + std::to_string(height) + ": " +
              code_text(status);
        return false;
    }
    sceGxmDepthStencilSurfaceSetBackgroundDepth(&surface.surface, 1.0f);
    sceGxmDepthStencilSurfaceSetBackgroundStencil(&surface.surface, 0);
    sceGxmDepthStencilSurfaceSetForceLoadMode(&surface.surface, SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED);
    sceGxmDepthStencilSurfaceSetForceStoreMode(&surface.surface, SCE_GXM_DEPTH_STENCIL_FORCE_STORE_DISABLED);
    return true;
}

TargetSurfaces::TargetSurfaces(Device& device, NotificationSource& notifications, LogFn log)
    : device_(device), notifications_(notifications), log_(std::move(log)), extents_(device.target_pool.bytes) {}

bool TargetSurfaces::pool_ready(std::string& err) const {
    if (device_.target_pool.base != nullptr && device_.target_pool.bytes != 0) return true;
    err = "render target pool: Device::target_pool is not allocated";
    return false;
}

uint32_t TargetSurfaces::parked_bytes() const {
    uint32_t total = 0;
    for (const Parked& parked : parked_) total += parked.bytes;
    return total;
}

void TargetSurfaces::retire_up_to(uint32_t notified) {
    for (size_t i = 0; i < parked_.size();) {
        if (serial_pending(notified, parked_[i].serial)) {
            ++i;
            continue;
        }
        extents_.release(parked_[i].offset, parked_[i].bytes);
        parked_[i] = parked_.back();
        parked_.pop_back();
    }
}

void TargetSurfaces::retire() { retire_up_to(notifications_.current()); }

// Spec M17-D3, D5 and the plan's "No hidden waits": retire what the notification word has reached, wait ONCE for the
// newest submitted scene, retry once, then fail with the pool and the bytes. The wait names Device::serials.submitted and
// nothing older: sceGxmNotificationWait completes only when the word equals the value (gxm/init.h, spec M17-D2), and the
// word cannot pass the newest serial while this thread, the only one that submits scenes, waits. A scene still being
// built has no sceGxmEndScene yet, so extents parked behind it are not waited for.
std::optional<uint32_t> TargetSurfaces::place(uint32_t bytes, const std::string& what, std::string& err) {
    if (const auto offset = extents_.allocate(bytes)) return offset;
    retire_up_to(notifications_.current());
    if (const auto offset = extents_.allocate(bytes)) return offset;

    bool any_submitted = false;
    uint32_t unsubmitted_bytes = 0;
    for (const Parked& parked : parked_) {
        if (int32_t(device_.serials.submitted - parked.serial) >= 0) any_submitted = true;
        else unsubmitted_bytes += parked.bytes;
    }
    if (any_submitted) {
        notifications_.wait(device_.serials.submitted);
        retire_up_to(notifications_.current());
        if (const auto offset = extents_.allocate(bytes)) return offset;
    }
    err = "render target pool: no room for " + std::to_string(bytes) + " bytes for " + what + ": " +
          std::to_string(extents_.free_bytes()) + " bytes free in " + std::to_string(extents_.extent_count()) +
          " extents, largest " + std::to_string(extents_.largest_free()) + "; " + std::to_string(parked_bytes()) +
          " bytes parked behind scenes the GPU has not finished (" + std::to_string(unsubmitted_bytes) +
          " not yet submitted); pool " + std::to_string(extents_.total_bytes()) + " bytes";
    return std::nullopt;
}

void TargetSurfaces::release(uint32_t offset, uint32_t bytes, bool used, uint32_t last_use) {
    if (used && serial_pending(notifications_.current(), last_use)) {
        parked_.push_back(Parked{offset, bytes, last_use});
        return;
    }
    extents_.release(offset, bytes);
}

bool TargetSurfaces::create_color(TextureId id, uint32_t width, uint32_t height, std::string& err) {
    const std::string what = describe("colour", id, width, height);
    if (id == 0 || colors_.count(id) != 0 || depths_.count(id) != 0) {
        err = what + ": texture id " + std::to_string(id) + " is zero or already a target";
        return false;
    }
    if (width < 1 || height < 1 || width > kMaxTargetExtent || height > kMaxTargetExtent) {
        err = what + ": the width and height must be 1.." + std::to_string(kMaxTargetExtent);
        return false;
    }
    if (!pool_ready(err)) return false;
    // The render target of this size (M17-D3): created here, once, outside the per-draw path.
    if (!create_target_size(device_, width, height, kLateSizeScenesPerFrame, log_, err)) return false;

    const ColorLayout layout = color_target_layout(width, height);
    const auto offset = place(layout.bytes, what, err);
    if (!offset) return false;

    ColorTarget target;
    target.width = width;
    target.height = height;
    target.stride_pixels = layout.stride_pixels;
    target.offset = *offset;
    target.bytes = layout.bytes;
    target.pixels = static_cast<uint8_t*>(device_.target_pool.base) + *offset;
    // A linear RGBA8 surface; the same memory is the sampling storage of a later pass (spec M17-D7). The output register
    // size is 32 bits for the UCHAR4 output of the fragment programs.
    const int status = sceGxmColorSurfaceInit(&target.surface, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
                                              SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, width, height,
                                              layout.stride_pixels, target.pixels);
    if (status < 0) {
        extents_.release(*offset, layout.bytes);
        err = what + ": sceGxmColorSurfaceInit failed: " + code_text(status);
        return false;
    }
    colors_.emplace(id, target);
    return true;
}

bool TargetSurfaces::create_depth(TextureId id, uint32_t width, uint32_t height, std::string& err) {
    const std::string what = describe("depth", id, width, height);
    if (id == 0 || colors_.count(id) != 0 || depths_.count(id) != 0) {
        err = what + ": texture id " + std::to_string(id) + " is zero or already a target";
        return false;
    }
    if (width < 1 || height < 1 || width > kMaxTargetExtent || height > kMaxTargetExtent) {
        err = what + ": the width and height must be 1.." + std::to_string(kMaxTargetExtent);
        return false;
    }
    if (!pool_ready(err)) return false;

    const DepthLayout layout = depth_target_layout(width, height);
    const auto offset = place(layout.bytes, what, err);
    if (!offset) return false;

    DepthTarget target;
    target.width = width;
    target.height = height;
    target.offset = *offset;
    target.bytes = layout.bytes;
    uint8_t* memory = static_cast<uint8_t*>(device_.target_pool.base) + *offset;
    if (!init_depth_surface(target.depth, memory, width, height, err)) {
        extents_.release(*offset, layout.bytes);
        err = what + ": " + err;
        return false;
    }
    // The pool is mapped once by Task 26; this surface owns no memblock of its own.
    target.depth.memory.base = memory;
    target.depth.memory.bytes = layout.bytes;
    depths_.emplace(id, target);
    return true;
}

bool TargetSurfaces::destroy(TextureId id, std::string& err) {
    const auto color_it = colors_.find(id);
    if (color_it != colors_.end()) {
        const ColorTarget& target = color_it->second;
        release(target.offset, target.bytes, target.used, target.last_use);
        colors_.erase(color_it);
        return true;
    }
    const auto depth_it = depths_.find(id);
    if (depth_it != depths_.end()) {
        const DepthTarget& target = depth_it->second;
        release(target.offset, target.bytes, target.used, target.last_use);
        depths_.erase(depth_it);
        return true;
    }
    err = "texture " + std::to_string(id) + " is not a render target";
    return false;
}

ColorTarget* TargetSurfaces::color(TextureId id) {
    const auto it = colors_.find(id);
    return it == colors_.end() ? nullptr : &it->second;
}
DepthTarget* TargetSurfaces::depth(TextureId id) {
    const auto it = depths_.find(id);
    return it == depths_.end() ? nullptr : &it->second;
}
const ColorTarget* TargetSurfaces::color(TextureId id) const {
    const auto it = colors_.find(id);
    return it == colors_.end() ? nullptr : &it->second;
}
const DepthTarget* TargetSurfaces::depth(TextureId id) const {
    const auto it = depths_.find(id);
    return it == depths_.end() ? nullptr : &it->second;
}

DepthSurface* TargetSurfaces::scratch_depth(size_t size_index, std::string& err) {
    if (size_index >= device_.sizes.size()) {
        err = "scratch depth: no render target size " + std::to_string(size_index);
        return nullptr;
    }
    TargetSize& size = device_.sizes[size_index];
    if (size.scratch_depth.memory.base != nullptr) return &size.scratch_depth;
    if (!pool_ready(err)) return nullptr;

    // Created on first need (spec M17-D4a): one per size, shared by the depth-less targets of that size, for the life of
    // the device.
    const std::string what = "the scratch depth of " + std::to_string(size.width) + "x" + std::to_string(size.height);
    const DepthLayout layout = depth_target_layout(size.width, size.height);
    const auto offset = place(layout.bytes, what, err);
    if (!offset) return nullptr;
    uint8_t* memory = static_cast<uint8_t*>(device_.target_pool.base) + *offset;
    if (!init_depth_surface(size.scratch_depth, memory, size.width, size.height, err)) {
        extents_.release(*offset, layout.bytes);
        err = what + ": " + err;
        return nullptr;
    }
    size.scratch_depth.memory.base = memory;
    size.scratch_depth.memory.bytes = layout.bytes;
    size.scratch_depth.written = false;
    size.scratch_depth.stored = false;
    return &size.scratch_depth;
}

void TargetSurfaces::note_use(TextureId id, uint32_t serial) {
    if (ColorTarget* color_target = color(id)) {
        if (!color_target->used || serial_after(serial, color_target->last_use)) color_target->last_use = serial;
        color_target->used = true;
    } else if (DepthTarget* depth_target = depth(id)) {
        if (!depth_target->used || serial_after(serial, depth_target->last_use)) depth_target->last_use = serial;
        depth_target->used = true;
    }
}

}  // namespace rhi::gxm::m17::vita
