#include "gxm/m17/vita/target_sizes.h"

#include <algorithm>
#include <cstdio>

#include <psp2/gxm.h>
#include <psp2/kernel/sysmem.h>

namespace rhi::gxm::m17::vita {

namespace {

std::string size_name(uint32_t width, uint32_t height) {
    return "render target size " + std::to_string(width) + "x" + std::to_string(height);
}

std::string code_text(int status) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08X", unsigned(status));
    return text;
}

uint32_t round_up(uint32_t value, uint32_t granule) { return (value + granule - 1) / granule * granule; }

}  // namespace

void log_to_stderr(const std::string& line) { std::fprintf(stderr, "%s\n", line.c_str()); }

int find_target_size(const Device& device, uint32_t width, uint32_t height) {
    for (size_t i = 0; i < device.sizes.size(); ++i)
        if (device.sizes[i].width == width && device.sizes[i].height == height) return int(i);
    return -1;
}

bool create_target_size(Device& device, uint32_t width, uint32_t height, uint32_t scenes_per_frame, const LogFn& log,
                        std::string& err) {
    if (find_target_size(device, width, height) >= 0) return true;
    const std::string name = size_name(width, height);

    // 1. The extent. SceGxmRenderTargetParams::width and height are 16 bits and libgxm accepts up to 4096.
    if (width < 1 || height < 1 || width > kMaxTargetExtent || height > kMaxTargetExtent) {
        err = name + ": the width and height must be 1.." + std::to_string(kMaxTargetExtent);
        return false;
    }
    // 2. The object limit (spec M17-D3): every size is one SceGxmRenderTarget.
    if (device.sizes.size() >= kMaxRenderTargets) {
        err = name + ": " + std::to_string(kMaxRenderTargets) + " render targets exist already (SCE_GXM_MAX_RENDER_TARGETS)";
        return false;
    }

    SceGxmRenderTargetParams params{};
    params.flags = 0;
    params.width = uint16_t(width);
    params.height = uint16_t(height);
    params.scenesPerFrame = uint16_t(std::min(std::max(scenes_per_frame, 1u), kMaxScenesPerFrame));
    params.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
    params.multisampleLocations = 0;
    params.driverMemBlock = -1;   // SCE_UID_INVALID_UID while only the size is asked for

    unsigned int driver_bytes = 0;
    int status = sceGxmGetRenderTargetMemSize(&params, &driver_bytes);
    if (status < 0) {
        err = name + ": sceGxmGetRenderTargetMemSize failed: " + code_text(status);
        return false;
    }
    // The driver memory is an uncached contiguous memblock, which the kernel hands out in whole MiB (spec M17-D3).
    const uint32_t block_bytes = round_up(driver_bytes, kContiguousGranule);

    // 3. The budget: the contiguous memory still free, which the frame slots and every other target size draw on.
    SceKernelFreeMemorySizeInfo free_memory{};
    free_memory.size = int(sizeof free_memory);
    status = sceKernelGetFreeMemorySize(&free_memory);
    if (status < 0) {
        err = name + ": sceKernelGetFreeMemorySize failed: " + code_text(status);
        return false;
    }
    if (free_memory.size_phycont < 0 || uint32_t(free_memory.size_phycont) < block_bytes) {
        err = name + ": " + std::to_string(block_bytes) + " bytes of contiguous memory are needed for its driver memory and only " +
              std::to_string(std::max(free_memory.size_phycont, 0)) + " are free";
        return false;
    }

    const std::string block_name = "jsrf-gxm-target-" + std::to_string(width) + "x" + std::to_string(height);
    const SceUID uid = sceKernelAllocMemBlock(block_name.c_str(), SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, block_bytes, nullptr);
    if (uid < 0) {
        err = name + ": allocating " + std::to_string(block_bytes) + " bytes of contiguous driver memory failed: " + code_text(uid);
        return false;
    }
    // libgxm refuses a mapped driver block, so the block is never passed to sceGxmMapMemory (render_target.h).
    params.driverMemBlock = uid;

    SceGxmRenderTarget* target = nullptr;
    status = sceGxmCreateRenderTarget(&params, &target);
    if (status < 0) {
        (void)sceKernelFreeMemBlock(uid);
        err = name + ": sceGxmCreateRenderTarget failed: " + code_text(status);
        return false;
    }

    TargetSize size;
    size.width = width;
    size.height = height;
    size.target = target;
    size.driver_memory.uid = uid;
    size.driver_memory.bytes = block_bytes;
    size.driver_memory.mapped = false;
    size.scenes_per_frame = params.scenesPerFrame;
    device.sizes.push_back(size);
    if (log) {
        log("gxm target size " + std::to_string(width) + "x" + std::to_string(height) + ": scenes per frame " +
            std::to_string(params.scenesPerFrame) + ", driver memory " + std::to_string(block_bytes) + " bytes (" +
            std::to_string(device.sizes.size()) + " of " + std::to_string(kMaxRenderTargets) + " render targets)");
    }
    return true;
}

bool create_target_size(Device& device, uint32_t width, uint32_t height, std::string& err) {
    return create_target_size(device, width, height, kLateSizeScenesPerFrame, log_to_stderr, err);
}

void reset_scene_counts(Device& device) {
    for (TargetSize& size : device.sizes) size.scenes_this_frame = 0;
}

bool count_scene(TargetSize& size, BackendStats& stats) {
    ++size.scenes_this_frame;
    if (size.scenes_this_frame <= size.scenes_per_frame) return false;
    ++stats.scenes_per_frame_overflows;
    return true;
}

}  // namespace rhi::gxm::m17::vita
