#include "gxm/m17/vita/device_vita.h"

#include <psp2/display.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "gxm/m17/geometry_plan.h"
#include "gxm/m17/slot_ring.h"
#include "gxm/m17/vita/display_vita.h"

#if defined(JSRF_ENABLE_RAZOR) && !defined(JSRF_RAZOR_GPU_TRACE)
#include <xplat/profile.h>
#endif

namespace rhi::gxm::m17::vita {

namespace {

// xplat's libperf hooks, referenced only in a CPU-capture build: a GPU-timing build must not even link
// xplat::profile_frame, whose sceRazorCpuSync import is what the GPU-timing build leaves out (razor_vita.h).
ProfileHooks xplat_profile_hooks() {
    ProfileHooks hooks;
#if defined(JSRF_ENABLE_RAZOR) && !defined(JSRF_RAZOR_GPU_TRACE)
    hooks.start = &xplat::profile_initialize;
    hooks.stop = &xplat::profile_shutdown;
    hooks.frame = &xplat::profile_frame;
#endif
    return hooks;
}

// VitaSDK declares sceGxmInitialize's flag as an enum; Sony's gxm/init.h:44-46 (CPU_0 = 0, CPU_1 = 0x10000,
// CPU_2 = 0x20000) agrees. Spec M17-D14 names this value, and gate D15.1 checks the call accepts it.
static_assert(SCE_GXM_INITIALIZE_FLAG_DISPLAY_QUEUE_THREAD_AFFINITY_CPU_2 == 0x00020000u, "spec M17-D14");
static_assert(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW == 0x09408060, "CDRAM memblock type");
static_assert(SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW == 0x0D808060, "uncached contiguous memblock type");

bool gxm_ok(int status, const char* operation, std::string& err) {
    if (status >= 0) return true;
    char message[160];
    std::snprintf(message, sizeof message, "GXM %s failed: 0x%08X", operation, unsigned(status));
    err = message;
    return false;
}

void* patcher_host_alloc(void*, SceSize bytes) { return std::malloc(bytes); }
void patcher_host_free(void*, void* memory) { std::free(memory); }

// What create_device is working with: the device, its options, the log.
struct Build {
    Device& device;
    const DeviceOptions& options;
    std::string& err;

