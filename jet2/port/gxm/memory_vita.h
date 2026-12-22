#pragma once
// The MemoryDevice of the Vita: one memblock per map_block, mapped once for the GPU. Call only after sceGxmInitialize.
#include "memory.h"

namespace jet2gxm {

class VitaMemory : public MemoryDevice {
public:
    bool map_block(const char* name, MemoryKind kind, MemoryAccess access, uint32_t bytes, MemoryBlock& out,
                   std::string& err) override;
    void unmap_block(MemoryBlock& block) override;
};

}  // namespace jet2gxm
