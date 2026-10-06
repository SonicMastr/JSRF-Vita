// MSVC x86 inline assembly is allowed here because the hybrid layer is x86-only (spec M10-D2); the portable core
// never contains it.
#include "game/hybrid/x87_exact.h"

#include "game/x87.h"

namespace game::hybrid {

int32_t exact_atan2_to_angle(double y, double x, float scale) {
    int32_t angle;
    // As 0x0014C7D0 does it: y pushed first (ST1), x second (ST0); FPATAN leaves atan(ST1/ST0) in its quadrant; FMUL
    // by the dword scale; FISTP rounds by the control word's mode (round to nearest) and stores the dword.
    __asm {
        fld y
        fld x
        fpatan
        fmul scale
        fistp angle
    }
    return angle;
}

void install_exact_x87() {
    static const game::x87::ExactHooks hooks = {&exact_atan2_to_angle};
    game::x87::set_exact_hooks(&hooks);
}

}  // namespace game::hybrid