    void log(const std::string& line) const {
        if (options.log) options.log(line);
        else std::fprintf(stderr, "%s\n", line.c_str());
    }
};

// Allocates the budget's pool `name` as one memblock, maps it once the way its row says (spec M17-D3), and logs its line.
// `usse_offset` receives the USSE offset of a vertex or fragment USSE mapping.
bool allocate(Build& build, const std::string& name, Span& span, uint32_t* usse_offset = nullptr) {
    const Pool* pool = build.device.budget.find(name);
    if (!pool) {
        build.err = "gxm memory: the budget has no pool " + name;
        return false;
    }
    const SceKernelMemBlockType type = pool->memory == PoolMemory::Cdram ? SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW
                                                                         : SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW;
    const std::string block_name = "jsrf-gxm-" + name;
    span.uid = sceKernelAllocMemBlock(block_name.c_str(), type, pool->bytes, nullptr);
    if (span.uid < 0) {
        char message[200];
        std::snprintf(message, sizeof message, "gxm memory: cannot allocate %s (%u bytes of %s): 0x%08X", name.c_str(),
                      unsigned(pool->bytes), memory_name(pool->memory), unsigned(span.uid));
        build.err = message;
        span.uid = -1;
        return false;
    }
    span.bytes = pool->bytes;
    if (!gxm_ok(sceKernelGetMemBlockBase(span.uid, &span.base), "get a memblock base", build.err)) return false;

    // Each pool is mapped exactly once. Rings are mapped READ (the SDK says "mapped to the GPU with read access",
    // gxm/context.h); the parameter buffer and the render-target driver memory are not ours to map.
    int status = 0;
    switch (pool->mapping) {
        case PoolMapping::Read:
            status = sceGxmMapMemory(span.base, span.bytes, SCE_GXM_MEMORY_ATTRIB_READ);
            span.map_kind = MapKind::Gpu;
            break;
        case PoolMapping::ReadWrite:
            status = sceGxmMapMemory(span.base, span.bytes,
                                     SceGxmMemoryAttribFlags(SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE));
            span.map_kind = MapKind::Gpu;
            break;
        case PoolMapping::VertexUsse:
            status = sceGxmMapVertexUsseMemory(span.base, span.bytes, usse_offset);
            span.map_kind = MapKind::VertexUsse;
            break;
        case PoolMapping::FragmentUsse:
            status = sceGxmMapFragmentUsseMemory(span.base, span.bytes, usse_offset);
            span.map_kind = MapKind::FragmentUsse;
            break;
        case PoolMapping::ByLibgxm:
        case PoolMapping::Unmapped:
            break;
    }
    if (span.map_kind != MapKind::None) {
        if (!gxm_ok(status, ("map " + name).c_str(), build.err)) {
            span.map_kind = MapKind::None;
            return false;
        }
        span.mapped = true;
    }
    build.log(budget_line(*pool));
    return true;
}

// Unmaps the way the span was mapped, then frees its memblock.
void release(Span& span) {
    if (span.mapped) {
        switch (span.map_kind) {
            case MapKind::Gpu: (void)sceGxmUnmapMemory(span.base); break;
            case MapKind::VertexUsse: (void)sceGxmUnmapVertexUsseMemory(span.base); break;
            case MapKind::FragmentUsse: (void)sceGxmUnmapFragmentUsseMemory(span.base); break;
            case MapKind::None: break;
        }
    }
    if (span.uid >= 0) (void)sceKernelFreeMemBlock(span.uid);
    span = Span{};
}

uint32_t driver_memory_bytes(uint32_t width, uint32_t height, uint32_t scenes_per_frame) {
    SceGxmRenderTargetParams params{};
    params.width = uint16_t(width);
    params.height = uint16_t(height);
    params.scenesPerFrame = uint16_t(scenes_per_frame);
    params.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
    params.driverMemBlock = -1;   // only the size is asked
    unsigned bytes = 0;
    return sceGxmGetRenderTargetMemSize(&params, &bytes) >= 0 ? bytes : 0;
}

// ---- the steps of create_device, in the SDK's order ---------------------------------------------------------------

bool initialize_gxm(Build& build) {
    Device& device = build.device;
    SceGxmInitializeParams init{};
    init.flags = SCE_GXM_INITIALIZE_FLAG_DISPLAY_QUEUE_THREAD_AFFINITY_CPU_2;   // 0x00020000 (M17-D14)
    init.displayQueueMaxPendingCount = device.display_queue_depth;
    init.displayQueueCallback = &display_queue_callback;
    init.displayQueueCallbackDataSize = kDisplayEntryBytes;
    init.parameterBufferSize = build.options.budget.parameter_buffer_bytes;
    if (!gxm_ok(sceGxmInitialize(&init), "initialize", build.err)) return false;
    device.initialized = true;
    // Sony's gxm/init.h: the notification region is 512 words, zero at initialization. Every scene signals entry 0.
    volatile uint32_t* region = sceGxmGetNotificationRegion();
    if (!region) {
        build.err = "GXM notification region is unavailable";
        return false;
    }
    device.serials.word = region;
    *device.serials.word = 0;
    // The vertex notification of every scene (spec M17-D5a), two entries on: entry 1 is the probe copies' word.
    device.serials.vertex_word = region + kVertexWordOffset;
    *device.serials.vertex_word = 0;
    device.serials.next = 1;
    device.serials.submitted = 0;
    return true;
}

bool make_budget_and_check(Build& build) {
    // The host's frame arenas are pools of the budget too (logged, counted as memblocks), one per block, whole.
    BudgetOptions options = build.options.budget;
    options.frame_arena_bytes.clear();
    for (const ArenaBlock& block : build.options.frame_arenas)
        options.frame_arena_bytes.push_back(uint32_t(block.bytes + block.guard_bytes));
    if (!make_budget(options, driver_memory_bytes, build.device.budget, build.err)) return false;
    return check_budget(build.device.budget, build.err);
}

bool create_context(Build& build) {
    Device& device = build.device;
    const Budget& budget = device.budget;
    // Rings: VDM, vertex and fragment mapped READ, the fragment USSE ring as fragment USSE code (gxm/context.h).
    if (!allocate(build, "vdm-ring", device.vdm_ring) || !allocate(build, "vertex-ring", device.vertex_ring) ||
        !allocate(build, "fragment-ring", device.fragment_ring) ||
        !allocate(build, "fragment-usse-ring", device.fragment_usse_ring, &device.fragment_usse_ring_offset))
        return false;
    device.context_host_memory = std::calloc(1, SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE);
    if (!device.context_host_memory) {
        build.err = "GXM context host memory allocation failed";
        return false;
    }
    SceGxmContextParams params{};
    params.hostMem = device.context_host_memory;
    params.hostMemSize = SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE;
    params.vdmRingBufferMem = device.vdm_ring.base;
    params.vdmRingBufferMemSize = budget.find("vdm-ring")->requested;
    params.vertexRingBufferMem = device.vertex_ring.base;
    params.vertexRingBufferMemSize = budget.find("vertex-ring")->requested;
    params.fragmentRingBufferMem = device.fragment_ring.base;
    params.fragmentRingBufferMemSize = budget.find("fragment-ring")->requested;
    params.fragmentUsseRingBufferMem = device.fragment_usse_ring.base;
    params.fragmentUsseRingBufferMemSize = budget.find("fragment-usse-ring")->requested;
    params.fragmentUsseRingBufferOffset = device.fragment_usse_ring_offset;
    if (!gxm_ok(sceGxmCreateContext(&params, &device.context), "create context", build.err)) return false;
    // The W clamp and the two-sided state are NOT set here: DrawEmitter::scene_began sets both after every sceGxmBeginScene
    // (the form the M16 code validated on the device), so there is one place that decides them.
    return true;
}

bool create_patcher(Build& build) {
    Device& device = build.device;
    if (!allocate(build, "patcher-buffer", device.patcher_buffer) ||
        !allocate(build, "patcher-vertex-usse", device.patcher_vertex_usse, &device.patcher_vertex_usse_offset) ||
        !allocate(build, "patcher-fragment-usse", device.patcher_fragment_usse, &device.patcher_fragment_usse_offset))
        return false;
    SceGxmShaderPatcherParams params{};
    params.hostAllocCallback = &patcher_host_alloc;
    params.hostFreeCallback = &patcher_host_free;
    params.bufferMem = device.patcher_buffer.base;
    params.bufferMemSize = device.patcher_buffer.bytes;
    params.vertexUsseMem = device.patcher_vertex_usse.base;
    params.vertexUsseMemSize = device.patcher_vertex_usse.bytes;
    params.vertexUsseOffset = device.patcher_vertex_usse_offset;
    params.fragmentUsseMem = device.patcher_fragment_usse.base;
    params.fragmentUsseMemSize = device.patcher_fragment_usse.bytes;
    params.fragmentUsseOffset = device.patcher_fragment_usse_offset;
    return gxm_ok(sceGxmShaderPatcherCreate(&params, &device.patcher), "create shader patcher", build.err);
}

bool create_back_buffer(Build& build) {
    Device& device = build.device;
    if (!allocate(build, "back-buffer-color", device.back_color) ||
        !allocate(build, "back-buffer-depth", device.back_depth.memory))
        return false;
    if (!gxm_ok(sceGxmColorSurfaceInit(&device.back_surface, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
                                       SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,
                                       kBackBufferWidth, kBackBufferHeight, kBackBufferWidth, device.back_color.base),
                "initialize the back buffer colour surface", build.err))
        return false;
    // DF32_S8: a 32-bit float depth plane, then a separate 8-bit stencil plane (1,536,000 bytes = 640 x 480 x 5). The
    // stride is in samples and must be a multiple of the tile width, 32 (gxm/surface.h).
    uint8_t* depth_plane = static_cast<uint8_t*>(device.back_depth.memory.base);
    uint8_t* stencil_plane = depth_plane + size_t(kBackBufferWidth) * kBackBufferHeight * 4;
    return gxm_ok(sceGxmDepthStencilSurfaceInit(&device.back_depth.surface, SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8,
                                                SCE_GXM_DEPTH_STENCIL_SURFACE_LINEAR, kBackBufferWidth, depth_plane,
                                                stencil_plane),
                  "initialize the back buffer depth surface", build.err);
}

bool create_display_buffers(Build& build) {
    Device& device = build.device;
    for (uint32_t i = 0; i < kDisplayBuffers; ++i) {
        DisplayBuffer& buffer = device.display[i];
        if (!allocate(build, "display-buffer-" + std::to_string(i), buffer.memory)) return false;
        // Zeroed once: the bars beside the 725x544 rectangle stay black because nothing ever writes them again (M17-D13).
        std::memset(buffer.memory.base, 0, buffer.memory.bytes);
        if (!gxm_ok(sceGxmColorSurfaceInit(&buffer.surface, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
                                           SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,
                                           kDisplayTargetWidth, kDisplayTargetHeight, kDisplayTargetWidth, buffer.memory.base),
                    "initialize a display surface", build.err) ||
            !gxm_ok(sceGxmSyncObjectCreate(&buffer.sync), "create a display sync object", build.err))
            return false;
    }
    return true;
}

bool create_static_pools(Build& build) {
    Device& device = build.device;
    if (!allocate(build, "index-buffer", device.sequential_indices)) return false;

    // The texture arena: one block, READ only. Its first kArenaPrefixBytes hold the constant block (static_data.h);
    // TextureArena starts after them (Device::texture_arena_base).
    if (!allocate(build, "texture-arena", device.texture_arena)) return false;
    uint8_t* arena = static_cast<uint8_t*>(device.texture_arena.base);
    device.constant_block = arena + kZeroInputOffset;
    device.present_vertices = arena + kPresentVertexOffset;
    device.present_indices = arena + kPresentIndexOffset;

    if (build.device.budget.find("target-pool") && !allocate(build, "target-pool", device.target_pool)) return false;
    if (build.device.budget.find("bank") && !allocate(build, "bank", device.bank)) return false;
    if (build.device.budget.find("resident-mirror") && !allocate(build, "resident-mirror", device.resident_mirror))
        return false;
    if (build.device.budget.find("probe") && !allocate(build, "probe", device.probe)) return false;

    for (uint32_t i = 0; i < kFrameSlots; ++i)
        if (!allocate(build, "frame-slot-" + std::to_string(i), device.frame_slots[i])) return false;
    write_static_memory(device);
    return true;
}

// Spec M17-D5a item 1: the host's frame arenas, each mapped READ once as one whole block (arena and guard: an SGX
// overfetch past a run at the arena's end reads the guard). The host allocated them and frees them never; teardown only
// unmaps them (uid -1).
bool map_frame_arenas(Build& build) {
    Device& device = build.device;
    for (size_t i = 0; i < build.options.frame_arenas.size(); ++i) {
        const ArenaBlock& block = build.options.frame_arenas[i];
        const std::string name = "frame-arena-" + std::to_string(i);
        const Pool* pool = device.budget.find(name);
        if (!pool) {
            build.err = "gxm memory: the budget has no pool " + name;
            return false;
        }
        MappedArena arena;
        arena.block.base = block.data;
        arena.block.bytes = uint32_t(block.bytes + block.guard_bytes);
        arena.arena_bytes = uint32_t(block.bytes);
        if (!gxm_ok(sceGxmMapMemory(arena.block.base, arena.block.bytes, SCE_GXM_MEMORY_ATTRIB_READ),
                    ("map " + name).c_str(), build.err))
            return false;
        arena.block.mapped = true;
        arena.block.map_kind = MapKind::Gpu;
        device.frame_arenas.push_back(arena);
        build.log(budget_line(*pool));
    }
    return true;
}

// Spec M18-D4.11: the guest block, mapped READ once so that resident vertex runs are drawn where they lie. USER_RW
// memory is coherent with the GPU, which snoops the CPU's caches on a miss (SDK Graphics guide §3), so the game's
// writes need no flush; the front never lets a run the GPU may still read be written (M18-D4.11, the Lock waits). The
// host owns the block: teardown only unmaps it.
bool map_resident_memory(Build& build) {
    const ArenaBlock& block = build.options.resident_memory;
    if (!block.data) return true;
    Device& device = build.device;
    constexpr uint32_t kOverfetchMargin = 64;
    if (block.bytes <= kOverfetchMargin) {
        build.err = "gxm memory: the resident memory is too small to map";
        return false;
    }
    device.resident.block.base = block.data;
    device.resident.block.bytes = uint32_t(block.bytes);
    device.resident.arena_bytes = uint32_t(block.bytes) - kOverfetchMargin;
    if (!gxm_ok(sceGxmMapMemory(device.resident.block.base, device.resident.block.bytes, SCE_GXM_MEMORY_ATTRIB_READ),
                "map resident guest memory", build.err))
        return false;
    device.resident.block.mapped = true;
    device.resident.block.map_kind = MapKind::Gpu;
    build.log("gxm memory: resident guest memory read " + std::to_string(device.resident.block.bytes));
    return true;
}

bool create_render_targets(Build& build) {
    Device& device = build.device;
    for (const TargetSizeBudget& size : device.budget.sizes) {
        device.sizes.emplace_back();
        TargetSize& entry = device.sizes.back();
        entry.width = size.width;
        entry.height = size.height;
        entry.scenes_per_frame = size.scenes_per_frame;
        // Driver memory: one uncached contiguous memblock per target, left UNMAPPED (libgxm refuses a mapped one), and
        // rounded to 1 MiB by the budget (spec M17-D3).
        const std::string pool_name = "render-target-" + std::to_string(size.width) + "x" + std::to_string(size.height);
        if (!allocate(build, pool_name, entry.driver_memory)) return false;
        SceGxmRenderTargetParams params{};
        params.width = uint16_t(size.width);
        params.height = uint16_t(size.height);
        params.scenesPerFrame = uint16_t(size.scenes_per_frame);
        params.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
        params.driverMemBlock = entry.driver_memory.uid;
        if (!gxm_ok(sceGxmCreateRenderTarget(&params, &entry.target), "create a render target", build.err)) return false;
    }
    return true;
}

void log_free_memory(const Build& build) {
    SceKernelFreeMemorySizeInfo info{};
    info.size = sizeof info;
    const int status = sceKernelGetFreeMemorySize(&info);
    if (status < 0) {
        char message[96];
        std::snprintf(message, sizeof message, "gxm memory: free-memory query failed: 0x%08X", unsigned(status));
        build.log(message);
        return;
    }
    build.log(free_memory_line(info.size_user, info.size_cdram, info.size_phycont));
}

// A failed step: everything built so far is destroyed (Razor modules included) and the step's error stays in `err`.
bool fail(Device& device) {
    destroy_device(device);
    return false;
}

}  // namespace

void write_static_memory(Device& device) {
    // The sequential index buffer (spec M17-D5): every non-indexed draw reads 0, 1, 2, ... from it. Only values below
    // kMaxIndexedVertices (64,000) are ever read, and only those are written (VitaSDK gxm.h:931).
    uint16_t* sequential = static_cast<uint16_t*>(device.sequential_indices.base);
    for (uint32_t i = 0; i < kMaxIndexedVertices; ++i) sequential[i] = uint16_t(i);

    // The arena's first block: zero input, fixed-function defaults, white texel, present quad (static_data.h).
    fill_arena_prefix(static_cast<uint8_t*>(device.texture_arena.base));

    // Each frame slot ends in a zero guard (spec M17-D5).
    for (Span& slot : device.frame_slots)
        std::memset(static_cast<uint8_t*>(slot.base) + slot.bytes - kSlotGuardBytes, 0, kSlotGuardBytes);
}

bool create_device(Device& device, const DeviceOptions& options, std::string& err) {
    if (device.initialized || device.context) {
        err = "GXM device already created";
        return false;
    }
    if (options.display_queue_depth != 3 && options.display_queue_depth != 4) {
        err = "GXM display queue depth must be 3 or 4";
        return false;
    }
    device.display_queue_depth = options.display_queue_depth;
    Build build{device, options, err};

    // 1. The Razor contract comes before sceGxmInitialize (M17-D2).
    if (options.razor) {
        ProfileHooks given;
        given.start = options.profile_start;
        given.stop = options.profile_stop;
        given.frame = options.profile_frame;
        const ProfileHooks hooks = choose_profile_hooks(given, kRazorCapture, xplat_profile_hooks());
        if (!device.razor.load(hooks.start, err)) return false;
        device.profile_stop = hooks.stop;
        device.profile_frame = hooks.frame;
    }

    // 2. libgxm.
    if (!initialize_gxm(build)) return fail(device);

    // 3. The budget, then the pools. The parameter buffer is libgxm's own allocation inside sceGxmInitialize; it is
    // the budget's first line.
    if (!make_budget_and_check(build)) return fail(device);
    device.parameter_buffer.bytes = device.budget.pools.front().bytes;
    build.log(budget_line(device.budget.pools.front()));

    // 4-6. The objects, in the order the budget lists their pools.
    if (!create_context(build) || !create_patcher(build) || !create_back_buffer(build) ||
        !create_display_buffers(build) || !create_static_pools(build) || !create_render_targets(build))
        return fail(device);

    // 7. The host's frame arenas (spec M17-D5a).
    if (!map_frame_arenas(build) || !map_resident_memory(build)) return fail(device);

    // 8. What is left.
    log_free_memory(build);
    return true;
}

void finish_device(Device& device) {
    if (device.gpu_idle) return;
    device.gpu_idle = true;
    // The GPU is idle first: this is the only sceGxmFinish (spec M17-D2), and the caller has no scene open.
    if (device.context) sceGxmFinish(device.context);
    // The display queue drains, then scan-out stops before the display buffers' memory is freed (SDK guide 7.3).
    if (device.initialized) (void)sceGxmDisplayQueueFinish();
    if (device.display_started) {
        (void)sceDisplaySetFrameBuf(nullptr, SCE_DISPLAY_SETBUF_NEXTFRAME);
        (void)sceDisplayWaitSetFrameBuf();
    }
}

void destroy_device(Device& device) {
    finish_device(device);   // a no-op when the renderer already did it, before releasing its programs
    // SDK guide 3.1: sync objects, shader patcher, render targets, context; then memory; then sceGxmTerminate.
    for (DisplayBuffer& buffer : device.display)
        if (buffer.sync) (void)sceGxmSyncObjectDestroy(buffer.sync);
    if (device.patcher) (void)sceGxmShaderPatcherDestroy(device.patcher);
    for (TargetSize& size : device.sizes) {
        if (size.target) (void)sceGxmDestroyRenderTarget(size.target);
        release(size.driver_memory);
    }
    if (device.context) (void)sceGxmDestroyContext(device.context);
    std::free(device.context_host_memory);

    Span* spans[] = {&device.vdm_ring,        &device.vertex_ring,           &device.fragment_ring,
                     &device.fragment_usse_ring, &device.patcher_buffer,     &device.patcher_vertex_usse,
                     &device.patcher_fragment_usse, &device.texture_arena,   &device.sequential_indices,
                     &device.target_pool,     &device.probe,                 &device.bank,
                     &device.resident_mirror,
                     &device.back_color,      &device.back_depth.memory};
    for (Span* span : spans) release(*span);
    for (DisplayBuffer& buffer : device.display) release(buffer.memory);
    for (Span& slot : device.frame_slots) release(slot);
    for (MappedArena& arena : device.frame_arenas) release(arena.block);   // unmapped only: the host's memblock
    release(device.resident.block);                                         // unmapped only: the guest block

    if (device.initialized) (void)sceGxmTerminate();
    // Only after sceGxmTerminate, and on an init failure too (spec M17-D2).
    device.razor.unload(device.profile_stop);

    device = Device{};
}

}  // namespace rhi::gxm::m17::vita
