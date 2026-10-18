#pragma once
// Xbox D3D8 structures (XDK 4134) in the exact layouts the game and XGRAPHC read and write (spec M3a §4.3, M3a-D5).
// Facts: docs/superpowers/notes/2026-10-02-m3a-surface.md §B (present parameters), §C (resource headers), §E (tiles),
// §2.3 (locked rects and surface descriptions). Fields that hold guest pointers are DWORDs holding guest addresses
// (spec M14-D3): the guest is 32-bit, so every structure has the same size on every host, and xd3d8 reaches the
// memory behind a field through xmem (the front's guest_ptr.h). The headers xd3d8 allocates come from the kernel's pool
// and are sized by these structures alone (spec M14-D4).
//
// Spec M18-D4.1: this header is the Direct3D recorder's back's (xd3d8_back), so it names no guest-memory type: both
// halves of xd3d8 share these layouts, and the front's xd3d8/d3d_types.h adds what needs xmem (the vblank callback's
// guest address).
#include <cstddef>
#include <cstdint>

namespace xd3d8 {

using DWORD = uint32_t;
using UINT = uint32_t;
using INT = int32_t;
using LONG = int32_t;
using BOOL = int32_t;
using HRESULT = int32_t;
using D3DCOLOR = uint32_t;   // 0xAARRGGBB
using BYTE = uint8_t;

constexpr HRESULT kS_OK = 0;
constexpr HRESULT kInvalidCall = int32_t(0x8876086C);    // D3DERR_INVALIDCALL
constexpr HRESULT kNotFound = int32_t(0x88760866);       // D3DERR_NOTFOUND, GetDepthStencilSurface (0x0018DA70)
constexpr HRESULT kOutOfMemory = int32_t(0x8007000E);    // E_OUTOFMEMORY
constexpr HRESULT kFail = int32_t(0x80004005);           // E_FAIL

// ---- D3DResource.Common (notes §C: D3DResource_AddRef 0x00192950, Release 0x00192990, GetType 0x00192790) ----
constexpr DWORD kCommonRefCountMask = 0x0000FFFF;      // bits 0-15: the game's references
constexpr DWORD kCommonTypeMask = 0x00070000;          // bits 16-18: the kind of resource
constexpr DWORD kCommonTypeVertexBuffer = 0x00000000;
constexpr DWORD kCommonTypeIndexBuffer = 0x00010000;
constexpr DWORD kCommonTypePushBuffer = 0x00020000;
constexpr DWORD kCommonTypePalette = 0x00030000;
constexpr DWORD kCommonTypeTexture = 0x00040000;
constexpr DWORD kCommonTypeSurface = 0x00050000;
constexpr DWORD kCommonInternalRefMask = 0x00780000;   // bits 19-22: references D3D itself holds (SetTexture, ...)
constexpr DWORD kCommonInternalRefOne = 0x00080000;
constexpr DWORD kCommonD3DCreated = 0x01000000;        // set in headers D3D creates (texture 0x01040001)
constexpr DWORD kCommonSurfaceOwnsMemory = 0x80000000; // CreateImageSurface writes 0x81050001

constexpr DWORD common_refcount(DWORD c) { return c & kCommonRefCountMask; }
constexpr DWORD common_type(DWORD c) { return c & kCommonTypeMask; }
constexpr DWORD common_internal_refs(DWORD c) { return (c & kCommonInternalRefMask) >> 19; }

// ---- D3DPixelContainer.Format (notes §C: helpers 0x00193010, 0x00192E00) ----
constexpr DWORD format_is_cube(DWORD f) { return (f >> 2) & 1; }        // bit 2
constexpr DWORD format_dimension(DWORD f) { return (f >> 4) & 0xF; }     // bits 4-7: 2 = 2D, 3 = 3D
constexpr DWORD format_code(DWORD f) { return (f >> 8) & 0xFF; }         // bits 8-15: the D3DFORMAT code
constexpr DWORD format_levels(DWORD f) { return (f >> 16) & 0xF; }       // bits 16-19: mip levels
constexpr DWORD format_log2_width(DWORD f) { return (f >> 20) & 0xF; }   // bits 20-23
constexpr DWORD format_log2_height(DWORD f) { return (f >> 24) & 0xF; }  // bits 24-27
constexpr DWORD format_log2_depth(DWORD f) { return (f >> 28) & 0xF; }   // bits 28-31
constexpr DWORD make_format(DWORD code, DWORD dimension, DWORD levels, DWORD log2_w, DWORD log2_h, DWORD log2_d) {
    return (log2_d << 28) | (log2_h << 24) | (log2_w << 20) | (levels << 16) | (code << 8) | (dimension << 4);
}

// ---- D3DPixelContainer.Size: non-zero only for linear surfaces (notes §C) ----
constexpr DWORD size_width(DWORD s) { return (s & 0xFFF) + 1; }
constexpr DWORD size_height(DWORD s) { return ((s >> 12) & 0xFFF) + 1; }
constexpr DWORD size_pitch(DWORD s) { return ((s >> 24) + 1) << 6; }   // bits 24-31: pitch / 64 - 1
constexpr DWORD make_size(DWORD width, DWORD height, DWORD pitch) {
    return (width - 1) | ((height - 1) << 12) | ((pitch / 64 - 1) << 24);
}

// D3DRESOURCETYPE (what D3DResource_GetType 0x00192790 returns).
enum : DWORD {
    kTypeSurface = 1, kTypeVolume = 2, kTypeTexture = 3, kTypeVolumeTexture = 4, kTypeCubeTexture = 5,
    kTypeVertexBuffer = 6, kTypeIndexBuffer = 7,
};

constexpr DWORD kMultisampleNone = 0x11;            // D3DMULTISAMPLE_NONE
constexpr DWORD kPresentIntervalOne = 1;            // D3DPRESENT_INTERVAL_ONE
constexpr DWORD kPresentIntervalImmediate = 0x80000000;
constexpr DWORD kClearTarget = 0xF0;                // D3DCLEAR_TARGET: the four channel bits
constexpr DWORD kClearZBuffer = 0x01;
constexpr DWORD kClearStencil = 0x02;

struct D3DResource {
    DWORD Common;
    DWORD Data;   // the memory's guest address (xd3d8 keeps it whole, unmasked; spec M3a §4.3, notes §A)
    DWORD Lock;
};
static_assert(sizeof(D3DResource) == 0xC && offsetof(D3DResource, Data) == 4 && offsetof(D3DResource, Lock) == 8);

struct D3DPixelContainer {
    DWORD Common;
    DWORD Data;
    DWORD Lock;
    DWORD Format;
    DWORD Size;
};
static_assert(sizeof(D3DPixelContainer) == 0x14);
static_assert(offsetof(D3DPixelContainer, Format) == 0xC && offsetof(D3DPixelContainer, Size) == 0x10);

using D3DBaseTexture = D3DPixelContainer;
using D3DTexture = D3DPixelContainer;
using D3DVolumeTexture = D3DPixelContainer;
using D3DCubeTexture = D3DPixelContainer;
using D3DVertexBuffer = D3DResource;
using D3DIndexBuffer = D3DResource;

struct D3DSurface {
    DWORD Common;
    DWORD Data;
    DWORD Lock;
    DWORD Format;
    DWORD Size;
    DWORD Parent;   // D3DBaseTexture*: the texture a surface level belongs to, or 0
};
static_assert(sizeof(D3DSurface) == 0x18 && offsetof(D3DSurface, Parent) == 0x14);

struct D3DLOCKED_RECT {   // Lock2DSurface 0x00193240: [out] = Pitch, [out+4] = pBits
    INT Pitch;
    DWORD pBits;
};
static_assert(sizeof(D3DLOCKED_RECT) == 8);

struct D3DLOCKED_BOX {    // Lock3DSurface 0x001932E0: three stores
    INT RowPitch;
    INT SlicePitch;
    DWORD pBits;
};
static_assert(sizeof(D3DLOCKED_BOX) == 0xC && offsetof(D3DLOCKED_BOX, pBits) == 8);

struct D3DSURFACE_DESC {  // Get2DSurfaceDesc 0x00192F50
    DWORD Format;           // the format code
    DWORD Type;             // D3DRESOURCETYPE
    DWORD Usage;            // 1 renderable, 2 depth/stencil, else 0
    UINT Size;              // bytes of the level
    DWORD MultiSampleType;
    UINT Width;
    UINT Height;
};
static_assert(sizeof(D3DSURFACE_DESC) == 0x1C && offsetof(D3DSURFACE_DESC, Width) == 0x14);

struct D3DTILE {          // notes §E: 6 dwords
    DWORD Flags;
    DWORD pMemory;
    DWORD Size;
    DWORD Pitch;
    DWORD ZStartTag;
    DWORD ZOffset;
};
static_assert(sizeof(D3DTILE) == 0x18);

struct D3DPRESENT_PARAMETERS {   // notes §B: built by FUN_00156AB0, 0x44 bytes
    UINT BackBufferWidth;
    UINT BackBufferHeight;
    DWORD BackBufferFormat;
    UINT BackBufferCount;
    DWORD MultiSampleType;
    DWORD SwapEffect;
    DWORD hDeviceWindow;
    BOOL Windowed;
    BOOL EnableAutoDepthStencil;
    DWORD AutoDepthStencilFormat;
    DWORD Flags;
    UINT FullScreen_RefreshRateInHz;
    UINT FullScreen_PresentationInterval;
    DWORD BufferSurfaces[3];
    DWORD DepthStencilSurface;
};
static_assert(sizeof(D3DPRESENT_PARAMETERS) == 0x44);
static_assert(offsetof(D3DPRESENT_PARAMETERS, AutoDepthStencilFormat) == 0x24);
static_assert(offsetof(D3DPRESENT_PARAMETERS, FullScreen_PresentationInterval) == 0x30);

struct D3DVBLANKDATA {   // the vblank callback's argument (notes §2.4)
    DWORD VBlank;
    DWORD Swap;
    DWORD Flags;
};
static_assert(sizeof(D3DVBLANKDATA) == 0xC);

struct D3DRASTER_STATUS {   // FUN_0018D660 writes {InVBlank@0, ScanLine@4}
    BOOL InVBlank;
    UINT ScanLine;
};
static_assert(sizeof(D3DRASTER_STATUS) == 8);

struct D3DRECT {
    LONG x1, y1, x2, y2;
};
static_assert(sizeof(D3DRECT) == 0x10);

struct D3DPOINT {
    LONG x, y;
};
static_assert(sizeof(D3DPOINT) == 8);

struct D3DGAMMARAMP {
    uint8_t red[256];
    uint8_t green[256];
    uint8_t blue[256];
};
static_assert(sizeof(D3DGAMMARAMP) == 768);

struct D3DVIEWPORT8 {
    DWORD X, Y, Width, Height;
    float MinZ, MaxZ;
};
static_assert(sizeof(D3DVIEWPORT8) == 0x18);

struct D3DMATRIX {
    float m[4][4];
};
static_assert(sizeof(D3DMATRIX) == 0x40);

struct D3DCOLORVALUE {
    float r, g, b, a;
};

struct D3DMATERIAL8 {   // SetMaterial copies 0x44 bytes (0x0018CDA0)
    D3DCOLORVALUE Diffuse, Ambient, Specular, Emissive;
    float Power;
};
static_assert(sizeof(D3DMATERIAL8) == 0x44);

struct D3DVECTOR {
    float x, y, z;
};

struct D3DLIGHT8 {
    DWORD Type;
    D3DCOLORVALUE Diffuse, Specular, Ambient;
    D3DVECTOR Position, Direction;
    float Range, Falloff, Attenuation0, Attenuation1, Attenuation2, Theta, Phi;
};
static_assert(sizeof(D3DLIGHT8) == 0x68);

}  // namespace xd3d8
