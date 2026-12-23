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
// stores it, as the renderer cannot know whether a later scene will read it.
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
    SceneStart begin(SurfaceState* colour, SurfaceState* depth);
    void end() { open_ = false; }
    // A clear: true when it belongs to the open scene and is to be drawn there now; false when it is kept for the next
    // scene of that target.
    bool clear_colour(SurfaceState* target, const float rgba[4]);
    bool clear_depth(SurfaceState* target, bool depth, bool stencil, float z, uint8_t s);

    // JET2_GXM_DEPTH_STORE=never, a measurement of what the stores cost the GPU: no scene stores its depth buffer.
    // Left to itself the hardware keeps depth and stencil on chip (Graphics Internals Guide 3.2), so every store is
    // two megabytes of bandwidth at 960x544. A later scene that loads then reads stale values: the picture is right
    // only while a frame has one scene on each depth buffer.
    void never_store(bool never) { never_store_ = never; }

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
    bool never_store_ = false;
};

}  // namespace jet2::gxm
