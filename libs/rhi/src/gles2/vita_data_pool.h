#pragma once

#include <cstdint>
#include <limits>

namespace rhi::gles2 {

template <typename Allocate>
void* reserve_aligned_vita_data(Allocate allocate, uint32_t size) {
    // Installed vitaGL's vgl.o advances its temporary pool without alignment;
    // gpu_utils.o passes these blocks to GXM transfers requiring 16 bytes
    // (M15 Vita driver notes). Keep the original pool allocation/lifetime and
    // reserve enough headroom to align the payload without overrunning it.
    constexpr uint32_t padding = 15;
    if (size > std::numeric_limits<uint32_t>::max() - padding) return nullptr;
    void* raw = allocate(size + padding);
    if (!raw) return nullptr;
    const uintptr_t aligned = (reinterpret_cast<uintptr_t>(raw) + padding) & ~uintptr_t(padding);
    return reinterpret_cast<void*>(aligned);
}

}  // namespace rhi::gles2
