#pragma once
// Creating and destroying resources whose memory xd3d8 owns (spec M3a §4.3). Headers come from the kernel's pool and
// data from contiguous memory, so the guest can hold pointers to both (spec M2 §4.4).
#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

// A linear 2D surface: Format = (code, 2D, 1 level), Size = (width, height, pitch rounded up to 64 bytes). Common is
// kCommonTypeSurface | kCommonD3DCreated | kCommonSurfaceOwnsMemory | extra_common, with a refcount of 0. Device
// surfaces pass kCommonInternalRefOne so the game's Release never destroys them. Aborts on an unknown format.
D3DSurface* create_linear_surface(UINT width, UINT height, DWORD format_code, DWORD extra_common);

// Frees what xd3d8 allocated for a resource: its data (only if xd3d8 created it and it is not a surface level of a
// texture) and its header (only if xd3d8 created the header). Headers the game built itself (XGSet*Header) are left
// alone: their memory belongs to the game. Textures and buffers (later tasks) follow the same rule, so this stays
// the one place that frees.
void destroy_resource(D3DResource* resource);

// The references D3D itself holds on a bound resource (SetRenderTarget, SetTexture, SetStreamSource, SetIndices:
// Common += 0x80000; notes §2.2). drop_internal_ref destroys the resource when neither the game nor D3D holds it any
// more ((Common & 0x78FFFF) == 0, as SetTexture 0x0018DF10 tests).
void add_internal_ref(D3DResource* resource);
void drop_internal_ref(D3DResource* resource);
// Whether drop_internal_ref(resource) would destroy the resource or its parent texture (spec M26-D4).
bool drop_destroys(const D3DResource* resource);

// Width and height of a surface: Size for linear surfaces, the log2 fields of Format otherwise (notes §C).
void surface_extent(const D3DSurface& s, DWORD& width, DWORD& height);

}  // namespace xd3d8::detail
