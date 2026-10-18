#pragma once
// The D3D device (spec M3a §4.3). XDK 4134's device methods take no `this`: the device is an implicit global
// (notes §0 item 5), so xd3d8 has one Device and the pointer the game gets back from CreateDevice is a token it
// only passes to AddRef and Release (notes §1 rows 0x0018E460, 0x0018CDD0, 0x0018CDF0).
#include <rhi/rhi.h>

#include <cstdint>
#include <vector>

#include "draw_snapshot.h"
#include "draw_stats.h"
#include "render_targets.h"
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
    // Spec M18-D0's scene signature: the guest bytes the recorded draws read, (hi - lo + 1) x stride of each draw's
    // vertex range plus 2 bytes an index (draw_recorder.cpp), whatever the renderer then does with them.
    uint64_t run_bytes = 0;
};
// One vertex of Begin/End: the attribute registers as they were when D3DVSDE_VERTEX (-1) was written. Before any
// write a vertex is white with no specular, at (0, 0, 0, 1).
struct ImmediateVertex {
    float position[4] = {0, 0, 0, 1};
    float diffuse[4] = {1, 1, 1, 1};
    float specular[4] = {0, 0, 0, 0};
    float tex[4][2] = {};                 // TEXCOORD0-3 (registers 9-12)
};

struct ImmediateDraw {   // Begin ... End (0x001996A0, 0x001996E0)
    bool active = false;
    DWORD primitive = 0;
    UINT data_calls = 0;                  // SetVertexData2f/4f calls, for M3a's "d3d: first Begin/End" line
    ImmediateVertex current;              // what SetVertexData last wrote to each register
    std::vector<ImmediateVertex> vertices;   // one per VERTEX write
};

// The device is host state. Its header pointers (front ... depth_target, and the state block's bound resources) are
// host pointers into guest memory, used only by xd3d8; the game is given their guest addresses (spec M14-D3).
struct Device {
    D3DPRESENT_PARAMETERS params{};
    xkrnl::PVOID token = 0;               // what *ppReturnedDeviceInterface receives: a pool block's guest address
    uint32_t refcount = 0;
    D3DSurface* front = nullptr;          // GetBackBuffer(-1)
    D3DSurface* back[2] = {};             // GetBackBuffer(0), GetBackBuffer(1)
    D3DSurface* depth = nullptr;          // GetDepthStencilSurface
    D3DSurface* render_target = nullptr;  // the current target: the back buffer, or an off-screen one (spec M8-D3)
    D3DSurface* depth_target = nullptr;
    D3DTILE tiles[8] = {};                // SetTile/GetTile slots (notes §E); unused slots are all zeros
    rhi::FrameList recording;             // the frame recorded since the last Swap (frame_builder.cpp)
    bool recording_open = false;          // recording has had BeginFrame + BeginPass and no Present yet
    rhi::Target pass_target;              // the target of recording's open pass (frame_builder.cpp)
    RenderTargets render_targets;         // off-screen targets by surface memory (spec M8-D3)
    size_t last_frame_draw_bytes = 0;    // recurring vertices/indices only; texture-upload bursts are not reserved again
    size_t last_frame_draws = 0;         // previous frame's draw count, for the next reservation (frame_builder.cpp)
    uint64_t frames_presented = 0;
    StateBlock state;                     // what the setters recorded for M3b (state.cpp)
    // Spec M18-D4.1: the fields of `state` that draw production reads, and the vertex constants, which only it reads.
    // The setters write both; production reads only this.
    BackState back_state;
    DrawCounters draws;                   // draws the game issued, by kind (M3a, draws.cpp)
    DrawStats stats;                      // executed and skipped draws since the last `d3d: draws` line (M3b-D9)
    ImmediateDraw immediate;
    TextureCache texture_cache;           // rhi ids of the textures bound so far (spec M3b-D6)
    DrawStateCache draw_cache;            // the previous draw's snapshot values and their inputs (draw_snapshot.h)
    VblankSource vblank;
};

// The one device and whether Direct3D_CreateDevice has made it (device.cpp). Reach them through the functions below,
// which are defined here so they inline: every setter and draw asks for the device (M16 plan, survey item 8).
extern Device g_device;
extern bool g_device_created;
// Logs a D3D call made before CreateDevice and aborts (device.cpp).
[[noreturn]] void device_missing();

inline Device* current_device() { return g_device_created ? &g_device : nullptr; }   // nullptr before CreateDevice
// The device for a function that needs one. A D3D call before CreateDevice is a guest bug the Xbox would crash on;
// this logs it and aborts.
inline Device& device() {
    if (!g_device_created) device_missing();
    return g_device;
}
// Stops the vblank source and frees everything the device owns (tests; the game never destroys its device).
void destroy_device();
// --d3d-discard (xd3d8::set_discard_recording, spec M18-D1): record no draw and no texture (present.cpp).
bool discard_recording();
// For Direct3D_CreateDevice only, which fills the device in before it counts as created.
Device& device_storage();
void mark_device_created();

// The bodies of D3DDevice_SetViewport and D3DDevice_SetTransform (state.cpp), for xd3d8's own calls with a value in
// host memory: SetRenderTarget's whole-target viewport, the default state's identity matrices. The entry points take
// guest addresses (spec M14-D3).
void set_viewport(const D3DVIEWPORT8& viewport);
void set_transform(DWORD state, const D3DMATRIX& matrix);

}  // namespace xd3d8::detail
