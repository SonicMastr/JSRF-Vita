#include "game/x87.h"

#include <cmath>

#include "game/convert.h"

namespace game::x87 {
namespace {

const ExactHooks* g_hooks = nullptr;

}  // namespace

void set_exact_hooks(const ExactHooks* hooks) {
    g_hooks = hooks;
}

const ExactHooks* exact_hooks() {
    return g_hooks;
}

int32_t atan2_to_angle(double y, double x, float scale) {
    if (g_hooks && g_hooks->atan2_to_angle) return g_hooks->atan2_to_angle(y, x, scale);
    // FPATAN returns atan(ST1 / ST0) in the quadrant of (ST0, ST1), which is std::atan2(y, x); FMUL rounds the product
    // at the control word's 53 bits, a double; FISTP rounds to an integer, ties to even.
    return round_to_int32(std::atan2(y, x) * double(scale));
}

SinCos sin_cos(float angle) {
    if (g_hooks && g_hooks->sin_cos) return g_hooks->sin_cos(angle);
    // FLD of a dword is exact in a double; each FSTP dword rounds its result to a float.
    const double radians = angle;
    return {float(std::sin(radians)), float(std::cos(radians))};
}

}  // namespace game::x87
