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

bool MappedMemory::allocate(uint32_t bytes, bool cdram, Mapping mapping, std::string& err) {
    if (uid_ >= 0 || !bytes) { err = "GXM invalid allocation request"; return false; }
    // SDK graphics guide 3.2/10.1; also verified against VitaSDK sysmem.h.
    const uint32_t alignment = cdram ? 256u << 10 : 4096;
    if (bytes > std::numeric_limits<uint32_t>::max() - (alignment - 1)) {
        err = "GXM allocation size overflows";
        return false;
    }
    size_ = (bytes + alignment - 1) & ~(alignment - 1);
    mapping_ = mapping;
    uid_ = sceKernelAllocMemBlock("jsrf-gxm", cdram ? SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW :
        SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, size_, nullptr);
    if (!check(uid_, "allocate mapped memory", err) ||
        !check(sceKernelGetMemBlockBase(uid_, &base_), "get memory base", err)) return false;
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
