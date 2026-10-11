#pragma once
#include "fragment_programs_vita.h"
#include "texture_memory_vita.h"

namespace rhi::gxm {
// M16-D8: bounded bring-up object budget, pending production qualification.
constexpr unsigned kMaxTargetColors = 32;
struct TargetBinding {
    SceGxmRenderTarget* target = nullptr;
    SceGxmColorSurface* color = nullptr;
    SceGxmDepthStencilSurface* depth = nullptr;
    bool* color_written = nullptr;
    bool* depth_written = nullptr;
};
// Color rendering objects and independent depth histories reference the image
// heap's exact storage. Their lifetime follows accepted fragment epochs.
class TargetSurfaces {
public:
    bool admits(const TexturePlan&, std::string& err) const;
    PrepareResult prepare(const TexturePlan&, const TextureMemory&, std::string& err);
    void retire(const TextureHeap&, uint64_t completed);
    TargetBinding binding(const TexturePass&);
    void reset(); // Caller drains its context before releasing native objects.
    size_t colors() const { return colors_.size(); }
    size_t depths() const { return depths_.size(); }
private:
    struct Color {
        TextureId id = 0;
        SceGxmRenderTarget* target = nullptr;
        SceGxmColorSurface surface{};
        bool written = false;
    };
    struct Depth {
        TextureId id = 0;
        SceGxmDepthStencilSurface surface{};
        bool written = false;
    };
    Color* color(TextureId);
    Depth* depth(TextureId);
    std::vector<Color> colors_;
    std::vector<Depth> depths_;
};
} // namespace rhi::gxm
