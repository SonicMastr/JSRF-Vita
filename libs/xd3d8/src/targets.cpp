// Tiles, render targets and CopyRects (spec M3a §4.3; notes §E).
#include <xkrnl/log.h>

#include <cstring>

#include "device.h"
#include "formats.h"
#include "frame_builder.h"
#include "guest_ptr.h"
#include "resources.h"
#include "surfaces.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8 {

void XBOXAPI D3DDevice_GetTile(DWORD Index, GuestPtr<D3DTILE> pTile) {
    detail::check_front_entry();
    if (Index >= 8) {
        xkrnl::warn_once("D3DDevice_GetTile", Index, "tile index past 7; an empty tile is returned");
        *pTile = D3DTILE{};
        return;
    }
    *pTile = detail::device().tiles[Index];
}

void XBOXAPI D3DDevice_SetTile(DWORD Index, GuestPtr<const D3DTILE> pTile) {
    detail::check_front_entry();
    if (Index >= 8) {
        xkrnl::warn_once("D3DDevice_SetTile", Index, "tile index past 7; ignored");
        return;
    }
    // Kept exactly: the game frees tile.pMemory with MmFreeContiguousMemory after GetTile (0x0014E5D0). The original
    // also programs the NV2A tile from pMemory & 0x3FFFFFF; there is no NV2A here. NULL (or pMemory 0) clears the slot.
    D3DTILE& slot = detail::device().tiles[Index];
    if (!pTile || pTile->pMemory == 0) std::memset(&slot, 0, sizeof slot);
    else slot = *pTile;
}

HRESULT XBOXAPI D3DDevice_SetRenderTarget(GuestPtr<D3DSurface> pTarget, GuestPtr<D3DSurface> pZStencil) {
    detail::check_front_entry();
    D3DSurface* pRenderTarget = pTarget.get();
    D3DSurface* pNewZStencil = pZStencil.get();
    detail::Device& d = detail::device();
    // The device holds an internal reference on what it renders to, like SetTexture does on textures (notes §2.2); the
    // old targets lose theirs and are destroyed if nothing else holds them. A NULL target keeps the current one.
    D3DSurface* new_rt = pRenderTarget ? pRenderTarget : d.render_target;
    if (new_rt == d.front || new_rt == d.back[1])
        xkrnl::warn_once("D3DDevice_SetRenderTarget", 0,
                         "the front buffer or the second back buffer is bound as a target: it renders off-screen, not to the window");
    if (new_rt != d.render_target) {
        detail::add_internal_ref(reinterpret_cast<D3DResource*>(new_rt));
        if (d.render_target) detail::drop_internal_ref(reinterpret_cast<D3DResource*>(d.render_target));
        d.render_target = new_rt;
    }
    if (pNewZStencil != d.depth_target) {
        if (pNewZStencil) detail::add_internal_ref(reinterpret_cast<D3DResource*>(pNewZStencil));
        if (d.depth_target) detail::drop_internal_ref(reinterpret_cast<D3DResource*>(d.depth_target));
        d.depth_target = pNewZStencil;
    }
    // The tail of the original (0x0018D0F0) resets the viewport to the whole target and ORs the dirty bit 0x100 (notes
    // §2.2, via SetViewport): {X 0, Y 0, Width 0x7FFFFFFF, Height 0x7FFFFFFF, MinZ 0, MaxZ 1}, clipped to the target.
    const D3DVIEWPORT8 whole_target{0, 0, 0x7FFFFFFF, 0x7FFFFFFF, 0.0f, 1.0f};
    detail::set_viewport(whole_target);
    detail::retarget();   // spec M8-D3: what follows draws to the new target's pass
    return kS_OK;
}

namespace {

// Whether `rect` lies inside a width x height surface (the rectangles come from the game, so nothing is assumed).
bool rect_fits(const D3DRECT& r, DWORD width, DWORD height) {
    return r.x1 >= 0 && r.y1 >= 0 && r.x1 < r.x2 && r.y1 < r.y2 && DWORD(r.x2) <= width && DWORD(r.y2) <= height;
}

}  // namespace

HRESULT XBOXAPI D3DDevice_CopyRects(GuestPtr<D3DSurface> pSource, GuestPtr<const D3DRECT> pRects, UINT count,
                                    GuestPtr<D3DSurface> pDestination, GuestPtr<const D3DPOINT> pPoints) {
    detail::check_front_entry();
    const D3DSurface* src = pSource.get();
    const D3DSurface* dst = pDestination.get();
    const D3DRECT* rects = pRects.get();
    const D3DPOINT* points = pPoints.get();
    // A CPU copy between linear surfaces of the same format (the GPU blit is M3b's). The one game caller (0x001527FA)
    // copies one rectangle.
    if (src->Size == 0 || dst->Size == 0 || format_code(src->Format) != format_code(dst->Format)) {
        xkrnl::warn_once("D3DDevice_CopyRects", format_code(src->Format),
                         "only same-format linear copies are supported; nothing copied");
        return kS_OK;
    }
    const DWORD bpp = detail::format_info(format_code(src->Format)).bits_per_pixel / 8;
    const DWORD sw = size_width(src->Size), sh = size_height(src->Size);
    const DWORD dw = size_width(dst->Size), dh = size_height(dst->Size);
    const DWORD sp = size_pitch(src->Size), dp = size_pitch(dst->Size);
    const D3DRECT whole{0, 0, LONG(sw), LONG(sh)};
    const UINT n = rects ? count : 1;   // NULL rectangles: the whole source surface, once
    for (UINT i = 0; i < n; ++i) {
        const D3DRECT& r = rects ? rects[i] : whole;
        const LONG dx = points ? points[i].x : r.x1, dy = points ? points[i].y : r.y1;
        const bool source_fits = rect_fits(r, sw, sh);
        const bool destination_fits =
            source_fits && dx >= 0 && dy >= 0 && DWORD(dx) + DWORD(r.x2 - r.x1) <= dw && DWORD(dy) + DWORD(r.y2 - r.y1) <= dh;
        if (!source_fits || !destination_fits) {
            xkrnl::warn_once("D3DDevice_CopyRects", i, "a rectangle outside a surface is skipped");
            continue;
        }
        for (LONG y = r.y1; y < r.y2; ++y) {
            const auto* from = detail::guest_ptr<uint8_t>(src->Data + DWORD(y) * sp + DWORD(r.x1) * bpp);
            auto* to = detail::guest_ptr<uint8_t>(dst->Data + DWORD(dy + (y - r.y1)) * dp + DWORD(dx) * bpp);
            std::memcpy(to, from, DWORD(r.x2 - r.x1) * bpp);
        }
    }
    return kS_OK;
}

}  // namespace xd3d8
