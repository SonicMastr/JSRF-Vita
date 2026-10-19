// The libgxm shim tests of plan Task 26: device initialization, the memory budget, render targets and the Razor contract
// (spec M17-D2, D3, D4, D13, D14). They drive libs/rhi/src/gxm/m17/vita/device_vita.cpp through the recording shim.
#include <algorithm>
#include <set>

#include "m17_fixture.h"

using namespace m17test;

namespace {

constexpr uint32_t kMiB = 1u << 20;

int code(SceSysmoduleErrorCode value) { return static_cast<int>(value); }

// The hooks stand in for xplat::profile_initialize / profile_shutdown: they note how many shim calls had been recorded.
size_t g_profile_started_at = SIZE_MAX, g_profile_stopped_at = SIZE_MAX;
int fake_profile_start() {
    g_profile_started_at = shim_calls().size();
    return 0;
}
int failing_profile_start() { return -1; }
void fake_profile_stop() { g_profile_stopped_at = shim_calls().size(); }
void fake_profile_frame() {}   // stands in for xplat::profile_frame (sceRazorCpuSync)

void reset_profile_marks() { g_profile_started_at = g_profile_stopped_at = SIZE_MAX; }

size_t first_call_after(const char* name, size_t after) {
    const std::vector<GxmCall>& calls = shim_calls();
    for (size_t i = after + 1; i < calls.size(); ++i)
        if (calls[i].name == name) return i;
    return SIZE_MAX;
}

}  // namespace

GXM_TEST("create_device logs the budget's pool lines in allocation order, then the free memory line") {
    DeviceFixture fixture;
    fixture.create_ok();
    const std::vector<std::string> expected = m17::budget_lines(fixture.device.budget);
    require(fixture.log.size() == expected.size() + 1, "one line per pool and the free line");
    for (size_t i = 0; i < expected.size(); ++i) require(fixture.log[i] == expected[i], "line " + std::to_string(i) + ": " + fixture.log[i]);
    require(fixture.log.back().rfind("gxm memory: free user ", 0) == 0 &&
                fixture.log.back().find(", cdram ") != std::string::npos &&
                fixture.log.back().find(", contiguous ") != std::string::npos,
            "the last line is the free line: " + fixture.log.back());
    // The free line reports what is left: the shim's budgets minus what the pools took (the parameter buffer is
    // libgxm's own allocation, which the shim does not model).
    const size_t cdram_free = (112u << 20) - shim_memory_in_use(ShimMemory::Cdram);
    const size_t contiguous_free = (26u << 20) - shim_memory_in_use(ShimMemory::PhysicallyContiguous);
    require(fixture.log.back().find(", cdram " + std::to_string(cdram_free)) != std::string::npos, "cdram free: " + fixture.log.back());
    require(fixture.log.back().find(", contiguous " + std::to_string(contiguous_free)) != std::string::npos,
            "contiguous free: " + fixture.log.back());
    require(fixture.log.front() == "gxm memory: parameter-buffer cdram libgxm 16777216", "libgxm's parameter buffer first");
    require_clean();
}

GXM_TEST("the pools are the budget's: contiguous 8 of 26 MiB, one memblock per pool, spec M17-D3 mapping attributes") {
    DeviceFixture fixture;
    fixture.create_ok();
    const vita::Device& device = fixture.device;
    require(shim_memory_in_use(ShimMemory::PhysicallyContiguous) == 8 * kMiB, "3 frame slots of 2 MiB and two 1 MiB driver blocks");
    require(device.budget.contiguous_bytes == 8 * kMiB, "and the budget said so");
    require(shim_memory_in_use(ShimMemory::Cdram) == device.budget.cdram_bytes - 16 * kMiB, "CDRAM: every pool but libgxm's parameter buffer");
    require(shim_memblock_count() == device.budget.memblocks, "memblocks == the budget's count");
    require(shim_count("sceKernelAllocMemBlock") == device.budget.memblocks, "and one alloc call each");
    // Frame slots are uncached contiguous memory, the texture arena is CDRAM.
    for (const vita::Span& slot : device.frame_slots) require(slot.bytes == 2 * kMiB && slot.base != nullptr, "frame slot");
    require(device.texture_arena.bytes == 24 * kMiB, "texture arena 24 MiB");
    require(device.texture_arena_bytes() == 24 * kMiB - m17::kArenaPrefixBytes, "less the constant prefix");
    require(reinterpret_cast<uintptr_t>(device.texture_arena_base()) % 64 == 0, "the arena starts on a granule");
    require(device.back_color.bytes == 1310720 && device.back_depth.memory.bytes == 1572864, "back buffer pools rounded to 256 KiB");
    require_clean();
}

