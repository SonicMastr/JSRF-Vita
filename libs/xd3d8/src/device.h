#pragma once
// The D3D device (spec M3a §4.3). XDK 4134's device methods take no `this`: the device is an implicit global
// (notes §0 item 5), so xd3d8 has one Device and the pointer the game gets back from CreateDevice is a token it
// only passes to AddRef and Release (notes §1 rows 0x0018E460, 0x0018CDD0, 0x0018CDF0).
#include <rhi/rhi.h>

#include <cstdint>

#include "state.h"
#include "texture_cache.h"
#include "vblank.h"
#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

enum DrawKind { kDrawVertices, kDrawIndexedVertices, kDrawVerticesUP, kDrawIndexedVerticesUP, kDrawBeginEnd,
                kDrawKinds };
struct DrawCounters {
    uint64_t by_kind[kDrawKinds] = {};
    uint64_t vertices = 0;
};
struct ImmediateDraw {   // Begin ... End (0x001996A0, 0x001996E0)
    bool active = false;
    DWORD primitive = 0;
    UINT data_calls = 0;   // SetVertexData2f/4f calls so far; the vertex size is unknown without a declaration
};

struct Device {
    D3DPRESENT_PARAMETERS params{};
    void* token = nullptr;                // what *ppReturnedDeviceInterface receives (pool memory, < 2 GB)
    uint32_t refcount = 0;
    D3DSurface* front = nullptr;          // GetBackBuffer(-1)
    D3DSurface* back[2] = {};             // GetBackBuffer(0), GetBackBuffer(1)
    D3DSurface* depth = nullptr;          // GetDepthStencilSurface
    D3DSurface* render_target = nullptr;  // the current target: Clear reaches the screen only for the back buffer
    D3DSurface* depth_target = nullptr;
    D3DTILE tiles[8] = {};                // SetTile/GetTile slots (notes §E); unused slots are all zeros
    rhi::FrameList recording;             // the frame recorded since the last Swap (frame_builder.cpp)
    bool recording_open = false;          // recording has had BeginFrame + BeginPass and no Present yet
    uint64_t frames_presented = 0;
    uint64_t offscreen_clears = 0;        // clears of a target other than the back buffer, which M3a does not draw
    StateBlock state;                     // what the setters recorded for M3b (state.cpp)
    DrawCounters draws;                   // draws the game issued; M3a only counts them (draws.cpp)
    ImmediateDraw immediate;
    TextureCache texture_cache;           // rhi ids of the textures bound so far (spec M3b-D6)
    VblankSource vblank;
};

Device* current_device();   // nullptr before Direct3D_CreateDevice
// The device for a function that needs one. A D3D call before CreateDevice is a guest bug the Xbox would crash on;
// this logs it and aborts.
Device& device();
// Stops the vblank source and frees everything the device owns (tests; the game never destroys its device).
void destroy_device();
// For Direct3D_CreateDevice only, which fills the device in before it counts as created.
Device& device_storage();
void mark_device_created();

}  // namespace xd3d8::detail
