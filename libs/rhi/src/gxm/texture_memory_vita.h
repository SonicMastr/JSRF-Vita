#pragma once
#include "memory_vita.h"
#include "texture_heap.h"
#include <array>
#include <optional>

namespace rhi::gxm {
using TextureDescriptors = std::array<std::optional<SceGxmTexture>,4>;
// Native descriptors are CPU values; their underlying image revisions remain
// pinned by TextureHeap until fragment completion, independently of geometry.
class TextureMemory {
public:
    explicit TextureMemory(uint32_t capacity = kTexturePoolBytes) : capacity_(capacity) {}
    bool descriptors(const FrameList& frame, const TexturePlan& plan,
                     std::vector<TextureDescriptors>& out, std::string& err);
    void upload(const FrameList& frame, const TexturePlan& plan);
    void reset() { memory_.reset(); }
    void* data(const TextureImage& image) const {
        return static_cast<uint8_t*>(memory_.data()) + image.offset;
    }
    uint64_t upload_bytes() const { return uploaded_; }
    uint64_t initialized_bytes() const { return initialized_; }
    uint64_t copied_images() const { return copies_; }
    uint64_t preserved_bytes() const { return preserved_; }
private:
    uint32_t capacity_;
    MappedMemory memory_;
    uint64_t uploaded_ = 0, initialized_ = 0, copies_ = 0, preserved_ = 0;
};
} // namespace rhi::gxm