GXM_TEST("every pool is mapped exactly once, with the attribute its row says") {
    DeviceFixture fixture;
    fixture.create_ok();
    const vita::Device& device = fixture.device;

    // The shim's view: ranges currently mapped. Each non-render-target memblock appears exactly once.
    const std::vector<ShimMapping> mappings = shim_mappings();
    size_t gpu = 0, vertex_usse = 0, fragment_usse = 0;
    std::set<const void*> bases;
    for (const ShimMapping& mapping : mappings) {
        require(bases.insert(mapping.base).second, "a base mapped twice");
        if (std::string(mapping.kind) == "gpu") ++gpu;
        else if (std::string(mapping.kind) == "vertex usse") ++vertex_usse;
        else if (std::string(mapping.kind) == "fragment usse") ++fragment_usse;
    }
    require(vertex_usse == 1, "the patcher's vertex USSE pool");
    require(fragment_usse == 2, "the fragment USSE ring and the patcher's fragment USSE pool");
    require(gpu + vertex_usse + fragment_usse == mappings.size(), "no other kind");
    require(shim_count("sceGxmMapMemory") == gpu, "one sceGxmMapMemory per GPU pool");
    require(shim_count("sceGxmMapVertexUsseMemory") == 1 && shim_count("sceGxmMapFragmentUsseMemory") == 2, "USSE maps");
    // Every memblock is mapped, except the render-target driver memory.
    require(shim_memblock_count() == mappings.size() + device.sizes.size(), "all memblocks mapped but the render targets'");

    // The attribute of each map call, found by base address.
    auto attribute_of = [&](const void* base) {
        for (size_t index : find_all("sceGxmMapMemory"))
            if (shim_calls()[index].args[0] == pointer_bits(base)) return shim_calls()[index].args[2];
        return uint64_t(~0ull);
    };
    constexpr uint64_t kRead = SCE_GXM_MEMORY_ATTRIB_READ, kReadWrite = SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE;
    require(attribute_of(device.texture_arena.base) == kRead, "texture arena READ");
    require(attribute_of(device.sequential_indices.base) == kRead, "index buffer READ");
    for (const vita::Span& slot : device.frame_slots) require(attribute_of(slot.base) == kRead, "frame slot READ");
    require(attribute_of(device.vdm_ring.base) == kRead && attribute_of(device.vertex_ring.base) == kRead &&
                attribute_of(device.fragment_ring.base) == kRead,
            "rings READ (gxm/context.h: mapped to the GPU with read access)");
    require(attribute_of(device.patcher_buffer.base) == kReadWrite, "patcher buffer READ|WRITE");
    require(attribute_of(device.back_color.base) == kReadWrite && attribute_of(device.back_depth.memory.base) == kReadWrite,
            "back buffer READ|WRITE");
    for (const vita::DisplayBuffer& buffer : device.display) require(attribute_of(buffer.memory.base) == kReadWrite, "display READ|WRITE");
    // The USSE offsets the shim handed out reached the context and the patcher.
    const SceGxmContextParams context = blob_as<SceGxmContextParams>(shim_calls()[shim_find("sceGxmCreateContext")], 0);
    require(context.fragmentUsseRingBufferOffset == device.fragment_usse_ring_offset &&
                context.fragmentUsseRingBufferMem == device.fragment_usse_ring.base,
            "fragment USSE ring offset");
    require(context.vdmRingBufferMem == device.vdm_ring.base && context.vertexRingBufferMem == device.vertex_ring.base &&
                context.fragmentRingBufferMem == device.fragment_ring.base,
            "ring memory");
    require(context.vdmRingBufferMemSize == device.budget.find("vdm-ring")->requested &&
                context.vertexRingBufferMemSize == device.budget.find("vertex-ring")->requested &&
                context.fragmentRingBufferMemSize == device.budget.find("fragment-ring")->requested &&
                context.fragmentUsseRingBufferMemSize == device.budget.find("fragment-usse-ring")->requested,
            "ring sizes are the budget's");
    require(context.hostMem != nullptr && context.hostMemSize >= SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE, "context host memory");
    const SceGxmShaderPatcherParams patcher = blob_as<SceGxmShaderPatcherParams>(shim_calls()[shim_find("sceGxmShaderPatcherCreate")], 0);
    require(patcher.bufferMem == device.patcher_buffer.base && patcher.bufferMemSize == device.patcher_buffer.bytes, "patcher buffer");
    require(patcher.vertexUsseMem == device.patcher_vertex_usse.base && patcher.vertexUsseOffset == device.patcher_vertex_usse_offset &&
                patcher.vertexUsseMemSize == device.patcher_vertex_usse.bytes,
            "patcher vertex USSE");
    require(patcher.fragmentUsseMem == device.patcher_fragment_usse.base &&
                patcher.fragmentUsseOffset == device.patcher_fragment_usse_offset,
            "patcher fragment USSE");
    require(patcher.hostAllocCallback != nullptr && patcher.hostFreeCallback != nullptr, "patcher host callbacks");
    require_clean();
}

