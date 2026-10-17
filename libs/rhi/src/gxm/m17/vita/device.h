#pragma once
// M17 native GXM renderer: the libgxm objects and memory every part of the Vita core shares (spec M17-D2, D3, D4a, D5,
// D13). Vita only. device_vita (plan Task 26) creates and destroys everything here; the display queue (Task 27), scenes
// and clears (Task 29) and draws (Task 30) use it and never allocate GPU memory themselves.
//
// One immediate context, used only by the render thread inside execute() (M17-D2). Every scene ends with the fragment
// notification `serials.word = serial`; `serials.submitted` is the newest serial handed to sceGxmEndScene and the only
// serial a sceGxmNotificationWait may name (it completes when the word *equals* the value, gxm/init.h); an older serial
// is only compared with the wrap-safe test serial_pending (slot_ring.h).
#include <psp2/gxm.h>
#include <psp2/kernel/sysmem.h>

#include <array>
#include <cstdint>
#include <vector>

namespace rhi::gxm::m17::vita {

// One memblock mapped once for the GPU (M17-D3), or, for render-target driver memory, left unmapped.
struct Span {
    SceUID uid = -1;         // the memblock; -1 when not allocated
    void* base = nullptr;    // sceKernelGetMemBlockBase
    uint32_t bytes = 0;      // the memblock's size (a granule multiple: CDRAM 256 KiB, contiguous 1 MiB)
    bool mapped = false;     // sceGxmMapMemory (or the USSE variants) succeeded on it
};

// The fragment notification word the scenes signal, and the serials (M17-D2, D5).
struct SceneSerials {
    volatile uint32_t* word = nullptr;   // one entry of sceGxmGetNotificationRegion()
    uint32_t next = 1;                   // the serial the next scene ends with
    uint32_t submitted = 0;              // the newest serial handed to sceGxmEndScene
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

constexpr uint32_t kFrameSlots = 3;           // M17-D5
constexpr uint32_t kDisplayBuffers = 3;       // M17-D13: displayQueueMaxPendingCount 3 until the depth trial
constexpr uint32_t kBackBufferWidth = 640, kBackBufferHeight = 480;
constexpr uint32_t kDisplayWidth = 960, kDisplayHeight = 544;

struct Device {
    SceGxmContext* context = nullptr;
    SceGxmShaderPatcher* patcher = nullptr;
    SceneSerials serials;

    // Context and patcher memory (M17-D3).
    Span parameter_buffer, vdm_ring, vertex_ring, fragment_ring, fragment_usse_ring;
    uint32_t fragment_usse_ring_offset = 0;
    Span patcher_buffer, patcher_vertex_usse, patcher_fragment_usse;
    uint32_t patcher_vertex_usse_offset = 0, patcher_fragment_usse_offset = 0;

    // Pools the renderer sub-allocates. The texture arena span is handed to TextureArena (texture_arena.h); its first
    // block also holds the constant default-attribute stream (M17-D9a), `default_attributes` points into it.
    Span texture_arena;
    void* default_attributes = nullptr;
    std::array<Span, kFrameSlots> frame_slots;   // USER_MAIN_PHYCONT_NC_RW, each ending in a 16-byte overfetch guard
    Span sequential_indices;                     // 65,536 uint16_t 0..65535 (M17-D5)
    Span target_pool;                            // colour and depth surfaces of RHI targets (M8-D3), scratch depth
    Span probe;                                  // --probe-frames only
    Span bank;                                   // the shader bank's GXPs, resident until unregistered (M17-D10)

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
};

}  // namespace rhi::gxm::m17::vita
