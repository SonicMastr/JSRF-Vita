#pragma once
// The D3D device (spec M3a §4.3). XDK 4134's device methods take no `this`: the device is an implicit global
// (notes §0 item 5), so xd3d8 has one Device and the pointer the game gets back from CreateDevice is a token it
// only passes to AddRef and Release (notes §1 rows 0x0018E460, 0x0018CDD0, 0x0018CDF0).
#include <rhi/rhi.h>
#include <xd3d8_back/back_recorder.h>
#include <xd3d8_back/packets.h>

#include <cstdint>
#include <vector>

#include "draw_snapshot.h"
#include "draw_stats.h"
#include "kernel_log.h"
#include "recorder.h"
#include "render_targets.h"
#include "resident_buffers.h"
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
    // vertex range plus 2 bytes an index (draw_plan.cpp), whatever the renderer then does with them.
    uint64_t run_bytes = 0;
};
// ImmediateVertex, one vertex of Begin/End: xd3d8_back/packets.h (End's packet carries them).

// MmQueryAllocationSize's answers for the vertex buffers draws read (draws.cpp stream_zero), remembered with the guest
// arena's block generation, under which every answer stays the same (xkrnl::arena_block_generation). The query takes
// the arena's lock and walks its block map, and every draw asked it (the front-cost audit's item 6; spec M18-D4.1).
// 256 entries, chosen by the buffer's page number: a vertex buffer is a whole-page Mm block (resources.cpp).
struct AllocationSizes {
    struct Entry {
        DWORD data = 0;
        uint32_t size = 0;
        uint64_t generation = ~uint64_t(0);   // none yet: the arena's generation never reaches all ones
    };
    Entry entries[256];
    // MmQueryAllocationSize(data), from the entry when it holds `data` at the arena's current generation.
    uint32_t size_of(DWORD data);
};

struct ImmediateDraw {   // Begin ... End (0x001996A0, 0x001996E0)
    bool active = false;
    DWORD primitive = 0;
    UINT data_calls = 0;                  // SetVertexData2f/4f calls, for M3a's "d3d: first Begin/End" line
    ImmediateVertex current;              // what SetVertexData last wrote to each register
    std::vector<ImmediateVertex> vertices;   // one per VERTEX write
};

// The back's door to the FrameQueue and the frame digest log (present.cpp): the services' queue and set_frame_finished's
// hook.
const FrameSink& front_frame_sink();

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
    // Spec M18-D4.1: the back, which records the frame (its recording, last frame's sizes, BackState: the fields of
    // `state` production reads, and the vertex constants), and the front's recorder, which hands it the packets. The
    // back is declared first: the recorder refers to it.
    BackRecorder back_recorder{front_frame_sink(), kernel_log()};
    Recorder recorder{back_recorder};
    bool recording_open = false;          // the front has opened a frame (OpenFrame + BeginPass) and not presented it
    rhi::Target pass_target;              // the target of the open pass (frame_builder.cpp)
    RenderTargets render_targets;         // off-screen targets by surface memory (spec M8-D3)
    uint64_t frames_presented = 0;
    StateBlock state;                     // what the setters recorded for M3b (state.cpp)
    DrawCounters draws;                   // draws the game issued, by kind (M3a, draws.cpp)
    DrawStats stats;                      // executed and skipped draws since the last `d3d: draws` line (M3b-D9)
    ImmediateDraw immediate;
    TextureCache texture_cache;           // rhi ids of the textures bound so far (spec M3b-D6)
    FrontSnapshot snapshot;               // the previous draw's snapshot, its generation and decisions (draw_snapshot.h)
    uint64_t snapshot_sent = 0;           // the generation of the last snapshot packet the back was sent
    // Spec M24-D1, the delta snapshot: the guarded bytes the back holds (the sum of the snapshot packets sent; zero, as
    // the back's, until the first), and the packed blocks of the packet being sent.
    uint8_t snapshot_back_bytes[kSnapshotBytes] = {};
    uint8_t snapshot_delta[kSnapshotBytes] = {};
    AllocationSizes allocation_sizes;     // the vertex buffers' sizes, by the arena's block generation (draws.cpp)
    ResidentBuffers resident_buffers;     // which vertex buffers draws name in place (spec M18-D4.11)
    VblankSource vblank;
};

// Spec M18-D4.1's entry check: the host stack of the thread that called CreateDevice, the front's (0, 0 before, or when
// the platform cannot tell). Every entry compares the address of one of its locals with it: two compares, no TLS.
extern uintptr_t g_front_stack_low;
extern uintptr_t g_front_stack_high;
// An entry from another thread: counted, logged once, then run as before (device.cpp).
void note_foreign_entry();
inline void check_front_entry() {
    const char probe = 0;
    const uintptr_t here = reinterpret_cast<uintptr_t>(&probe);
    if (g_front_stack_high != 0 && (here < g_front_stack_low || here >= g_front_stack_high)) note_foreign_entry();
}
// Whether the calling thread is the one that called CreateDevice, by its xplat thread id (device.cpp). False before
// CreateDevice: an unknown front is never the caller. For the calls that are rare and must be exact on every platform,
// such as stop_recorder, which drains the ring only on the front (spec M18-D4.3); the entry check keeps its two
// compares.
bool on_front_thread();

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