GXM_TEST("sceGxmInitialize gets the flag 0x00020000, the display callback and the queue depth") {
    {
        DeviceFixture fixture;
        fixture.create_ok();
        const SceGxmInitializeParams params = blob_as<SceGxmInitializeParams>(shim_calls()[shim_find("sceGxmInitialize")], 0);
        require(params.flags == 0x00020000u, "spec M17-D14: DISPLAY_QUEUE_THREAD_AFFINITY_CPU_2");
        require(params.displayQueueMaxPendingCount == 3, "depth 3 by default");
        require(params.displayQueueCallback == &vita::display_queue_callback, "the display callback");
        require(params.displayQueueCallbackDataSize == vita::kDisplayEntryBytes, "its payload size");
        require(params.displayQueueMaxPendingCount * params.displayQueueCallbackDataSize <= 512, "SDK: at most 512 bytes");
        require(params.parameterBufferSize == 16 * kMiB, "16 MiB parameter buffer");
        require_clean();
    }
    {
        DeviceFixture fixture;
        fixture.options.display_queue_depth = 4;
        fixture.create_ok();
        require(blob_as<SceGxmInitializeParams>(shim_calls()[shim_find("sceGxmInitialize")], 0).displayQueueMaxPendingCount == 4,
                "depth 4 for the trial (spec M17-D13)");
        require(fixture.device.display.size() == 3, "still three display buffers");
        require_clean();
    }
    {
        DeviceFixture fixture;
        fixture.options.display_queue_depth = 5;
        require(!fixture.create() && fixture.err.find("3 or 4") != std::string::npos, "other depths are refused: " + fixture.err);
        require(shim_calls().empty(), "before any libgxm call");
    }
}

GXM_TEST("the notification word is an entry of the region, and the first serial is 1") {
    DeviceFixture fixture;
    fixture.create_ok();
    const vita::Device& device = fixture.device;
    volatile unsigned* region = sceGxmGetNotificationRegion();
    require(device.serials.word != nullptr && device.serials.word >= region && device.serials.word < region + kShimNotificationCount,
            "inside the region");
    require(*device.serials.word == 0 && device.serials.next == 1 && device.serials.submitted == 0, "nothing submitted yet");
    // Spec M17-D5a: the vertex notification word is entry 2 after it (entry 1 is the probe copies'), zeroed.
    require(device.serials.vertex_word == device.serials.word + vita::kVertexWordOffset && vita::kVertexWordOffset == 2,
            "the vertex word is two entries on");
    require(device.serials.vertex_word < region + kShimNotificationCount && *device.serials.vertex_word == 0,
            "inside the region, zero");
}

GXM_TEST("create_device leaves the W clamp and the two-sided state to the scenes") {
    // DrawEmitter::scene_began sets both after every sceGxmBeginScene (the form the M16 code validated on the device); the
    // device does not set them a second time, so there is one place that decides them (M17 integration, draw tests).
    DeviceFixture fixture;
    fixture.create_ok();
    require(shim_find("sceGxmSetWClampEnable") == SIZE_MAX, "no W clamp call at creation");
    require(shim_find("sceGxmSetTwoSidedEnable") == SIZE_MAX, "no two-sided call at creation");
    require_clean();
}

GXM_TEST("render-target driver memory is unmapped, one memblock per target") {
    DeviceFixture fixture;
    fixture.create_ok();
    const vita::Device& device = fixture.device;
    const std::vector<size_t> creates = find_all("sceGxmCreateRenderTarget");
    require(creates.size() == device.sizes.size() && creates.size() == 2, "one render target for 640x480 and one for 960x544");
    std::set<SceUID> blocks;
    for (size_t i = 0; i < creates.size(); ++i) {
        const SceGxmRenderTargetParams params = blob_as<SceGxmRenderTargetParams>(shim_calls()[creates[i]], 0);
        const vita::TargetSize& size = device.sizes[i];
        require(params.width == size.width && params.height == size.height, "size");
        require(params.driverMemBlock == size.driver_memory.uid && params.driverMemBlock >= 0, "the driver memory is a memblock");
        require(blocks.insert(params.driverMemBlock).second, "one memblock per target");
        require(!shim_memblock_is_mapped(params.driverMemBlock), "and it is not mapped");
        require(!size.driver_memory.mapped && size.driver_memory.bytes % kMiB == 0 && size.driver_memory.bytes >= kMiB,
                "rounded to 1 MiB");
        require(params.multisampleMode == SCE_GXM_MULTISAMPLE_NONE, "no MSAA");
        require(size.target != nullptr, "target created");
    }
    require(device.sizes[0].width == 640 && device.sizes[0].height == 480 && device.sizes[1].width == 960 &&
                device.sizes[1].height == 544,
            "the two sizes that exist from start");
    require(device.find_size(960, 544) == &device.sizes[1] && device.find_size(512, 512) == nullptr, "find_size");
    require_clean();
}

