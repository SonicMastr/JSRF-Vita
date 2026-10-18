#include "frame_arenas.h"

#include <psp2/kernel/sysmem.h>

#include <cstdio>
#include <cstring>

#include "log.h"

namespace host::native_host::vita {

// Installed psp2/kernel/sysmem.h; spikes note S6 measured both kinds (USER_RW_UNCACHE: the GPU reads it as fast as
// uncached contiguous memory, the CPU writes it a third faster than cached memory).
static_assert(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE == 0x0C208060, "uncached user memblock type");
static_assert(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW == 0x0C20D060, "cached user memblock type");

bool allocate_frame_arenas(const host::FrameArenaPlan& plan, std::vector<rhi::ArenaBlock>& blocks, std::string& err) {
    const SceKernelMemBlockType type =
        plan.uncached ? SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE : SCE_KERNEL_MEMBLOCK_TYPE_USER_RW;
    const char* type_name = plan.uncached ? "USER_RW_UNCACHE" : "USER_RW";
    for (uint32_t i = 0; i < plan.blocks; ++i) {
        const SceUID uid = sceKernelAllocMemBlock("jsrf-frame-arena", type, plan.block_bytes, nullptr);
        void* base = nullptr;
        const int status = uid < 0 ? uid : sceKernelGetMemBlockBase(uid, &base);
        if (status < 0) {
            char text[160];
            std::snprintf(text, sizeof text, "Vita frame arenas: cannot allocate block %u (%u bytes of %s): 0x%08X",
                          unsigned(i), unsigned(plan.block_bytes), type_name, unsigned(status));
            err = text;
            return false;
        }
        // The guard is zeroed once and never written again: the GPU may read into it, never the recording.
        uint8_t* data = static_cast<uint8_t*>(base);
        std::memset(data + plan.arena_bytes(), 0, plan.guard_bytes);
        blocks.push_back(rhi::ArenaBlock{data, plan.arena_bytes(), plan.guard_bytes});
    }
    log::write(log::Level::Info, "Vita frame arenas: %u x %u bytes %s (arena %u, guard %u)%s", unsigned(plan.blocks),
               unsigned(plan.block_bytes), type_name, unsigned(plan.arena_bytes()), unsigned(plan.guard_bytes),
               plan.uncached ? ": the gxm renderer draws them in place" : "");
    return true;
}

}  // namespace host::native_host::vita
