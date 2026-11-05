#include "surfaces.h"

#include <xkrnl/functions.h>
#include <xkrnl/log.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "device.h"
#include "formats.h"
#include "guest_ptr.h"
#include "texture_cache.h"

namespace xd3d8::detail {
namespace {

constexpr DWORD kPageReadWrite = 0x04;            // PAGE_READWRITE
constexpr DWORD kSurfaceAlignment = 0x1000;
constexpr DWORD kHighestAddress = 0x7FFFFFFF;     // any guest address below 2 GB

DWORD round_up(DWORD value, DWORD multiple) {
    return (value + multiple - 1) / multiple * multiple;
}

}  // namespace

D3DSurface* create_linear_surface(UINT width, UINT height, DWORD format_code, DWORD extra_common) {
    const FormatInfo info = format_info(format_code);
    if (!info.known || width == 0 || height == 0 || width > 4096 || height > 4096) {
        std::fprintf(stderr, "xd3d8: cannot create a %ux%u surface of format 0x%02X\n", width, height, format_code);
        std::abort();
    }
    const DWORD pitch = round_up(width * info.bits_per_pixel / 8, 64);
    void* data = contiguous_alloc(pitch * height, kHighestAddress, kSurfaceAlignment, kPageReadWrite);
    auto* surface = static_cast<D3DSurface*>(pool_alloc(sizeof(D3DSurface)));
    if (!data || !surface) {
        std::fprintf(stderr, "xd3d8: out of memory for a %ux%u surface\n", width, height);
        std::abort();
    }
    std::memset(data, 0, pitch * height);
    std::memset(surface, 0, sizeof *surface);
    surface->Common = kCommonTypeSurface | kCommonD3DCreated | kCommonSurfaceOwnsMemory | extra_common;
    surface->Data = guest_address(data);
    surface->Format = make_format(format_code, 2, 1, 0, 0, 0);
    surface->Size = make_size(width, height, pitch);
    return surface;
}

void surface_extent(const D3DSurface& s, DWORD& width, DWORD& height) {
    if (s.Size != 0) {
        width = size_width(s.Size);
        height = size_height(s.Size);
    } else {
        width = 1u << format_log2_width(s.Format);
        height = 1u << format_log2_height(s.Format);
    }
}

void destroy_resource(D3DResource* resource) {
    const DWORD common = resource->Common;
    // Every destroy comes through here (D3DResource_Release, and drop_internal_ref when a stage lets go of a released
    // texture), so this is where a bound texture's rhi texture is destroyed (spec M3b §4.6).
    if (common_type(common) == kCommonTypeTexture) forget_texture(resource);
    const bool created = (common & kCommonD3DCreated) != 0;
    const bool surface_level =
        common_type(common) == kCommonTypeSurface && reinterpret_cast<D3DSurface*>(resource)->Parent != 0;
    if (created && !surface_level && resource->Data != 0) {
        // Spec M8-D3: the render targets on this memory go with it (a surface level's memory is its texture's, so
        // only the owner's destroy frees it).
        forget_render_targets(resource->Data);
        // Spec M18-D4.11: draws may name a vertex buffer's memory in place; they stop before it is freed.
        if (Device* d = current_device()) prepare_buffer_write(*d, resource->Data, true);
        xkrnl::MmFreeContiguousMemory(resource->Data);
    }
    if (created) pool_free(resource);
}

}  // namespace xd3d8::detail

namespace xd3d8::detail {

namespace {

// A surface level's Parent is the texture it points into (notes §C). The level's internal reference also pins that
// texture, so a bound level keeps its texture's memory alive after the game releases both.
D3DResource* surface_parent(D3DResource* resource) {
    if (common_type(resource->Common) != kCommonTypeSurface) return nullptr;
    return guest_ptr<D3DResource>(reinterpret_cast<D3DSurface*>(resource)->Parent);
}

}  // namespace

// FUN_00192910: on a surface's 0 -> 1 transition of the internal count, the Parent gets one too.
void add_internal_ref(D3DResource* resource) {
    if (common_internal_refs(resource->Common) == 0) {
        if (D3DResource* parent = surface_parent(resource)) parent->Common += kCommonInternalRefOne;
    }
    resource->Common += kCommonInternalRefOne;
}

// Whether drop_internal_ref(resource) would destroy something: the resource, or the parent texture of a surface level
// (spec M26-D4: such a drop makes its call a sync call). The same tests drop_internal_ref makes, in its order.
bool drop_destroys(const D3DResource* resource) {
    if (common_internal_refs(resource->Common) != 1) return false;
    if (D3DResource* parent = surface_parent(const_cast<D3DResource*>(resource))) {
        const DWORD after = parent->Common - kCommonInternalRefOne;
        if ((after & (kCommonInternalRefMask | kCommonRefCountMask)) == 0) return true;
    }
    return common_refcount(resource->Common) == 0 && (resource->Common & kCommonD3DCreated) != 0;
}

// FUN_00192A10: on the 1 -> 0 transition the Parent loses its internal reference and is destroyed when nothing holds it
// ((Common & 0x78FFFF) == 0); then the resource itself is destroyed if the game holds no reference, else it just loses
// the count.
void drop_internal_ref(D3DResource* resource) {
    if (common_internal_refs(resource->Common) == 0) {
        xkrnl::warn_once("drop_internal_ref", resource->Common, "dropped an internal reference that was not held");
        return;
    }
    if (common_internal_refs(resource->Common) == 1) {
        if (D3DResource* parent = surface_parent(resource)) {
            parent->Common -= kCommonInternalRefOne;
            if ((parent->Common & (kCommonInternalRefMask | kCommonRefCountMask)) == 0) destroy_resource(parent);
        }
        // A header the game built itself is not freed by destroy_resource (it is the game's), so it still has to lose
        // the count; otherwise a later AddRef would find a stale internal reference.
        if (common_refcount(resource->Common) == 0 && (resource->Common & kCommonD3DCreated) != 0) {
            destroy_resource(resource);
            return;
        }
    }
    resource->Common -= kCommonInternalRefOne;
}

}  // namespace xd3d8::detail