GXM_TEST("scenesPerFrame is per size and capped at 8") {
    DeviceFixture fixture;
    fixture.options.budget.frame_slot_bytes = 4 * kMiB;   // room in the 26 MiB of contiguous memory for four sizes
    fixture.options.budget.extra_sizes.push_back({512, 512, 3});
    fixture.options.budget.extra_sizes.push_back({256, 256, 50});
    fixture.create_ok();
    const std::vector<size_t> creates = find_all("sceGxmCreateRenderTarget");
    require(creates.size() == 4, "four sizes");
    const unsigned expected[] = {2, 2, 4, 8};
    for (size_t i = 0; i < 4; ++i) {
        const SceGxmRenderTargetParams params = blob_as<SceGxmRenderTargetParams>(shim_calls()[creates[i]], 0);
        require(params.scenesPerFrame == expected[i], "scenesPerFrame of size " + std::to_string(i));
        require(fixture.device.sizes[i].scenes_per_frame == expected[i], "and the device keeps it");
    }
    require_clean();
}

GXM_TEST("a budget that does not fit fails with a clear error before anything is allocated") {
    {
        DeviceFixture fixture;
        fixture.options.budget.texture_arena_bytes = 120 * kMiB;
        require(!fixture.create(), "CDRAM over 112 MiB");
        require(fixture.err.find("CDRAM") != std::string::npos && fixture.err.find("texture-arena") != std::string::npos,
                "names the pool: " + fixture.err);
        require(shim_count("sceKernelAllocMemBlock") == 0 && shim_memblock_count() == 0, "nothing allocated");
        require(shim_count("sceGxmTerminate") == 1, "libgxm initialized for the driver sizes, and terminated again");
        require_clean();
    }
    {
        DeviceFixture fixture;
        // 2 MiB slots leave room for eighteen sizes beyond 640x480 and 960x544 (spec M17-D5a item 5); a nineteenth does
        // not fit.
        for (uint32_t i = 1; i <= 18; ++i) fixture.options.budget.extra_sizes.push_back({64 * i, 32, 1});
        fixture.options.budget.extra_sizes.push_back({64, 64, 1});
        require(!fixture.create(), "contiguous over 26 MiB");
        require(fixture.err.find("contiguous") != std::string::npos && fixture.err.find("render-target-64x64") != std::string::npos,
                "names the pool: " + fixture.err);
        require(shim_memblock_count() == 0, "nothing allocated");
        require_clean();
    }
}

GXM_TEST("the host's frame arenas are mapped READ once, logged, unmapped at teardown and never freed") {
    // Spec M17-D5a item 1: the Vita host allocates one USER_RW_UNCACHE memblock per recording at boot and lends it to the
    // recording's arena; the renderer maps each once, READ, when it creates the device. The last 4 KiB page of each is
    // the overfetch guard, mapped with it.
    DeviceFixture fixture;
    std::vector<SceUID> uids;
    for (int i = 0; i < 3; ++i) {
        const SceUID uid = sceKernelAllocMemBlock("frame arena", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, 8 * kMiB, nullptr);
        void* base = nullptr;
        require(uid >= 0 && sceKernelGetMemBlockBase(uid, &base) == SCE_OK, "the host's block");
        uids.push_back(uid);
        fixture.options.frame_arenas.push_back(rhi::ArenaBlock{static_cast<uint8_t*>(base), 8 * kMiB - 4096, 4096});
    }
    fixture.create_ok();
    const vita::Device& device = fixture.device;
    require(device.frame_arenas.size() == 3, "three frame arenas");
    for (size_t i = 0; i < 3; ++i) {
        const vita::MappedArena& arena = device.frame_arenas[i];
        require(arena.block.base == fixture.options.frame_arenas[i].data && arena.block.bytes == 8 * kMiB,
                "the whole block, guard included");
        require(arena.arena_bytes == 8 * kMiB - 4096, "of which the arena");
        require(arena.block.uid == -1 && arena.block.mapped, "mapped, not owned");
        require(shim_memblock_is_mapped(uids[i]), "the shim sees it mapped");
        const std::string line = "gxm memory: frame-arena-" + std::to_string(i) + " uncached-main read 8388608";
        require(std::find(fixture.log.begin(), fixture.log.end(), line) != fixture.log.end(), "logged: " + line);
    }
    size_t reads = 0;
    for (size_t index : find_all("sceGxmMapMemory")) {
        const GxmCall& call = shim_calls()[index];
        for (const rhi::ArenaBlock& block : fixture.options.frame_arenas)
            if (call.args[0] == pointer_bits(block.data)) {
                require(call.args[1] == 8 * kMiB && call.args[2] == SCE_GXM_MEMORY_ATTRIB_READ, "READ, the whole block");
                ++reads;
            }
    }
    require(reads == 3, "each mapped exactly once");
    require(device.budget.memblocks == shim_memblock_count(), "the budget counts the host's blocks too");

    vita::destroy_device(fixture.device);
    for (SceUID uid : uids) {
        void* base = nullptr;
        require(!shim_memblock_is_mapped(uid), "unmapped at teardown");
        require(sceKernelGetMemBlockBase(uid, &base) == SCE_OK, "and still the host's: never freed");
        require(sceKernelFreeMemBlock(uid) == SCE_OK, "the host may free it");
    }
    require_clean();
}

