// Texture, surface and buffer resources (spec M3a §4.3; notes §A, §C, §2.3).
#include "resources.h"

#include <xkrnl/functions.h>
#include <xkrnl/log.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "device.h"
#include "formats.h"
#include "guest_ptr.h"
#include "surfaces.h"
#include "texture_cache.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8 {
namespace detail {
namespace {

constexpr DWORD kPageReadWrite = 0x04;
constexpr DWORD kHighestAddress = 0x7FFFFFFF;
constexpr DWORD kDataAlignment = 0x1000;

DWORD log2_ceil(DWORD v) {
    DWORD n = 0;
    while ((1u << n) < v) ++n;
    return n;
}

DWORD round_up(DWORD value, DWORD multiple) {
    return (value + multiple - 1) / multiple * multiple;
}

// Width, height and depth of the whole resource (level 0).
void base_size(const D3DPixelContainer& p, DWORD& w, DWORD& h, DWORD& d) {
    if (p.Size != 0) {   // linear: dimensions in Size (notes §C)
        w = size_width(p.Size);
        h = size_height(p.Size);
        d = 1;
        return;
    }
    w = 1u << format_log2_width(p.Format);
    h = 1u << format_log2_height(p.Format);
    d = format_dimension(p.Format) == 3 ? 1u << format_log2_depth(p.Format) : 1;
}

void* allocate_data(DWORD bytes) {
    void* data = xkrnl::MmAllocateContiguousMemoryEx(bytes, 0, kHighestAddress, kDataAlignment, kPageReadWrite);
    if (data) std::memset(data, 0, bytes);
    return data;
}

template <typename T>
T* allocate_header() {
    auto* h = static_cast<T*>(xkrnl::ExAllocatePool(sizeof(T)));
    if (h) std::memset(h, 0, sizeof(T));
    return h;
}

// A texture header for (w, h, d) of `code` with `levels` (0 = the whole chain), and its memory.
HRESULT create_texture(UINT w, UINT h, UINT d, UINT levels, DWORD code, bool volume, D3DPixelContainer** out) {
    const FormatInfo info = format_info(code);
    if (!info.known || w == 0 || h == 0 || d == 0 || w > 4096 || h > 4096) {
        xkrnl::warn_once("D3DDevice_CreateTexture", code, "unsupported format or size; D3DERR_INVALIDCALL");
        return kInvalidCall;
    }
    auto* tex = allocate_header<D3DPixelContainer>();
    if (!tex) return kOutOfMemory;
    tex->Common = kCommonTypeTexture | kCommonD3DCreated | 1;
    if (info.linear) {
        // Linear textures have one level and their dimensions in Size, like a linear surface.
        if (levels > 1) xkrnl::warn_once("D3DDevice_CreateTexture", code, "a linear texture gets one level");
        const DWORD pitch = round_up(w * info.bits_per_pixel / 8, 64);
        tex->Format = make_format(code, 2, 1, 0, 0, 0);
        tex->Size = make_size(w, h, pitch);
    } else {
        const DWORD lw = log2_ceil(w), lh = log2_ceil(h), ld = volume ? log2_ceil(d) : 0;
        if ((1u << lw) != w || (1u << lh) != h)
            xkrnl::warn_once("D3DDevice_CreateTexture", w | (h << 16), "a swizzled size that is not a power of two "
                                                                     "is rounded up");
        const DWORD full_chain = std::max(lw, std::max(lh, ld)) + 1;
        const DWORD n = levels == 0 ? full_chain : std::min<DWORD>(levels, full_chain);
        tex->Format = make_format(code, volume ? 3 : 2, n, lw, lh, ld);
    }
    void* data = allocate_data(chain_bytes(*tex));
    if (!data) {
        xkrnl::ExFreePool(tex);
        return kOutOfMemory;
    }
    tex->Data = guest_address(data);
    *out = tex;
    return kS_OK;
}

}  // namespace

LevelLayout level_layout(const D3DPixelContainer& p, UINT level) {
    const DWORD code = format_code(p.Format);
    const FormatInfo info = format_info(code);
    const DWORD levels = p.Size != 0 ? 1 : std::max<DWORD>(1, format_levels(p.Format));
    if (level >= levels) {
        std::fprintf(stderr, "xd3d8: level %u of a %u-level resource\n", level, levels);
        std::abort();
    }
    DWORD w0, h0, d0;
    base_size(p, w0, h0, d0);
    LevelLayout l;
    for (UINT i = 0; i <= level; ++i) {
        l.offset += i == 0 ? 0 : l.bytes;
        l.width = std::max<DWORD>(1, w0 >> i);
        l.height = std::max<DWORD>(1, h0 >> i);
        l.depth = std::max<DWORD>(1, d0 >> i);
        if (p.Size != 0) {
            l.pitch = size_pitch(p.Size);
            l.slice = l.pitch * l.height;
        } else if (is_dxt(code)) {
            const DWORD block_bytes = code == 0x0C ? 8 : 16;
            l.pitch = l.width * (code == 0x0C ? 2 : 4);   // nominal row size (notes §2.3)
            l.slice = std::max<DWORD>(1, (l.width + 3) / 4) * std::max<DWORD>(1, (l.height + 3) / 4) * block_bytes;
        } else {
            l.pitch = l.width * info.bits_per_pixel / 8;
            l.slice = l.pitch * l.height;
        }
        l.bytes = l.slice * l.depth;
    }
    return l;
}

DWORD chain_bytes(const D3DPixelContainer& p) {
    const DWORD levels = p.Size != 0 ? 1 : std::max<DWORD>(1, format_levels(p.Format));
    const LevelLayout last = level_layout(p, levels - 1);
    return last.offset + last.bytes;
}

DWORD resource_type(const D3DPixelContainer& p) {
    const bool is_3d = format_dimension(p.Format) > 2;   // GetType tests (Format & 0xF0) > 0x20
    switch (common_type(p.Common)) {
        case kCommonTypeSurface: return is_3d ? kTypeVolume : kTypeSurface;
        case kCommonTypeTexture:
            if (format_is_cube(p.Format)) return kTypeCubeTexture;
            return is_3d ? kTypeVolumeTexture : kTypeTexture;
        default:
            xkrnl::warn_once("resource_type", p.Common, "not a surface or texture header");
            return 0;
    }
}

}  // namespace detail

