#pragma once
// x87 sequences the original runs whose results no portable code reproduces bit for bit (spec M10-D2): the x87's
// transcendental instructions compute in its 64-bit extended format with its own algorithms. Each sequence the game
// uses is one function here, with a portable body. The hybrid host installs exact versions at boot (game_hybrid's
// install_exact_x87(), which runs the original instructions), so A/B there compares bit for bit; a native build runs
// the portable body.
//
// Arguments are doubles: the original computes them at the x87's 53-bit precision (the game's control word, set by
// the CRT at 0x0017DB1E; spec M9-D6 c), so a double holds them exactly.
#include <cstdint>

namespace game::x87 {

// FLD y; FLD x; FPATAN; FMUL dword scale; FISTP: the angle of the point (x, y), from atan2(y, x) in radians, times
// `scale`, rounded to the nearest integer (ties to even; 0x80000000 when out of range). The game's binary angles use
// a scale of 65536 / 2pi. The portable body rounds the product in double, so it differs from the x87 only when the
// scaled angle lies within about 1e-11 of a half-integer (spec M10 R2).
int32_t atan2_to_angle(double y, double x, float scale);

// The exact versions, one per sequence; a null entry runs the portable body.
struct ExactHooks {
    int32_t (*atan2_to_angle)(double y, double x, float scale) = nullptr;
};
// Installs `hooks` (nullptr for the portable bodies). Called once at boot, before any game code runs.
void set_exact_hooks(const ExactHooks* hooks);
// The hooks installed, or nullptr.
const ExactHooks* exact_hooks();

}  // namespace game::x87