GXM_TEST("the display buffers are zeroed once and have one sync object each") {
    DeviceFixture fixture;
    fixture.create_ok();
    const vita::Device& device = fixture.device;
    // The shim fills a new memblock with 0xCD, so a zero here was written by the core.
    for (const vita::DisplayBuffer& buffer : device.display) {
        require(buffer.memory.bytes >= 960u * 544u * 4u && buffer.sync != nullptr, "buffer and sync object");
        const uint8_t* bytes = static_cast<const uint8_t*>(buffer.memory.base);
        require(std::all_of(bytes, bytes + buffer.memory.bytes, [](uint8_t b) { return b == 0; }), "zeroed");
    }
    require(shim_live(ShimObject::SyncObject) == 3, "three sync objects");
    const std::vector<size_t> surfaces = find_all("sceGxmColorSurfaceInit");
    require(surfaces.size() == 4, "the back buffer and three display buffers");
    // Display surfaces: A8B8G8R8, linear, 960x544, pitch 960 (spec M17-D13).
    const GxmCall& display_surface = shim_calls()[surfaces[1]];
    require(display_surface.args[1] == SCE_GXM_COLOR_FORMAT_A8B8G8R8 && display_surface.args[2] == SCE_GXM_COLOR_SURFACE_LINEAR &&
                display_surface.args[5] == 960 && display_surface.args[6] == 544 && display_surface.args[7] == 960,
            "display surface geometry");
    require_clean();
}

GXM_TEST("the back buffer surfaces are 640x480 A8B8G8R8 and DF32_S8 with a separate stencil plane") {
    DeviceFixture fixture;
    fixture.create_ok();
    const vita::Device& device = fixture.device;
    const GxmCall& color = shim_calls()[find_all("sceGxmColorSurfaceInit")[0]];
    require(color.args[5] == 640 && color.args[6] == 480 && color.args[7] == 640 && color.args[8] == pointer_bits(device.back_color.base),
            "colour surface");
    const GxmCall& depth = shim_calls()[shim_find("sceGxmDepthStencilSurfaceInit")];
    require(depth.args[1] == SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8 && depth.args[3] == 640, "format and stride");
    require(depth.args[4] == pointer_bits(device.back_depth.memory.base), "depth plane");
    require(depth.args[5] == pointer_bits(static_cast<uint8_t*>(device.back_depth.memory.base) + 640 * 480 * 4), "stencil plane after it");
    require(device.back_depth.memory.bytes >= 640u * 480u * 5u, "1,536,000 bytes");
    require_clean();
}