using detail::guest_address;
using detail::guest_ptr;

HRESULT XBOXAPI D3DDevice_CreateTexture(UINT Width, UINT Height, UINT Levels, DWORD, DWORD Format, DWORD,
                                        D3DTexture** pp) {
    const HRESULT hr = detail::create_texture(Width, Height, 1, Levels, Format, false, pp);
    // Spec M3b-D6: the rhi texture is created now, at load time, rather than at the first bind (facts §10.1).
    if (hr == kS_OK) detail::create_texture_early(*pp);
    return hr;
}

HRESULT XBOXAPI D3DDevice_CreateVolumeTexture(UINT Width, UINT Height, UINT Depth, UINT Levels, DWORD, DWORD Format,
                                              DWORD, D3DVolumeTexture** pp) {
    return detail::create_texture(Width, Height, Depth, Levels, Format, true, pp);
}

HRESULT XBOXAPI D3DDevice_CreateImageSurface(UINT Width, UINT Height, DWORD Format, D3DSurface** pp) {
    // D3D_CreateStandAloneSurface (0x0018E800) writes Common 0x81050001: a surface that owns its memory. A linear
    // format gets a linear layout; any other format the same packed layout as a one-level texture.
    if (!detail::format_info(Format).known || Width == 0 || Height == 0 || Width > 4096 || Height > 4096) {
        xkrnl::warn_once("D3DDevice_CreateImageSurface", Format, "unsupported format or size; D3DERR_INVALIDCALL");
        return kInvalidCall;
    }
    if (detail::format_info(Format).linear) {
        D3DSurface* s = detail::create_linear_surface(Width, Height, Format, 0);
        s->Common += 1;
        *pp = s;
        return kS_OK;
    }
    D3DPixelContainer* tex = nullptr;
    const HRESULT hr = detail::create_texture(Width, Height, 1, 1, Format, false, &tex);
    if (hr != kS_OK) return hr;
    auto* s = detail::allocate_header<D3DSurface>();
    if (!s) {
        detail::destroy_resource(reinterpret_cast<D3DResource*>(tex));
        return kOutOfMemory;
    }
    std::memcpy(s, tex, sizeof *tex);
    s->Common = kCommonTypeSurface | kCommonD3DCreated | kCommonSurfaceOwnsMemory | 1;
    xkrnl::ExFreePool(tex);   // only the temporary header: its memory now belongs to the surface
    *pp = s;
    return kS_OK;
}

