// Plan Task 29: render target sizes on the device (spec M17-D3), checked against the libgxm shim.
#include "gxm/m17/vita/target_sizes.h"
#include "shim_test_util.h"

using namespace scene_test;

// ---- target sizes -------------------------------------------------------------------------------------------------

GXM_TEST("a render target size is created with unmapped contiguous driver memory, once") {
    shim_reset();
    Session session;
    session.open();
    Device device;
    device.context = session.context;
    std::string err;
    std::vector<std::string> log;
    const LogFn logger = [&](const std::string& line) { log.push_back(line); };
    const size_t from = shim_calls().size();   // the session's own setup is not what is checked
    require(create_target_size(device, 640, 480, 2, logger, err), err);
    require(device.sizes.size() == 1 && device.sizes[0].width == 640 && device.sizes[0].height == 480 &&
                device.sizes[0].target != nullptr && device.sizes[0].scenes_per_frame == 2 && device.sizes[0].scenes_this_frame == 0,
            "the entry");
    const size_t size_query = shim_find("sceGxmGetRenderTargetMemSize", from);
    const size_t free_query = shim_find("sceKernelGetFreeMemorySize", from);
    const size_t allocate = shim_find("sceKernelAllocMemBlock", from);
    const size_t create = shim_find("sceGxmCreateRenderTarget", from);
    require(size_query < allocate && free_query < allocate && allocate < create, "size, budget check, memblock, then the render target");
    const GxmCall& alloc_call = shim_calls()[allocate];
    require(alloc_call.args[1] == SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW && alloc_call.args[2] % kMiB == 0 && alloc_call.args[2] >= kMiB,
            "uncached contiguous memory in whole MiB");
    require(!shim_memblock_is_mapped(device.sizes[0].driver_memory.uid) && !device.sizes[0].driver_memory.mapped,
            "never mapped (libgxm refuses a mapped driver block)");
    const SceGxmRenderTargetParams params = blob_as<SceGxmRenderTargetParams>(shim_calls()[create], 0);
    require(params.width == 640 && params.height == 480 && params.scenesPerFrame == 2 &&
                params.multisampleMode == SCE_GXM_MULTISAMPLE_NONE && params.driverMemBlock == device.sizes[0].driver_memory.uid,
            "the parameters");
    require(log.size() == 1 && contains(log[0], "640x480"), "logged");
    require(find_target_size(device, 640, 480) == 0 && find_target_size(device, 480, 640) == -1, "lookup");

    const size_t calls = shim_calls().size();
    require(create_target_size(device, 640, 480, 2, logger, err) && shim_calls().size() == calls && device.sizes.size() == 1,
            "a size that exists is not created again");

    // Scenes per frame are clamped to libgxm's range.
    require(create_target_size(device, 320, 240, 0, logger, err) && create_target_size(device, 128, 128, 99, logger, err), err);
    require(device.sizes[1].scenes_per_frame == 1 && device.sizes[2].scenes_per_frame == 8, "1..8");
    require(create_target_size(device, 64, 64, err) && device.sizes[3].scenes_per_frame == kLateSizeScenesPerFrame,
            "the short form uses the late-size default");

    for (TargetSize& size : device.sizes) {
        require(sceGxmDestroyRenderTarget(size.target) == SCE_OK, "destroy");
        free_span(size.driver_memory);
    }
    session.close();
    require_clean();
}

GXM_TEST("a render target size is refused past the 48-object limit, outside the extent range and over budget, naming the size") {
    shim_reset();
    Session session;
    session.open();
    shim_set_memory_budget(ShimMemory::PhysicallyContiguous, 64 * size_t(kMiB));
    Device device;
    device.context = session.context;
    std::string err;
    const LogFn quiet = [](const std::string&) {};
    const size_t session_allocations = shim_count("sceKernelAllocMemBlock");
    require(!create_target_size(device, 0, 480, 1, quiet, err) && contains(err, "0x480"), "zero width: " + err);
    require(!create_target_size(device, 640, 4097, 1, quiet, err) && contains(err, "640x4097"), "too tall: " + err);
    require(shim_count("sceKernelAllocMemBlock") == session_allocations, "no memory for a refused size");
    // 48 sizes exist already (placeholders: the shim's own limit counts the session's target too, and the 48-object rule is
    // checked before libgxm is asked).
    for (uint32_t i = 0; i < kMaxRenderTargets; ++i) {
        TargetSize placeholder;
        placeholder.width = 32 + i;
        placeholder.height = 32;
        device.sizes.push_back(placeholder);
    }
    const size_t blocks = shim_memblock_count();
    const size_t calls_before = shim_calls().size();
    require(!create_target_size(device, 1000, 1000, 1, quiet, err), "the 49th");
    require(contains(err, "1000x1000") && contains(err, "48"), "names the size and the limit: " + err);
    require(shim_memblock_count() == blocks && device.sizes.size() == kMaxRenderTargets && shim_calls().size() == calls_before,
            "nothing was allocated, added or asked of libgxm");
    device.sizes.clear();

    // The budget: contiguous memory still free, checked before the memblock is asked for.
    // The session already holds one 1 MiB driver block; leave room for exactly one more and half a MiB.
    shim_set_memory_budget(ShimMemory::PhysicallyContiguous, 2 * size_t(kMiB) + kMiB / 2);
    require(create_target_size(device, 640, 480, 1, quiet, err), err);
    const size_t allocations = shim_count("sceKernelAllocMemBlock");
    require(!create_target_size(device, 512, 512, 1, quiet, err), "over budget");
    require(contains(err, "512x512") && contains(err, "contiguous") && shim_count("sceKernelAllocMemBlock") == allocations,
            "names the size, says contiguous, and does not allocate: " + err);

    // A failed sceGxmCreateRenderTarget gives its memblock back.
    shim_set_memory_budget(ShimMemory::PhysicallyContiguous, 64 * size_t(kMiB));
    const size_t before = shim_memblock_count();
    shim_fail("sceGxmCreateRenderTarget", int64_t(SCE_GXM_ERROR_DRIVER));
    require(!create_target_size(device, 256, 256, 1, quiet, err) && contains(err, "256x256") && contains(err, "sceGxmCreateRenderTarget"),
            "the driver's refusal is reported: " + err);
    require(shim_memblock_count() == before && device.sizes.size() == 1, "and leaves nothing behind");
    for (TargetSize& size : device.sizes) {
        require(sceGxmDestroyRenderTarget(size.target) == SCE_OK, "destroy");
        free_span(size.driver_memory);
    }
    session.close();
    require_clean();
}
