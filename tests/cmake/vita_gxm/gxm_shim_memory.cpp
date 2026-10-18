// The libgxm recording shim: memblocks, GPU mappings, sysmodules and the display (plan Task 25; spec M17-D3, D13).
#include <algorithm>

#include "gxm_shim_internal.h"

namespace shim {
namespace {
constexpr size_t kPage = 4096;                      // sceGxmMapMemory's alignment (Sony's gxm/memory.h)
constexpr size_t kCdramGranularity = 256 * 1024;    // spec M17-D3
constexpr size_t kContiguousGranularity = 1024 * 1024;

int index_of(ShimMemory kind) { return static_cast<int>(kind); }

// A memblock type the shim knows (the macros in shim/psp2/kernel/sysmem.h) and the pool it draws from.
bool known_type(SceKernelMemBlockType type) {
    switch (type) {
        case SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW:
        case SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_R:
        case SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_L1WBWA_RW:
        case SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_DEVICE_RW:
        case SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_R:
        case SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_RW:
        case SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_NC_RW:
        case SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_GAME_RW:
        case SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_RW:
        case SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW:
            return true;
        default:
            return false;   // USER_RW and USER_RW_UNCACHE repeat MAIN_RW and MAIN_NC_RW, so the cases above cover them
    }
}

ShimMemory kind_of(SceKernelMemBlockType type) {
    switch (type) {
        case SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW:
        case SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_R:
        case SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_L1WBWA_RW:
            return ShimMemory::Cdram;
        case SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_RW:
        case SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW:
            return ShimMemory::PhysicallyContiguous;
        default:
            return ShimMemory::User;
    }
}

int clamp_to_int(size_t value) { return value > 0x7FFFFFFFu ? 0x7FFFFFFF : int(value); }

enum MappingKind { kGpu = 0, kVertexUsse = 1, kFragmentUsse = 2 };
const char* kind_name(int kind) { return kind == kGpu ? "gpu" : kind == kVertexUsse ? "vertex usse" : "fragment usse"; }

int map_range(const char* function, void* base_pointer, SceSize size, int kind, unsigned int* usse_offset) {
    State& s = state();
    if (!s.initialized) return SCE_GXM_ERROR_UNINITIALIZED;
    const uint8_t* base = static_cast<const uint8_t*>(base_pointer);
    if (!base || reinterpret_cast<uintptr_t>(base) % kPage != 0) {
        violation(std::string(function) + ": base is null or not 4 KiB aligned");
        return SCE_GXM_ERROR_INVALID_POINTER;
    }
    if (size == 0 || size % kPage != 0) {
        violation(std::string(function) + ": size " + std::to_string(size) + " is not a multiple of 4 KiB");
        return SCE_GXM_ERROR_INVALID_VALUE;
    }
    if (kind != kGpu && !usse_offset) return SCE_GXM_ERROR_INVALID_POINTER;
    const BlockRec* block = find_block_containing(base, size);
    if (!block) {
        violation(std::string(function) + ": the range is not inside one sceKernelAllocMemBlock block");
        return SCE_GXM_ERROR_INVALID_POINTER;
    }
    if (block->kind == ShimMemory::User && block->type != SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE) {
        // Global constraint of the M17 plan: GPU memory comes only from CDRAM, physically contiguous main memory, or
        // uncached user memory (USER_RW_UNCACHE, the frame arenas of spec M17-D5a). The GPU reads cached user memory
        // through the CPU's snooped port, 5.5 times slower (spikes note S6).
        violation(std::string(function) + ": mapped memory is cached user memory, in neither CDRAM, contiguous nor "
                  "uncached main memory (M17-D3, D5a)");
    }
    for (const MappingRec& mapping : s.mappings) {
        if (mapping.kind == kind && base < mapping.base + mapping.size && mapping.base < base + size) {
            violation(std::string(function) + ": the range overlaps one already mapped as " + kind_name(kind));
            return SCE_GXM_ERROR_DRIVER;
        }
    }
    MappingRec mapping;
    mapping.base = base;
    mapping.size = size;
    mapping.kind = kind;
    s.mappings.push_back(mapping);
    if (usse_offset) {
        *usse_offset = s.next_usse_offset;
        s.next_usse_offset += unsigned(size);
    }
    return SCE_OK;
}

int unmap_range(const char* function, void* base_pointer, int kind) {
    State& s = state();
    if (!s.initialized) return SCE_GXM_ERROR_UNINITIALIZED;
    for (auto it = s.mappings.begin(); it != s.mappings.end(); ++it) {
        if (it->kind == kind && it->base == base_pointer) {
            s.mappings.erase(it);
            return SCE_OK;
        }
    }
    violation(std::string(function) + ": the base does not match a mapped range");
    return SCE_GXM_ERROR_INVALID_POINTER;
}
}  // namespace

int memblock_class(SceKernelMemBlockType type) { return known_type(type) ? index_of(kind_of(type)) : -1; }

size_t memblock_granularity(ShimMemory kind) {
    switch (kind) {
        case ShimMemory::Cdram: return kCdramGranularity;
        case ShimMemory::PhysicallyContiguous: return kContiguousGranularity;
        default: return kPage;
    }
}

const BlockRec* find_block_containing(const void* address, size_t bytes) {
    const uint8_t* start = static_cast<const uint8_t*>(address);
    for (const auto& entry : state().blocks) {
        const BlockRec& block = entry.second;
        if (start >= block.base && start + bytes <= block.base + block.size) return &block;
    }
    return nullptr;
}

bool is_mapped(const void* base, size_t size) {
    const uint8_t* start = static_cast<const uint8_t*>(base);
    for (const MappingRec& mapping : state().mappings)
        if (start < mapping.base + mapping.size && mapping.base < start + size) return true;
    return false;
}

bool is_gpu_mapped(const void* base, size_t size) {
    const uint8_t* start = static_cast<const uint8_t*>(base);
    for (const MappingRec& mapping : state().mappings)
        if (mapping.kind == kGpu && start >= mapping.base && start + size <= mapping.base + mapping.size) return true;
    return false;
}

namespace behavior {

int sceKernelAllocMemBlock(const char* name, SceKernelMemBlockType type, SceSize size, SceKernelAllocMemBlockOpt*) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    if (!known_type(type)) {
        violation("sceKernelAllocMemBlock: unknown memblock type " + std::to_string(type));
        return SCE_KERNEL_ERROR_ILLEGAL_MEMBLOCK_TYPE;
    }
    const ShimMemory kind = kind_of(type);
    const size_t granularity = memblock_granularity(kind);
    if (size == 0 || size % granularity != 0) {
        violation("sceKernelAllocMemBlock: size " + std::to_string(size) + " is not a multiple of " +
                  std::to_string(granularity) + " (spec M17-D3)");
        return SCE_KERNEL_ERROR_ILLEGAL_MEMBLOCK_SIZE;
    }
    if (s.used[index_of(kind)] + size > s.budget[index_of(kind)]) return SCE_KERNEL_ERROR_NO_MEMORY;
    BlockRec block;
    block.uid = s.next_uid++;
    block.type = type;
    block.kind = kind;
    block.size = size;
    block.name = name ? name : "";
    block.storage.reset(new uint8_t[size + granularity]);
    const uintptr_t raw = reinterpret_cast<uintptr_t>(block.storage.get());
    block.base = reinterpret_cast<uint8_t*>((raw + granularity - 1) / granularity * granularity);
    std::memset(block.base, s.fill, size);
    s.used[index_of(kind)] += size;
    const SceUID uid = block.uid;
    s.blocks.emplace(uid, std::move(block));
    return uid;
}

int sceKernelGetMemBlockBase(SceUID uid, void** base) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    if (!base) return SCE_KERNEL_ERROR_INVALID_ARGUMENT;
    auto it = s.blocks.find(uid);
    if (it == s.blocks.end()) return SCE_KERNEL_ERROR_INVALID_UID;
    *base = it->second.base;
    return SCE_OK;
}