HRESULT XBOXAPI D3DDevice_CreateVertexBuffer(UINT Length, DWORD, DWORD, DWORD, D3DVertexBuffer** pp) {
    auto* vb = detail::allocate_header<D3DVertexBuffer>();
    void* data = detail::allocate_data(Length ? Length : 1);
    if (!vb || !data) {
        if (vb) xkrnl::ExFreePool(vb);
        if (data) xkrnl::MmFreeContiguousMemory(data);
        return kOutOfMemory;
    }
    vb->Common = kCommonTypeVertexBuffer | kCommonD3DCreated | 1;   // 0x01000001, as 0x00199760 writes
    vb->Data = guest_address(data);
    *pp = vb;
    return kS_OK;
}

HRESULT XBOXAPI D3DDevice_CreateIndexBuffer(UINT Length, DWORD, DWORD, DWORD, D3DIndexBuffer** pp) {
    // The original keeps the indices inline after the header in game-heap memory (0x00199720); xd3d8 gives them their
    // own contiguous block like a vertex buffer, so destroy_resource frees every resource the same way. The game only
    // uses Data as a pointer (0x0015603B), so the difference is invisible to it.
    auto* ib = detail::allocate_header<D3DIndexBuffer>();
    void* data = detail::allocate_data(Length ? Length : 1);
    if (!ib || !data) {
        if (ib) xkrnl::ExFreePool(ib);
        if (data) xkrnl::MmFreeContiguousMemory(data);
        return kOutOfMemory;
    }
    ib->Common = kCommonTypeIndexBuffer | kCommonD3DCreated | 1;    // 0x01010001
    ib->Data = guest_address(data);
    *pp = ib;
    return kS_OK;
}

void XBOXAPI D3DResource_Register(D3DResource* pResource, void* pBase) {
    // The original stores (Data + pBase) & 0x3FFFFFF, a 26-bit physical address (0x001929E0). Here the identity-mapped
    // address is kept whole, because every reader of Data is an xd3d8 function or uses it as a CPU pointer (notes §A).
    pResource->Data += guest_address(pBase);
}

HRESULT XBOXAPI D3DTexture_GetSurfaceLevel(D3DTexture* pTexture, UINT Level, D3DSurface** pp) {
    const detail::LevelLayout l = detail::level_layout(*pTexture, Level);
    auto* s = detail::allocate_header<D3DSurface>();
    if (!s) return kOutOfMemory;
    // A surface level owns no memory: it points into its texture and holds a reference on it (Parent, notes §C).
    s->Common = kCommonTypeSurface | kCommonD3DCreated | 1;
    s->Data = pTexture->Data + l.offset;
    s->Size = pTexture->Size;
    s->Format = pTexture->Size != 0 ? pTexture->Format
                                    : make_format(format_code(pTexture->Format), 2, 1, detail::log2_ceil(l.width),
                                                  detail::log2_ceil(l.height), 0);
    s->Parent = guest_address(pTexture);
    pTexture->Common += 1;
    *pp = s;
    return kS_OK;
}

