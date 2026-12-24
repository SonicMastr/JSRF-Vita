#include "draw_changes.h"

#include <cstdio>
#include <cstring>

namespace jet2::gxm {

void DrawChanges::count(const SinkDraw& draw, bool same_programs) {
    const bool state = std::memcmp(&state_, draw.state, sizeof state_) == 0 && stencil_ref_ == draw.stencil_ref;
    const bool viewport = std::memcmp(viewport_, draw.viewport, sizeof viewport_) == 0;
    const bool scissor = std::memcmp(&scissor_, draw.scissor, sizeof scissor_) == 0;
    const bool targets = colour_ == draw.colour && depth_ == draw.depth;
    bool textures = true, samplers = true;
    for (int unit = 0; unit < 4; ++unit) {
        textures &= textures_[unit] == draw.textures[unit];
        if (draw.textures[unit] == nullptr) continue;
        samplers &= std::memcmp(&samplers_[unit], draw.samplers[unit], sizeof samplers_[unit]) == 0;
        samplers_[unit] = *draw.samplers[unit];
    }

    ++counts_.draws;
    counts_.programs += same_programs;
    counts_.state += state;
    counts_.viewport += viewport;
    counts_.scissor += scissor;
    counts_.targets += targets;
    counts_.textures += textures;
    counts_.samplers += samplers;
    counts_.constants += vertex_constants_ == draw.vertex_constants;
    counts_.geometry += geometry_ == draw.geometry && draw.geometry != nullptr;
    counts_.all += same_programs && state && viewport && scissor && targets && textures && samplers;

    colour_ = draw.colour;
    depth_ = draw.depth;
    std::memcpy(textures_, draw.textures, sizeof textures_);
    state_ = *draw.state;
    stencil_ref_ = draw.stencil_ref;
    std::memcpy(viewport_, draw.viewport, sizeof viewport_);
    scissor_ = *draw.scissor;
    vertex_constants_ = draw.vertex_constants;
    geometry_ = draw.geometry;
}

bool DrawChanges::line(std::string& out) {
    if (frames_ == 0) return false;
    const uint32_t frames = frames_;
    const auto mean = [frames](uint32_t n) { return (n + frames / 2) / frames; };
    const Counts& c = counts_;
    char text[320];
    std::snprintf(text, sizeof text,
                  "gxm: changes: a frame %u draws, as the draw before: programs %u, state %u, viewport %u, scissor %u, "
                  "targets %u, textures %u, samplers %u, constants %u, mesh %u; all but constants and mesh %u",
                  mean(c.draws), mean(c.programs), mean(c.state), mean(c.viewport), mean(c.scissor), mean(c.targets),
                  mean(c.textures), mean(c.samplers), mean(c.constants), mean(c.geometry), mean(c.all));
    out = text;
    counts_ = Counts{};
    frames_ = 0;
    return true;
}

}  // namespace jet2::gxm
