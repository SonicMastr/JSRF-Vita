#pragma once
// The exact x87 sequences (spec M10-D2): game::x87's functions computed with the instructions the original runs, so
// that A/B on the hybrid host compares bit for bit. The host calls install_exact_x87() at boot.
#include <cstdint>

#include "game/x87.h"

namespace game::hybrid {

void install_exact_x87();

// The exact body of game::x87::atan2_to_angle: FLD, FLD, FPATAN, FMUL dword, FISTP. It runs under the calling thread's
// x87 control word, which on a guest thread is the game's (53-bit precision, round to nearest).
int32_t exact_atan2_to_angle(double y, double x, float scale);

// The exact body of game::x87::sin_cos: FLD dword, FSINCOS, FSTP dword twice (spec M11-D7).
game::x87::SinCos exact_sin_cos(float angle);

}  // namespace game::hybrid
