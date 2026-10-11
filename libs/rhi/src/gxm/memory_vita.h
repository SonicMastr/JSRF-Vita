#pragma once
#include <psp2/gxm.h>
#include <psp2/kernel/sysmem.h>
#include <string>

namespace rhi::gxm {
enum class Mapping { Data, ReadOnlyData, VertexUsse, FragmentUsse };
enum class MemoryPool { UncachedMain, Cdram, UncachedContiguous };
bool check(int status, const char* operation, std::string& err);

// The owning context must drain GPU work before these allocations are reset.
class MappedMemory {
public:
    ~MappedMemory() { reset(); }
    MappedMemory() = default;
    MappedMemory(const MappedMemory&) = delete;
    MappedMemory& operator=(const MappedMemory&) = delete;
    bool allocate(uint32_t bytes, MemoryPool pool, Mapping mapping, std::string& err);
    void reset();
    void* data() const { return base_; }
    uint32_t size() const { return size_; }
    uint32_t usse_offset() const { return offset_; }
private:
    SceUID uid_ = -1;
    void* base_ = nullptr;
    uint32_t size_ = 0, offset_ = 0;
    Mapping mapping_ = Mapping::Data;
    bool mapped_ = false;
};
} // namespace rhi::gxm
