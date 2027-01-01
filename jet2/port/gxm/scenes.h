// Which render-thread operations share a libgxm scene, and what a new scene starts from. Pure decisions: the sink
// makes the libgxm calls.
//
// The GPU is tile based: every scene ends with its tiles written out, so scenes are kept few (Graphics Internals Guide
// 2.8 and 11). A scene keeps going while draws target the same colour buffer; a draw without a depth buffer joins a
// scene that has one, with the depth test off for it.
//
// Colour: a surface keeps its pixels across scenes (the background object reads them, guide 3.5), so only a clear has
// to be drawn: an opaque full-screen triangle first in the scene. Depth and stencil live on chip and reach memory only
// when the surface says so: a clear of both planes before the scene becomes the surface's background values with
// loading off, which costs nothing; otherwise the scene loads what the last one stored. Every scene with a depth buffer
// stores it, as the renderer cannot know whether a later scene will read it. A scene of the other multisample mode than
// the one that stored it starts as if nothing had been stored.
#pragma once

#include <cstdint>

namespace jet2::gxm {

// A render target as the planner sees it (a colour target or a depth-stencil buffer).
struct SurfaceState {
    bool pending_colour = false;   // cleared, and no scene has drawn the clear yet
    float rgba[4] = {};
    bool pending_depth = false, pending_stencil = false;
    float z = 0;
    uint8_t stencil = 0;
    bool stored = false;           // depth buffers: a scene has stored contents to load
    // And for how many samples a pixel (msaa.h): depth is stored a value a sample, so a scene with another number
    // cannot load it.
    uint8_t stored_samples = 1;
};

// What a new scene does first.
struct SceneStart {
    bool load = false, store = false;   // of the depth buffer (both false without one)
    float background_depth = 0;         // the game's depth is reversed: 0 is the far plane
    uint8_t background_stencil = 0;
    bool colour_quad = false;           // draw a clear quad first
    float rgba[4] = {};
    bool depth_quad = false, stencil_quad = false;
    float z = 0;
    uint8_t s = 0;
};

class Scenes {
public:
    bool open() const { return open_; }
    SurfaceState* colour() const { return colour_; }
    SurfaceState* depth() const { return depth_; }
    // Whether a draw on these targets goes into the open scene. Either may be null (no such buffer).
    bool fits(const SurfaceState* colour, const SurfaceState* depth) const {
        return open_ && colour == colour_ && (depth == nullptr || depth == depth_);
    }
    // Opens a scene on the targets, taking their pending clears. The open scene must have been ended.
    // `samples`: of the scene, a pixel.
    SceneStart begin(SurfaceState* colour, SurfaceState* depth, uint8_t samples = 1);
    void end() { open_ = false; }
    // A clear: true when it belongs to the open scene and is to be drawn there now; false when it is kept for the next
    // scene of that target.
    bool clear_colour(SurfaceState* target, const float rgba[4]);
    bool clear_depth(SurfaceState* target, bool depth, bool stencil, float z, uint8_t s);

    uint32_t count() const { return count_; }   // scenes begun this frame
    uint32_t take_count() {
        const uint32_t count = count_;
        count_ = 0;
        return count;
    }

private:
    bool open_ = false;
    SurfaceState* colour_ = nullptr;
    SurfaceState* depth_ = nullptr;
    uint32_t count_ = 0;
};

}  // namespace jet2::gxm
