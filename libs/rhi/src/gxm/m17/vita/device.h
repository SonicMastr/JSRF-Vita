#pragma once
// M17 native GXM renderer: the libgxm objects and memory every part of the Vita core shares (spec M17-D2, D3, D4a, D5,
// D13). Vita only. device_vita (plan Task 26) creates and destroys everything here; the display queue (Task 27), scenes
// and clears (Task 29) and draws (Task 30) use it and never allocate GPU memory themselves.
//
// One immediate context, used only by the render thread inside execute() (M17-D2). Every scene ends with the fragment
// notification `serials.word = serial` and the vertex notification `serials.vertex_word = serial` (M17-D5a);
// `serials.submitted` is the newest serial handed to sceGxmEndScene and the only serial a sceGxmNotificationWait may name
// (it completes when the word *equals* the value, gxm/init.h); an older serial is only compared with the wrap-safe test
// serial_pending (slot_ring.h).
#include <psp2/gxm.h>
#include <psp2/kernel/sysmem.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

#include "gxm/m17/budget.h"
#include "gxm/m17/pass_plan.h"
#include "gxm/m17/static_data.h"
#include "gxm/m17/vita/razor_vita.h"

namespace rhi::gxm::m17::vita {

// How a memblock was made visible to the GPU, so that teardown unmaps it the same way.
enum class MapKind : uint8_t { None, Gpu, VertexUsse, FragmentUsse };

// One memblock mapped once for the GPU (M17-D3), or, for render-target driver memory, left unmapped. device_vita owns
// every Span below that has a memblock (uid >= 0) and frees it at teardown. A range a task carves out of a pool (a
// surface of `target_pool`, a scratch depth surface) is a Span with uid -1 and mapped false: teardown ignores it.
struct Span {
    SceUID uid = -1;         // the memblock; -1 when not allocated
    void* base = nullptr;    // sceKernelGetMemBlockBase
    uint32_t bytes = 0;      // the memblock's size (a granule multiple: CDRAM 256 KiB, contiguous 1 MiB)
    bool mapped = false;     // sceGxmMapMemory (or the USSE variants) succeeded on it
    MapKind map_kind = MapKind::None;   // which of them (device_vita unmaps accordingly)
};

// The notification words, as offsets from SceneSerials::word in sceGxmGetNotificationRegion(): the scenes' fragment
// notification at +0, the probe and read-back copies' at +1 (renderer_vita.cpp) and the scenes' vertex notification at
// +2 (spec M17-D5a).
constexpr size_t kVertexWordOffset = 2;

// The notification words the scenes signal, and the serials (M17-D2, D5, D5a).
struct SceneSerials {
    volatile uint32_t* word = nullptr;          // one entry of sceGxmGetNotificationRegion(): fragment work done
    // word + kVertexWordOffset: the vertex work of the scene with that serial is done, so the GPU reads nothing more of
    // the frame arenas it drew from (SDK graphics guide 11.2; spec M17-D5a item 4). Same serials, reached sooner.
    volatile uint32_t* vertex_word = nullptr;
    uint32_t next = 1;                          // the serial the next scene ends with
    uint32_t submitted = 0;                     // the newest serial handed to sceGxmEndScene
};

// A DF32_S8 depth/stencil surface with its memory (M17-D4a).
struct DepthSurface {
    Span memory;
    SceGxmDepthStencilSurface surface{};
    bool written = false;   // first-use flag (rhi::detail::first_use_clear)
    bool stored = false;    // an earlier scene stored it (force load is legal)
};

// One SceGxmRenderTarget per (width, height, no MSAA), shared by every RHI target, the back buffer and the present of
// that size (M17-D3). `scenes_per_frame` is the census maximum plus headroom, capped at 8, and the scenes begun on
// this size in the current frame are counted against it.
struct TargetSize {
    uint32_t width = 0, height = 0;
    SceGxmRenderTarget* target = nullptr;
    Span driver_memory;                  // USER_MAIN_PHYCONT_NC_RW, unmapped, sceGxmGetRenderTargetMemSize rounded to 1 MiB
    uint32_t scenes_per_frame = 0;
    uint32_t scenes_this_frame = 0;
    DepthSurface scratch_depth;          // for depth-less colour targets of this size, created on first need
};

// One display buffer of the queue (M17-D13): 960x544 A8B8G8R8, pitch 960, zeroed once at allocation.
struct DisplayBuffer {
    Span memory;
    SceGxmColorSurface surface{};
    SceGxmSyncObject* sync = nullptr;
};

// A frame arena (spec M17-D5a): a memblock the Vita host allocated at boot and lent to one frame recording's arena, which
// create_device maps READ so that the draws read the recording's vertex and index runs in place. The host owns the
// memblock (`block.uid` is -1: teardown unmaps it and never frees it). The recording uses its first `arena_bytes`; the
// rest of the block is the overfetch guard (the SGX may read up to 3 bytes past an attribute, M17-D5), mapped with it.
struct MappedArena {
    Span block;
    uint32_t arena_bytes = 0;
};

constexpr uint32_t kFrameSlots = 3;           // M17-D5
constexpr uint32_t kDisplayBuffers = 3;       // M17-D13: displayQueueMaxPendingCount 3 until the depth trial

struct Device {
    SceGxmContext* context = nullptr;
    SceGxmShaderPatcher* patcher = nullptr;
    SceneSerials serials;