GXM_TEST("create_device writes the static memory: sequential indices, slot guards and the whole constant prefix") {
    DeviceFixture fixture;
    fixture.create_ok();
    const vita::Device& device = fixture.device;
    // 0..63,999: a 16-bit GXM index must be lower than 64000 (VitaSDK gxm.h:931), and nothing past it is ever read.
    const uint16_t* indices = static_cast<const uint16_t*>(device.sequential_indices.base);
    for (uint32_t i = 0; i < m17::kMaxIndexedVertices; ++i) require(indices[i] == i, "index " + std::to_string(i));
    for (const vita::Span& slot : device.frame_slots) {
        const uint8_t* guard = static_cast<const uint8_t*>(slot.base) + slot.bytes - m17::kSlotGuardBytes;
        require(std::all_of(guard, guard + m17::kSlotGuardBytes, [](uint8_t b) { return b == 0; }),
                "16-byte overfetch guard (M17-D5)");
    }
    std::vector<uint8_t> prefix(m17::kArenaPrefixBytes);
    m17::fill_arena_prefix(prefix.data());
    require(std::memcmp(device.texture_arena.base, prefix.data(), prefix.size()) == 0, "the whole constant prefix");
    std::string why;
    require(m17::arena_prefix_intact(static_cast<const uint8_t*>(device.texture_arena.base), why), why);
    require(device.constant_block == device.texture_arena.base, "the constant block starts the arena's memblock");
    require(device.present_vertices == static_cast<uint8_t*>(device.texture_arena.base) + m17::kPresentVertexOffset &&
                device.present_indices == static_cast<uint8_t*>(device.texture_arena.base) + m17::kPresentIndexOffset,
            "present quad");
    // The present quad is still there after the fixed-function defaults and the white texel were written beside it.
    require(std::memcmp(device.present_vertices, m17::present_quad().vertices, sizeof m17::present_quad().vertices) == 0,
            "the present quad survives");
}

GXM_TEST("optional pools: the probe buffer only with probes, the bank only with a bank") {
    {
        DeviceFixture fixture;
        fixture.create_ok();
        require(fixture.device.probe.uid < 0 && fixture.device.bank.uid < 0, "neither by default");
    }
    {
        DeviceFixture fixture;
        fixture.options.budget.probe = true;
        fixture.options.budget.bank_bytes = 2 * kMiB;
        fixture.create_ok();
        require(fixture.device.probe.uid >= 0 && fixture.device.probe.bytes == 1310720 && fixture.device.probe.mapped, "probe buffer");
        require(fixture.device.bank.uid >= 0 && fixture.device.bank.bytes == 2 * kMiB && fixture.device.bank.mapped, "bank");
        require_clean();
    }
}

GXM_TEST("Razor modules and libperf load before sceGxmInitialize and unload after sceGxmTerminate") {
    DeviceFixture fixture;
    reset_profile_marks();
    fixture.options.razor = true;
    fixture.options.profile_start = &fake_profile_start;
    fixture.options.profile_stop = &fake_profile_stop;
    fixture.create_ok();
    require(fixture.device.razor.active(), "under the Razor contract");
    const size_t initialize = shim_find("sceGxmInitialize");
    const std::vector<size_t> loads = find_all("sceSysmoduleLoadModule");
    require(loads.size() == 2, "both modules");
    require(shim_calls()[loads[0]].args[0] == SCE_SYSMODULE_RAZOR_HUD && shim_calls()[loads[1]].args[0] == SCE_SYSMODULE_RAZOR_CAPTURE, "HUD, then capture");
    require(loads[1] < initialize, "before sceGxmInitialize");
    require(g_profile_started_at != SIZE_MAX && g_profile_started_at > loads[1] && g_profile_started_at <= initialize,
            "libperf starts after the modules, before sceGxmInitialize");
    require(sceSysmoduleIsLoaded(SCE_SYSMODULE_RAZOR_HUD) == SCE_SYSMODULE_LOADED, "loaded while running");

    vita::destroy_device(fixture.device);
    const size_t terminate = shim_find("sceGxmTerminate");
    require(terminate != SIZE_MAX, "terminated");
    const std::vector<size_t> unloads = find_all("sceSysmoduleUnloadModule");
    require(unloads.size() == 2 && unloads[0] > terminate && unloads[1] > terminate, "unloaded after sceGxmTerminate");
    require(g_profile_stopped_at != SIZE_MAX && g_profile_stopped_at > terminate, "libperf stopped after sceGxmTerminate");
    require(sceSysmoduleIsLoaded(SCE_SYSMODULE_RAZOR_HUD) == code(SCE_SYSMODULE_ERROR_UNLOADED), "gone again");
    require_clean();
}

