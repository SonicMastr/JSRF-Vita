#pragma once
// A MemoryDevice over the PC's heap. It can be told to run out of one memory kind, to test what the arenas do then.
#include <cstdlib>
#include <cstring>
#include <map>

#include "memory.h"

namespace jet2gxm::test {

class FakeMemory : public MemoryDevice {
public:
    uint32_t cdram_left = 112u << 20;
    uint32_t main_left = 256u << 20;
    int live_blocks = 0;
    int mapped_total = 0;

    ~FakeMemory() override {
        for (auto& block : blocks_) std::free(block.second);
    }

    bool map_block(const char* name, MemoryKind kind, MemoryAccess, uint32_t bytes, MemoryBlock& out,
                   std::string& err) override {
        uint32_t& left = kind == MemoryKind::Cdram ? cdram_left : main_left;
        if (bytes > left || bytes % granule_of(kind) != 0) {
            err = std::string("fake: no ") + memory_kind_name(kind) + " for " + name;
            return false;
        }
        left -= bytes;
        // 4 KiB aligned like a mapped block, so offsets and pointers agree on alignment.
        void* base = std::aligned_alloc(4096, bytes);
        std::memset(base, 0xCD, bytes);
        out.base = static_cast<uint8_t*>(base);
        out.bytes = bytes;
        out.id = ++next_id_;
        out.kind = kind;
        blocks_[out.id] = base;
        ++live_blocks;
        ++mapped_total;
        return true;
    }
    void unmap_block(MemoryBlock& block) override {
        std::free(blocks_[block.id]);
        blocks_.erase(block.id);
        --live_blocks;
        block = MemoryBlock{};
    }

private:
    std::map<int32_t, void*> blocks_;
    int32_t next_id_ = 0;
};

}  // namespace jet2gxm::test
