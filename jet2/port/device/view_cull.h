// Leaving out a kept draw that lies wholly outside the picture (task M30o-V). The title sends 94-134k primitives a
// frame and the GPU keeps 20-34k: the hardware culls off-screen triangles only after it has run the vertex program on
// every vertex (Graphics Internals Guide line 219, "Culling happens after vertex shading (in the MTE)"), so a draw
// that no point of which can reach the picture still costs its vertex job and the device thread's work for it.
//
// What is proven, for one draw:
//   the box   when the geometry is kept, the x, y and z of every vertex's position input lie in lo..hi (and w is 1);
//   the rows  affine_run.h: before the screen-space end, r12.x, r12.y and r12.w are affine in that input;
//   the way   host/shaders.cpp ProgramVertexSource turns r12 into the clip position o.pos, with the screen-space end
//             (c58, c59) between: with s = head.screen and d = depthRange.zw,
//                X = s.z * ((r12.x*c58.x + c59.x*w)*s.x + (d.x - 1)*w) + s.w*w
//                Y = (1 - d.y)*w - s.y*(r12.y*c58.y + c59.y*w)
//                W = w
//             (rcc(w)*w is 1 for the w used here, and w == 0 or |w| < 1e-10, which the epilogue replaces, are kept
//             away), so X, Y and W are affine in the input too, and a box of inputs maps into the convex hull of the
//             images of its corners.
// The GPU draws of a triangle only the part inside -W <= X <= W, -W <= Y <= W, in homogeneous clip space (depth is not
// looked at). So the draw draws nothing when every corner of the box satisfies the same one of
//   X - W > m,   X + W < -m,   Y - W > m,   Y + W < -m   (with every corner's W above the eye margin), or
//   W < -eye    (every vertex behind the eye).
// Each is an affine inequality: it holds on the whole box, so on every vertex and on every point of every triangle
// (a convex combination of three vertices). Where the box crosses the eye plane nothing is proven and nothing is left
// out, though a side inequality may hold: the epilogue puts a w of less than 1e-10 to +1e-10, which moves a vertex of
// a tiny negative w to the other side of the eye and breaks the convexity, and libgxm's W clamp (gxm/state.cpp enables
// it; default 1e-5) moves such vertices too.
//
// The margins, beyond exactness. The GPU computes in floats, the rows exactly, and its rasterizer snaps:
//   m = |W|/32 + (Ex + Ew)/2^18 + 2^-10    |W|/32: a vertex must lie 1/32 of the half width past the edge (15 pixels
//                                          at 960 wide, 8 at 544 tall);
//       E = the magnitudes of every term of the row and of the epilogue's steps over the box: the rounding of a chain
//           of up to 64 float operations (2^-24 each) stays below E/2^18;
//   eye = 2^-10 + Ew/2^18                  clear of the W clamp (1e-5) and of the epilogue's rule (1e-10).
// Never proven (and so never left out): a coefficient, a bound or a margin that is not finite (a NaN or an infinity
// anywhere in the constants, the vertices or the arithmetic); |W| above 1e15 (rcc clamps); the depth planes are not
// used; lines and points (their width reaches inside); a draw that samples its own target (a copy is made first).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <vector>

#include "affine_run.h"
#include "position_program.h"

