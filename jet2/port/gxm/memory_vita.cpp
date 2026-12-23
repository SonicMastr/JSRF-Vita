#include "errors.h"
#include "memory_vita.h"

#include <psp2/gxm.h>
#include <psp2/kernel/sysmem.h>

#include <cstdio>

namespace jet2gxm {

namespace {

SceKernelMemBlockType block_type(MemoryKind kind) {
    switch (kind) {
        case MemoryKind::Cdram: return SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW;
        case MemoryKind::Contiguous: return SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW;
        default: return SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE;
    }
}

std::string code_text(const char* what, int status) {
    char text[96];
    std::snprintf(text, sizeof text, "%s: 0x%08X", what, unsigned(status));
    return text;
}

}  // namespace

bool VitaMemory::map_block(const char* name, MemoryKind kind, MemoryAccess access, uint32_t bytes, MemoryBlock& out,
                           std::string& err) {
    if (kind == MemoryKind::Libgxm) {
        err = "libgxm's memory is allocated by libgxm";
        return false;
    }
    const SceUID uid = sceKernelAllocMemBlock(name, block_type(kind), bytes, nullptr);
    if (uid < 0) {
        err = code_text("sceKernelAllocMemBlock", uid);
        return false;
    }
    void* base = nullptr;
    int status = sceKernelGetMemBlockBase(uid, &base);
    if (status < 0) {
        jet2::gxm::note_result("sceKernelFreeMemBlock", sceKernelFreeMemBlock(uid));
        err = code_text("sceKernelGetMemBlockBase", status);
        return false;
    }
    // The base and size of a mapping are 4 KiB aligned (Graphics guide 3.2); every block size is a whole page. A block
    // is mapped once, read-only unless the GPU writes it (guide 3.2 and 11.1).
    const unsigned int attributes = access == MemoryAccess::Read
                                        ? SCE_GXM_MEMORY_ATTRIB_READ
                                        : SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE;
    status = sceGxmMapMemory(base, bytes, SceGxmMemoryAttribFlags(attributes));
    if (status < 0) {
        jet2::gxm::note_result("sceKernelFreeMemBlock", sceKernelFreeMemBlock(uid));
        err = code_text("sceGxmMapMemory", status);
        return false;
    }
    out.base = static_cast<uint8_t*>(base);
    out.bytes = bytes;
    out.id = uid;
    out.kind = kind;
    return true;
}

void VitaMemory::unmap_block(MemoryBlock& block) {
    // The caller has made sure the GPU is done with it (sceGxmFinish at shutdown; guide 3.2).
    if (block.base) jet2::gxm::note_result("sceGxmUnmapMemory", sceGxmUnmapMemory(block.base));
    if (block.id >= 0) jet2::gxm::note_result("sceKernelFreeMemBlock", sceKernelFreeMemBlock(block.id));
    block = MemoryBlock{};
}

}  // namespace jet2gxm
