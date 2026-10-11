#pragma once
#include "memory_vita.h"
#include <array>
#include <atomic>

namespace rhi::gxm {
// Display buffers use their own sync objects, independently of geometry
// notifications. Queue completion transfers scan-out ownership (guide 3.8).
class Display {
public:
    ~Display() { reset(); }
    void configure(SceGxmInitializeParams& params);
    bool initialize(SceGxmShaderPatcher* patcher, const void* source, std::string& err);
    bool present(SceGxmContext* context, std::string& err);
    bool read_pixel(uint32_t x, uint32_t y, uint8_t (&rgba)[4], std::string& err);
    void close_scene(SceGxmContext* context);
    void reset(); // Called after context finish/destruction, before patcher termination.
private:
    struct Flip { void* address; std::atomic<int>* error; };
    static void flip(const void* payload);
    std::array<MappedMemory, 2> buffers_;
    std::array<SceGxmColorSurface, 2> surfaces_{};
    std::array<SceGxmSyncObject*, 2> sync_{};
    MappedMemory geometry_;
    SceGxmRenderTarget* target_ = nullptr;
    SceGxmShaderPatcher* patcher_ = nullptr;
    SceGxmShaderPatcherId vertex_id_ = nullptr, fragment_id_ = nullptr;
    SceGxmVertexProgram* vertex_ = nullptr;
    SceGxmFragmentProgram* fragment_ = nullptr;
    SceGxmTexture source_{};
    SceGxmDepthStencilSurface depth_{};
    std::atomic<int> error_{0};
    uint32_t front_ = 0;
    bool visible_ = false, queued_ = false, scene_open_ = false;
};
} // namespace rhi::gxm
