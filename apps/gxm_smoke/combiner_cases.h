#pragma once
#include <rhi/draw_types.h>
#include <xshader/combiner.h>
#include <vector>

// Synthetic source configurations shared by the host bank builder and the
// device's independent CPU-reference pixels. No game-derived data.
namespace gxm_smoke {
namespace cb = xshader::combiner;
struct Case {
    cb::Config config;
    cb::Vec4 diffuse{.75f, .5f, .25f, .5f}, specular{.25f, .125f, .375f, .25f};
    rhi::CompareFunc alpha = rhi::CompareFunc::Always;
    bool combiners = true;
    rhi::StageKey stages[2];
};
Case base();
Case dependent_eight();
std::vector<Case> combiner_cases();
rhi::DrawCall combiner_draw(const Case&);
} // namespace gxm_smoke