namespace {

// The byte offset of a rectangle's top-left corner in a level. A rectangle in a swizzled or DXT level has no simple
// offset; such locks warn once and lock the whole level, which is what every lock the game makes asks for anyway
// (notes §2.3: pRect is NULL at every traced site).
DWORD rect_offset(const D3DPixelContainer& p, const detail::LevelLayout& l, const D3DRECT* rect, const char* fn) {
    if (!rect) return 0;
    if (p.Size == 0) {
        xkrnl::warn_once(fn, format_code(p.Format), "a rectangle lock of a swizzled level locks the whole level");
        return 0;
    }
    return DWORD(rect->y1) * l.pitch + DWORD(rect->x1) * detail::format_info(format_code(p.Format)).bits_per_pixel / 8;
}

HRESULT lock_level(D3DPixelContainer* p, UINT level, D3DLOCKED_RECT* out, const D3DRECT* rect, const char* fn) {
    const detail::LevelLayout l = detail::level_layout(*p, level);
    out->Pitch = INT(l.pitch);
    out->pBits = p->Data + l.offset + rect_offset(*p, l, rect, fn);   // Data + offset; never | 0x80000000
    return kS_OK;
}

void describe(const D3DPixelContainer& p, UINT level, D3DSURFACE_DESC* desc) {
    const detail::LevelLayout l = detail::level_layout(p, level);
    const detail::FormatInfo info = detail::format_info(format_code(p.Format));
    desc->Format = format_code(p.Format);
    desc->Type = detail::resource_type(p);
    // Usage is only derived for level 0 and tests the renderable bit before the depth bit (0x00192F50).
    desc->Usage = level != 0 ? 0 : info.renderable ? 1 : info.depth ? 2 : 0;
    desc->Size = l.bytes;
    // The device's multisample type for the current render target, D3DMULTISAMPLE_NONE for anything else.
    const detail::Device* d = detail::current_device();
    desc->MultiSampleType = d && d->render_target && d->render_target->Data == p.Data ? d->params.MultiSampleType
                                                                                       : kMultisampleNone;
    desc->Width = l.width;
    desc->Height = l.height;
}

}  // namespace

HRESULT XBOXAPI D3DTexture_LockRect(D3DTexture* pTexture, UINT Level, D3DLOCKED_RECT* pLockedRect,
                                    const D3DRECT* pRect, DWORD) {
    detail::mark_texture_dirty(pTexture);   // spec M3b-D6: upload again at the next bind
    return lock_level(pTexture, Level, pLockedRect, pRect, "D3DTexture_LockRect");
}

HRESULT XBOXAPI D3DSurface_LockRect(D3DSurface* pSurface, D3DLOCKED_RECT* pLockedRect, const D3DRECT* pRect, DWORD) {
    // A surface level writes its parent texture's memory (Parent, notes §C).
    if (pSurface->Parent) detail::mark_texture_dirty(guest_ptr<void>(pSurface->Parent));
    return lock_level(reinterpret_cast<D3DPixelContainer*>(pSurface), 0, pLockedRect, pRect, "D3DSurface_LockRect");
}

HRESULT XBOXAPI D3DVolumeTexture_LockBox(D3DVolumeTexture* pVolume, UINT Level, D3DLOCKED_BOX* out, const void* pBox,
                                         DWORD) {
    detail::mark_texture_dirty(pVolume);   // spec M3b-D6 (volume textures themselves bind as magenta: never bound, survey §6)
    if (pBox) xkrnl::warn_once("D3DVolumeTexture_LockBox", 1, "a box lock locks the whole level");
    const detail::LevelLayout l = detail::level_layout(*pVolume, Level);
    out->RowPitch = INT(l.pitch);
    out->SlicePitch = INT(l.slice);
    out->pBits = pVolume->Data + l.offset;
    return kS_OK;
}

HRESULT XBOXAPI D3DVertexBuffer_Lock(D3DVertexBuffer* pVB, UINT OffsetToLock, UINT, BYTE** ppbData, DWORD) {
    *ppbData = guest_ptr<BYTE>(pVB->Data + OffsetToLock);   // (Data | 0x80000000) + offset in the original
    return kS_OK;
}

HRESULT XBOXAPI D3DSurface_GetDesc(D3DSurface* pSurface, D3DSURFACE_DESC* pDesc) {
    describe(*reinterpret_cast<D3DPixelContainer*>(pSurface), 0, pDesc);
    return kS_OK;
}

HRESULT XBOXAPI Get2DSurfaceDesc(D3DPixelContainer* pPixels, DWORD Level, D3DSURFACE_DESC* pDesc) {
    describe(*pPixels, Level, pDesc);
    return kS_OK;
}

}  // namespace xd3d8
