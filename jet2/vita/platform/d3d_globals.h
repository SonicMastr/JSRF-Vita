// Direct3D's global data, which the game and libs/xd3d8 share (spec M28-D8). In the XBE they are two blocks of the XDK
// library's own data; this build does not compile that library, so the platform defines the storage.
//
// The platform's start-up hands both to xd3d8 through Services::d3d_globals and Services::d3d_tables
// (libs/xd3d8/include/xd3d8/xd3d8.h); xd3d8 reaches them by XBE address minus the block's base, so it needs no change.
// The game's names for parts of the globals block are defined in d3d_globals.cpp.
#pragma once

#include <cstddef>
#include <cstdint>

// XBE 0x0019DCE0-0x0019E340 (xd3d8::kD3DGlobalsBase/End): all zero in the image, D3D_g_pDevice up to past the
// push-buffer sizes.
constexpr uint32_t kJet2D3dGlobalsBase = 0x0019DCE0;
constexpr uint32_t kJet2D3dGlobalsBytes = 0x0019E340 - kJet2D3dGlobalsBase;

// XBE 0x0019A170-0x0019A724 (xd3d8::kD3DTablesBase/End): the parts xd3d8 reads. The rest of the range holds tables of
// code this build replaces (vertex shader, math), which nothing reads.
struct Jet2D3dTables {
    float identity[16];                       // 0x0019A170, XDK/D3D/d3dbase.cpp D3D::g_IdentityMatrix
    uint8_t unread_0x040[0x430 - 0x40];
    uint8_t initial_texture_states[32];       // 0x0019A5A0, XDK/D3D/dxgcreate.cpp g_InitialTextureStates
    uint32_t initial_render_states[89];       // 0x0019A5C0, render states 57-145, g_InitialRenderStates
};
static_assert(offsetof(Jet2D3dTables, initial_texture_states) == 0x0019A5A0 - 0x0019A170, "XBE offset");
static_assert(offsetof(Jet2D3dTables, initial_render_states) == 0x0019A5C0 - 0x0019A170, "XBE offset");
static_assert(sizeof(Jet2D3dTables) == 0x0019A724 - 0x0019A170, "XBE size");

extern "C" unsigned char jet2_d3d_globals[kJet2D3dGlobalsBytes];
extern "C" const Jet2D3dTables jet2_d3d_tables;
