#include "targets.h"

#include <algorithm>
#include <cstring>

#include "msaa.h"

namespace jet2gxm {

namespace {
constexpr uint32_t kTileSize = 32;   // SCE_GXM_TILE_SIZEX and _SIZEY
uint32_t align_up(uint32_t value, uint32_t alignment) { return (value + alignment - 1) / alignment * alignment; }
}  // namespace

ColourLayout colour_layout(uint32_t width, uint32_t height) {
    ColourLayout layout;
    layout.width = width;
    layout.height = height;
    layout.stride_pixels = align_up(width, 8);
    layout.bytes = align_up(layout.stride_pixels * height * 4, kTargetAlignment);
    return layout;
}

DepthLayout depth_layout(uint32_t width, uint32_t height, uint32_t samples) {
    DepthLayout layout;
    layout.width = width;
    layout.height = height;
    layout.stride_samples = align_up(width, kTileSize) * (samples == 4 ? 2 : 1);
    layout.rows = align_up(height, kTileSize) * (samples >= 2 ? 2 : 1);
    // 4 bytes of depth a sample, then 1 byte of stencil. The depth plane is a multiple of 4096 bytes, so the stencil
    // plane is 16-byte aligned (SCE_GXM_DEPTHSTENCIL_SURFACE_ALIGNMENT).
    layout.stencil_offset = layout.stride_samples * layout.rows * 4;
    layout.bytes = align_up(layout.stencil_offset + layout.stride_samples * layout.rows, kTargetAlignment);
    return layout;
}

Target* TargetPool::create(const gpu::TextureDesc& desc, std::string& err) {
    const std::string size = std::to_string(desc.width) + "x" + std::to_string(desc.height);
    if (!desc.target || desc.kind != gpu::KIND_2D) {
        err = "target " + size + ": only 2D render targets and depth buffers";
        return nullptr;
    }
    if (desc.format == gpu::FORMAT_FLOAT16 || desc.format == gpu::FORMAT_HDR10) {
        err = "target " + size + ": HDR formats are not supported on the Vita (HDR is off)";
        return nullptr;
    }
    if (desc.format != gpu::FORMAT_BGRA8 && desc.format != gpu::FORMAT_DEPTH) {
        err = "target " + size + ": a render target is BGRA8 or a depth buffer";
        return nullptr;
    }
    if (desc.width == 0 || desc.height == 0 || desc.width > kMaxTargetSize || desc.height > kMaxTargetSize) {
        err = "target " + size + ": sizes are 1..4096";
        return nullptr;
    }

    auto target = std::make_unique<Target>();
    target->width = desc.width;
    target->height = desc.height;
    uint32_t bytes = 0;
    if (desc.format == gpu::FORMAT_DEPTH) {
        target->kind = TargetKind::Depth;
        target->depth = depth_layout(desc.width, desc.height);
        target->samples = samples_possible(desc.samples);
        if (target->samples > 1) target->depth_msaa = depth_layout(desc.width, desc.height, target->samples);
        bytes = std::max(target->depth.bytes, target->depth_msaa.bytes);
    } else {
        target->colour = colour_layout(desc.width, desc.height);
        bytes = target->colour.bytes;
    }
    if (!arena_.allocate(bytes, target->memory, err)) return nullptr;
    targets_.push_back(std::move(target));
    return targets_.back().get();
}

void TargetPool::note_use(Target& target, uint32_t serial) {
    if (!target.used || serial_after(serial, target.last_use)) target.last_use = serial;
    target.used = true;
}

void TargetPool::release(Target* target) {
    if (target == nullptr || target->released) return;
    target->released = true;
    releasing_.push_back(target);
}

void TargetPool::retire(uint32_t completed_serial) {
    for (size_t i = 0; i < releasing_.size();) {
        Target* target = releasing_[i];
        if (target->used && !serial_reached(completed_serial, target->last_use)) {
            ++i;
            continue;
        }
        arena_.release_now(target->memory);
        releasing_.erase(releasing_.begin() + i);
        targets_.erase(std::find_if(targets_.begin(), targets_.end(),
                                    [&](const std::unique_ptr<Target>& t) { return t.get() == target; }));
    }
    arena_.retire(completed_serial);
}

void read_colour(const ColourLayout& layout, const uint8_t* surface, std::vector<uint8_t>& out) {
    const size_t row = size_t(layout.width) * 4;
    out.resize(row * layout.height);
    for (uint32_t y = 0; y < layout.height; ++y)
        std::memcpy(&out[y * row], surface + size_t(y) * layout.stride_pixels * 4, row);
}

}  // namespace jet2gxm