int sceKernelFreeMemBlock(SceUID uid) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    auto it = s.blocks.find(uid);
    if (it == s.blocks.end()) return SCE_KERNEL_ERROR_INVALID_UID;
    const BlockRec& block = it->second;
    if (is_mapped(block.base, block.size))
        violation("sceKernelFreeMemBlock: block " + block.name + " is still mapped with sceGxmMapMemory");
    for (const auto& target : s.render_targets)
        if (target.second.block == uid) violation("sceKernelFreeMemBlock: block " + block.name + " is a live render target's driver memory");
    s.used[index_of(block.kind)] -= block.size;
    s.blocks.erase(it);
    return SCE_OK;
}

int sceKernelGetFreeMemorySize(SceKernelFreeMemorySizeInfo* info) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    if (!info) return SCE_KERNEL_ERROR_INVALID_ARGUMENT;
    if (info->size != int(sizeof(SceKernelFreeMemorySizeInfo))) {
        violation("sceKernelGetFreeMemorySize: info->size was not set to sizeof(SceKernelFreeMemorySizeInfo)");
        return SCE_KERNEL_ERROR_INVALID_ARGUMENT;
    }
    info->size_user = clamp_to_int(s.budget[index_of(ShimMemory::User)] - s.used[index_of(ShimMemory::User)]);
    info->size_cdram = clamp_to_int(s.budget[index_of(ShimMemory::Cdram)] - s.used[index_of(ShimMemory::Cdram)]);
    info->size_phycont = clamp_to_int(s.budget[index_of(ShimMemory::PhysicallyContiguous)] -
                                      s.used[index_of(ShimMemory::PhysicallyContiguous)]);
    return SCE_OK;
}

