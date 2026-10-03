#pragma once
// Where each level of a texture or surface lives (spec M3a §4.3). The layout is xd3d8's own: levels packed from Data,
// level 0 first; the game reaches levels only through LockRect, LockBox and GetSurfaceLevel.
#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

struct LevelLayout {
    DWORD offset = 0;   // bytes from Data
    DWORD width = 0, height = 0, depth = 1;
    DWORD pitch = 0;    // bytes per row (per row of 4x4 blocks for DXT)
    DWORD slice = 0;    // bytes per depth slice (pitch * height, or the whole level for DXT)
    DWORD bytes = 0;    // the whole level
};

// The layout of `level` of a texture or surface header. A level past the last one is a guest bug: logs and aborts.
LevelLayout level_layout(const D3DPixelContainer& pixels, UINT level);

// The bytes a whole mip chain needs.
DWORD chain_bytes(const D3DPixelContainer& pixels);

// What D3DResource_GetType (0x00192790, notes §C) returns for a surface or texture header, which
// Get2DSurfaceDesc stores in D3DSURFACE_DESC.Type.
DWORD resource_type(const D3DPixelContainer& pixels);

}  // namespace xd3d8::detail
