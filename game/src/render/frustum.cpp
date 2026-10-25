// The view-frustum sphere tests of the render library (render.h): 0x00153B70 and the device method 0x00153C50 that
// reaches it. Disassembly 0x00153B70-0x00153C92. Every COMISS is written as the condition the following jump reads
// (spec M10-D4), so a NaN coordinate takes the original's path.
#include "game/global.h"
#include "game/sse_arithmetic.h"
#include "render/render.h"

namespace game::render {

namespace {

constexpr xmem::GuestAddr kNearDepth = 0x0022E6AC;   // the near plane's depth
constexpr xmem::GuestAddr kFarDepth = 0x0022E6B0;    // the far plane's depth

// The frustum's side planes as (radius factor, depth factor) pairs, each tested as `edge +- radius * factor` against
// `depth * factor`.
constexpr xmem::GuestAddr kLeftPlane = 0x00264E80;     // x <= 0 side
constexpr xmem::GuestAddr kRightPlane = 0x00264E88;    // x > 0 side
constexpr xmem::GuestAddr kTopPlane = 0x00264E78;      // y >= 0 side
constexpr xmem::GuestAddr kBottomPlane = 0x00264E90;   // y < 0 side

float plane(xmem::GuestAddr base, uint32_t index) {
    return global<float>(base + 4 * index);
}

}  // namespace

uint32_t sphere_visibility(const float* sphere) {
    const float x = sphere[0], y = sphere[1], depth = sphere[2], radius = sphere[3];
    // 0x00153B73-0x00153B7A: COMISS x,0; JA. x > 0 tests the right plane, anything else (x <= 0, or NaN) the left.
    if (x > 0.0f) {
        // 0x00153BA0-0x00153BC1: x - radius * f0 against depth * f1; JC continues, so only "not >=" does.
        const float edge = sse_subtract(x, sse_multiply(radius, plane(kRightPlane, 0)));
        const float limit = sse_multiply(depth, plane(kRightPlane, 1));
        if (edge >= limit) return 0;
    } else {
        // 0x00153B7C-0x00153B9B: x + radius * f0 against depth * f1; JA continues.
        const float edge = sse_add(x, sse_multiply(radius, plane(kLeftPlane, 0)));
        const float limit = sse_multiply(depth, plane(kLeftPlane, 1));
        if (!(edge > limit)) return 0;
    }
    // 0x00153BD0-0x00153BD8: COMISS y,0; JC. y >= 0 tests the top plane, y < 0 (or NaN) the bottom.
    if (y >= 0.0f) {
        const float edge = sse_subtract(y, sse_multiply(radius, plane(kTopPlane, 0)));
        const float limit = sse_multiply(depth, plane(kTopPlane, 1));
        if (edge >= limit) return 0;   // 0x00153BF9: JC continues
    } else {
        const float edge = sse_add(y, sse_multiply(radius, plane(kBottomPlane, 0)));
        const float limit = sse_multiply(depth, plane(kBottomPlane, 1));
        if (!(edge > limit)) return 0;   // 0x00153C1F: JA continues
    }
    // 0x00153C30-0x00153C4B: the sphere's nearest depth against the near plane: CMOVC gives 2 unless it is >=.
    const float nearest = sse_subtract(depth, radius);
    return nearest >= global<float>(kNearDepth) ? 1 : 2;
}

uint32_t sphere_in_view(xmem::GuestAddr /*self*/, xmem::GuestAddr sphere) {
    const float* s = xmem::host<float>(sphere);
    const float depth = s[2], radius = s[3];
    // 0x00153C54-0x00153C77: depth + radius against the near plane (JBE returns 0 unless it is greater), depth -
    // radius against the far plane (JAE returns 0 when it is not below).
    const float farthest = sse_add(depth, radius);
    const float nearest = sse_subtract(depth, radius);
    if (!(farthest > global<float>(kNearDepth))) return 0;
    if (nearest >= global<float>(kFarDepth)) return 0;
    return sphere_visibility(s);
}

}  // namespace game::render