GXM_TEST("the libperf hooks: xplat's in a CPU-capture build, none in a GPU-timing build, a test's own in any") {
    const vita::ProfileHooks xplat{&fake_profile_start, &fake_profile_stop, &fake_profile_frame};
    const vita::ProfileHooks none{};
    // A CPU-capture build (JSRF_VITA_RAZOR) starts libperf, stops it, and syncs a CPU frame once a displayed frame.
    vita::ProfileHooks hooks = vita::choose_profile_hooks(none, vita::RazorCapture::cpu, xplat);
    require(hooks.start == &fake_profile_start && hooks.stop == &fake_profile_stop && hooks.frame == &fake_profile_frame,
            "xplat's three in a CPU-capture build");
    // A GPU-timing build (JSRF_VITA_RAZOR_GPU_TRACE) takes none of them: CPU and GPU traces share the PA hardware, and
    // the README's GPU-timing build makes no CPU frame sync and no CPU PERF initialization.
    hooks = vita::choose_profile_hooks(none, vita::RazorCapture::gpu_timing, xplat);
    require(!hooks.start && !hooks.stop && !hooks.frame, "no libperf and no sceRazorCpuSync in a GPU-timing build");
    hooks = vita::choose_profile_hooks(none, vita::RazorCapture::none, xplat);
    require(!hooks.start && !hooks.stop && !hooks.frame, "none outside a Razor build");
    // A hook the options name (a test's) is run in any build; the others still follow the build.
    const vita::ProfileHooks given{&failing_profile_start, nullptr, nullptr};
    hooks = vita::choose_profile_hooks(given, vita::RazorCapture::gpu_timing, xplat);
    require(hooks.start == &failing_profile_start && !hooks.stop && !hooks.frame, "the given start alone");
    hooks = vita::choose_profile_hooks(given, vita::RazorCapture::cpu, xplat);
    require(hooks.start == &failing_profile_start && hooks.stop == &fake_profile_stop && hooks.frame == &fake_profile_frame,
            "the given start, xplat's stop and frame");
    // This shim build defines neither JSRF_ENABLE_RAZOR nor JSRF_RAZOR_GPU_TRACE.
    require(vita::kRazorCapture == vita::RazorCapture::none, "the shim build captures nothing");
}

GXM_TEST("a Razor module that was already loaded is kept loaded") {
    DeviceFixture fixture;
    fixture.options.razor = true;
    require(sceSysmoduleLoadModule(SCE_SYSMODULE_RAZOR_HUD) == SCE_OK, "preload");
    fixture.create_ok();
    require(shim_count("sceSysmoduleLoadModule") == 2, "the preload and one load (capture)");
    vita::destroy_device(fixture.device);
    require(sceSysmoduleIsLoaded(SCE_SYSMODULE_RAZOR_HUD) == SCE_SYSMODULE_LOADED, "the HUD module stays");
    require(sceSysmoduleIsLoaded(SCE_SYSMODULE_RAZOR_CAPTURE) == code(SCE_SYSMODULE_ERROR_UNLOADED), "the capture module goes");
}

GXM_TEST("without Razor no module is loaded and no libperf is started") {
    DeviceFixture fixture;
    reset_profile_marks();
    fixture.options.profile_start = &fake_profile_start;
    fixture.options.profile_stop = &fake_profile_stop;
    fixture.create_ok();
    vita::destroy_device(fixture.device);
    require(shim_count("sceSysmoduleLoadModule") == 0 && g_profile_started_at == SIZE_MAX && g_profile_stopped_at == SIZE_MAX, "none");
}

GXM_TEST("an init failure unloads the Razor modules too") {
    {
        DeviceFixture fixture;
        reset_profile_marks();
        fixture.options.razor = true;
        fixture.options.profile_start = &fake_profile_start;
        fixture.options.profile_stop = &fake_profile_stop;
        shim_fail("sceGxmInitialize", SCE_GXM_ERROR_DRIVER);
        require(!fixture.create(), "sceGxmInitialize failed");
        require(fixture.err.find("initialize") != std::string::npos, "names the call: " + fixture.err);
        require(sceSysmoduleIsLoaded(SCE_SYSMODULE_RAZOR_HUD) == code(SCE_SYSMODULE_ERROR_UNLOADED) &&
                    sceSysmoduleIsLoaded(SCE_SYSMODULE_RAZOR_CAPTURE) == code(SCE_SYSMODULE_ERROR_UNLOADED),
                "modules unloaded");
        require(g_profile_stopped_at != SIZE_MAX, "libperf stopped");
        require(shim_count("sceGxmTerminate") == 0, "libgxm never came up, so no sceGxmTerminate");
        require_clean();
    }
    {
        // A failing libperf start stops the whole creation, with the modules unloaded again.
        DeviceFixture fixture;
        fixture.options.razor = true;
        fixture.options.profile_start = &failing_profile_start;
        require(!fixture.create() && fixture.err.find("libperf") != std::string::npos, "libperf: " + fixture.err);
        require(sceSysmoduleIsLoaded(SCE_SYSMODULE_RAZOR_HUD) == code(SCE_SYSMODULE_ERROR_UNLOADED), "unloaded");
        require(shim_count("sceGxmInitialize") == 0, "no libgxm call after the failure");
    }
    {
        // A failure deep inside (the context) unwinds everything: no memblock, mapping or object is left.
        DeviceFixture fixture;
        fixture.options.razor = true;
        fixture.options.profile_start = &fake_profile_start;
        fixture.options.profile_stop = &fake_profile_stop;
        reset_profile_marks();
        shim_fail("sceGxmCreateContext", kShimErrorOutOfHostMemory);
        require(!fixture.create(), "context creation failed");
        require(shim_memblock_count() == 0 && shim_mappings().empty(), "no memblock or mapping left");
        require(shim_live(ShimObject::Context) == 0 && shim_live(ShimObject::SyncObject) == 0 && shim_live(ShimObject::RenderTarget) == 0,
                "no object left");
        require(shim_count("sceGxmTerminate") == 1 && g_profile_stopped_at != SIZE_MAX, "terminated and libperf stopped");
        require(sceSysmoduleIsLoaded(SCE_SYSMODULE_RAZOR_HUD) == code(SCE_SYSMODULE_ERROR_UNLOADED), "modules unloaded");
        require_clean();
    }
}

