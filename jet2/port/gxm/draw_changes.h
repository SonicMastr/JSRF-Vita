// What of each draw the render thread submits is as the draw before had it (M41, JET2_GXM_CHANGES=1): the work a draw
// could skip. Counted while the sink draws, and logged once a second.
#pragma once

#include <cstdint>
#include <string>

#include "decode.h"

namespace jet2::gxm {

class DrawChanges {
public:
    // A submitted draw; `same_programs`: its programs are made of what the last one's were (gxm_sink.h ProgramsKey).
    void count(const SinkDraw& draw, bool same_programs);
    void frame() { ++frames_; }
    // The line for the draws counted since the last one, as means a frame, and starts again; false with no frame.
    bool line(std::string& out);

private:
    // Of the draw before.
    gpu::Texture* colour_ = nullptr;
    gpu::Texture* depth_ = nullptr;
    gpu::Texture* textures_[4] = {};
    gpu::Sampler samplers_[4] = {};
    gpu::State state_{};
    float viewport_[4] = {};
    RECT scissor_{};
    uint8_t stencil_ref_ = 0;
    const uint8_t* vertex_constants_ = nullptr;
    const gpu::Geometry* geometry_ = nullptr;

    // Since the last line.
    struct Counts {
        uint32_t draws = 0, programs = 0, state = 0, viewport = 0, scissor = 0, targets = 0, textures = 0,
                 samplers = 0, constants = 0, geometry = 0, all = 0;
    } counts_;
    uint32_t frames_ = 0;
};

}  // namespace jet2::gxm