namespace jet2::device {

constexpr float kCullWiden = 1.0f + 1.0f / 32;          // of W, on each side
constexpr float kCullRounding = 1.0f / 262144;          // 2^-18, of the magnitudes
constexpr float kCullAbsolute = 1.0f / 1024;            // 2^-10, in clip units
constexpr float kCullEye = 1.0f / 1024;                 // 2^-10: clip w this far from the eye plane

// A kept geometry's vertices, seen once when it is kept.
struct GeometryBounds {
    bool box = false;            // lo..hi hold every vertex's x, y, z of the position input, and every w is 1
    uint8_t position = 0;        // the v register of the box: v0 where the geometry has it, else its lowest
    uint16_t attributes = 0;
    uint64_t same = 0;           // bit 4k + l: lane l of attribute register k has the same bits at every vertex
    float lo[3] = {}, hi[3] = {};
    std::vector<float> first;    // the first vertex: four floats an attribute, in register order
};

// vertices: `count` of them, four floats for each register in `attributes`, in register order (device.cpp s_fetched).
void bound_geometry(GeometryBounds & out, const float * vertices, uint32_t count, uint16_t attributes);

// The vertex shader's way back to clip space, as Prepare sets it up for this draw.
struct ScreenMap {
    float screen[4];        // VertexHeader.screen: 2 / width, 2 / height, wide, shift
    float half_pixel[2];    // depthRange.zw: 1 / hostWidth, 1 / hostHeight
    float row58[4], row59[4];   // c58 and c59 as the GPU gets them
};

enum class CullVerdict : uint8_t {
    kKept,        // a corner may be inside
    kLeft, kRight, kTop, kBottom, kBehind,   // outside: every vertex, by the side named (top: above, Y > W)
    kCrossing,    // the box crosses the eye plane: no side is proven
    // not tried
    kNoProgram, kNotTriangles, kPlaced, kFeedback, kNoBox, kEnd, kOtherInput, kUnknownLane, kNotFinite,
    kCount
};

inline bool is_outside(CullVerdict v) { return v >= CullVerdict::kLeft && v <= CullVerdict::kBehind; }

// The box test on its own, given the rows.
CullVerdict judge_box(const AffineResult & rows, const GeometryBounds & bounds, const ScreenMap & map);

// What a kept draw is.
struct CullDraw {
    const PositionProgram * program = nullptr;   // null: no vertex program is bound
    const GeometryBounds * bounds = nullptr;
    const float (*constants)[4] = nullptr;       // the 192 registers
    const float (*vertex_data)[4] = nullptr;     // v0..v15, for the inputs no attribute supplies
    ScreenMap map = {};
    bool triangles = false;                      // a triangle list or strip
    bool whole_picture = false;                  // drawn in the middle or stretched: one pass over the picture
    bool feedback = false;                       // a stage samples the target drawn to
    uint32_t indices = 0;
};

CullVerdict judge_draw(const CullDraw & draw);

enum class CullMode : uint8_t { kOff, kCount, kOn, kCheck };
// What to do with the draw.
enum class CullAction : uint8_t {
    kDraw,
    kLeaveOut,     // nothing is recorded
    kDrawMarked,   // drawn, with the mark that the frame compare's proven pass skips
};

const char * cull_mode_name(CullMode mode);
// "on", "off", "count" or "check"; false for anything else (mode is then unchanged).
bool parse_cull_mode(const char * value, CullMode & mode);

// The mode, the counts of a second, and the one mark the device thread's DrawPlaced reads. One thread (the one that
// draws).
class ViewCull {
public:
    CullMode mode = CullMode::kCount;
    bool marking = false;   // the kept draw being drawn is proven outside (check)

    // Judges the draw (nothing at all with kOff), counts it and says what to do.
    CullAction kept_draw(const CullDraw & draw);
    // The time of one test, for the draws that are timed.
    void add_time(uint64_t us);
    // Once a frame, with the time in microseconds: true when a second has gone by, with the line of the frames since
    // the last one (means a frame) in `line`; the counts then start again.
    bool end_frame(uint64_t now_us, char * line, size_t size);

private:
    struct Counts {
        uint32_t frames = 0, tried = 0;
        uint32_t draws[static_cast<int>(CullVerdict::kCount)] = {};
        uint64_t indices[static_cast<int>(CullVerdict::kCount)] = {};
        uint32_t timed = 0;
        uint64_t time_us = 0;
    };
    Counts counts_;
    uint64_t since_us_ = 0;
};

}  // namespace jet2::device