    // Context and patcher memory (M17-D3).
    Span parameter_buffer, vdm_ring, vertex_ring, fragment_ring, fragment_usse_ring;
    uint32_t fragment_usse_ring_offset = 0;
    Span patcher_buffer, patcher_vertex_usse, patcher_fragment_usse;
    uint32_t patcher_vertex_usse_offset = 0, patcher_fragment_usse_offset = 0;

    // Pools the renderer sub-allocates. The texture arena span is handed to TextureArena (texture_arena.h) from
    // texture_arena_base(): its first block, kArenaPrefixBytes (static_data.h), holds the constant block (zero input,
    // fixed-function defaults, white texel, present quad). `constant_block` is the start of that block: stream 1 of the
    // programs that read it, and the offsets of static_data.h are from it.
    Span texture_arena;
    void* constant_block = nullptr;
    std::array<Span, kFrameSlots> frame_slots;   // USER_MAIN_PHYCONT_NC_RW, each ending in a kSlotGuardBytes overfetch guard
    Span sequential_indices;                     // 0, 1, 2 ... 63,999 as uint16_t (M17-D5; psp2/gxm.h:931)
    Span target_pool;                            // colour and depth surfaces of RHI targets (M8-D3), scratch depth
    Span probe;                                  // --probe-frames only
    Span bank;                                   // the shader bank's GXPs, resident until unregistered (M17-D10)
    Span resident_mirror;                        // spec M18-D4.13: copies of resident vertex runs (resident_mirror.h)
    std::vector<MappedArena> frame_arenas;       // the host's, mapped READ (M17-D5a); empty on a desktop
    // The guest block, mapped READ (spec M18-D4.11): resident vertex runs are drawn where they lie. Its arena_bytes
    // keeps a 64-byte tail no run may reach, the overfetch margin (the SGX reads up to 3 bytes past an attribute,
    // M17-D5). block.base null: none.
    MappedArena resident;

    // The back buffer: 640x480 colour + DF32_S8 depth/stencil (M17-D3, D4a).
    Span back_color;
    SceGxmColorSurface back_surface{};
    bool back_written = false;
    DepthSurface back_depth;

    // Render targets by size; the 640x480 and 960x544 sizes exist from start.
    std::vector<TargetSize> sizes;

    // The display queue (Task 27).
    std::array<DisplayBuffer, kDisplayBuffers> display;
    uint32_t display_back = 0;   // the buffer the next present draws into

    // ---- Added by Task 26 (device_vita.cpp owns them)
    bool initialized = false;                  // sceGxmInitialize succeeded (sceGxmTerminate is owed)
    bool gpu_idle = false;                     // finish_device ran: the one sceGxmFinish is spent (M17-D2)
    uint32_t display_queue_depth = 3;          // displayQueueMaxPendingCount: 3 or 4 (M17-D13)
    void* context_host_memory = nullptr;       // SceGxmContextParams::hostMem, freed after the context
    RazorModules razor;                        // the Razor contract (M17-D2); razor.active() = under Razor
    void (*profile_stop)() = nullptr;          // libperf's stop, run after sceGxmTerminate (null: none was started)
    void (*profile_frame)() = nullptr;         // Razor's CPU frame boundary, once a displayed frame (null: none)
    Budget budget;                             // the pool table this device was built from (budget.h)
    // The arena's first kArenaPrefixBytes hold constant data; the TextureArena starts after them.
    uint8_t* texture_arena_base() const;
    uint32_t texture_arena_bytes() const;
    // The 960x544 size is `sizes[1]`; this finds any size.
    TargetSize* find_size(uint32_t width, uint32_t height);
    const TargetSize* find_size(uint32_t width, uint32_t height) const;

    // ---- Added by Task 27 (display_vita.cpp owns them)
    void* present_vertices = nullptr;          // 4 PresentVertex in the arena's first block (present_plan.h)
    void* present_indices = nullptr;           // 6 uint16_t, likewise
    SceGxmTexture present_source{};            // the 640x480 back buffer as a bilinear, clamped linear texture
    SceGxmDepthStencilSurface present_depth{}; // disabled: the present scene has no depth surface
    uint32_t display_front = 0;                // the buffer on screen (or queued to be)
    bool display_started = false;              // start_display ran: scan-out is ours
    // The display queue callback cannot call libgxm, so it leaves a failure here for the next present to report. A
    // heap cell: the callback's payload carries its address, which must not change when a Device is moved.
    std::unique_ptr<std::atomic<int>> display_error = std::make_unique<std::atomic<int>>(0);
};

inline uint8_t* Device::texture_arena_base() const {
    return static_cast<uint8_t*>(texture_arena.base) + kArenaPrefixBytes;
}
inline uint32_t Device::texture_arena_bytes() const { return texture_arena.bytes - kArenaPrefixBytes; }
inline TargetSize* Device::find_size(uint32_t width, uint32_t height) {
    return const_cast<TargetSize*>(static_cast<const Device*>(this)->find_size(width, height));
}
inline const TargetSize* Device::find_size(uint32_t width, uint32_t height) const {
    for (const TargetSize& size : sizes)
        if (size.width == width && size.height == height) return &size;
    return nullptr;
}

}  // namespace rhi::gxm::m17::vita
