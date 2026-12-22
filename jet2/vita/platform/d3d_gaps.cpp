// The Direct3D calls the game makes that libs/xd3d8 does not define under the game's name. In the hybrid port these ran
// as the original Xbox code (symbols/redirect_overrides.csv, redirect=no): pure CPU code. Here each follows the
// decompilation's XDK/D3D function, cited by its XBE address.
#include <cstdint>
#include <cstring>

#include <xd3d8/xd3d8.h>
#include <xkrnl/functions.h>
#include <xmem/guest.h>

#include "d3d_globals.h"

extern "C" __attribute__((noreturn)) void jet2_unimplemented(const char *name);

namespace {

using xd3d8::DWORD;
using xd3d8::HRESULT;
using xd3d8::UINT;

constexpr HRESULT kInvalidDevice = static_cast<HRESULT>(0x8876086B);   // D3DERR_INVALIDDEVICE
constexpr HRESULT kNotAvailable = static_cast<HRESULT>(0x8876086A);    // D3DERR_NOTAVAILABLE
constexpr DWORD kDeviceTypeHal = 1;                                   // D3DDEVTYPE_HAL

// ---- D3DResource_GetType's extra kinds (XDK/D3D/resource.cpp) ----
constexpr DWORD kCommonTypeFixup = 0x00060000;
constexpr DWORD kTypePushBuffer = 8;
constexpr DWORD kTypePalette = 9;
constexpr DWORD kTypeFixup = 10;

// ---- The display (XDK/D3D/mpmode.cpp) ----
struct DisplayMode {
    uint32_t av_info;
    uint16_t width;
    uint16_t height;
};

constexpr uint32_t kAvPackMask = 0x000000ff;
constexpr uint32_t kAvPackHdtv = 0x00000004;
constexpr uint32_t kAvStandardMask = 0x0000ff00;
constexpr uint32_t kAvStandardNtscM = 0x00000100;
constexpr uint32_t kAvHdtvModeMask = 0x000e0000;
constexpr uint32_t kAvRefreshMask = 0x00c00000;
constexpr uint32_t kAvRefresh60Hz = 0x00400000;
constexpr uint32_t kAvWidescreen = 0x00010000;
constexpr uint32_t kAvHdtv720p = 0x00020000;
constexpr uint32_t kAvHdtv1080i = 0x00040000;
constexpr uint32_t kAvInterlaced = 0x00200000;
constexpr uint32_t kAvField = 0x01000000;
constexpr uint32_t kAvPixelAspect10x11 = 0x02000000;

// The part of D3D::g_DisplayModes (0x0019A728) for the console libs/xkrnl reports (NTSC-M, HDTV pack): its rows 4-24,
// every row of AV pack 4 after the first NTSC-M row. The fourth column (the hardware mode) is SetVideoMode's only.
constexpr DisplayMode kHdtvNtscModes[] = {
    {0x00480104, 640, 480},  {0x00490104, 640, 480},  {0x00480104, 720, 480},  {0x00490104, 720, 480},
    {0x02480104, 640, 480},  {0x02490104, 640, 480},  {0x00430104, 1280, 720}, {0x00600104, 640, 480},
    {0x00610104, 640, 480},  {0x00600104, 720, 480},  {0x00610104, 720, 480},  {0x01400104, 640, 240},
    {0x01410104, 640, 240},  {0x01400104, 720, 240},  {0x01410104, 720, 240},  {0x02600104, 640, 480},
    {0x02610104, 640, 480},  {0x03400104, 640, 240},  {0x03410104, 640, 240},  {0x00650104, 1920, 1080},
    {0x01450104, 1920, 540},
};

// CMiniport::GetDisplayCapabilities (0x001935C0).
uint32_t display_capabilities() {
    constexpr uint32_t kQueryAvCapabilities = 6;   // AV_QUERY_AV_CAPABILITIES
    uint32_t capabilities = 0;
    xkrnl::AvSendTVEncoderOption(0, kQueryAvCapabilities, 0, xmem::GuestPtr<uint32_t>::from(&capabilities));
    return capabilities;
}

// GetTableForCurrentAvInfo (0x001935DF) picks a section of the table; only this console's section is kept here.
void require_this_console(uint32_t system) {
    if ((system & kAvStandardMask) != kAvStandardNtscM || (system & kAvPackMask) != kAvPackHdtv) {
        jet2_unimplemented("the display mode table of another AV pack or video standard");
    }
}

// The filter of Direct3D_GetAdapterModeCount and Direct3D_EnumAdapterModes (0x00199830, 0x001998D0): whether the
// attached pack and display accept `mode`.
bool is_accepted(const DisplayMode &mode, uint32_t system) {
    const bool is_hd_pack = (system & kAvPackMask) == kAvPackHdtv;
    const bool is_hd_mode = (mode.av_info & (kAvHdtv720p | kAvHdtv1080i)) != 0;
    if ((!is_hd_pack || !is_hd_mode) && (mode.av_info & kAvWidescreen) && !(system & kAvWidescreen)) {
        return false;
    }
    if (!(mode.av_info & system & kAvRefreshMask)) {
        return false;
    }
    if (is_hd_pack && !(mode.av_info & system & kAvHdtvModeMask) && (mode.av_info & kAvHdtvModeMask) != 0) {
        return false;
    }
    return true;
}

// CMiniport::GetPresentFlagsFromAvInfo (0x00193580), with the D3DPRESENTFLAG_* values.
DWORD present_flags(uint32_t av_info) {
    DWORD flags = 0;
    if (av_info & kAvWidescreen) flags |= 0x10;
    if (av_info & kAvInterlaced) {
        flags |= 0x20;
    } else if (av_info & kAvField) {
        flags |= 0x20 | 0x80;   // field implies interlaced
    } else {
        flags |= 0x40;          // progressive
    }
    if (av_info & kAvPixelAspect10x11) flags |= 0x100;
    return flags;
}

// ---- What the hardware can do with a D3DFORMAT: D3D::g_TextureFormat (0x0019A058) ----
// Formats past 0x41 are past the table; the original reads the next data there, here they have no abilities.
bool is_render_target(DWORD format) {
    switch (format) {
        case 0x03: case 0x05: case 0x06: case 0x07: case 0x11: case 0x12: case 0x13: case 0x17: case 0x1C: case 0x1E:
            return true;
        default:
            return false;
    }
}

bool is_depth_buffer(DWORD format) {
    return format >= 0x2A && format <= 0x31;
}

// Whether the table gives the format a size (BitsPerPixelOfD3DFORMAT is not 0): every format it knows.
bool is_known_format(DWORD format) {
    switch (format) {
        case 0x08: case 0x09: case 0x0A: case 0x0D: case 0x14: case 0x15: case 0x18: case 0x21: case 0x22: case 0x23:
        case 0x26: case 0x34: case 0x36:
            return false;
        default:
            return format <= 0x41;
    }
}

// The checks every adapter query starts with (0x00199A30, 0x00199A60, 0x00199AE0).
HRESULT check_adapter(UINT adapter, DWORD device_type) {
    if (adapter != 0) return xd3d8::kInvalidCall;
    if (device_type != kDeviceTypeHal) return kInvalidDevice;
    return xd3d8::kS_OK;
}

uint32_t float_bits(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

struct DisplayModeResult {   // D3DDISPLAYMODE (XDK/D3D/enum.cpp)
    UINT width;
    UINT height;
    UINT refresh_rate;
    DWORD flags;
    DWORD format;
};

}  // namespace

extern "C" {

// 0x00199820: the Direct3D object is not real; only a non-null value is needed.
DWORD Direct3DCreate8(DWORD) {
    return 1;
}

// 0x00199830
UINT Direct3D_GetAdapterModeCount(UINT) {
    const uint32_t system = display_capabilities();
    require_this_console(system);
    UINT count = 0;
    for (const DisplayMode &mode : kHdtvNtscModes) {
        if (is_accepted(mode, system)) count++;
    }
    return count * 4;   // four pixel formats per mode
}

// 0x001998D0
HRESULT Direct3D_EnumAdapterModes(UINT, UINT mode_number, DisplayModeResult *result) {
    constexpr DWORD kFormats[4] = {0x1E, 0x11, 0x1C, 0x12};   // LIN_X8R8G8B8, LIN_R5G6B5, LIN_X1R5G5B5, LIN_A8R8G8B8
    const DWORD format = kFormats[mode_number % 4];
    UINT remaining = mode_number / 4;
    const uint32_t system = display_capabilities();
    require_this_console(system);
    for (const DisplayMode &mode : kHdtvNtscModes) {
        if (!is_accepted(mode, system)) continue;
        if (remaining-- != 0) continue;
        result->width = mode.width;
        result->height = mode.height;
        result->refresh_rate = (mode.av_info & kAvRefresh60Hz) ? 60 : 50;
        result->flags = present_flags(mode.av_info);
        result->format = format;
        return xd3d8::kS_OK;
    }
    return xd3d8::kInvalidCall;
}

// 0x00199A30, through D3DDevice_GetDeviceCaps (0x0018CB40), which copies D3D::g_DeviceCaps (0x0022E480).
HRESULT Direct3D_GetDeviceCaps(UINT adapter, DWORD device_type, uint32_t *caps) {
    const HRESULT check = check_adapter(adapter, device_type);
    if (check != xd3d8::kS_OK) return check;
    // D3DCAPS8 is 0x35 dwords, in the XDK header's member order; the floats are stored as their bits.
    const uint32_t device_caps[0x35] = {
        kDeviceTypeHal, 0, 0x00020000, 0, 0,               // DeviceType, AdapterOrdinal, Caps, Caps2, Caps3
        0x80000003, 0, 0x007bbef0, 0x00000cf2,             // PresentationIntervals, Cursor, Dev, PrimitiveMisc
        0x00377101, 0x000000ff, 0x00001fff, 0x00001fff,    // Raster, ZCmp, SrcBlend, DestBlend
        0x000000ff, 0x00084208, 0x0007ec87, 0x1f030700,    // AlphaCmp, Shade, Texture, TextureFilter
        0x1f030700, 0, 0x00000017, 0,                      // CubeFilter, VolumeFilter, Address, VolumeAddress
        0x0000001f, 0x1000, 0x1000, 0,                     // LineCaps, MaxTextureWidth, Height, VolumeExtent
        0x00002000, 0, 2, float_bits(1.0e10f),             // MaxTextureRepeat, AspectRatio, Anisotropy, VertexW
        float_bits(-1.0e8f), float_bits(-1.0e8f),          // GuardBandLeft, Top
        float_bits(1.0e8f), float_bits(1.0e8f),            // GuardBandRight, Bottom
        0, 0x000000ff, 0x00080004, 0x00ffffff,             // ExtentsAdjust, Stencil, FVF, TextureOp
        8, 4, 0x000000bb, 8,                               // BlendStages, Textures, VertexProcessing, Lights
        0, 4, 0, float_bits(64.0f),                        // ClipPlanes, BlendMatrices, MatrixIndex, PointSize
        0xffff, 0xffff, 16, 0xff,                          // Primitives, VertexIndex, Streams, StreamStride
        0xffff0101, 0x60, 0xffff0101, float_bits(1.0f),    // VS version, VS constants, PS version, PS value
    };
    std::memcpy(caps, device_caps, sizeof device_caps);
    return xd3d8::kS_OK;
}

// 0x00199A60
HRESULT Direct3D_CheckDeviceFormat(UINT adapter, DWORD device_type, DWORD adapter_format, DWORD usage, DWORD,
                                   DWORD check_format) {
    constexpr DWORD kUsageRenderTarget = 1;
    constexpr DWORD kUsageDepthStencil = 2;
    const HRESULT check = check_adapter(adapter, device_type);
    if (check != xd3d8::kS_OK) return check;
    if (!is_render_target(adapter_format)) return kNotAvailable;
    if (usage & kUsageDepthStencil) {
        return is_depth_buffer(check_format) ? xd3d8::kS_OK : kNotAvailable;
    }
    if (usage & kUsageRenderTarget) {
        return is_render_target(check_format) ? xd3d8::kS_OK : kNotAvailable;
    }
    return is_known_format(check_format) ? xd3d8::kS_OK : kNotAvailable;
}

// 0x00199AE0
HRESULT Direct3D_CheckDepthStencilMatch(UINT adapter, DWORD device_type, DWORD, DWORD render_target_format,
                                        DWORD depth_stencil_format) {
    const HRESULT check = check_adapter(adapter, device_type);
    if (check != xd3d8::kS_OK) return check;
    if (!is_render_target(render_target_format) || !is_depth_buffer(depth_stencil_format)) return kNotAvailable;
    return xd3d8::kS_OK;
}

// 0x0018E440: the sizes Direct3D_CreateDevice would use, in the globals block (CDevice::m_PushBufferSize at
// 0x0019E32C, m_PushSegmentSize at 0x0019E328). xd3d8 has no push buffer and reads neither.
void Direct3D_SetPushBufferSize(DWORD push_buffer_size, DWORD kick_off_size) {
    std::memcpy(jet2_d3d_globals + (0x0019E32C - kJet2D3dGlobalsBase), &push_buffer_size, sizeof push_buffer_size);
    std::memcpy(jet2_d3d_globals + (0x0019E328 - kJet2D3dGlobalsBase), &kick_off_size, sizeof kick_off_size);
}

// 0x0018D660: xd3d8 has it as d3d__FUN_0018D660 (present.cpp), whose raster position comes from the field clock.
void D3DDevice_GetRasterStatus(xd3d8::D3DRASTER_STATUS *status) {
    xd3d8::d3d__FUN_0018D660(xmem::GuestPtr<xd3d8::D3DRASTER_STATUS>::from(status));
}

// 0x0018E5D0: Get2DSurfaceDesc of the texture's level.
void D3DTexture_GetLevelDesc(xd3d8::D3DPixelContainer *texture, UINT level, xd3d8::D3DSURFACE_DESC *description) {
    xd3d8::Get2DSurfaceDesc(xmem::GuestPtr<xd3d8::D3DPixelContainer>::from(texture), level,
                            xmem::GuestPtr<xd3d8::D3DSURFACE_DESC>::from(description));
}

// 0x00192790
DWORD D3DResource_GetType(xd3d8::D3DResource *resource) {
    const DWORD type = xd3d8::common_type(resource->Common);
    switch (type) {
        case xd3d8::kCommonTypeVertexBuffer: return xd3d8::kTypeVertexBuffer;
        case xd3d8::kCommonTypeIndexBuffer: return xd3d8::kTypeIndexBuffer;
        case xd3d8::kCommonTypePushBuffer: return kTypePushBuffer;
        case kCommonTypeFixup: return kTypeFixup;
        case xd3d8::kCommonTypePalette: return kTypePalette;
        case xd3d8::kCommonTypeTexture:
        case xd3d8::kCommonTypeSurface: {
            const DWORD format = reinterpret_cast<xd3d8::D3DPixelContainer *>(resource)->Format;
            const bool is_3d = xd3d8::format_dimension(format) > 2;
            if (type == xd3d8::kCommonTypeSurface) return is_3d ? xd3d8::kTypeVolume : xd3d8::kTypeSurface;
            if (xd3d8::format_is_cube(format)) return xd3d8::kTypeCubeTexture;
            return is_3d ? xd3d8::kTypeVolumeTexture : xd3d8::kTypeTexture;
        }
        default: return 0;
    }
}

// 0x00192950: a surface's first external reference also references its parent texture.
DWORD D3DResource_AddRef(xd3d8::D3DResource *resource) {
    if (xd3d8::common_refcount(resource->Common) == 0 &&
        xd3d8::common_type(resource->Common) == xd3d8::kCommonTypeSurface) {
        const xd3d8::D3DSurface *surface = reinterpret_cast<xd3d8::D3DSurface *>(resource);
        if (surface->Parent) D3DResource_AddRef(xmem::host<xd3d8::D3DResource>(surface->Parent));
    }
    return xd3d8::common_refcount(++resource->Common);
}

// 0x00199B40: write-combined contiguous memory, below the GPU's 128 MB.
void *D3D_AllocContiguousMemory(uint32_t size, DWORD alignment) {
    constexpr uint32_t kPageReadWriteWriteCombine = 0x404;
    const xkrnl::PVOID address =
        xkrnl::MmAllocateContiguousMemoryEx(size, 0, 0x07FFFFFF, alignment, kPageReadWriteWriteCombine);
    return address ? xmem::host<void>(address) : nullptr;
}

// 0x00199B60
void D3D_FreeContiguousMemory(void *memory) {
    xkrnl::MmFreeContiguousMemory(xmem::guest(memory));
}

}  // extern "C"
