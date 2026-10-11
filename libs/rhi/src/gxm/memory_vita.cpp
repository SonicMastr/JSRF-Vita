#include "memory_vita.h"
#include <cstdio>
#include <limits>

namespace rhi::gxm {
bool check(int status, const char* operation, std::string& err) {
    if (status >= 0) return true;
    char message[128];
    std::snprintf(message, sizeof message, "GXM %s failed: 0x%08X", operation, unsigned(status));
    err = message;
    return false;
}

bool MappedMemory::allocate(uint32_t bytes, MemoryPool pool, Mapping mapping, std::string& err) {
    if (uid_ >= 0 || !bytes) { err = "GXM invalid allocation request"; return false; }
    // GXM mapping needs 4K alignment, but the kernel's contiguous pool rejects
    // sub-MiB sizes. Console Size allocation checks accept 1/2/3 MiB and reject
    // 4/64/256 KiB and 1.5 MiB (M16 depth-memory note). Round its blocks to 1 MiB.
    const uint32_t alignment = pool == MemoryPool::UncachedContiguous ? 1u << 20 :
        pool == MemoryPool::Cdram ? 256u << 10 : 4096;
    if (bytes > std::numeric_limits<uint32_t>::max() - (alignment - 1)) {
        err = "GXM allocation size overflows";
        return false;
    }
    size_ = (bytes + alignment - 1) & ~(alignment - 1);
    mapping_ = mapping;
    auto type = SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE;
    const char* pool_name = "uncached main";
    if (pool == MemoryPool::Cdram) {
        type = SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW;
        pool_name = "CDRAM";
    } else if (pool == MemoryPool::UncachedContiguous) {
        // SDK kernel/sysmem/memblock.h: a separate LPDDR2 physical-contiguous
        // area, still CPU-uncached. GXM memory.h accepts its 4K-aligned USSE mapping.
        type = SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW;
        pool_name = "uncached contiguous main";
    }
    uid_ = sceKernelAllocMemBlock("jsrf-gxm", type, size_, nullptr);
    if (uid_ < 0) {
        char message[160];
        std::snprintf(message, sizeof message,
            "GXM allocate %u bytes in %s failed: 0x%08X", size_, pool_name, unsigned(uid_));
        err = message;
        return false;
    }
    if (!check(sceKernelGetMemBlockBase(uid_, &base_), "get memory base", err)) return false;
    int status;
    if (mapping == Mapping::VertexUsse) status = sceGxmMapVertexUsseMemory(base_, size_, &offset_);
    else if (mapping == Mapping::FragmentUsse) status = sceGxmMapFragmentUsseMemory(base_, size_, &offset_);
    else status = sceGxmMapMemory(base_, size_, mapping == Mapping::ReadOnlyData ? SCE_GXM_MEMORY_ATTRIB_READ :
        SceGxmMemoryAttribFlags(SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE));
    mapped_ = status >= 0;
    return check(status, "map memory", err);
}

void MappedMemory::reset() {
    if (mapped_) {
        if (mapping_ == Mapping::VertexUsse) (void)sceGxmUnmapVertexUsseMemory(base_);
        else if (mapping_ == Mapping::FragmentUsse) (void)sceGxmUnmapFragmentUsseMemory(base_);
        else (void)sceGxmUnmapMemory(base_);
    }
    if (uid_ >= 0) (void)sceKernelFreeMemBlock(uid_);
    uid_ = -1;
    base_ = nullptr;
    size_ = offset_ = 0;
    mapped_ = false;
}
} // namespace rhi::gxm