int sceSysmoduleLoadModule(SceSysmoduleModuleId id) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    if (id == SCE_SYSMODULE_INVALID) return SCE_SYSMODULE_ERROR_INVALID_VALUE;
    state().modules.insert(int(id));
    return SCE_OK;
}

int sceSysmoduleUnloadModule(SceSysmoduleModuleId id) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return state().modules.erase(int(id)) ? SCE_OK : int(SCE_SYSMODULE_ERROR_UNLOADED);
}

int sceSysmoduleIsLoaded(SceSysmoduleModuleId id) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return state().modules.count(int(id)) ? int(SCE_SYSMODULE_LOADED) : int(SCE_SYSMODULE_ERROR_UNLOADED);
}

int sceDisplaySetFrameBuf(const SceDisplayFrameBuf* frame, SceDisplaySetBufSync sync) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    ++s.set_frame_buf_calls;
    if (sync != SCE_DISPLAY_SETBUF_IMMEDIATE && sync != SCE_DISPLAY_SETBUF_NEXTFRAME) return SCE_DISPLAY_ERROR_INVALID_VALUE;
    if (!frame) return SCE_OK;   // "If NULL is provided as pParam pointer, output is blacked out" (psp2/display.h)
    if (frame->size != sizeof(SceDisplayFrameBuf)) return SCE_DISPLAY_ERROR_INVALID_VALUE;
    if (!frame->base) return SCE_DISPLAY_ERROR_INVALID_ADDR;
    if (frame->pixelformat != SCE_DISPLAY_PIXELFORMAT_A8B8G8R8 && frame->pixelformat != SCE_DISPLAY_PIXELFORMAT_A2B10G10R10)
        return SCE_DISPLAY_ERROR_INVALID_PIXELFORMAT;
    if (frame->width == 0 || frame->height == 0 || frame->width > 960 || frame->height > 544)
        return SCE_DISPLAY_ERROR_INVALID_RESOLUTION;
    if (frame->pitch < frame->width) return SCE_DISPLAY_ERROR_INVALID_PITCH;
    if (reinterpret_cast<uintptr_t>(frame->base) % 256 != 0)
        violation("sceDisplaySetFrameBuf: the frame buffer is not 256-byte aligned (spec M17-D13)");
    return SCE_OK;
}

int sceDisplayWaitSetFrameBuf(void) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    ++state().wait_set_frame_buf_calls;
    return SCE_OK;
}

int sceGxmMapMemory(void* base, SceSize size, SceGxmMemoryAttribFlags attr) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    if (attr == 0 || (attr & ~SCE_GXM_MEMORY_ATTRIB_RW) != 0) {
        violation("sceGxmMapMemory: attribs must be READ, WRITE or RW");
        return SCE_GXM_ERROR_INVALID_VALUE;
    }
    return map_range("sceGxmMapMemory", base, size, kGpu, nullptr);
}

int sceGxmUnmapMemory(void* base) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return unmap_range("sceGxmUnmapMemory", base, kGpu);
}

int sceGxmMapVertexUsseMemory(void* base, SceSize size, unsigned int* offset) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return map_range("sceGxmMapVertexUsseMemory", base, size, kVertexUsse, offset);
}

int sceGxmUnmapVertexUsseMemory(void* base) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return unmap_range("sceGxmUnmapVertexUsseMemory", base, kVertexUsse);
}

int sceGxmMapFragmentUsseMemory(void* base, SceSize size, unsigned int* offset) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return map_range("sceGxmMapFragmentUsseMemory", base, size, kFragmentUsse, offset);
}

int sceGxmUnmapFragmentUsseMemory(void* base) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return unmap_range("sceGxmUnmapFragmentUsseMemory", base, kFragmentUsse);
}

}  // namespace behavior
}  // namespace shim

using namespace shim;

void shim_set_memory_budget(ShimMemory kind, size_t bytes) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    state().budget[index_of(kind)] = bytes;
}

size_t shim_memory_in_use(ShimMemory kind) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return state().used[index_of(kind)];
}

size_t shim_memblock_count() {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return state().blocks.size();
}

void shim_set_memory_fill(uint8_t value) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    state().fill = value;
}

std::vector<ShimMapping> shim_mappings() {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    std::vector<ShimMapping> result;
    for (const MappingRec& mapping : state().mappings) {
        ShimMapping entry;
        entry.base = mapping.base;
        entry.size = mapping.size;
        entry.kind = kind_name(mapping.kind);
        result.push_back(entry);
    }
    return result;
}

bool shim_memblock_is_mapped(SceUID block) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    auto it = state().blocks.find(block);
    return it != state().blocks.end() && is_mapped(it->second.base, it->second.size);
}

SceUID shim_memblock_of(const void* address) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    const BlockRec* block = find_block_containing(address, 1);
    return block ? block->uid : -1;
}