GXM_TEST("a failed allocation names the pool and the bytes") {
    DeviceFixture fixture;
    shim_set_memory_budget(ShimMemory::Cdram, 20 * kMiB);   // less than the texture arena and the rest need
    require(!fixture.create(), "an allocation failed");
    require(fixture.err.find("cannot allocate") != std::string::npos && fixture.err.find("bytes") != std::string::npos,
            "names the pool and bytes: " + fixture.err);
    require(shim_memblock_count() == 0, "and everything allocated before it was freed");
    require_clean();
}

GXM_TEST("no sceGxmFinish before teardown, and teardown follows the SDK's order") {
    DeviceFixture fixture;
    fixture.create_ok();
    require(shim_count("sceGxmFinish") == 0, "creation submits nothing and never finishes");
    require(shim_count("sceGxmBeginScene") == 0, "no scene during creation");
    const m17::Budget budget_after_create = fixture.device.budget;   // destroy_device resets the device
    vita::destroy_device(fixture.device);

    require(shim_count("sceGxmFinish") == 1, "exactly one finish, at teardown (spec M17-D2)");
    const size_t finish = shim_find("sceGxmFinish");
    const size_t queue_finish = shim_find("sceGxmDisplayQueueFinish");
    const size_t sync_destroy = shim_find("sceGxmSyncObjectDestroy");
    const size_t patcher_destroy = shim_find("sceGxmShaderPatcherDestroy");
    const size_t target_destroy = shim_find("sceGxmDestroyRenderTarget");
    const size_t context_destroy = shim_find("sceGxmDestroyContext");
    const size_t first_unmap = shim_find("sceGxmUnmapMemory");
    const size_t terminate = shim_find("sceGxmTerminate");
    require(finish < queue_finish && queue_finish < sync_destroy && sync_destroy < patcher_destroy &&
                patcher_destroy < target_destroy && target_destroy < context_destroy && context_destroy < first_unmap &&
                first_unmap < terminate,
            "finish, display queue, sync objects, patcher, render targets, context, unmap, terminate");
    // A memblock is freed only after its unmap, and the render-target driver memory after its target is destroyed.
    require(first_call_after("sceKernelFreeMemBlock", target_destroy) != SIZE_MAX, "driver memory freed after the targets");
    size_t mapped_pools = 0;
    for (const m17::Pool& pool : budget_after_create.pools)
        if (pool.mapping != m17::PoolMapping::ByLibgxm && pool.mapping != m17::PoolMapping::Unmapped) ++mapped_pools;
    require(shim_count("sceGxmUnmapMemory") + shim_count("sceGxmUnmapVertexUsseMemory") + shim_count("sceGxmUnmapFragmentUsseMemory") ==
                mapped_pools,
            "every mapping undone, once");
    require(shim_memblock_count() == 0 && shim_mappings().empty(), "and every memblock freed");
    require(shim_live(ShimObject::Context) == 0 && shim_live(ShimObject::RenderTarget) == 0 &&
                shim_live(ShimObject::SyncObject) == 0 && shim_live(ShimObject::ShaderPatcher) == 0,
            "no object left");
    require_clean();
    // A second destroy is harmless.
    vita::destroy_device(fixture.device);
    require(shim_count("sceGxmFinish") == 1 && shim_count("sceGxmTerminate") == 1, "nothing runs twice");
}

GXM_TEST("create_device refuses a second device and recovers after destroy") {
    DeviceFixture fixture;
    fixture.create_ok();
    std::string err;
    require(!vita::create_device(fixture.device, fixture.options, err) && err.find("already") != std::string::npos, "already created");
    vita::destroy_device(fixture.device);
    fixture.log.clear();
    fixture.create_ok();
    require(fixture.device.context != nullptr, "created again");
    require_clean();
}
