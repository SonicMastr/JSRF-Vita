#pragma once
#include "memory_vita.h"
#include "diagnostic_support.h"
#include <array>

namespace rhi::gxm {
// Dedicated PSIZE entries keep triangle/line vertex fetch and exports intact.
// Pixel varyings match the existing fixed entries; device parity qualifies
// sharing their fragment programs without enlarging the fragment caches.
class PointPrograms {
public:
    bool initialize(SceGxmShaderPatcher*, std::string&);
    SceGxmVertexProgram* vertex(const DrawCall&) const;
    void reset(); // Context drained and unbound by owner.
private:
    SceGxmShaderPatcher* patcher_ = nullptr;
    std::array<SceGxmShaderPatcherId,3> ids_{};
    std::array<SceGxmVertexProgram*,4> vertices_{};
};
} // namespace rhi::gxm
