// The render thread's own draws: clear quads and textured blits (copies and the final picture). They use the bank's
// fallback programs (tools/jet2shaders/fallback/*.cg): the vertex program for screen coordinates and the fragment
// program that multiplies texture 0 by the vertex colour, in its variant without `discard` (kFallbackQuadPixel).
#pragma once

#include <cstdint>

#include "gxm_calls.h"
#include "programs.h"
#include "sink_memory.h"
#include "state.h"

namespace jet2::gxm {

struct ClearValues {
    bool colour = false;
    float rgba[4] = {};
    bool depth = false;
    float z = 0;
    bool stencil = false;
    uint8_t s = 0;
};

// Pixels of the scene's target, x0/y0 inclusive, x1/y1 exclusive; or texture coordinates.
struct QuadRect {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};

// What a blit samples.
struct BlitSource {
    const TextureWords* words = nullptr;
    uint32_t identity = 0;
    TextureShapeFacts facts;
    bool linear = false;   // filter linearly (the picture is scaled)
};

class Quads {
public:
    Quads(GxmContext* context, const Bank& bank, ProgramCache& programs, SinkMemory& memory, DrawState& state,
          Bindings& bindings);

    // With each sceGxmBeginScene: the quads' fragment programs must be made for the scene's mode, as the game's are.
    void scene_began(bool multisampled) { multisampled_ = multisampled; }

    // Draws into the open scene, whose target is width x height. False (nothing drawn) without programs or scratch.
    bool clear(uint32_t width, uint32_t height, const QuadRect& rect, const ClearValues& values, bool depth_attached,
               Gaps& gaps);
    bool blit(uint32_t width, uint32_t height, const QuadRect& rect, const QuadRect& uv, const BlitSource& source,
              bool depth_attached, Gaps& gaps);

private:
    struct Corner {
        float position[4];   // x, y in pixels, depth (1 near, as the shader reverses it), 1 / w
        float attribute[4];  // the colour or the texture coordinates
    };
    bool draw(uint32_t width, uint32_t height, const Corner (&corners)[4], const ShaderRef& vertex,
              const gpu::State& state, const BlitSource& source, bool depth_attached, uint8_t stencil_ref, Gaps& gaps);

    GxmContext* context_;
    ProgramCache& programs_;
    SinkMemory& memory_;
    DrawState& state_;
    Bindings& bindings_;
    ShaderRef colour_vertex_, textured_vertex_, pixel_;
    bool multisampled_ = false;   // the open scene
};

}  // namespace jet2::gxm
