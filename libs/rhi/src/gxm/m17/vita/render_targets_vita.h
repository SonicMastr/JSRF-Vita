#pragma once
// The RHI target surfaces on the device (spec M8-D3, M17-D3, D4a, D7; plan Task 29). Vita only.
//
// A colour target texture (TextureUsage::ColorTarget) is an RGBA8 LINEAR surface that later passes sample in place, and a
// depth target texture (TextureUsage::DepthTarget) is a DF32_S8 surface; both are keyed by their RHI texture id, as in
// the GLES2 backend (gles2/texture_store.h). A colour target with no depth texture draws on the scratch depth of its size
// (TargetSize::scratch_depth), created on first need.
//
// Memory. All of it is sub-allocated from Device::target_pool (CDRAM, mapped READ|WRITE once by Task 26) with the
// texture arena's ExtentAllocator, so nothing here allocates GPU memory of its own and a destroyed target's bytes are
// reusable. A destroyed target is not freed while a scene the GPU has not finished may still draw into it or sample it:
// its extent is parked until the fragment notification reaches the last scene that used it (wrap-safe, slot_ring.h
// serial_pending). Scratch depth surfaces live as long as the device. An allocation that does not fit retires what the
// word has reached, waits ONCE for the newest submitted scene (the only serial a wait may name, M17-D2), retries, and
// then fails naming the pool and the bytes (plan Global Constraints, "No hidden waits").
#include <psp2/gxm.h>

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <rhi/rhi.h>

#include "gxm/m17/texture_arena.h"
#include "gxm/m17/vita/device.h"
#include "gxm/m17/vita/target_sizes.h"

namespace rhi::gxm::m17::vita {

// Memory in the target pool is handed out in 256-byte units: more than the SDK's 16-byte alignment of depth and stencil
// data (SCE_GXM_DEPTHSTENCIL_SURFACE_ALIGNMENT) and the same unit as the display buffers (spec M17-D3).
constexpr uint32_t kTargetPoolGranule = 256;

// A linear RGBA8 colour surface: its row stride in pixels (the width rounded up to 8, which is also the stride
// sceGxmTextureInitLinear assumes when the surface is sampled, texture_layout.h linear_target_stride) and the bytes it
// takes, rounded to the pool granule.
struct ColorLayout {
    uint32_t stride_pixels = 0;
    uint32_t bytes = 0;
};
ColorLayout color_target_layout(uint32_t width, uint32_t height);

// A DF32_S8 surface: a 32-bit depth plane and an 8-bit stencil plane. The stride is a multiple of SCE_GXM_TILE_SIZEX (32)
// samples (sceGxmDepthStencilSurfaceInit, surface.h), and the rows are rounded up to whole tiles so that a partial render
// of a border tile stays inside the allocation (M16-D8, notes/2026-10-10-m16-gxm-targets.md). The stencil plane follows
// the depth plane; both are 16-byte aligned. 640x480 gives 1,228,800 + 307,200 bytes, the spec's 1,536,000.
struct DepthLayout {
    uint32_t stride_samples = 0;
    uint32_t stencil_offset = 0;   // from the start of the allocation
    uint32_t bytes = 0;            // the whole allocation, rounded to the pool granule
};
DepthLayout depth_target_layout(uint32_t width, uint32_t height);

// Initializes `surface.surface` as a LINEAR DF32_S8 surface over `memory`: a depth plane and, after it, the stencil plane
// of depth_target_layout(width, height). Background depth 1, stencil 0, force load and store off: the scenes set all four
// every time (scene_vita.cpp). `surface.memory` and the flags are the caller's.
bool init_depth_surface(DepthSurface& surface, uint8_t* memory, uint32_t width, uint32_t height, std::string& err);

struct ColorTarget {
    uint32_t width = 0, height = 0;
    uint32_t stride_pixels = 0;
    uint32_t offset = 0, bytes = 0;      // in Device::target_pool
    uint8_t* pixels = nullptr;           // the pool base + offset; also the sampling storage (M17-D7)
    SceGxmColorSurface surface{};
    bool written = false;                // a scene has begun on it: its first-use clear has been issued
    bool used = false;
    uint32_t last_use = 0;               // the newest scene that draws into it or samples it
};

struct DepthTarget {
    uint32_t width = 0, height = 0;
    uint32_t offset = 0, bytes = 0;
    DepthSurface depth;                  // surface, written (first use handled) and stored (a scene stored it)
    bool used = false;
    uint32_t last_use = 0;
};

class TargetSurfaces {
public:
    // `notifications` reads the fragment notification word and waits for the newest submitted scene
    // (GxmNotifications, texture_arena_vita.h). Everything lives for the life of the device; the pool is the one in
    // `device` and is not touched before the first create.
    TargetSurfaces(Device& device, NotificationSource& notifications, LogFn log = log_to_stderr);

    // CreateTexture of a ColorTarget / DepthTarget. The first call for a size also creates that size's render target
    // (create_target_size) when it does not exist yet. A duplicate id is an error. Nothing changes on failure.
    bool create_color(TextureId id, uint32_t width, uint32_t height, std::string& err);
    bool create_depth(TextureId id, uint32_t width, uint32_t height, std::string& err);
    // DestroyTexture of either kind. False for an id that is not a target here.
    bool destroy(TextureId id, std::string& err);

    ColorTarget* color(TextureId id);
    DepthTarget* depth(TextureId id);
    const ColorTarget* color(TextureId id) const;
    const DepthTarget* depth(TextureId id) const;

    // The scratch depth surface of device.sizes[size_index], created on first need.
    DepthSurface* scratch_depth(size_t size_index, std::string& err);

    // A scene that will end with `serial` draws into or samples this target (spec M17-D2: the serial is
    // Device::serials.next while the scene is open). Unknown ids are ignored: the back buffer (0) and textures that are
    // not targets.
    void note_use(TextureId id, uint32_t serial);
    // Frees the parked extents whose scenes the notification word has reached. The renderer calls it once per frame.
    void retire();

    uint32_t free_bytes() const { return extents_.free_bytes(); }
    uint32_t parked_bytes() const;
    size_t color_count() const { return colors_.size(); }
    size_t depth_count() const { return depths_.size(); }

private:
    struct Parked {
        uint32_t offset = 0, bytes = 0;
        uint32_t serial = 0;
    };

    std::optional<uint32_t> place(uint32_t bytes, const std::string& what, std::string& err);
    void retire_up_to(uint32_t notified);
    void release(uint32_t offset, uint32_t bytes, bool used, uint32_t last_use);
    bool pool_ready(std::string& err) const;

    Device& device_;
    NotificationSource& notifications_;
    LogFn log_;
    ExtentAllocator extents_;
    std::unordered_map<TextureId, ColorTarget> colors_;
    std::unordered_map<TextureId, DepthTarget> depths_;
    std::vector<Parked> parked_;
};

}  // namespace rhi::gxm::m17::vita
