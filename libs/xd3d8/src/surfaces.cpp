#include "surfaces.h"

#include <xkrnl/functions.h>
#include <xkrnl/log.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "formats.h"
#include "guest_ptr.h"

namespace xd3d8::detail {
namespace {

constexpr DWORD kPageReadWrite = 0x04;            // PAGE_READWRITE
constexpr DWORD kSurfaceAlignment = 0x1000;
constexpr DWORD kHighestAddress = 0x7FFFFFFF;     // anywhere below 2 GB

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
    void* data = xkrnl::MmAllocateContiguousMemoryEx(pitch * height, 0, kHighestAddress, kSurfaceAlignment,
                                                     kPageReadWrite);
    auto* surface = static_cast<D3DSurface*>(xkrnl::ExAllocatePool(sizeof(D3DSurface)));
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

void destroy_resource(D3DResource* resource) {
    const DWORD common = resource->Common;
    const bool created = (common & kCommonD3DCreated) != 0;
    const bool surface_level =
        common_type(common) == kCommonTypeSurface && reinterpret_cast<D3DSurface*>(resource)->Parent != 0;
    if (created && !surface_level && resource->Data != 0) xkrnl::MmFreeContiguousMemory(guest_ptr<void>(resource->Data));
    if (created) xkrnl::ExFreePool(resource);
}

}  // namespace xd3d8::detail

namespace xd3d8::detail {

void add_internal_ref(D3DResource* resource) {
    resource->Common += kCommonInternalRefOne;
}

void drop_internal_ref(D3DResource* resource) {
    if (common_internal_refs(resource->Common) == 0) {
        xkrnl::warn_once("drop_internal_ref", resource->Common, "dropped an internal reference that was not held");
        return;
    }
    resource->Common -= kCommonInternalRefOne;
    if ((resource->Common & (kCommonInternalRefMask | kCommonRefCountMask)) == 0) destroy_resource(resource);
}

}  // namespace xd3d8::detail
